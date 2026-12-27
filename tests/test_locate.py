"""Holo names its target; the provider asks it where that is and writes the
click with numbers (providers/locate.py)."""

import asyncio
import json

import httpx
import pytest

from freefall.brain.prompt import system_prompt
from freefall.commands import parse_all
from freefall.config import Config
from freefall.providers import _http, get_provider
from freefall.providers.base import Message
from freefall.providers.locate import (
    LocatingProvider,
    finds_by_name,
    named_prompt,
    named_target,
    read_point,
    sized_area,
)
from freefall.types import Frame

SPEC = "ollama:holo3.1-freefall:4b"


def sse(text):
    return httpx.Response(
        200,
        headers={"content-type": "text/event-stream"},
        text="".join(
            f"data: {json.dumps({'choices': [{'delta': {'content': text[i : i + 5]}}]})}\n\n"
            for i in range(0, len(text), 5)
        )
        + "data: [DONE]\n\n",
    )


def run(monkeypatch, replies, images=True):
    """The provider's output and the requests it made."""
    sent, left = [], list(replies)

    def handler(request):
        sent.append(json.loads(request.content))
        return sse(left.pop(0))

    client = httpx.AsyncClient(transport=httpx.MockTransport(handler))
    monkeypatch.setattr(_http, "client", lambda *a, **k: client)
    provider = get_provider(SPEC, Config())
    frame = Frame(jpeg=b"jpg", width=1728, height=1080, t=0.0, seq=1)
    messages = [Message("system", system_prompt("norm1000", platform="linux")), Message("user", "Task: x")]

    async def go():
        return "".join([c async for c in provider.stream(messages, images=[frame] if images else [])])

    return asyncio.run(go()), sent


def test_a_named_click_becomes_numbers_with_one_short_question(monkeypatch):
    out, sent = run(monkeypatch, ['say "ok"\nclick "Done" button\npress return\n', '{"x":446,"y":672}'])
    assert out == 'say "ok"\nclick 446 672\npress return\n'
    [cmd] = [c for c in parse_all(out, width=1728, height=1080, space="norm1000") if c.verb == "click"]
    assert (cmd.args["x"], cmd.args["y"]) == (770, 725)

    first, second = (r["messages"] for r in sent)
    # The same start, screenshot included, so the server can use its cache.
    assert second[: len(first)] == first
    assert [m["role"] for m in second[len(first) :]] == ["assistant", "user"]
    assert second[-1]["content"].endswith("Target: Done button")
    assert sent[1]["temperature"] == 0 and sent[1]["max_tokens"] < 100
    assert 'click "target"' in first[0]["content"] and "click X Y" not in first[0]["content"]


def test_numbers_and_other_lines_pass_as_they_are(monkeypatch):
    out, sent = run(monkeypatch, ['click 10 20\nopen "Firefox"\nscroll 500 500 0 300'])
    assert out == 'click 10 20\nopen "Firefox"\nscroll 500 500 0 300' and len(sent) == 1


def test_a_target_it_cannot_find_stops_the_lines_after_it(monkeypatch):
    out, _ = run(monkeypatch, ['click "Save"\ntype "secret"\n', "not on this screen"])
    assert "secret" not in out
    assert parse_all(out, width=1728, height=1080, space="norm1000") == []


def test_only_so_many_questions_in_one_reply(monkeypatch):
    out, sent = run(monkeypatch, ['click "a"\n' * 9, *['{"x":1,"y":2}'] * 9])
    assert out == "click 1 2\n" * 4 and len(sent) == 5


def test_no_screenshot_no_question(monkeypatch):
    out, sent = run(monkeypatch, ['click "a"'], images=False)
    assert out == 'click "a"' and len(sent) == 1


@pytest.mark.parametrize(
    "line, target",
    [
        ("click `Office 365`", "Office 365"),
        ('click "Office 365" in the list of accounts', "Office 365 in the list of accounts"),
        ("double the Trash icon", "the Trash icon"),
        ("click “Save”", "Save"),
        ("click 10 20", None),
        ("click(10, 20)", None),
        ("click #4", None),
        ("Click the button to go on.", None),
        ('type "click here"', None),
        ('click ""', None),
    ],
)
def test_named_target(line, target):
    named = named_target(line)
    assert (named and named[1]) == target


@pytest.mark.parametrize(
    "reply, point",
    [
        ('{"x":446,"y":672}', (446, 672)),
        ('{"x": 440, 670}', (440, 670)),
        ('{"x":460, "362}', (460, 362)),
        ('{"x":4460,"y":672}', None),
        ("", None),
    ],
)
def test_read_point(reply, point):
    assert read_point(reply) == point


def test_holo_only_and_the_prompt_still_has_the_lines_it_replaces():
    for spec in (SPEC, "lmstudio:hcompany/holo-3.1-9b", "vllm:Hcompany/Holo4-27B"):
        assert isinstance(get_provider(spec, Config()), LocatingProvider)
    for spec in ("ollama:qwen3-vl:4b", "ollama:holo1.5:7b", "ollama:hologram"):
        assert not finds_by_name(spec.partition(":")[2])
    for platform in ("linux", "macos", "windows"):
        prompt = named_prompt(system_prompt("norm1000", platform=platform))
        assert all(f'\n{verb} "target"' in prompt for verb in ("click", "rightclick", "double", "move"))
        assert '\nbox X1 Y1 X2 Y2 "label"' in prompt and "\ninspect X1 Y1 X2 Y2 " in prompt


def test_an_area_given_as_corners_becomes_a_size(monkeypatch):
    """Live: `box 722 504 734 514` for a button at 704-727, 503-513."""
    out, _ = run(
        monkeypatch, ['box 722 504 734 514 "Choose"\nclick "Choose"\ninspect 0 900 1000 1000', '{"x":715,"y":508}']
    )
    assert out == 'box 722 504 12 10 "Choose"\nclick 715 508\ninspect 0 900 1000 100\n'
    [box, *_] = parse_all(out, width=1728, height=1080, space="norm1000")
    assert (box.args["w"], box.args["h"]) == (21, 11)


@pytest.mark.parametrize("line", ["box 700 500 40 20", 'box #4 "Save"', "arrow 1 2 30 40", "circle 5 5 9", "box 1 2 3"])
def test_other_drawings_stay_as_they_are(line):
    assert sized_area(line) == line
