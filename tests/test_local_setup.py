"""`freefall local-model`: Holo in Ollama, against a stand-in for Ollama."""

import json

import httpx
import pytest

from freefall import cli, local_setup
from freefall.config import Config
from freefall.local_setup import DEFAULT, MODELS, LocalSetupError, Ollama

PICK = MODELS[DEFAULT]


class FakeOllama:
    def __init__(self, files=PICK.files, version="0.40.26", pull_error=None, cut=False):
        self.files, self.version, self.pull_error, self.cut = files, version, pull_error, cut
        self.models: dict[str, dict] = {}

    def __call__(self, request):
        path, body = request.url.path, json.loads(request.content or b"{}")
        if path == "/api/version":
            return httpx.Response(200, json={"version": self.version})
        if path == "/api/tags":
            return httpx.Response(200, json={"models": [{"name": n} for n in self.models]})
        if path == "/api/pull":
            rows = [{"status": "pulling manifest"}]
            if self.pull_error:
                rows.append({"error": self.pull_error})
            else:
                half = PICK.size // 2
                rows += [{"status": "pulling", "digest": "sha256:a", "completed": half}]
                if not self.cut:
                    rows += [{"status": "pulling", "digest": "sha256:b", "completed": half}, {"status": "success"}]
                    self.models[body["model"]] = {}
            return httpx.Response(200, text="".join(json.dumps(r) + "\n" for r in rows))
        if path == "/api/show":
            froms = "".join(f"FROM /models/blobs/sha256-{d}\n" for d in self.files)
            return httpx.Response(200, json={"modelfile": f"# FROM {body['model']}\n{froms}TEMPLATE x\n"})
        if path == "/api/create":
            self.models[body["model"]] = body
            return httpx.Response(200, json={"status": "success"})
        if path == "/api/delete":
            del self.models[body["model"]]
            return httpx.Response(200)
        return httpx.Response(404)

    def client(self):
        return Ollama(Config(), transport=httpx.MockTransport(self))


def test_install_leaves_one_model_with_room_for_a_screenshot():
    fake, seen = FakeOllama(), []
    local_setup.install(fake.client(), DEFAULT, seen.append)
    assert list(fake.models) == ["holo3.1-freefall:4b"]
    made = fake.models["holo3.1-freefall:4b"]
    assert made["from"] == PICK.source and made["parameters"] == {"num_ctx": 8192}
    assert seen == sorted(seen) and seen[-1] == 1.0 and 0.4 < seen[0] < 0.6
    assert local_setup.status(fake.client())[DEFAULT] is True
    local_setup.remove(fake.client(), DEFAULT)
    local_setup.remove(fake.client(), DEFAULT)
    assert fake.models == {}


def test_a_model_the_user_had_already_stays():
    fake = FakeOllama()
    fake.models[PICK.source] = {}
    local_setup.install(fake.client(), DEFAULT)
    assert set(fake.models) == {PICK.source, "holo3.1-freefall:4b"}


@pytest.mark.parametrize(
    "fake, says",
    [
        (FakeOllama(files=("0" * 64, PICK.files[1])), "not the model Freefall was tested with"),
        (FakeOllama(version="0.21.3"), "too old"),
        (FakeOllama(pull_error="no space left on device"), "no space left"),
        (FakeOllama(cut=True), "Try again"),
    ],
)
def test_nothing_is_set_up_when_a_step_fails(fake, says):
    with pytest.raises(LocalSetupError, match=says):
        local_setup.install(fake.client(), DEFAULT)
    assert fake.models == {}


def test_the_command_says_when_ollama_is_off(monkeypatch, capsys):
    def refuse(request):
        raise httpx.ConnectError("refused")

    monkeypatch.setattr(local_setup, "Ollama", lambda cfg: Ollama(cfg, transport=httpx.MockTransport(refuse)))
    assert cli.main(["local-model", "status"]) == 1
    assert capsys.readouterr().out.startswith("error Ollama is not running.")


def test_the_command_prints_the_lines_an_app_reads(monkeypatch, capsys):
    fake = FakeOllama()
    monkeypatch.setattr(local_setup, "Ollama", lambda cfg: fake.client())
    assert cli.main(["local-model", "install"]) == 0
    lines = capsys.readouterr().out.splitlines()
    assert lines[0].startswith("progress 0.") and lines[-1] == "ready"
    assert cli.main(["local-model", "status"]) == 0
    assert f"{DEFAULT} ready" in capsys.readouterr().out.splitlines()
