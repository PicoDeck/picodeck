"""System menu -> Settings -> Default apps: the user's choice of app per file
type (/system/file-types.json). By type: Enter on a type picks the default in
the "Open with..." list, Del clears it; By app is a view. The page logs its
rows on every draw and every change as [DEFAULTS] lines. src/os/
default_apps_page.c; the store's rules are unit-tested in
tests/unit/test_file_types.c.
"""

import json
import time

import pytest

from helpers import stage_lua_app

pytestmark = [pytest.mark.timeout(120),
              pytest.mark.sd(fixtures=[], reserve=6)]

STORE = "system/file-types.json"
# Main page: Battery, Settings.  Settings: Brightness, Battery %, Show FPS,
# Controls, Bluetooth, Default apps.  (The simulator has Bluetooth.)
TO_DEFAULT_APPS = ["down", "enter", "down", "down", "down", "down", "down", "enter"]
REGION = (60, 40, 260, 280)

RUNNER = ('local sys, input = picocalc.sys, picocalc.input\n'
          'while true do sys.resetIdleTimer() input.update() sys.sleep(20) end\n')


def _stage(sd, runner=False):
    stage_lua_app(sd, "hand_a", 'picocalc.sys.log("hand_a")', hidden=False, opens=["aa"])
    stage_lua_app(sd, "hand_b", 'picocalc.sys.log("hand_b")', hidden=False, opens=["aa", "bb"])
    if runner:
        stage_lua_app(sd, "runner", RUNNER)


def _keys(sim, keys, delay=0.25):
    for k in keys:
        sim.keypress(k)
        time.sleep(delay)


def _defaults(sim, since=0):
    return [l["text"] for l in sim.get_log_lines(since)
            if l.get("src") == "os" and l.get("text", "").startswith("[DEFAULTS] ")]


def _mark(sim):
    return sim.get_log_buffer(tail=1).get("next_seq", 0)


def _open_page(sim):
    sim.keypress("menu")
    time.sleep(0.4)
    _keys(sim, TO_DEFAULT_APPS)
    sim.wait_for_log(r"^\[DEFAULTS\] rows: ", timeout=10, src="os")


def _store(sim):
    return json.loads((sim.sd_card_path_obj / STORE).read_text())


@pytest.fixture
def staged(sim_factory, test_sd_card):
    from pathlib import Path
    _stage(test_sd_card)
    s = sim_factory(test_sd_card)
    s.sd_card_path_obj = Path(s.sd_card_path)
    return s


def test_page_lists_types(staged):
    _open_page(staged)
    assert "[DEFAULTS] rows: .aa ask | .bb hand_b | .lua Run script" in _defaults(staged)


def test_enter_sets_and_del_clears(staged):
    sim = staged
    _open_page(sim)
    mark = _mark(sim)
    _keys(sim, ["enter"])
    sim.wait_for_log(r"^\[OPEN\] list shown$", timeout=10, src="os")
    _keys(sim, ["down", "enter"])      # hand_a, hand_b: the second
    sim.wait_for_log(r"^\[DEFAULTS\] \.aa -> com\.test\.hand_b$", timeout=10,
                     src="os", since_seq=mark)
    assert _store(sim)["aa"]["default"] == "com.test.hand_b"
    assert "[DEFAULTS] rows: .aa hand_b | .bb hand_b | .lua Run script" in _defaults(sim, mark)
    mark = _mark(sim)
    _keys(sim, ["del"])
    sim.wait_for_log(r"^\[DEFAULTS\] \.aa -> auto$", timeout=10, src="os", since_seq=mark)
    assert _store(sim)["aa"].get("default", "") == ""
    assert "[DEFAULTS] rows: .aa ask | .bb hand_b | .lua Run script" in _defaults(sim, mark)


