"""The planner's first reply, asked for before push to talk is released
(brain/prepared.py): used for the same request only, and inert until then."""

import asyncio
import json
from io import BytesIO

import pytest
from PIL import Image, ImageDraw

from freefall.brain.prepared import MAX_CHANGED, changed_part, words
from freefall.config import Config, load_config
from freefall.providers.fake import FakeProvider
from freefall.server.dispatch import stale
from freefall.commands import parse_line
from freefall.types import Frame
from test_early_stt import CountingSTT, quiet, voiced
from test_live_words import SPEC, talk
from test_server import HEADER, client, send


class Planner(FakeProvider):
    asked = []  # the requests, over all instances
    closed = 0

    def __init__(self, script='click 60 40\ndone "ok"\n'):
        super().__init__(script=script)

    async def stream(self, messages, images=(), max_tokens=0, **kw):
        Planner.asked.append((messages, [f.seq for f in images]))
        try:
            async for chunk in super().stream(messages, images=images, max_tokens=max_tokens, **kw):
                yield chunk
        finally:
            Planner.closed += 1


@pytest.fixture
def planner(monkeypatch):
    Planner.asked, Planner.closed = [], 0
    monkeypatch.setattr("freefall.server.session.get_provider", lambda *_: Planner())
    return Planner


def picture(box=None, size=(640, 480)):
    im = Image.new("RGB", size, "white")
    if box:
        ImageDraw.Draw(im).rectangle(box, fill="black")
    buf = BytesIO()
    im.save(buf, "JPEG")
    return buf.getvalue()


def hear(monkeypatch, *texts):
    stt = CountingSTT()
    said = iter(texts)

    async def transcribe(pcm, rate):
        stt.calls.append(len(pcm))
        return next(said)

    stt.transcribe = transcribe
    monkeypatch.setattr("freefall.server.session.make_stt", lambda *a, **kw: stt)
    return stt


async def show(ws, s, seq, jpeg):
    await ws.send(HEADER.pack(1, 0.5 + seq / 10, seq) + jpeg)
    await send(ws, "media.frame.meta", seq=seq, display=7)
    async with asyncio.timeout(2):
        while s.ring.newest().seq != seq or "display" not in s.ring.newest().meta:
            await asyncio.sleep(0.01)


async def events(ws, wait=0.2):
    seen = []
    while True:
        try:
            seen.append(json.loads(await asyncio.wait_for(ws.recv(), wait)))
        except TimeoutError:
            return seen


def early(s):
    s.cfg.stt_early, s.cfg.prepare_early = "on", True


async def commands(ws):
    async with asyncio.timeout(3):
        while True:
            event = json.loads(await ws.recv())
            if event["type"] == "computer.commands":
                return event["data"]


def test_nothing_happens_before_the_release_and_the_reply_is_used_after_it(monkeypatch, planner):
    hear(monkeypatch, "Click the box.")

    async def run():
        async with client(mode="dry-run") as (ws, s):
            early(s)
            await show(ws, s, 18, picture())
            await talk(ws, voiced(600), quiet(400))
            seen = await events(ws)
            # The reply is there, and says click. Nothing of it left the brain.
            assert len(planner.asked) == 1 and planner.closed == 1
            assert not {e["type"] for e in seen} - {"live.transcript"}, seen
            assert s.job is None and not s.tasks.list()
            await send(ws, "input.audio.end")
            data = await commands(ws)
            assert data["cmds"][0]["line"].startswith("click ")
            assert len(planner.asked) == 1  # not asked again

    asyncio.run(run())


def test_words_after_the_pause_throw_the_reply_away(monkeypatch, planner):
    hear(monkeypatch, "delete the file", "delete the file no wait keep it")

    async def run():
        async with client() as (ws, s):
            early(s)
            await show(ws, s, 18, picture())
            seq = await talk(ws, voiced(600), quiet(400))
            await events(ws)
            assert s.preparer._reply is not None
            await talk(ws, voiced(400), seq=seq)
            await events(ws)
            assert s.preparer._reply is None
            await send(ws, "input.audio.end")
            await commands(ws)
            assert len(planner.asked) == 2
            assert "keep it" in planner.asked[1][0][1].content

    asyncio.run(run())


def test_a_changed_screen_throws_the_reply_away(monkeypatch, planner):
    hear(monkeypatch, "click the box")

    async def run():
        async with client() as (ws, s):
            early(s)
            await show(ws, s, 18, picture())
            await talk(ws, voiced(600), quiet(400))
            await events(ws)
            await show(ws, s, 19, picture((100, 100, 400, 400)))
            await send(ws, "input.audio.end")
            await commands(ws)
            assert [seqs[-1] for _, seqs in planner.asked] == [18, 19]

    asyncio.run(run())


