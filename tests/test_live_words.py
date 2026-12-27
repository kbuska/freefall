"""Live words (audio/live_words.py), against a stand-in for OpenRouter's
realtime transcription on a loopback port."""

import asyncio
import base64
import json
from contextlib import asynccontextmanager
from http import HTTPStatus

import pytest
from websockets.asyncio.server import serve

from freefall.audio import live_words
from freefall.audio.live_words import LiveWords, Spare, is_live, realtime_url
from freefall.audio.stt import make_stt
from freefall.config import Config
from test_early_stt import CountingSTT, feed_all, quiet, voiced
from test_server import HEADER, client, send, until

SPEC = "openrouter-live:mistralai/voxtral-mini-transcribe-realtime-3"
RATE = 24000


class Service:
    """Hears `said` a word at a time, one for each 100 ms of sound."""

    def __init__(self, said="open the settings", status=None, open_after=0.0, breaks=False, silent=False):
        self.said, self.status, self.open_after = said, status, open_after
        self.breaks, self.silent = breaks, silent
        self.requests, self.sessions, self.sound = [], [], bytearray()
        self.closed = 0

    async def refuse(self, connection, request):
        self.requests.append(request)
        await asyncio.sleep(self.open_after)
        if self.status:
            return connection.respond(HTTPStatus(self.status), "no\n")

    async def handle(self, ws):
        words, got = self.said.split(), 0
        try:
            async for message in ws:
                event = json.loads(message)
                match event["type"]:
                    case "session.update":
                        self.sessions.append(event["session"])
                        await ws.send(json.dumps({"type": "session.updated"}))
                    case "input_audio.append":
                        if self.breaks:
                            await ws.close()
                            return
                        self.sound.extend(base64.b64decode(event["audio"]))
                        while words and len(self.sound) >= (got + 1) * RATE * 2 // 10:
                            got += 1
                            text = words.pop(0)
                            await ws.send(
                                json.dumps(
                                    {"type": "transcription.text.delta", "text": text if got == 1 else f" {text}"}
                                )
                            )
                    case "input_audio.end" if not self.silent:
                        await ws.send(json.dumps({"type": "transcription.done", "text": self.said}))
        finally:
            self.closed += 1


@asynccontextmanager
async def service(monkeypatch, **options):
    fake = Service(**options)
    spare = Spare()
    monkeypatch.setattr(live_words, "SPARE", spare)
    monkeypatch.setenv("OPENROUTER_API_KEY", "test-key")
    async with serve(fake.handle, "127.0.0.1", 0, process_request=fake.refuse) as server:
        port = server.sockets[0].getsockname()[1]
        fake.config = Config(
            provider="fake",
            decider="fake",
            stt=SPEC,
            base_urls={"openrouter": f"http://127.0.0.1:{port}/api/v1"},
        )
        try:
            yield fake, spare
        finally:
            spare.drop()
            await asyncio.gather(*spare._closing)


def test_the_address_and_the_fallback_follow_the_openrouter_settings(monkeypatch):
    monkeypatch.setenv("OPENROUTER_API_KEY", "test-key")
    assert is_live(SPEC) and not is_live("openrouter:openai/whisper-large-v3-turbo")
    assert (
        realtime_url("https://openrouter.ai/api/v1", "mistralai/voxtral-mini-transcribe-realtime-3")
        == "wss://openrouter.ai/api/alpha/realtime?model=mistralai/voxtral-mini-transcribe-realtime-3"
    )
    stt = make_stt(SPEC, Config())
    assert stt.name.endswith(live_words.FALLBACK_MODEL)


