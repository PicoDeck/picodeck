"""Run script (builtin:run-script): a loose .lua file runs as a tiny app in its
own sandbox. It reads its folder's direct children only, reads and writes
/data/script.<name> and reads /system/lib, and has no requirements. The
session loads it from its file (src/os/launcher.c, file_open.c)."""

import pytest

from helpers import stage_lua_app
from test_open_files import (CALLER_RETURNED, OPEN, _at_list, _caller, _file,
                             _handler, _nodes, _os, _run, _store, node)
from test_menu_key_hold import hold_shim  # noqa: F401 (a fixture)

pytestmark = [pytest.mark.timeout(120),
              pytest.mark.sd(fixtures=[], reserve=6)]

PROBE = r"""
local fs, sys = picocalc.fs, picocalc.sys
local function log(s) sys.log("NODE probe " .. s) end
local function can_read(p) return fs.readFile(p) ~= nil end
local function can_write(p) local f = fs.open(p, "w"); if f then fs.close(f) end; return f ~= nil end
log("start id=" .. APP_ID .. " dir=" .. APP_DIR .. " file=" .. tostring(APP_FILE) ..
    " returned=" .. tostring(APP_RETURNED))
local u = require("util")
log("util=" .. tostring(u.v))
log("notes=" .. tostring(can_read("/scripts/notes.txt")))
log("deep=" .. tostring(can_read("/scripts/lib/deep.lua")))
log("req_deep=" .. tostring((pcall(require, "lib.deep"))))
log("write_dir=" .. tostring(can_write("/scripts/new.txt")))
log("write_data=" .. tostring(can_write("/data/script.probe/x")))
log("read_caller=" .. tostring(can_read("/apps/.test/caller/main.lua")))
log("end")
"""


def _scripts(sd, probe=PROBE):
    _file(sd, "scripts/probe.lua", probe)
    _file(sd, "scripts/util.lua", "return {v = 42}")
    _file(sd, "scripts/lib/deep.lua", "return {}")
    _file(sd, "scripts/notes.txt", "hello")


def test_lua_file_runs_as_a_script(sim_factory, test_sd_card):
    sd = test_sd_card
    _scripts(sd)
    _caller(sd, OPEN("caller", "/scripts/probe.lua"))
    _handler(sd, "ed", ["txt", "lua"])
    sim = sim_factory(sd)
    _run(sim)
    assert _os(sim, "[OPEN] .lua -> ") == ["[OPEN] .lua -> builtin:run-script"]
    assert _os(sim, "[OPEN] list ") == []
    assert _nodes(sim) == [
        "caller start file=nil returned=false",
        "probe start id=script.probe dir=/scripts file=nil returned=false",
        "probe util=42", "probe notes=true", "probe deep=false", "probe req_deep=false",
        "probe write_dir=false", "probe write_data=true", "probe read_caller=false",
        "probe end", *CALLER_RETURNED]
    assert (sd / "data/script.probe/x").exists()
    assert not (sd / "scripts/new.txt").exists()


def test_root_folder_script_requires_a_sibling(sim_factory, test_sd_card):
    sd = test_sd_card
    _file(sd, "top.lua", 'picocalc.sys.log("NODE top " .. require("util2").v .. " " .. APP_DIR)')
    _file(sd, "util2.lua", "return {v = 7}")
    _caller(sd, OPEN("caller", "/top.lua"))
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == ["caller start file=nil returned=false", "top 7 /",
                           *CALLER_RETURNED]


def test_editor_through_open_with(sim_factory, test_sd_card):
    sd = test_sd_card
    _scripts(sd)
    _caller(sd, OPEN("caller", "/scripts/probe.lua", ", {ask=true}"))
    _handler(sd, "ed", ["txt", "lua"])
    sim = sim_factory(sd)
    sim.launch_app("caller")
    assert _at_list(sim) == "[OPEN] list .lua always=0: Run script (default) | ed (from the store)"
    sim.keypress_sequence(["down", "enter"])
    sim.wait_for_exit(timeout=30)
    assert _nodes(sim)[1] == "ed start file=/scripts/probe.lua returned=false"
    assert _os(sim, "[OPEN] .lua -> ") == ["[OPEN] .lua -> com.test.ed"]


def test_script_id_clash_is_refused(sim_factory, test_sd_card):
    sd = test_sd_card
    _scripts(sd)
    _caller(sd, OPEN("caller", "/scripts/probe.lua"))
    stage_lua_app(sd, "other", "", hidden=False, id="script.probe")
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == [
        "caller start file=nil returned=false",
        "caller open false an installed app already has the id script.probe",
        "caller end"]


