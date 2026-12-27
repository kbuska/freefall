"""The model is told which of the user's monitors the screenshot shows."""

from freefall.server.session import monitor_hint


def _displays(*origins):
    return {i: {"id": i, "origin": origin} for i, origin in enumerate(origins, 1)}


def test_the_shown_monitor_is_counted_from_the_left():
    displays = _displays([2649, 0], [0, 0], [5298, 290])
    assert "3 monitors" in monitor_hint(displays, 1) and "only monitor 2," in monitor_hint(displays, 1)
    assert "only monitor 3," in monitor_hint(displays, 3)


def test_one_monitor_or_an_unknown_one_says_nothing():
    assert monitor_hint(_displays([0, 0]), 1) == ""
    assert monitor_hint(_displays([0, 0], [1920, 0]), 9) == ""


def test_an_origin_that_is_not_one_counts_as_the_corner():
    assert "only monitor 1," in monitor_hint(_displays("x", [1920, 0]), 1)