def test_words_come_while_talking_and_all_of_them_at_the_end(monkeypatch):
    async def run():
        async with service(monkeypatch) as (fake, spare):
            spare.warm(SPEC, fake.config, RATE)
            seen = []
            live = LiveWords(spare.take(), on_words=seen.append)
            feed_all(live, quiet(200), voiced(600))
            async with asyncio.timeout(2):
                while len(seen) < 3:
                    await asyncio.sleep(0.01)
            assert seen == ["open", "open the", "open the settings"]
            assert await live.take() == "open the settings"
            assert bytes(fake.sound) == quiet(200) + voiced(600)
            assert fake.sessions[0]["audio_format"] == {"encoding": "pcm_s16le", "sample_rate": RATE}
            assert fake.requests[0].headers["Authorization"] == "Bearer test-key"

    asyncio.run(run())


def test_silence_is_never_sent(monkeypatch):
    async def run():
        async with service(monkeypatch) as (fake, spare):
            spare.warm(SPEC, fake.config, RATE)
            live = LiveWords(spare.take())
            feed_all(live, quiet(800))
            await asyncio.sleep(0.1)
            assert await live.take() is None and not fake.sound

    asyncio.run(run())


@pytest.mark.parametrize("problem", [{"status": 403}, {"open_after": 5.0}, {"breaks": True}, {"silent": True}])
def test_without_an_answer_the_whole_recording_is_transcribed(monkeypatch, problem):
    monkeypatch.setattr(live_words, "FINISH_S", 0.2)

    async def run():
        async with service(monkeypatch, **problem) as (fake, spare):
            spare.warm(SPEC, fake.config, RATE)
            live = LiveWords(spare.take())
            feed_all(live, voiced(600))
            await asyncio.sleep(0.1)
            async with asyncio.timeout(1):
                assert await live.take() is None

    asyncio.run(run())


def test_a_refused_account_is_asked_once_and_a_spare_is_used_once(monkeypatch):
    async def run():
        async with service(monkeypatch, status=403) as (fake, spare):
            for _ in range(3):
                spare.warm(SPEC, fake.config, RATE)
                await asyncio.sleep(0.05)
            assert len(fake.requests) == 1 and spare.take() is None
        async with service(monkeypatch) as (fake, spare):
            for _ in range(3):
                spare.warm(SPEC, fake.config, RATE)
            first = spare.take()
            assert first is not None and spare.take() is None
            assert await first.opening and len(fake.requests) == 1
            await first.discard()

    asyncio.run(run())


def test_an_unused_connection_is_closed(monkeypatch):
    monkeypatch.setattr(live_words, "SPARE_S", 0.1)

    async def run():
        async with service(monkeypatch) as (fake, spare):
            spare.warm(SPEC, fake.config, RATE)
            await asyncio.sleep(0.4)
            assert fake.closed == 1 and spare.take() is None

    asyncio.run(run())


async def talk(ws, *chunks, seq=1):
    for chunk in chunks:
        for i in range(0, len(chunk), 960):
            await ws.send(HEADER.pack(2, 0, seq) + chunk[i : i + 960])
            seq += 1
    return seq


@pytest.mark.parametrize("problem", [{}, {"status": 403}])
def test_a_spoken_request_uses_the_live_words_or_the_recording(monkeypatch, problem):
    stt = CountingSTT(text="open the settings please")
    monkeypatch.setattr("freefall.server.session.make_stt", lambda *a, **kw: stt)

    async def run():
        async with service(monkeypatch, **problem) as (fake, spare), client() as (ws, s):
            s.cfg.stt, s.cfg.base_urls = SPEC, fake.config.base_urls
            spare.warm(SPEC, s.cfg, RATE)
            await asyncio.sleep(0.1)
            await talk(ws, voiced(600))
            if not problem:
                await until(ws, "live.transcript", text="open the settings", final=False)
            assert s.job is None and not s.tasks.list()
            await send(ws, "input.audio.end")
            if problem:
                await until(ws, "task.updated", title="open the settings please")
                assert len(stt.calls) == 1
            else:
                await until(ws, "live.transcript", text="open the settings", final=True)
                await until(ws, "task.updated", title="open the settings")
                assert not stt.calls

    asyncio.run(run())
