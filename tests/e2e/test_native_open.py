"""Opening files from a native app (API version 12: sys->openFile, openedFile,
wasReturned). tests/e2e/native/open_probe.c is the one fixture ELF, staged under
a name per behaviour (its mode); the handlers are listed native apps with an
`opens` list. The same session as a Lua app's picocalc.sys.open (open_session,
launcher.c): src/os/file_open.c decides, src/main.c / sim_native_api.c wire it.
"""

import json
import re
import shutil
from pathlib import Path

import pytest

from helpers import PROJECT_ROOT, stage_lua_app
from hw_target import SimTarget
from test_native_malformed import stage_native_app

pytestmark = [pytest.mark.native, pytest.mark.timeout(120),
              pytest.mark.sd(fixtures=[], reserve=6)]

ELF = (Path(__file__).parent / "fixtures" / "native_open_probe" / "main.elf").read_bytes()


def _stage(sd, name, opens=None):
    d = stage_native_app(sd, name, ELF)
    if opens:
        app = json.loads((d / "app.json").read_text())
        app["opens"] = list(opens)
        (d / "app.json").write_text(json.dumps(app))


def _file(sd, rel, text="x"):
    p = sd / rel
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(text)


def _nopen(sim):
    """The NOPEN lines, in order, without the `[APP] ` / source prefix."""
    out = []
    for ln in sim.get_log_lines():
        m = re.fullmatch(r"(?:\[APP\] )?NOPEN (.*)", ln.get("text", ""))
        if m:
            out.append(m.group(1))
    return out


def _os(sim, prefix):
    return [ln["text"] for ln in sim.get_log_lines()
            if ln.get("src") == "os" and ln.get("text", "").startswith(prefix)]


def test_native_open_hands_over_and_returns(sim_factory, test_sd_card):
    """openFile accepted -> shouldExit() true -> the app returns -> the handler
    runs with openedFile == the file -> the caller starts again, wasReturned."""
    sd = test_sd_card
    _file(sd, "files/x.aa")
    _stage(sd, "opener_aa")
    _stage(sd, "handler", opens=["aa"])
    sim = sim_factory(sd)
    sim.launch_app("opener_aa")
    sim.wait_for_exit(timeout=30)
    assert _nopen(sim) == [
        "opener_aa start file=- returned=0",
        "opener_aa open 0",
        "opener_aa exit",
        "handler start file=/files/x.aa returned=0",
        "opener_aa start file=- returned=1",
    ]
    assert SimTarget(sim).status()["app"] == "launcher"


def test_returning_after_open_leaves_no_stale_exit_request(sim_factory, test_sd_card):
    """The documented use: `if (openFile(...) == 0) return;` never reads
    shouldExit(). The next apps (the handler, then the caller again) must not
    inherit the exit request: the handler polls and ends on its own. (The
    simulator clears its flag per app anyway; on the device the runner,
    native_loader.c, does: the device run is Task 12's.)"""
    sd = test_sd_card
    _file(sd, "files/x.aa")
    _stage(sd, "opener_ret")
    _stage(sd, "pollhandler", opens=["aa"])
    sim = sim_factory(sd)
    sim.launch_app("opener_ret")
    sim.wait_for_exit(timeout=30)
    assert _nopen(sim) == [
        "opener_ret start file=- returned=0",
        "opener_ret open 0",
        "pollhandler start file=/files/x.aa returned=0",
        "pollhandler end",
        "opener_ret start file=- returned=1",
    ]


def test_native_open_failure_changes_nothing(sim_factory, test_sd_card):
    """A refused open returns its PCOPEN_ERR_* (NOT_FOUND, -3) and the app goes
    on: no exit request."""
    sd = test_sd_card
    _stage(sd, "opener_bad")
    sim = sim_factory(sd)
    sim.launch_app("opener_bad")
    out = sim.wait_for_exit(timeout=30)
    assert out["result"] == "returned", out
    assert _nopen(sim) == ["opener_bad start file=- returned=0", "opener_bad open -3"]


def test_native_caller_may_run_a_script(sim_factory, test_sd_card):
    """A native app has the whole card, so it counts as root-filesystem for
    Run script (file_open_request): a Lua caller without it would get
    SCRIPT_NEEDS_ROOT."""
    sd = test_sd_card
    _file(sd, "files/s.lua", 'picocalc.sys.log("NOPEN script ran")\n')
    _stage(sd, "opener_lua")
    sim = sim_factory(sd)
    sim.launch_app("opener_lua")
    sim.wait_for_exit(timeout=30)
    assert _nopen(sim) == [
        "opener_lua start file=- returned=0",
        "opener_lua open 0",
        "opener_lua exit",
        "script ran",
        "opener_lua start file=- returned=1",
    ]


def test_menu_key_between_native_apps_ends_the_session(sim_factory, test_sd_card):
    """Deterministic version of test_open_files.py's menu-key end: the handler
    busy-waits ~1 s without polling (a native app takes the menu latch only in
    sys->poll), the key is pressed after its start line, and the pass between
    it and the caller's return ends the session."""
    sd = test_sd_card
    _file(sd, "files/x.aa")
    _stage(sd, "opener_aa")
    _stage(sd, "slow", opens=["aa"])
    sim = sim_factory(sd)
    sim.launch_app("opener_aa")
    sim.wait_for_log(r"NOPEN slow start", timeout=20)
    sim.keypress("f10")
    sim.wait_for_exit(timeout=30)
    assert _os(sim, "[LAUNCHER] Session ended: ") == [
        "[LAUNCHER] Session ended: menu key"]
    assert "opener_aa start file=- returned=1" not in _nopen(sim)
    assert SimTarget(sim).status()["app"] == "launcher"
