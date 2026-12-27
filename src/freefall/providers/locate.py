"""Models that find a named control exactly but do not plan in numbers (Holo).

H Company's Holo models are trained to answer "where is this control?" with a
point on a 0-1000 grid. Asked for `click X Y` among twenty other commands, the
4B one often writes the control's name instead (click `Office 365`), and that
line is no command. So these models are asked for the name, and each name is
turned into numbers with a second, short question in the same conversation.
The server still holds the screenshot from the first one, so the second costs
a few dozen tokens, not another look at the screen.

It also gives an area as two corners, also when the prompt asks for a corner
and a size, so it is asked for corners and those become a size here.

Only the provider knows about this: the brain sends its usual prompt and gets
ordinary `click X Y` lines back, which pass the same safety gate.
"""

from __future__ import annotations

import re
from typing import AsyncIterator, Sequence

from .base import Frame, Message, ToolSpec
from .openai_compatible import OpenAICompatibleProvider

# H Company's own wording for finding one element, at temperature 0
# (https://hub.hcompany.ai/agent-loop.md: one call, thinking off).
LOCATE_PROMPT = (
    "Localize an element on the GUI image according to the provided target and output a click position "
    'as JSON: {"x": int, "y": int}, integers normalized to 0-1000, origin top-left.\nTarget: '
)
LOCATE_TOKENS = 40
MAX_LOCATES = 4  # one reply; the lines after that wait for the next screenshot
MAX_TARGET_CHARS = 200

# The planner prompt's pointing lines, and what this kind of model reads instead.
_PROMPT_LINES = (
    (
        "click X Y [left|right|middle] [xN]",
        'click "target"            (say exactly which control, in a few words: click "the blue Save button")\n'
        'rightclick "target"',
    ),
    ("double X Y\n", 'double "target"\n'),
    ("move X Y\n", 'move "target"\n'),
)

# Lines that take an area: corner and size in the grammar, two corners here.
_AREA_VERBS = ("box", "highlight", "inspect", "copy")
_AREA = re.compile(rf"^(\s*(?:{'|'.join(_AREA_VERBS)})\s+)(\d+)[\s,]+(\d+)[\s,]+(\d+)[\s,]+(\d+)(?![\d.])(.*)$", re.I)

_NAMED = re.compile(
    r"^\s*(?:[-*]\s+|\d+[.)]\s+|`)?(click|rightclick|right_click|double|move)\s+(?!#|[-\d(\[])(.+)$", re.I
)
_QUOTED = re.compile(r"""^(["'`“‘])(.+?)["'`”’](.*)$""")
_POINT = re.compile(r'"x"\s*:\s*"?(\d+(?:\.\d+)?)"?\s*,\s*(?:"y"\s*:\s*)?"?(\d+(?:\.\d+)?)')


def finds_by_name(model: str) -> bool:
    """Holo 3 and later, under any server's name for it."""
    return bool(re.match(r"holo-?[34](?:\.\d+)?(?:$|[:-])", model.lower().rsplit("/", 1)[-1]))


def named_prompt(system: str) -> str:
    for numbers, name in _PROMPT_LINES:
        system = system.replace(numbers, name, 1)
    for verb in _AREA_VERBS:
        system = system.replace(f"{verb} X Y W H", f"{verb} X1 Y1 X2 Y2")
    return system


def sized_area(line: str) -> str:
    """`box X1 Y1 X2 Y2` as `box X Y W H`; any other line as it is."""
    m = _AREA.match(line)
    if not m:
        return line
    x1, y1, x2, y2 = (int(m.group(i)) for i in range(2, 6))
    if x2 <= x1 or y2 <= y1:  # no second corner: a size after all
        return line
    return f"{m.group(1)}{x1} {y1} {x2 - x1} {y2 - y1}{m.group(6)}"


def named_target(line: str) -> tuple[str, str] | None:
    """(verb, target) of a pointing line that names its target, else None."""
    m = _NAMED.match(line)
    if not m:
        return None
    verb, rest = m.group(1), m.group(2).strip()
    quoted = _QUOTED.match(rest)
    if quoted:
        # click "Office 365" in the list of accounts: the words after it count.
        target = f"{quoted.group(2)} {quoted.group(3).strip()}".strip()
    elif verb[0].isupper():
        return None  # "Click the button to..." is prose
    else:
        target = rest.strip("`")
    target = " ".join(target.split())[:MAX_TARGET_CHARS]
    return (verb.lower(), target) if any(c.isalnum() for c in target) else None


def read_point(reply: str) -> tuple[int, int] | None:
    m = _POINT.search(reply)
    if not m:
        return None
    x, y = round(float(m.group(1))), round(float(m.group(2)))
    return (x, y) if 0 <= x <= 1000 and 0 <= y <= 1000 else None


class LocatingProvider(OpenAICompatibleProvider):
    """An OpenAI-compatible model that names its targets; see the module."""

    last_reply = ""  # what the model wrote before its targets became numbers

    def payload(self, messages: list[Message], images: Sequence[Frame], max_tokens: int) -> dict:
        """The screenshot stays with the question it came with, so the server
        finds the start of the conversation in its cache."""
        turn = next((i for i, m in enumerate(messages) if m.role == "assistant"), len(messages))
        p = super().payload(messages[:turn], images, max_tokens)
        if turn < len(messages):
            p["messages"] += [{"role": m.role, "content": m.content} for m in messages[turn:]]
            p["temperature"] = 0
        return p

    async def stream(
        self,
        messages: list[Message],
        *,
        images: Sequence[Frame] = (),
        tools: Sequence[ToolSpec] = (),
        max_tokens: int = 800,
    ) -> AsyncIterator[str]:
        if not images:  # a question with no screen to point at
            async for text in super().stream(messages, tools=tools, max_tokens=max_tokens):
                yield text
            return
        asked = [Message(m.role, named_prompt(m.content)) if m.role == "system" else m for m in messages]
        said: list[str] = []
        waiting: list[str] = []  # from the first named target on: the lines run in the order written
        rest = ""
        async for text in super().stream(asked, images=images, tools=tools, max_tokens=max_tokens):
            said.append(text)
            rest += text
            *lines, rest = rest.split("\n")
            for line in lines:
                if waiting or named_target(line):
                    waiting.append(line)
                else:
                    yield sized_area(line) + "\n"
        if rest:
            if waiting or named_target(rest):
                waiting.append(rest)
            else:
                yield sized_area(rest)
        if not waiting:
            return
        # The questions below replace the timing the caller reads for this turn.
        timing = self.timing
        reply = self.last_reply = "".join(said)
        located = 0
        try:
            for line in waiting:
                named = named_target(line)
                if named is None:
                    yield sized_area(line) + "\n"
                    continue
                if located == MAX_LOCATES:
                    break
                located += 1
                verb, target = named
                point = await self._locate(asked, images, reply, target)
                if point is None:
                    # No command as it stands: the brain asks again. What
                    # follows was meant for after this click.
                    yield line + "\n"
                    break
                yield f"{verb} {point[0]} {point[1]}\n"
        finally:
            self.timing = timing
            timing.mark_done()

    async def _locate(
        self, asked: list[Message], images: Sequence[Frame], reply: str, target: str
    ) -> tuple[int, int] | None:
        out = []
        async for text in super().stream(
            [*asked, Message("assistant", reply), Message("user", LOCATE_PROMPT + target)],
            images=images,
            max_tokens=LOCATE_TOKENS,
        ):
            out.append(text)
        return read_point("".join(out))
