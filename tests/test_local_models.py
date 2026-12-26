import asyncio
import json

import httpx

from freefall import cli, local_models
from freefall.config import Config


def find(handler):
    servers = asyncio.run(local_models.find(Config(), transport=httpx.MockTransport(handler)))
    return {s.vendor: s for s in servers}


def test_ollama_says_which_models_read_images_and_which_run_elsewhere():
    can = {"qwen3-vl:4b": ["completion", "vision", "tools"], "llama3:8b": ["completion"], "big:cloud": ["vision"]}

    def handler(request):
        if request.url.port != 11434:
            raise httpx.ConnectError("refused")
        if request.url.path == "/api/tags":
            rows = [{"name": n, "size": 3_300_000_000} for n in can]
            rows[2]["remote_host"] = "https://ollama.com:443"
            return httpx.Response(200, json={"models": [*rows, {"name": "odd"}, {"size": 1}, "junk"]})
        name = json.loads(request.content)["model"]
        return httpx.Response(200, json={"capabilities": can[name]}) if name in can else httpx.Response(500)

    found = find(handler)
    models = {m.id: m for m in found["ollama"].models}
    assert {n: m.vision for n, m in models.items()} == {
        "qwen3-vl:4b": True,
        "llama3:8b": False,
        "big:cloud": True,
        "odd": None,
    }
    assert [n for n, m in models.items() if m.remote] == ["big:cloud"]
    assert models["qwen3-vl:4b"].spec == "ollama:qwen3-vl:4b"
    assert models["qwen3-vl:4b"].size == 3_300_000_000 and models["odd"].size is None
    assert not found["vllm"].running and found["vllm"].error == "not running"


def test_lmstudio_types_its_models_and_an_older_one_falls_back_to_the_plain_list():
    def new(request):
        rows = [{"id": "a", "type": "vlm"}, {"id": "b", "type": "llm"}, {"id": "c", "type": "embeddings"}]
        return httpx.Response(200, json={"data": rows})

    assert {m.id: m.vision for m in find(new)["lmstudio"].models} == {"a": True, "b": False}

    def old(request):
        if request.url.path == "/v1/models":
            return httpx.Response(200, json={"data": [{"id": "a"}]})
        return httpx.Response(404)

    found = find(old)
    assert [(m.spec, m.vision) for m in found["lmstudio"].models] == [("lmstudio:a", None)]
    assert found["ollama"].error == "HTTP 404"


def test_a_server_that_answers_something_else_is_not_running():
    found = find(lambda request: httpx.Response(200, text="<html>"))
    assert {s.error for s in found.values()} == {"unexpected response"}
    assert find(lambda request: httpx.Response(200, json={"data": None}))["vllm"].running


def test_the_key_goes_to_its_own_server_only(monkeypatch):
    monkeypatch.setenv("OLLAMA_API_KEY", "-".join(["synthetic", "ollama"]))
    seen = {}

    def handler(request):
        seen[request.url.port] = request.headers.get("authorization")
        return httpx.Response(200, json={"models": [], "data": []})

    find(handler)
    assert seen[11434] == "Bearer synthetic-ollama"
    assert seen[1234] is None and seen[8000] is None


def test_the_command_prints_what_an_app_reads(monkeypatch, capsys):
    async def fake(cfg):
        model = local_models.LocalModel("m", "ollama:m", True, 2_000_000_000)
        cloud = local_models.LocalModel("c", "ollama:c", None, None, True)
        return [
            local_models.LocalServer("ollama", "http://localhost:11434/v1", True, "", [model, cloud]),
            local_models.LocalServer("vllm", "http://localhost:8000/v1", error="not running"),
        ]

    monkeypatch.setattr(local_models, "find", fake)
    assert cli.main(["local-models", "--json"]) == 0
    data = json.loads(capsys.readouterr().out)
    assert data["servers"][0]["models"][0]["spec"] == "ollama:m"
    assert cli.main(["local-models"]) == 0
    text = capsys.readouterr().out
    assert "ollama:m" in text and "2.0 GB" in text and "runs on another host" in text
    assert "vllm: not running" in text
