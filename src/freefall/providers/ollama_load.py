"""Load an Ollama model before the first question, and say how that goes.

Ollama loads a model on its first request, which takes from a second to
minutes and looks like a model that thinks. And a model that does not fit on
the graphics card runs partly on the processor, often ten times slower, without
a word. An app that starts the brain with FREEFALL_WARM_MODEL=1 reads both from
the brain's output (`LINE`), one JSON object per line.
"""

from __future__ import annotations

import json
from typing import Any
from urllib.parse import urlsplit

import httpx

from ..config import _is_loopback

LINE = "model state: "
LOAD_TIMEOUT = httpx.Timeout(300.0, connect=1.0)
# A little of a model that fits can still be counted as on the processor.
FITS = 0.95


def _tell(state: str, **more: Any) -> None:
    print(LINE + json.dumps({"state": state, **more}), flush=True)


async def _loaded(client: httpx.AsyncClient, root: str, model: str) -> dict[str, Any] | None:
    r = await client.get(f"{root}/api/ps")
    r.raise_for_status()
    rows = r.json().get("models") or []
    names = {model, f"{model}:latest"}
    return next((m for m in rows if names & {m.get("name"), m.get("model")}), None)


async def load(base_url: str, model: str, key: str | None = None, transport: httpx.AsyncBaseTransport | None = None):
    """Have Ollama hold `model` in memory. Nothing of a request is sent. Any
    failure is left for the request itself to report."""
    root = base_url.removesuffix("/v1")
    async with httpx.AsyncClient(
        timeout=LOAD_TIMEOUT,
        trust_env=not _is_loopback(urlsplit(base_url).hostname),
        headers={"authorization": f"Bearer {key}"} if key else None,
        transport=transport,
    ) as client:
        row = await _loaded(client, root, model)
        if row is None:
            _tell("loading")
            try:
                # Without a prompt it only loads the model.
                r = await client.post(f"{root}/api/generate", json={"model": model, "stream": False})
                r.raise_for_status()
                row = await _loaded(client, root, model)
            except BaseException:
                _tell("unknown")
                raise
        size, on_card = (row or {}).get("size"), (row or {}).get("size_vram")
        share = on_card / size if isinstance(size, int) and isinstance(on_card, int) and size > 0 else None
        if share is None or share >= FITS:
            _tell("ready")
        else:
            _tell("ready", on_card=round(share, 2))
