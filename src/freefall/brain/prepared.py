"""The planner's first reply, asked for while the user is still talking.

In a pause, the session guesses that the request is complete and sends what a
task with these words would send. That is all that happens: the reply is only
kept. No task exists, nothing is parsed, checked, shown or run before the user
lets go of the talk key and a real task starts.

That task takes the reply only when it would have sent the same request: the
same words (apart from case and punctuation), the same state, and a screen
that looks the same. It then goes through the same parser, safety gate and
confirmations as any reply. In every other case the planner is asked again.
"""

from __future__ import annotations

import asyncio
import re
from collections.abc import AsyncIterator, Callable
from io import BytesIO

from PIL import Image, ImageChops

from ..types import Frame, Message

# At most this part of the screen may differ: the listening sign goes away, a
# clock ticks. A line that points at such a place is refused as stale
# (server/dispatch.py), because the frame it was planned on is marked.
MAX_CHANGED = 0.02
_SCALE = 4
_LEVELS = 24  # JPEG noise is below this
_PUNCTUATION = re.compile(r"[.,!?;:…]+(?=[\"'”’)]*(?:\s|$))|[\"“”]")
_TASK_ID = re.compile(r"^#\d+ (?=\[)", re.MULTILINE)


def words(text: str) -> list[str]:
    """What two transcripts of the same speech have in common."""
    return _PUNCTUATION.sub("", text).casefold().split()


def _same_messages(a: list[Message], b: list[Message]) -> bool:
    def key(messages: list[Message]) -> list:
        return [(m.role, words(_TASK_ID.sub("", m.content))) for m in messages]

    return key(a) == key(b)


def changed_part(a: Frame, b: Frame) -> float:
    """How much of the screen differs, 0 to 1."""
    if (a.width, a.height, a.meta.get("display")) != (b.width, b.height, b.meta.get("display")):
        return 1.0
    if a.jpeg == b.jpeg:
        return 0.0

    def small(f: Frame) -> Image.Image:
        with Image.open(BytesIO(f.jpeg)) as im:
            im.draft("L", (f.width // _SCALE, f.height // _SCALE))
            return im.convert("L")

    different = ImageChops.difference(small(a), small(b)).point(lambda v: 255 if v > _LEVELS else 0)
    return different.histogram()[255] / (different.width * different.height)


class PreparedReply:
    def __init__(self, provider, task: str, messages: list[Message], frames: list[Frame], max_tokens: int):
        self.provider, self.task, self.messages, self.frames = provider, task, messages, frames
        self._max_tokens = max_tokens
        self.taken = False  # a task has it, and cancels it when it ends
        self._chunks: list[str] = []
        self._more = asyncio.Event()
        self._reading = asyncio.create_task(self._read())
        self._reading.add_done_callback(self._read_done)

    async def _read(self) -> None:
        stream = self.provider.stream(self.messages, images=self.frames, max_tokens=self._max_tokens)
        try:
            async for chunk in stream:
                self._chunks.append(chunk)
                self._more.set()
        finally:
            if (aclose := getattr(stream, "aclose", None)) is not None:
                await aclose()

    def _read_done(self, task: asyncio.Task) -> None:
        self._more.set()
        if not task.cancelled():
            task.exception()  # retrieved: a reply nobody takes fails quietly

    def shows(self, frame: Frame) -> bool:
        """Whether the screen still looks as it did in the request."""
        return changed_part(self.frames[-1], frame) <= MAX_CHANGED

    def reply(self, messages: list[Message]) -> AsyncIterator[str] | None:
        """The reply to `messages`, or None: ask the planner."""
        failed = self._reading.done() and (self._reading.cancelled() or self._reading.exception() is not None)
        if failed or not _same_messages(self.messages, messages):
            self.cancel()
            return None
        for frame in self.frames:
            frame.meta["prepared"] = True
        return self._replay()

    async def _replay(self) -> AsyncIterator[str]:
        i = 0
        try:
            while True:
                while i < len(self._chunks):
                    i += 1
                    yield self._chunks[i - 1]
                if self._reading.done():
                    self._reading.result()  # raises what the planner raised
                    return
                self._more.clear()
                await self._more.wait()
        finally:
            self.cancel()

    def cancel(self) -> None:
        self._reading.cancel()


class Preparer:
    """The prepared reply of the request that is being spoken."""

    MOST = 2  # replies per request: each costs what a first turn costs

    def __init__(self) -> None:
        self._reply: PreparedReply | None = None
        self._asked = 0

    def wants(self, task: str) -> bool:
        if self._reply is not None and words(self._reply.task) == words(task):
            return False
        return self._asked < self.MOST

    def ask(self, make: Callable[[], PreparedReply]) -> None:
        self.drop()
        self._reply = make()
        self._asked += 1

    def drop(self) -> None:
        """They went on talking: whatever was prepared is for half a request."""
        reply, self._reply = self._reply, None
        if reply is not None:
            reply.cancel()

    def finish(self, task: str = "") -> PreparedReply | None:
        """The request is complete: its reply, when these are its words."""
        reply, self._reply, self._asked = self._reply, None, 0
        if reply is not None and words(reply.task) != words(task):
            reply.cancel()
            return None
        return reply
