"""Live words: speech-to-text that runs while the user is still talking.

Spec: `openrouter-live:<model>`, for the Voxtral Realtime models on
OpenRouter's realtime audio (an alpha, so everything here may stop working and
nothing may depend on it):

  openrouter-live:mistralai/voxtral-mini-transcribe-realtime-3

The recording is kept whole as before. Whenever the live connection is not
open in time, is refused, breaks or answers too late, `LiveWords.take()` is
None and the session transcribes the whole recording with FALLBACK_MODEL, so
the live path can only make a request faster.

Opening a connection takes seconds, longer than many requests. So one is kept
open ahead of time (`Spare`): from the moment a client connects, which is when
the user presses the talk key, and again after each use, for SPARE_S. Nothing
of the recording is sent before something louder than silence was heard.

Wire format: https://openrouter.ai/docs/guides/overview/multimodal/realtime
(Voxtral), the same events as Mistral's own realtime transcription.
"""

from __future__ import annotations

import asyncio
import base64
import json
import logging
import ssl
import time
from collections.abc import Callable
from contextlib import suppress
from urllib.parse import quote

import certifi
from websockets.asyncio.client import connect
from websockets.exceptions import InvalidStatus

from ..config import Config, split_spec, ws_proxy
from .early import EarlyTranscriber
from .utterance import heard_speech

log = logging.getLogger(__name__)

VENDOR = "openrouter-live"
FALLBACK_MODEL = "openai/whisper-large-v3-turbo"
REALTIME_PATH = "/alpha/realtime"
DELAY_MS = 240  # how much sound the model hears before it writes a word: less is faster and less accurate
CONNECT_S = 10.0
FINISH_S = 1.5  # after the release; then the whole recording is transcribed instead
SETTLE_S = (DELAY_MS + 160) / 1000  # no new word for this long in a pause: all of them are in
SPARE_S = 240.0  # an unused connection is closed after this; OpenRouter holds some credit while it is open


def is_live(spec: str) -> bool:
    return split_spec(spec)[0] == VENDOR


def realtime_url(base_url: str, model: str) -> str:
    """`https://openrouter.ai/api/v1` -> `wss://openrouter.ai/api/alpha/realtime?model=...`"""
    root = base_url.rstrip("/").removesuffix("/v1")
    return f"ws{root.removeprefix('http')}{REALTIME_PATH}?model={quote(model, safe='/')}"


class Connection:
    """One realtime transcription session, for one recording."""

    def __init__(self, url: str, key: str, language: str, rate: int):
        self.url, self._key, self.language, self.rate = url, key, language, rate
        self.ws = None
        self.refused = False  # the service said no: asking again gives the same answer
        self.opened_at = time.monotonic()
        self.opening = asyncio.create_task(self._open())

    async def _open(self) -> bool:
        try:
            async with asyncio.timeout(CONNECT_S):
                self.ws = await connect(
                    self.url,
                    ssl=ssl.create_default_context(cafile=certifi.where()) if self.url.startswith("wss:") else None,
                    additional_headers={"Authorization": f"Bearer {self._key}", "X-Title": "Freefall"},
                    max_size=1 << 20,
                    proxy=ws_proxy(self.url),
                )
                session = {
                    "audio_format": {"encoding": "pcm_s16le", "sample_rate": self.rate},
                    "target_streaming_delay_ms": DELAY_MS,
                }
                if self.language:
                    session["language"] = self.language
                await self.send({"type": "session.update", "session": session})
                while True:
                    kind = (await self.receive()).get("type")
                    if kind == "session.updated":
                        return True
                    if kind == "error":
                        raise ConnectionError("the session was refused")
        except InvalidStatus as exc:
            status = exc.response.status_code
            # 401 key, 402 credit, 403 no access to the alpha, 404 gone.
            self.refused = status in (400, 401, 402, 403, 404)
            log.warning("live words: OpenRouter answered HTTP %s; transcribing after the recording instead", status)
        except Exception as exc:
            log.warning("live words: no connection (%s); transcribing after the recording instead", type(exc).__name__)
        await self.close()
        return False

    async def send(self, event: dict) -> None:
        await self.ws.send(json.dumps(event))

    async def receive(self) -> dict:
        event = json.loads(await self.ws.recv())
        return event if isinstance(event, dict) else {}

    @property
    def usable(self) -> bool:
        """Open, or still opening."""
        if not self.opening.done():
            return True
        return self.ws is not None and self.ws.close_code is None

    async def close(self) -> None:
        ws, self.ws = self.ws, None
        if ws is not None:
            with suppress(Exception):
                await ws.close()

    async def discard(self) -> None:
        self.opening.cancel()
        await asyncio.gather(self.opening, return_exceptions=True)
        await self.close()