def test_a_small_change_keeps_the_reply(monkeypatch, planner):
    hear(monkeypatch, "click the box")

    async def run():
        async with client() as (ws, s):
            early(s)
            await show(ws, s, 18, picture((300, 460, 340, 475)))  # the listening sign
            await talk(ws, voiced(600), quiet(400))
            await events(ws)
            await show(ws, s, 19, picture())
            await send(ws, "input.audio.end")
            assert (await commands(ws))["cmds"][0]["line"].startswith("click ")
            assert len(planner.asked) == 1

    asyncio.run(run())


def test_at_most_two_replies_are_prepared_for_a_request(monkeypatch, planner):
    hear(monkeypatch, "click the", "click the big", "click the big red", "click the big red box")

    async def run():
        async with client() as (ws, s):
            early(s)
            await show(ws, s, 18, picture())
            seq = 1
            for _ in range(4):
                seq = await talk(ws, voiced(600), quiet(400), seq=seq)
                await events(ws, 0.1)
            assert len(planner.asked) == 2

    asyncio.run(run())


def test_an_account_without_live_words_still_prepares_in_the_pause(monkeypatch, planner):
    stt = hear(monkeypatch, "click the box")
    monkeypatch.delenv("OPENROUTER_API_KEY", raising=False)  # no connection to take

    async def run():
        async with client() as (ws, s):
            s.cfg.stt, s.cfg.prepare_early = SPEC, True
            await show(ws, s, 18, picture())
            await talk(ws, voiced(600), quiet(400))
            await events(ws)
            assert len(planner.asked) == 1
            await send(ws, "input.audio.end")
            await commands(ws)
            assert len(planner.asked) == 1 and len(stt.calls) == 1

    asyncio.run(run())


@pytest.mark.parametrize("text", ["stop", "Please stop listening.", "scroll down", ""])
def test_what_needs_no_model_prepares_nothing(monkeypatch, planner, text):
    hear(monkeypatch, text)

    async def run():
        async with client() as (ws, s):
            early(s)
            await show(ws, s, 18, picture())
            await talk(ws, voiced(600), quiet(400))
            await events(ws)
            assert not planner.asked

    asyncio.run(run())


def test_stop_and_the_default_setting(monkeypatch, planner):
    hear(monkeypatch, "click the box", "click the box")

    async def run():
        async with client() as (ws, s):
            s.cfg.stt_early = "on"
            assert not s.cfg.prepare_early
            await show(ws, s, 18, picture())
            await talk(ws, voiced(600), quiet(400))
            await events(ws)
            assert not planner.asked
            await s.stop()
            early(s)
            await show(ws, s, 19, picture())  # after a stop, only a newer picture counts
            await talk(ws, voiced(600), quiet(400), seq=1000)
            await events(ws)
            assert len(planner.asked) == 1
            await s.stop()
            assert s.preparer._reply is None and not s.tasks.list()

    asyncio.run(run())


def test_only_the_user_can_turn_it_on(monkeypatch):
    assert not Config().prepare_early
    monkeypatch.setenv("FREEFALL_PREPARE_EARLY", "1")
    assert load_config(overrides={}).prepare_early is True


def test_the_same_words_and_the_same_screen():
    assert words("Open the settings.") == words("open the settings")
    assert words("Type 3.5, please") == words("type 3.5 please") != words("type 35 please")
    assert words("open settings") != words("open the settings")
    one, sign, box = picture(), picture((300, 460, 340, 475)), picture((100, 100, 400, 400))
    make = lambda jpeg, w=640: Frame(jpeg, w, 480, 0.0, 1)  # noqa: E731
    assert changed_part(make(one), make(one)) == 0
    assert 0 < changed_part(make(one), make(sign)) < MAX_CHANGED < changed_part(make(one), make(box))
    assert changed_part(make(one), make(one, 320)) == 1


def test_a_target_that_changed_after_a_prepared_frame_is_stale():
    old, new = Frame(picture(), 640, 480, 1.0, 1), Frame(picture((300, 460, 340, 475)), 640, 480, 1.1, 2)
    on_it, elsewhere = parse_line("click 320 468"), parse_line("click 50 50")
    assert not stale(on_it, old, new, 1.2)  # as before: a frame this new is trusted
    old.meta["prepared"] = True
    assert stale(on_it, old, new, 1.2) and not stale(elsewhere, old, new, 1.2)


def test_a_follow_up_is_prepared_with_the_requests_before_it(monkeypatch, planner):
    hear(monkeypatch, "now close it")

    async def run():
        async with client() as (ws, s):
            early(s)
            await send(ws, "memory.set", text="- the user asked: open the notes; result: opened")
            await show(ws, s, 18, picture())
            await talk(ws, voiced(600), quiet(400))
            await events(ws)
            assert "open the notes" in planner.asked[0][0][1].content
            await send(ws, "input.audio.end")
            await commands(ws)
            assert len(planner.asked) == 1

    asyncio.run(run())
