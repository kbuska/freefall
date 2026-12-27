"""Sets up a model on this computer that can work the screen: Holo 3.1 in Ollama.

`freefall local-model status|install|remove [SPEC]`, in the same short lines
as `freefall speech-model`, so an app can show a button and a progress bar.

install has Ollama download the model, checks that it got the files Freefall
was tested with, and gives them a name of Freefall's own with a larger
context. Ollama's default on a graphics card under 24 GB is 4096 tokens
(https://docs.ollama.com/context-length). Freefall's prompt, a full screenshot
and the reply need more, and /v1/chat/completions has no field to ask for it.
"""

from __future__ import annotations

import json
import re
from dataclasses import dataclass
from typing import Any, Callable, Iterator
from urllib.parse import urlsplit

import httpx

from .config import Config, _is_loopback

CONTEXT = 8192
# Older versions cannot read these files (the picture part is a file of its own).
OLLAMA_MIN = (0, 30)
# A download can be quiet for a while when Ollama checks the finished file.
TIMEOUT = httpx.Timeout(300.0, connect=2.0)


@dataclass(frozen=True)
class Pick:
    source: str  # what Ollama downloads
    files: tuple[str, ...]  # their sha256: the model, then the part that sees
    size: int  # bytes


# H Company's Holo 3.1 (Apache 2.0), made smaller by mradermacher. The host is
# written out because Ollama takes huggingface.co and hf.co alike.
MODELS = {
    "ollama:holo3.1-freefall:4b": Pick(
        "huggingface.co/mradermacher/Holo-3.1-4B-GGUF:Q4_K_M",
        (
            "cfdd26e8e9ee34de0c052ea68fb5c61dd8f34986fa3e1b631e2bab6ab1b44ac9",
            "5118fd0455a94250a52ef741d5c3c836a6187e0ca18f851caf4abd746769aeac",
        ),
        3_433_281_888,
    ),
    "ollama:holo3.1-freefall:9b": Pick(
        "huggingface.co/mradermacher/Holo-3.1-9B-GGUF:Q4_K_M",
        (
            "e667aadce4ffd17cd351c5228bc5dd10bd4f362875c9bd4163ff2dee58249ff0",
            "f73c004cb5936351867593855eda826ece87f0bcc81539ee7f9a5e2beacaf5ad",
        ),
        6_253_340_544,
    ),
}
DEFAULT = "ollama:holo3.1-freefall:4b"


class LocalSetupError(RuntimeError):
    """In plain words, for the person setting it up."""


def _name(spec: str) -> str:
    return spec.partition(":")[2]


class Ollama:
    def __init__(self, cfg: Config, transport: httpx.BaseTransport | None = None):
        root = cfg.base_url("ollama").removesuffix("/v1")
        key = cfg.api_key("ollama")
        self.http = httpx.Client(
            base_url=root,
            timeout=TIMEOUT,
            trust_env=not _is_loopback(urlsplit(root).hostname),
            headers={"authorization": f"Bearer {key}"} if key else None,
            transport=transport,
        )

    def _call(self, method: str, path: str, **kw: Any) -> dict[str, Any]:
        try:
            r = self.http.request(method, path, **kw)
            r.raise_for_status()
            data = r.json() if r.content else {}
        except httpx.HTTPStatusError as exc:
            raise LocalSetupError(f"Ollama answered with an error (HTTP {exc.response.status_code}).") from exc
        except httpx.TransportError as exc:
            raise LocalSetupError(
                "Ollama is not running. Install it from https://ollama.com/download/linux, or start it with: "
                "sudo systemctl start ollama"
            ) from exc
        except ValueError as exc:
            raise LocalSetupError("Something other than Ollama answers at Ollama's address.") from exc
        return data if isinstance(data, dict) else {}

    def check_version(self) -> None:
        shown = str(self._call("GET", "/api/version").get("version", ""))
        m = re.match(r"(\d+)\.(\d+)", shown)
        if m and (int(m[1]), int(m[2])) < OLLAMA_MIN:
            raise LocalSetupError(
                f"Ollama {shown} is too old for this model. Update it: curl -fsSL https://ollama.com/install.sh | sh"
            )

    def names(self) -> set[str]:
        rows = self._call("GET", "/api/tags").get("models") or []
        return {str(r.get("name")) for r in rows if isinstance(r, dict)}

    def files(self, name: str) -> set[str]:
        """The sha256 of each file behind a model."""
        shown = self._call("POST", "/api/show", json={"model": name}).get("modelfile", "")
        return set(re.findall(r"(?m)^FROM .*sha256[-:]([0-9a-f]{64})\s*$", str(shown)))

    def pull(self, source: str) -> Iterator[dict[str, Any]]:
        try:
            with self.http.stream("POST", "/api/pull", json={"model": source}) as r:
                r.raise_for_status()
                for line in r.iter_lines():
                    row = json.loads(line) if line.strip() else {}
                    if isinstance(row, dict):
                        if row.get("error"):
                            raise LocalSetupError(f"Ollama could not download the model: {str(row['error'])[:200]}")
                        yield row
        except httpx.HTTPStatusError as exc:
            raise LocalSetupError(f"Ollama could not download the model (HTTP {exc.response.status_code}).") from exc
        except (httpx.TransportError, ValueError) as exc:
            raise LocalSetupError("The download stopped. Try again: it goes on from where it was.") from exc

    def create(self, name: str, source: str) -> None:
        body = {"model": name, "from": source, "parameters": {"num_ctx": CONTEXT}, "stream": False}
        self._call("POST", "/api/create", json=body)

    def delete(self, name: str) -> None:
        self._call("DELETE", "/api/delete", json={"model": name})


def status(ollama: Ollama) -> dict[str, bool]:
    names = ollama.names()
    return {spec: _name(spec) in names for spec in MODELS}


def install(ollama: Ollama, spec: str, progress: Callable[[float], None] = lambda p: None) -> None:
    pick = MODELS[spec]
    ollama.check_version()
    had = pick.source in ollama.names()
    done: dict[str, int] = {}
    finished = False
    for row in ollama.pull(pick.source):
        finished = row.get("status") == "success"
        digest, completed = row.get("digest"), row.get("completed")
        if isinstance(digest, str) and isinstance(completed, int):
            done[digest] = completed
            progress(min(0.99, sum(done.values()) / pick.size))
    if not finished:
        raise LocalSetupError("The download stopped. Try again: it goes on from where it was.")
    if ollama.files(pick.source) != set(pick.files):
        if not had:
            ollama.delete(pick.source)
        raise LocalSetupError("The download is not the model Freefall was tested with, so it is not used.")
    ollama.create(_name(spec), pick.source)
    if not had:
        ollama.delete(pick.source)  # only the second name: both share the files
    progress(1.0)


def remove(ollama: Ollama, spec: str) -> None:
    if _name(spec) in ollama.names():
        ollama.delete(_name(spec))