class Spare:
    """The connection kept open for the next recording, one per brain."""

    def __init__(self) -> None:
        self._connection: Connection | None = None
        self._key: tuple | None = None
        self._expiry: asyncio.TimerHandle | None = None
        self._refused: set[tuple] = set()
        self._closing: set[asyncio.Task] = set()

    def warm(self, spec: str, config: Config, rate: int) -> None:
        """Have a connection ready, or opening, for `spec`."""
        from .stt import normalize_language

        api_key = config.api_key("openrouter")
        if not api_key:
            return
        url = realtime_url(config.base_url("openrouter"), split_spec(spec)[1])
        key = (asyncio.get_running_loop(), url, api_key, normalize_language(config.stt_language), rate)
        self._note_refusal()
        if key in self._refused:
            return
        if self._connection is None or self._key != key or not self._connection.usable:
            self.drop()
            self._key, self._connection = key, Connection(*key[1:])
        if self._expiry is not None:
            self._expiry.cancel()
        self._expiry = key[0].call_later(SPARE_S, self.drop)

    def take(self) -> Connection | None:
        self._note_refusal()
        connection, self._connection = self._connection, None
        if self._expiry is not None:
            self._expiry.cancel()
            self._expiry = None
        return connection if connection is not None and connection.usable else None

    def _note_refusal(self) -> None:
        if self._connection is not None and self._connection.refused:
            self._refused.add(self._key)

    def drop(self) -> None:
        self._note_refusal()
        connection, self._connection = self._connection, None
        if self._expiry is not None:
            self._expiry.cancel()
            self._expiry = None
        if connection is not None and self._key[0].is_running():
            self.close_later(connection)

    def close_later(self, connection: Connection) -> None:
        task = self._key[0].create_task(connection.discard())
        self._closing.add(task)
        task.add_done_callback(self._closing.discard)


SPARE = Spare()


class LiveWords:
    """The words of one recording while it is made. Used like EarlyTranscriber:
    feed() each piece, take() at the end, cancel() when it is thrown away.

    `on_words(text)`: the words so far, each time there are more.
    `on_pause(text)`: the speaker stopped for a moment and `text` is all they
    said until now. `on_speech()`: they went on after that."""

    def __init__(
        self,
        connection: Connection,
        on_words: Callable[[str], None] = lambda _: None,
        on_pause: Callable[[str], None] | None = None,
        on_speech: Callable[[], None] | None = None,
    ):
        self.connection = connection
        self.on_words = on_words
        self.words = ""
        self._changed_at = time.monotonic()
        self._final: asyncio.Future[str] = asyncio.get_running_loop().create_future()
        self._sound: asyncio.Queue[bytes | None] = asyncio.Queue()
        self._held = bytearray()  # silence before the first sound
        self._heard = False
        self._ended = False  # the service was told that there is no more sound
        self._task = asyncio.create_task(self._run())
        # Finds the pauses. Its "transcription" waits for the words said so far.
        self._pauses = (
            EarlyTranscriber(_Settled(self), connection.rate, on_text=on_pause, on_speech=on_speech)
            if on_pause is not None
            else None
        )

    def feed(self, chunk: bytes, audio: bytes | bytearray | Callable[[], bytes]) -> None:
        if not self._heard:
            self._held.extend(chunk)
            if not heard_speech(chunk, self.connection.rate):
                return
            self._heard = True
            chunk = bytes(self._held)
            self._held.clear()
            self._sound.put_nowait(chunk)
        else:
            self._sound.put_nowait(bytes(chunk))
        if self._pauses is not None:
            self._pauses.feed(chunk, audio)

    async def _run(self) -> None:
        connection = self.connection
        try:
            if not await asyncio.shield(connection.opening):
                raise ConnectionError("not connected")
            async with asyncio.TaskGroup() as both:
                both.create_task(self._send())
                both.create_task(self._receive())
        except asyncio.CancelledError:
            raise
        except Exception as exc:
            if not self._final.done():
                self._final.set_exception(ConnectionError(type(exc).__name__))
                self._final.exception()  # retrieved: take() may never ask
        finally:
            await connection.discard()

    async def _send(self) -> None:
        while (chunk := await self._sound.get()) is not None:
            await self.connection.send({"type": "input_audio.append", "audio": base64.b64encode(chunk).decode()})
        self._ended = True
        await self.connection.send({"type": "input_audio.flush"})
        await self.connection.send({"type": "input_audio.end"})

    async def _receive(self) -> None:
        while True:
            event = await self.connection.receive()
            match event.get("type"):
                case "transcription.text.delta" if isinstance(event.get("text"), str):
                    self.words += event["text"]
                    self._changed_at = time.monotonic()
                    self.on_words(self.words.strip())
                case "transcription.done":
                    if not self._ended:
                        raise ConnectionError("the service stopped listening")
                    text = event.get("text")
                    if not self._final.done():
                        self._final.set_result(text if isinstance(text, str) and text.strip() else self.words)
                    return
                case "error":
                    raise ConnectionError("the service reported an error")

    async def settled(self) -> str:
        """The words so far, once no more of them come."""
        start = time.monotonic()
        while (wait := max(start, self._changed_at) + SETTLE_S - time.monotonic()) > 0:
            await asyncio.sleep(wait)
        return self.words.strip()

    async def take(self) -> str | None:
        """All the words, or None: transcribe the whole recording instead."""
        if self._pauses is not None:
            self._pauses.cancel()
        try:
            opening = self.connection.opening
            if not self._heard or not opening.done() or not opening.result():
                return None  # still connecting: the whole recording is faster now
            self._sound.put_nowait(None)
            async with asyncio.timeout(FINISH_S):
                return (await asyncio.shield(self._final)).strip() or None
        except (TimeoutError, ConnectionError):
            log.warning("live words: no answer in time; transcribing the whole recording instead")
            return None
        finally:
            self._task.cancel()

    def cancel(self) -> None:
        if self._pauses is not None:
            self._pauses.cancel()
        self._task.cancel()


class _Settled:
    """A speech-to-text for EarlyTranscriber that has listened all along."""

    name = "live"

    def __init__(self, live: LiveWords):
        self.live = live

    async def transcribe(self, pcm: bytes, rate: int) -> str:
        return await self.live.settled()