def test_esc_in_list_changes_nothing(staged):
    sim = staged
    _open_page(sim)
    before = _store(sim)
    mark = _mark(sim)
    _keys(sim, ["enter"])
    sim.wait_for_log(r"^\[OPEN\] list shown$", timeout=10, src="os")
    _keys(sim, ["esc"], delay=0.6)
    assert not [t for t in _defaults(sim, mark) if "->" in t]
    assert _store(sim) == before
    # Back on the page: it still answers keys (By app tab).
    mark = _mark(sim)
    _keys(sim, ["right"], delay=0.5)
    assert any(t.startswith("[DEFAULTS] apps: ") for t in _defaults(sim, mark))


def test_long_app_name_is_cut(sim_factory, test_sd_card):
    from pathlib import Path
    sd = Path(test_sd_card)
    name = "N" * 120
    d = sd / "apps" / "longname"
    d.mkdir(parents=True)
    (d / "app.json").write_text(json.dumps({
        "id": "com.test.longname", "name": name, "description": "x", "version": "1.0",
        "author": "t", "requirements": [], "opens": ["aa"]}))
    (d / "main.lua").write_text("")
    sim = sim_factory(sd)
    _open_page(sim)
    mark = _mark(sim)
    _keys(sim, ["right"], delay=0.5)
    line = next(t for t in _defaults(sim, mark) if t.startswith("[DEFAULTS] apps: "))
    assert "NNNN" in line and len(line) < 330
    _keys(sim, ["left", "down"], delay=0.3)
    assert sim.call("get_running_app") is not None


def test_by_app_tab_is_a_view(staged):
    sim = staged
    _open_page(sim)
    mark = _mark(sim)
    _keys(sim, ["right"], delay=0.5)
    lines = _defaults(sim, mark)
    assert "[DEFAULTS] apps: hand_a: aa | hand_b: aa, bb | Run script: lua" in lines, lines
    before = _store(sim)
    _keys(sim, ["enter", "del"], delay=0.5)
    assert _store(sim) == before


def _region(sim):
    return sim.screenshot_pil().convert("RGB").crop(REGION)


def _changed(a, b):
    from PIL import ImageChops
    m = ImageChops.difference(a, b).convert("L").point(lambda v: 255 if v > 24 else 0)
    return sum(1 for v in m.tobytes() if v)


def _closes_everything(sim, from_list):
    time.sleep(0.5)
    base = _region(sim)
    sim.keypress("menu")
    time.sleep(0.4)
    _keys(sim, TO_DEFAULT_APPS)
    sim.wait_for_log(r"^\[DEFAULTS\] rows: ", timeout=10, src="os")
    assert _changed(base, _region(sim)) > 2000, "the page is not up"
    if from_list:
        _keys(sim, ["enter"])
        sim.wait_for_log(r"^\[OPEN\] list shown$", timeout=10, src="os")
    sim.keypress("menu")
    deadline = time.monotonic() + 8
    while _changed(base, _region(sim)) > 300:
        assert time.monotonic() < deadline, "the menu is still up"
        time.sleep(0.1)
    time.sleep(1.0)
    assert _changed(base, _region(sim)) <= 300, "the menu came back"


def test_menu_key_closes_everything(staged):
    _closes_everything(staged, False)


def test_menu_key_in_the_list_closes_everything(staged):
    _closes_everything(staged, True)
    assert not [t for t in _defaults(staged) if "->" in t]


def test_works_inside_an_app(sim_factory, test_sd_card):
    from pathlib import Path
    _stage(test_sd_card, runner=True)
    sim = sim_factory(test_sd_card)
    sim.sd_card_path_obj = Path(sim.sd_card_path)
    sim.launch_app("runner")
    time.sleep(1.0)
    assert sim.call("get_running_app").get("running")
    _open_page(sim)
    mark = _mark(sim)
    _keys(sim, ["enter"])
    sim.wait_for_log(r"^\[OPEN\] list shown$", timeout=10, src="os")
    _keys(sim, ["down", "enter"])
    sim.wait_for_log(r"^\[DEFAULTS\] \.aa -> com\.test\.hand_b$", timeout=10,
                     src="os", since_seq=mark)
    assert _store(sim)["aa"]["default"] == "com.test.hand_b"
    _keys(sim, ["esc", "esc", "esc"])
    assert sim.call("get_running_app").get("running")