def test_removed_script_is_skipped(sim_factory, test_sd_card):
    sd = test_sd_card
    _file(sd, "scripts/x.aa")
    _file(sd, "scripts/probe.lua", OPEN("probe", "/scripts/x.aa") +
          '\npicocalc.sys.log("NODE probe after")')
    _caller(sd, OPEN("caller", "/scripts/probe.lua"))
    _handler(sd, "hand_a", ["aa"], requirements=["root-filesystem"],
             start='picocalc.sys.log("NODE hand_a rm " .. '
                   'tostring(picocalc.fs.delete("/scripts/probe.lua")))')
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == [
        "caller start file=nil returned=false",
        "hand_a start file=/scripts/x.aa returned=false", "hand_a rm true", "hand_a end",
        *CALLER_RETURNED]
    assert _os(sim, "[LAUNCHER] Return to ") == [
        "[LAUNCHER] Return to /scripts/probe.lua skipped: not found"]


# ── Run script is for callers with root-filesystem (spec 6.2's reasoning) ──

def test_sandboxed_caller_cannot_run_a_script(sim_factory, test_sd_card):
    sd = test_sd_card
    _file(sd, "data/com.test.caller/x.lua", 'picocalc.sys.log("NODE script ran")')
    _caller(sd, OPEN("caller", "/data/com.test.caller/x.lua"), requirements=())
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "caller open false running a script needs root-filesystem",
                           "caller end"]
    assert _os(sim, "[OPEN] .lua -> ") == []
    assert _os(sim, "[OPEN] toast: ") == []


def test_sandboxed_caller_gets_the_editor_not_run_script(sim_factory, test_sd_card):
    sd = test_sd_card
    _file(sd, "data/com.test.caller/x.lua", 'picocalc.sys.log("NODE script ran")')
    _caller(sd, OPEN("caller", "/data/com.test.caller/x.lua"), requirements=())
    _handler(sd, "ed", ["txt", "lua"])
    sim = sim_factory(sd)
    _run(sim)  # ed is the only handler left: no list
    assert _os(sim, "[OPEN] list ") == []
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "ed start file=/data/com.test.caller/x.lua returned=false",
                           "ed end", *CALLER_RETURNED]
    assert _os(sim, "[OPEN] .lua -> ") == ["[OPEN] .lua -> com.test.ed"]


def test_script_id_prefix_is_reserved(sim_factory, test_sd_card):
    sd = test_sd_card
    stage_lua_app(sd, "other", 'picocalc.sys.log("NODE other ran")', hidden=False,
                  id="script.probe", opens=["aa"])
    sim = sim_factory(sd)
    sim.launch_app("other")
    sim.wait_for_exit(timeout=15)
    assert "NODE other ran" not in [ln.get("text") for ln in sim.get_log_lines()]
    log = (sd / "system" / "error.log").read_text()
    assert "the id prefix script. is reserved for Run script" in log, log
    # and it is no handler either: nothing opens .aa
    _file(sd, "files/x.aa")
    stage_lua_app(sd, "caller", node_open_aa(), requirements=["root-filesystem"])
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "caller open false no app opens .aa files", "caller end"]


def node_open_aa():
    from test_open_files import node
    return node("caller", start=OPEN("caller", "/files/x.aa"))


def test_sandboxed_list_is_unticked_and_keeps_the_hidden_default(sim_factory, test_sd_card):
    sd = test_sd_card
    _file(sd, "data/com.test.caller/x.lua", 'picocalc.sys.log("NODE script ran")')
    _caller(sd, OPEN("caller", "/data/com.test.caller/x.lua"), requirements=())
    stage_lua_app(sd, "fm", node("fm", start=OPEN("fm", "/data/com.test.caller/x.lua")),
                  requirements=["root-filesystem"])
    _handler(sd, "ed1", ["lua"])
    _handler(sd, "ed2", ["lua"])
    sim = sim_factory(sd)
    sim.launch_app("caller")
    # Run script is the full list's default, hidden from this caller: the
    # list it sees starts unticked, so confirming leaves the default alone.
    assert _at_list(sim) == ("[OPEN] list .lua always=0: ed1 (from the store) | "
                             "ed2 (from the store)")
    sim.keypress_sequence(["enter"])
    sim.wait_for_exit(timeout=30)
    assert _os(sim, "[OPEN] .lua -> ") == ["[OPEN] .lua -> com.test.ed1"]
    assert _store(sd)["lua"]["default"] == ""
    # The root caller still gets Run script.
    sim2 = sim_factory(sd)
    sim2.launch_app("fm")
    sim2.wait_for_exit(timeout=30)
    assert "[OPEN] .lua -> builtin:run-script" in _os(sim2, "[OPEN] .lua -> ")
