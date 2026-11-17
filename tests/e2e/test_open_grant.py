"""An app launched with a file (`launch-file`, the launch_app RPC's "file"):
APP_FILE / APP_RETURNED, and the sandbox grant (fs_sandbox_check =
app_identity_access + fs_path_allowed_ex): the file's folder and its direct
children readable, the file itself writable, nothing else; an app launched
without a file gets exactly what it always got. These two are the owner's
tools, so the file is always writable through them; through sys.open it is
writable only when the asking app could write it (test_open_files.py).
"""

import re

import pytest

from helpers import stage_lua_app

PROBE = r"""
local fs, sys = picocalc.fs, picocalc.sys
local function can_read(p) return fs.readFile(p) ~= nil end
local function can_write(p) local f = fs.open(p, "a"); if f then fs.close(f) end; return f ~= nil end
sys.log("G file=" .. tostring(APP_FILE) .. " returned=" .. tostring(APP_RETURNED))
sys.log("G read_x=" .. tostring(can_read("/music/a/x.aa")))
sys.log("G read_y=" .. tostring(can_read("/music/a/y.aa")))
sys.log("G list=" .. tostring(#(fs.listDir("/music/a") or {}) > 0))
sys.log("G read_sub=" .. tostring(can_read("/music/a/sub/z.aa")))
sys.log("G read_other=" .. tostring(can_read("/music/b/q.aa")))
sys.log("G write_x=" .. tostring(can_write("/music/a/x.aa")))
sys.log("G write_y=" .. tostring(can_write("/music/a/y.aa")))
sys.log("G write_new=" .. tostring(can_write("/music/a/new.aa")))
"""

FILES = {"music/a/x.aa": "x", "music/a/y.aa": "y", "music/a/sub/z.aa": "z",
         "music/b/q.aa": "q"}


def _stage(sd):
    for rel, text in FILES.items():
        p = sd / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text)
    stage_lua_app(sd, "grant", PROBE)


def _g(sim):
    out = {}
    for ln in sim.get_log_lines():
        m = re.match(r"G (\w+)=(.*)$", ln.get("text", ""))
        if m and ln.get("src") == "lua":
            out[m.group(1)] = m.group(2)
        m2 = re.match(r"G file=(.*) returned=(.*)$", ln.get("text", ""))
        if m2:
            out["file"], out["returned"] = m2.group(1), m2.group(2)
    return out


def test_launched_with_a_file_gets_its_folder_and_the_file(sim_factory, test_sd_card):
    _stage(test_sd_card)
    sim = sim_factory(test_sd_card)
    sim.launch_app("grant", file="/music//a/x.aa")
    sim.wait_for_exit(timeout=20)
    assert _g(sim) == {"file": "/music/a/x.aa", "returned": "false",
                       "read_x": "true", "read_y": "true", "list": "true",
                       "read_sub": "false", "read_other": "false",
                       "write_x": "true", "write_y": "false",
                       "write_new": "false"}


def test_dev_console_launch_file_keeps_write(sim_factory, test_sd_card):
    """The dev console's `launch-file`, like the RPC above, gives write."""
    _stage(test_sd_card)
    sim = sim_factory(test_sd_card)
    sim.call("dev_command", {"cmd": "launch-file .test/grant /music/a/x.aa",
                             "timeout_ms": 5000}, timeout=10.0)
    sim.wait_for_log(r"^G write_new=", timeout=20, src="lua")
    g = _g(sim)
    assert (g["file"], g["read_x"], g["read_y"], g["write_x"], g["write_y"]) == (
        "/music/a/x.aa", "true", "true", "true", "false")


def test_launched_without_a_file_gets_nothing_extra(sim_factory, test_sd_card):
    _stage(test_sd_card)
    sim = sim_factory(test_sd_card)
    # A launch with a file first: nothing of it may reach the next launch.
    sim.launch_app("grant", file="/music/a/x.aa")
    sim.wait_for_exit(timeout=20)
    sim.clear_log()
    sim.launch_app("grant")
    sim.wait_for_exit(timeout=20)
    assert _g(sim) == {"file": "nil", "returned": "false",
                       "read_x": "false", "read_y": "false", "list": "false",
                       "read_sub": "false", "read_other": "false",
                       "write_x": "false", "write_y": "false",
                       "write_new": "false"}


@pytest.mark.parametrize("bad", ["music/x", "/music/../x", "/music/a.", "/",
                                 "/music/a\\..\\x", "/music/a/b:c"])
def test_launch_file_refuses_a_bad_path(sim_factory, test_sd_card, bad):
    _stage(test_sd_card)
    sim = sim_factory(test_sd_card)
    r = sim.call("dev_command", {"cmd": f"launch-file .test/grant {bad}",
                                 "timeout_ms": 5000}, timeout=10.0)
    assert "bad path" in r.get("output", ""), r
    assert not sim.call("get_running_app").get("running")
    assert not [ln for ln in sim.get_log_lines() if ln.get("text", "").startswith("G ")]


def test_launch_file_refuses_a_control_character(sim_factory, test_sd_card):
    _stage(test_sd_card)
    sim = sim_factory(test_sd_card)
    r = sim.call("dev_command", {"cmd": "launch-file .test/grant /music/a\x01/x.aa",
                                 "timeout_ms": 5000}, timeout=10.0)
    assert "bad path" in r.get("output", ""), r
    assert not [ln for ln in sim.get_log_lines() if ln.get("text", "").startswith("G ")]


def test_rpc_refuses_a_bad_file(sim_factory, test_sd_card):
    _stage(test_sd_card)
    sim = sim_factory(test_sd_card)
    with pytest.raises(Exception, match="bad path"):
        sim.launch_app("grant", file="/music/../x")


def test_a_refused_launch_leaves_no_file_for_the_next(sim_factory, test_sd_card):
    _stage(test_sd_card)
    sim = sim_factory(test_sd_card)
    sim.launch_app("nosuch", file="/music/a/x.aa")
    assert sim.wait_for_exit(timeout=20).get("found") is False
    sim.clear_log()
    sim.launch_app("grant")
    sim.wait_for_exit(timeout=20)
    g = _g(sim)
    assert g["file"] == "nil" and g["read_y"] == "false" and g["write_x"] == "false"
