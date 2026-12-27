"""FREEFALL_WARM_MODEL=1: the app that starts the brain has the model made
ready while the user still talks. And a finished reply keeps its connection."""

import asyncio
import json
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import httpx
import pytest

from freefall import local_models
from freefall.providers import ollama_load
from freefall.providers._http import aclose_all, connect, sse_json
from freefall.server import session as session_mod


class _Server(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    connections: set = set()
    seen: list = []

    def do_HEAD(self):
        self.connections.add(self.client_address)
        self.seen.append(("HEAD", self.headers.get("authorization")))
        self.send_response(404)
        self.send_header("content-length", "0")
        self.end_headers()

    def do_POST(self):
        self.connections.add(self.client_address)
        self.rfile.read(int(self.headers.get("content-length", 0)))
        self.send_response(200)
        self.send_header("content-type", "text/event-stream")
        self.send_header("transfer-encoding", "chunked")
        self.end_headers()
        for part in (b'data: {"n": 1}\n\n', b"data: [DONE]\n\n", b""):
            self.wfile.write(b"%x\r\n%s\r\n" % (len(part), part))
            self.wfile.flush()

    def log_message(self, *args):
        pass


@pytest.fixture
def server():
    _Server.connections, _Server.seen = set(), []
    http = ThreadingHTTPServer(("127.0.0.1", 0), _Server)
    threading.Thread(target=http.serve_forever, daemon=True).start()
    yield f"http://127.0.0.1:{http.server_address[1]}/v1"
    http.shutdown()
    http.server_close()


def test_every_turn_uses_the_connection_that_was_opened_early(server):
    async def go():
        try:
            await connect(server)
            for _ in range(3):
                events = sse_json(f"{server}/chat", headers={"authorization": "k"}, payload={}, base_url=server)
                assert [e async for e in events] == [{"n": 1}]
        finally:
            await aclose_all()

    asyncio.run(go())
    assert len(_Server.connections) == 1
    assert _Server.seen == [("HEAD", None)], "no key before a request needs it"


def ollama(size, on_card, loaded=False):
    calls = []

    def handler(request):
        calls.append(request.url.path)
        if request.url.path == "/api/generate":
            assert json.loads(request.content) == {"model": "big", "stream": False}
        there = loaded or "/api/generate" in calls
        rows = [{"name": "big:latest", "size": size, "size_vram": on_card}] if there else []
        return httpx.Response(200, json={"models": rows})

    asyncio.run(ollama_load.load("http://localhost:11434/v1", "big", transport=httpx.MockTransport(handler)))
    return calls


def said(capsys):
    lines = capsys.readouterr().out.splitlines()
    return [json.loads(line.removeprefix(ollama_load.LINE)) for line in lines]


def test_loading_is_told_and_so_is_a_model_too_big_for_the_card(capsys):
    assert "/api/generate" in ollama(24_000, 7_200)
    assert said(capsys) == [{"state": "loading"}, {"state": "ready", "on_card": 0.3}]
    assert ollama(3_000, 3_000, loaded=True) == ["/api/ps"], "it is in memory already"
    assert said(capsys) == [{"state": "ready"}]


def test_a_load_that_fails_does_not_stay_loading(capsys):
    def handler(request):
        return httpx.Response(200 if request.method == "GET" else 500, json={"models": []})

    with pytest.raises(httpx.HTTPStatusError):
        asyncio.run(ollama_load.load("http://localhost:11434/v1", "x", transport=httpx.MockTransport(handler)))
    assert said(capsys) == [{"state": "loading"}, {"state": "unknown"}]


def test_a_second_session_joins_the_warm_up_of_the_first():
    started = []

    class Slow:
        async def warm(self):
            started.append(1)
            await asyncio.sleep(0.05)

    async def go():
        first = asyncio.create_task(session_mod.warm_once("m", Slow()))
        await asyncio.sleep(0)
        await asyncio.sleep(0)
        first.cancel()  # the client closed that session
        await session_mod.warm_once("m", Slow())

    asyncio.run(go())
    assert started == [1]


def test_graphics_memory_is_the_largest_card_of_its_own(tmp_path, monkeypatch):
    def none(*args, **kwargs):
        raise FileNotFoundError

    monkeypatch.setattr(local_models.subprocess, "run", none)
    assert local_models.graphics_memory(tmp_path) is None
    for card, size in (("card0", 512 * 1024**2), ("card1", 8 * 1024**3)):
        (tmp_path / card / "device").mkdir(parents=True)
        (tmp_path / card / "device" / "mem_info_vram_total").write_text(f"{size}\n")
    assert local_models.graphics_memory(tmp_path) == 8 * 1024**3
