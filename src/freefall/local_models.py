"""The models of the servers running on this computer (Ollama, LM Studio, vLLM),
for an app's model picker: which can read a screenshot, and how big they are.

Each server's own list says more than the OpenAI-compatible `/models` one:
Ollama's `/api/show` names a model's capabilities, and LM Studio's
`/api/v0/models` its type. A server that does not say (vLLM, an older LM
Studio) gives `vision: null`, and the picker says so instead of guessing.

Ollama also lists models that run on another host (`remote_host`, its cloud
models). They are marked `remote`: the screenshot would leave the computer.

The same rules as `freefall doctor`: the addresses come from the config,
loopback ones skip HTTP(S)_PROXY, and a vendor's key goes to that vendor's
address only.
"""

from __future__ import annotations

import asyncio
import subprocess
from dataclasses import asdict, dataclass, field
from pathlib import Path
from typing import Any
from urllib.parse import urlsplit

import httpx

from .config import Config, _is_loopback

LOCAL_VENDORS = ("ollama", "lmstudio", "vllm")
TIMEOUT = httpx.Timeout(3.0, connect=0.5)
MAX_MODELS = 200  # one `/api/show` each
AT_ONCE = 8


@dataclass
class LocalModel:
    id: str
    spec: str  # what --provider takes
    vision: bool | None = None  # None: the server does not say
    size: int | None = None  # bytes on disk
    remote: bool = False


@dataclass
class LocalServer:
    vendor: str
    url: str
    running: bool = False
    error: str = ""
    models: list[LocalModel] = field(default_factory=list)


def _rows(payload: Any, key: str) -> list[dict[str, Any]]:
    rows = payload.get(key) if isinstance(payload, dict) else None
    if rows is None and isinstance(payload, dict) and key in payload:
        return []  # no model yet: some servers send null
    if not isinstance(rows, list):
        raise ValueError("unexpected response")
    return [r for r in rows if isinstance(r, dict)][:MAX_MODELS]


def _text(row: dict[str, Any], key: str) -> str:
    value = row.get(key)
    return value if isinstance(value, str) else ""


async def _json(client: httpx.AsyncClient, method: str, url: str, **kw: Any) -> Any:
    r = await client.request(method, url, **kw)
    r.raise_for_status()
    return r.json()


async def _ollama(client: httpx.AsyncClient, root: str) -> list[LocalModel]:
    rows = _rows(await _json(client, "GET", f"{root}/api/tags"), "models")
    slots = asyncio.Semaphore(AT_ONCE)

    async def model(row: dict[str, Any]) -> LocalModel | None:
        name = _text(row, "name") or _text(row, "model")
        if not name:
            return None
        vision = None
        try:
            async with slots:
                shown = await _json(client, "POST", f"{root}/api/show", json={"model": name})
            capabilities = shown.get("capabilities") if isinstance(shown, dict) else None
            if isinstance(capabilities, list):
                vision = "vision" in capabilities
        except (httpx.HTTPError, ValueError):
            pass  # listed all the same: the server only did not say
        size = row.get("size")
        return LocalModel(
            id=name,
            spec=f"ollama:{name}",
            vision=vision,
            size=size if isinstance(size, int) and size > 0 else None,
            remote=bool(_text(row, "remote_host") or _text(row, "remote_model")),
        )

    return [m for m in await asyncio.gather(*map(model, rows)) if m]


async def _openai_list(client: httpx.AsyncClient, vendor: str, base: str) -> list[LocalModel]:
    rows = _rows(await _json(client, "GET", f"{base}/models"), "data")
    return [LocalModel(id=i, spec=f"{vendor}:{i}") for r in rows if (i := _text(r, "id"))]


async def _lmstudio(client: httpx.AsyncClient, root: str, base: str) -> list[LocalModel]:
    try:
        rows = _rows(await _json(client, "GET", f"{root}/api/v0/models"), "data")
    except (httpx.HTTPStatusError, ValueError):
        return await _openai_list(client, "lmstudio", base)
    out = []
    for r in rows:
        name, kind = _text(r, "id"), _text(r, "type")
        if name and kind != "embeddings":
            out.append(LocalModel(id=name, spec=f"lmstudio:{name}", vision=kind == "vlm" if kind else None))
    return out


async def _server(vendor: str, cfg: Config, transport: httpx.AsyncBaseTransport | None) -> LocalServer:
    try:
        base = cfg.base_url(vendor)
    except ValueError as exc:
        return LocalServer(vendor, "", error=f"misconfigured: {exc}")
    server = LocalServer(vendor, base)
    key = cfg.api_key(vendor)
    root = base.removesuffix("/v1")
    async with httpx.AsyncClient(
        timeout=TIMEOUT,
        trust_env=not _is_loopback(urlsplit(base).hostname),
        headers={"authorization": f"Bearer {key}"} if key else None,
        transport=transport,
    ) as client:
        try:
            if vendor == "ollama":
                server.models = await _ollama(client, root)
            elif vendor == "lmstudio":
                server.models = await _lmstudio(client, root, base)
            else:
                server.models = await _openai_list(client, vendor, base)
            server.running = True
        except httpx.HTTPStatusError as exc:
            server.error = f"HTTP {exc.response.status_code}"
        except httpx.HTTPError:
            server.error = "not running"
        except ValueError:
            server.error = "unexpected response"
    return server


async def find(cfg: Config, transport: httpx.AsyncBaseTransport | None = None) -> list[LocalServer]:
    """Every known server with its models; one that is off says so."""
    return list(await asyncio.gather(*(_server(v, cfg, transport) for v in LOCAL_VENDORS)))


def graphics_memory(sys_root: Path = Path("/sys/class/drm")) -> int | None:
    """Bytes of the graphics card with the most memory of its own, or None: no
    such card, or nothing here can tell. Linux; NVIDIA's and AMD's drivers."""
    found = []
    try:
        out = subprocess.run(
            ["nvidia-smi", "--query-gpu=memory.total", "--format=csv,noheader,nounits"],
            capture_output=True,
            text=True,
            timeout=5,
        ).stdout
        found += [int(line) * 1024 * 1024 for line in out.split() if line.isdigit()]
    except (OSError, subprocess.SubprocessError):
        pass
    for file in sys_root.glob("card*/device/mem_info_vram_total"):
        try:
            found.append(int(file.read_text()))
        except (OSError, ValueError):
            pass
    # Graphics built into a processor borrow a little of the normal memory.
    return max((n for n in found if n >= 2 * 1024**3), default=None)


def to_json(servers: list[LocalServer], graphics: int | None = None) -> dict[str, Any]:
    """Shape an app reads (`freefall local-models --json`)."""
    return {"servers": [asdict(s) for s in servers], "graphics_memory": graphics}
