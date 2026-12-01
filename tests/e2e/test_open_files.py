"""picocalc.sys.open: the caller asks the firmware to open a file; the firmware
checks the caller could read it itself, picks the app that opens it (perhaps
asking with "Open with..."), ends the caller, runs that app with the file and,
when it ends, starts the caller again with APP_RETURNED (the return list is 4
deep). src/os/file_open.c, open_with.c and the session in launcher.c.

Every fixture is a `node`: it logs `NODE <name> start file=<APP_FILE>
returned=<APP_RETURNED>`, runs its `back` code when it was returned to and its
`start` code otherwise, then logs `NODE <name> end`. A successful sys.open
never returns, so the caller logs neither an `open` line nor `end`. The
handlers are listed apps (hidden apps never open files). The "Open with..."
rows carry a tag: `default`, `new` or `from the store` (an id outside
net.picodeck. and com.picocalc.: every com.test. fixture here).
"""

import errno
import json
import os
import time
from pathlib import Path

import pytest

from helpers import stage_lua_app
from hw_target import SimTarget
from test_menu_key_hold import hold_shim  # noqa: F401 (a fixture)

pytestmark = [pytest.mark.timeout(120),
              pytest.mark.sd(fixtures=[], reserve=6)]

STORE = "system/file-types.json"


def node(name, start="", back=""):
    """A fixture app: logs `NODE <name> start file=<APP_FILE> returned=<APP_RETURNED>`, runs `back` when
    returned, else `start`, then logs `NODE <name> end`."""
    return (f'picocalc.sys.log("NODE {name} start file=" .. tostring(APP_FILE) '
            f'.. " returned=" .. tostring(APP_RETURNED))\n'
            f'if APP_RETURNED then\n{back}\nelse\n{start}\nend\n'
            f'picocalc.sys.log("NODE {name} end")\n')


def _file(sd, rel, text="x"):
    """Writes a file on the test card, creating its folders."""
    p = sd / rel
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(text)
    return p


def OPEN(name, path, opts=""):
    return (f'local ok, why = picocalc.sys.open("{path}"{opts}) '
            f'picocalc.sys.log("NODE {name} open " .. tostring(ok) .. " " .. tostring(why))')


def RW(name, path="APP_FILE"):
    """Logs `NODE <name> rw <path> read=<bool> write=<bool>`: can the app read
    `path` (a Lua expression) and open it for append (which changes nothing)?"""
    return (f'local p = {path} '
            f'local r = picocalc.fs.readFile(p) ~= nil '
            f'local f = picocalc.fs.open(p, "a") if f then picocalc.fs.close(f) end '
            f'picocalc.sys.log("NODE {name} rw " .. tostring(p) .. " read=" .. tostring(r) '
            f'.. " write=" .. tostring(f ~= nil))')


def _nodes(sim):
    """The NODE texts, in order."""
    return [ln["text"][5:] for ln in sim.get_log_lines()
            if ln.get("src") == "lua" and ln.get("text", "").startswith("NODE ")]


def _os(sim, prefix):
    return [ln["text"] for ln in sim.get_log_lines()
            if ln.get("src") == "os" and ln.get("text", "").startswith(prefix)]


def _store(sd):
    return json.loads((sd / STORE).read_text())


def _write_store(sd, entries):
    (sd / STORE).parent.mkdir(parents=True, exist_ok=True)
    (sd / STORE).write_text(json.dumps(entries))


def _booted(sim_factory, sd):
    """A simulator whose boot scan is over (a dev command is served by the
    launcher loop, which starts after it): apps staged now are new to it."""
    sim = sim_factory(sd)
    SimTarget(sim).command("ping", timeout=30.0)
    return sim


def _run(sim, name="caller", timeout=30):
    sim.launch_app(name)
    return sim.wait_for_exit(timeout=timeout)


def _at_list(sim, timeout=20):
    """Wait for the "Open with..." list to be up and reading keys (it logs
    `[OPEN] list shown` once drawn with the keyboard taken, so no key sent
    after it is dropped by its entry) and return its `[OPEN] list .<ext>` line."""
    text = sim.wait_for_log(r"^\[OPEN\] list \.", timeout=timeout, src="os")
    sim.wait_for_log(r"^\[OPEN\] list shown$", timeout=timeout, src="os")
    return text


def _caller(sd, start, requirements=("root-filesystem",), back=""):
    stage_lua_app(sd, "caller", node("caller", start=start, back=back),
                  requirements=list(requirements))


def _handler(sd, name, opens, start="", requirements=(), back=""):
    stage_lua_app(sd, name, node(name, start=start, back=back),
                  requirements=list(requirements), hidden=False, opens=list(opens))


CALLER_RETURNED = ["caller start file=nil returned=true", "caller end"]


def test_open_starts_handler_and_returns(sim_factory, test_sd_card):
    sd = test_sd_card; _file(sd, "files/x.aa")
    stage_lua_app(sd, "caller", node("caller", start=OPEN("caller", "/files/x.aa")), requirements=["root-filesystem"])
    stage_lua_app(sd, "hand_a", node("hand_a"), hidden=False, opens=["aa"])
    sim = sim_factory(sd); sim.launch_app("caller"); sim.wait_for_exit(timeout=30)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "hand_a start file=/files/x.aa returned=false", "hand_a end",
                           "caller start file=nil returned=true", "caller end"]
    assert _os(sim, "[OPEN] .aa -> ") == ["[OPEN] .aa -> com.test.hand_a"]
    assert _os(sim, "[LAUNCHER] Opening ") == [
        "[LAUNCHER] Opening /apps/hand_a with /files/x.aa"]
    assert _os(sim, "[LAUNCHER] Returning to ") == [
        "[LAUNCHER] Returning to /apps/.test/caller"]
    assert not sim.call("get_running_app").get("running")


def test_three_app_chain(sim_factory, test_sd_card):
    sd = test_sd_card
    _file(sd, "files/x.aa"); _file(sd, "files/x.bb")
    _caller(sd, OPEN("caller", "/files/x.aa"))
    # hand_a is sandboxed: it reaches /files/x.bb through its file's folder.
    _handler(sd, "hand_a", ["aa"], start=OPEN("hand_a", "/files/x.bb"))
    _handler(sd, "hand_b", ["bb"])
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "hand_a start file=/files/x.aa returned=false",
                           "hand_b start file=/files/x.bb returned=false", "hand_b end",
                           "hand_a start file=/files/x.aa returned=true", "hand_a end",
                           *CALLER_RETURNED]


# The opened file's write grant follows the asking app's own write rights
# (file_open_request: fs_path_allowed_ex(canon, true, caller), carried on the
# hop as file_rw): the handler always reads it, and writes it only when the
# app that asked could.

def test_a_root_caller_hands_over_write(sim_factory, test_sd_card):
    """root-filesystem can write anything, so its handlers can save."""
    sd = test_sd_card; _file(sd, "files/x.aa")
    _caller(sd, OPEN("caller", "/files/x.aa"))
    _handler(sd, "hand_a", ["aa"], start=RW("hand_a"))
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "hand_a start file=/files/x.aa returned=false",
                           "hand_a rw /files/x.aa read=true write=true", "hand_a end",
                           *CALLER_RETURNED]


@pytest.mark.parametrize("where,write", [("/apps/.test/caller/doc.aa", "false"),
                                         ("/data/com.test.caller/doc.aa", "true")])
def test_a_sandboxed_caller_hands_over_only_what_it_may_write(
        sim_factory, test_sd_card, where, write):
    """Its own app folder is read-only to a sandboxed caller, so the file is
    read-only to the handler; its data folder it may write, so the handler may."""
    sd = test_sd_card
    _file(sd, where[1:], "d")
    _caller(sd, RW("caller", f'"{where}"') + "\n" + OPEN("caller", where),
            requirements=())
    _handler(sd, "hand_a", ["aa"], start=RW("hand_a"))
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           f"caller rw {where} read=true write={write}",
                           f"hand_a start file={where} returned=false",
                           f"hand_a rw {where} read=true write={write}", "hand_a end",
                           *CALLER_RETURNED]
    assert (sd / where[1:]).read_text() == "d"


def test_a_sibling_handed_on_is_read_only(sim_factory, test_sd_card):
    """hand_a was given /files/x.aa (read + write, from a root caller) and so
    reads its folder; a sibling it hands on is read-only to hand_b, as it is to
    hand_a. Back in hand_a, its own file is writable again: a return keeps the
    hop's own grant, never widened nor narrowed."""
    sd = test_sd_card; _file(sd, "files/x.aa"); _file(sd, "files/y.bb")
    _caller(sd, OPEN("caller", "/files/x.aa"))
    _handler(sd, "hand_a", ["aa"],
             start=RW("hand_a", '"/files/y.bb"') + "\n" + OPEN("hand_a", "/files/y.bb"),
             back=RW("hand_a"))
    _handler(sd, "hand_b", ["bb"], start=RW("hand_b"))
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "hand_a start file=/files/x.aa returned=false",
                           "hand_a rw /files/y.bb read=true write=false",
                           "hand_b start file=/files/y.bb returned=false",
                           "hand_b rw /files/y.bb read=true write=false", "hand_b end",
                           "hand_a start file=/files/x.aa returned=true",
                           "hand_a rw /files/x.aa read=true write=true", "hand_a end",
                           *CALLER_RETURNED]


def test_crash_in_handler_returns_to_caller(sim_factory, test_sd_card):
    sd = test_sd_card; _file(sd, "files/x.aa")
    _caller(sd, OPEN("caller", "/files/x.aa"))
    _handler(sd, "hand_a", ["aa"], start='error("boom")')
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "hand_a start file=/files/x.aa returned=false",
                           *CALLER_RETURNED]
    assert any("boom" in ln.get("text", "") for ln in sim.get_log_lines()
               if ln.get("src") == "err")


def test_no_handler_says_so(sim_factory, test_sd_card):
    sd = test_sd_card; _file(sd, "files/x.zz")
    _caller(sd, OPEN("caller", "/files/x.zz"))
    _handler(sd, "hand_a", ["aa"])
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "caller open false no app opens .zz files", "caller end"]
    assert _os(sim, "[OPEN] toast: ") == [
        "[OPEN] toast: No app opens .zz files. The App Store may have one."]


def test_caller_cannot_hand_over_what_it_cannot_read(sim_factory, test_sd_card):
    sd = test_sd_card; _file(sd, "data/com.test.other/k.aa")
    # A file there and one that is not read the same: the caller learns nothing.
    _caller(sd, OPEN("caller", "/data/com.test.other/k.aa") + "\n" +
            OPEN("caller", "/data/com.test.other/none.aa"), requirements=())
    _handler(sd, "hand_a", ["aa"])
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "caller open false permission denied",
                           "caller open false permission denied", "caller end"]


def test_bad_missing_and_folder_paths(sim_factory, test_sd_card):
    sd = test_sd_card; _file(sd, "files/x.aa")
    bad_opt = ('local okc, err = pcall(picocalc.sys.open, "/files/x.aa", 5) '
               'picocalc.sys.log("NODE caller opt " .. tostring(okc) .. " " .. '
               'tostring(err:find("table expected", 1, true) ~= nil))')
    _caller(sd, "\n".join([OPEN("caller", "files/x.aa"), OPEN("caller", "/files/none.aa"),
                           OPEN("caller", "/files"), OPEN("caller", "/files/noext"),
                           bad_opt]))
    _file(sd, "files/noext")
    _handler(sd, "hand_a", ["aa"])
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "caller open false bad path",
                           "caller open false not found",
                           "caller open false not a file",
                           "caller open false no app opens files without an extension",
                           "caller opt false true",
                           "caller end"]


def test_open_in_pcall_still_ends_caller(sim_factory, test_sd_card):
    sd = test_sd_card; _file(sd, "files/x.aa")
    _caller(sd, 'pcall(picocalc.sys.open, "/files/x.aa") picocalc.sys.log("NODE caller after")')
    _handler(sd, "hand_a", ["aa"])
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "hand_a start file=/files/x.aa returned=false", "hand_a end",
                           *CALLER_RETURNED]


def test_open_from_coroutine(sim_factory, test_sd_card):
    sd = test_sd_card; _file(sd, "files/x.aa")
    _caller(sd, "coroutine.wrap(function() " + OPEN("caller", "/files/x.aa") + " end)()")
    _handler(sd, "hand_a", ["aa"])
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "hand_a start file=/files/x.aa returned=false", "hand_a end",
                           *CALLER_RETURNED]


def test_removed_caller_is_skipped(sim_factory, test_sd_card):
    sd = test_sd_card; _file(sd, "files/x.aa")
    _caller(sd, OPEN("caller", "/files/x.aa"))
    _handler(sd, "hand_a", ["aa"], requirements=["root-filesystem"],
             start='picocalc.sys.log("NODE hand_a rm " .. '
                   'tostring(picocalc.fs.deleteRecursive("/apps/.test/caller")))')
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "hand_a start file=/files/x.aa returned=false",
                           "hand_a rm true", "hand_a end"]
    assert _os(sim, "[LAUNCHER] Return to ") == [
        "[LAUNCHER] Return to /apps/.test/caller skipped: not found"]
    assert not sim.call("get_running_app").get("running")


def test_return_list_keeps_four(sim_factory, test_sd_card):
    sd = test_sd_card
    for i in range(1, 6):
        _file(sd, f"files/x.t{i}")
    stage_lua_app(sd, "n0", node("n0", start=OPEN("n0", "/files/x.t1")),
                  requirements=["root-filesystem"])
    # n1..n5 each open the next type, so five returns are pushed
    for i in range(1, 6):
        start = OPEN(f"n{i}", f"/files/x.t{i + 1}") if i < 5 else ""
        _handler(sd, f"n{i}", [f"t{i}"], start=start)
    sim = sim_factory(sd)
    _run(sim, "n0", timeout=60)
    want = ["n0 start file=nil returned=false"]
    want += [f"n{i} start file=/files/x.t{i} returned=false" for i in range(1, 6)]
    want += ["n5 end"]
    for i in (4, 3, 2, 1):  # n0, the oldest of the five, was dropped
        want += [f"n{i} start file=/files/x.t{i} returned=true", f"n{i} end"]
    assert _nodes(sim) == want
    assert not sim.call("get_running_app").get("running")


def test_store_default_used(sim_factory, test_sd_card):
    sd = test_sd_card; _file(sd, "files/x.aa")
    _write_store(sd, {"aa": {"default": "com.test.hand_b",
                             "seen": ["com.test.hand_a", "com.test.hand_b"]}})
    _caller(sd, OPEN("caller", "/files/x.aa"))
    _handler(sd, "hand_a", ["aa"])
    _handler(sd, "hand_b", ["aa"])
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "hand_b start file=/files/x.aa returned=false", "hand_b end",
                           *CALLER_RETURNED]
    assert _os(sim, "[OPEN] list .") == []
    assert _os(sim, "[OPEN] .aa -> ") == ["[OPEN] .aa -> com.test.hand_b"]


def test_several_handlers_ask_and_always_saves_default(sim_factory, test_sd_card):
    sd = test_sd_card; _file(sd, "files/x.aa")
    _caller(sd, OPEN("caller", "/files/x.aa"))
    _handler(sd, "hand_a", ["aa"])
    _handler(sd, "hand_b", ["aa"])
    sim = sim_factory(sd)
    sim.launch_app("caller")
    assert _at_list(sim) == ("[OPEN] list .aa always=1: hand_a (from the store) | "
                             "hand_b (from the store)")
    sim.keypress_sequence(["down", "enter"])
    sim.wait_for_exit(timeout=30)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "hand_b start file=/files/x.aa returned=false", "hand_b end",
                           *CALLER_RETURNED]
    assert _store(sd)["aa"]["default"] == "com.test.hand_b"
    sim.clear_log()
    _run(sim)
    assert _os(sim, "[OPEN] list .") == []
    assert _nodes(sim)[1] == "hand_b start file=/files/x.aa returned=false"


def test_esc_cancels_and_keeps_the_caller(sim_factory, test_sd_card):
    sd = test_sd_card; _file(sd, "files/x.aa")
    _caller(sd, OPEN("caller", "/files/x.aa"))
    _handler(sd, "hand_a", ["aa"])
    _handler(sd, "hand_b", ["aa"])
    sim = sim_factory(sd)
    sim.launch_app("caller")
    _at_list(sim)
    sim.keypress("esc")
    sim.wait_for_exit(timeout=30)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "caller open false cancelled", "caller end"]
    assert _store(sd)["aa"]["default"] == ""


def test_ask_once_for_a_new_handler(sim_factory, test_sd_card):
    sd = test_sd_card; _file(sd, "files/x.aa")
    _write_store(sd, {"aa": {"default": "com.test.hand_a", "seen": ["com.test.hand_a"]}})
    _caller(sd, OPEN("caller", "/files/x.aa") + "\n" + OPEN("caller", "/files/x.aa"))
    _handler(sd, "hand_a", ["aa"])
    sim = _booted(sim_factory, sd)
    _handler(sd, "hand_c", ["aa"])        # installed after the boot scan
    # The device rescans after the next app once /apps changed; the
    # simulator's launch_app RPC does not, so ask for it.
    sim.rescan_apps()
    sim.wait_for_log(r"^\[LAUNCHER\] apps rescanned$", timeout=10, src="os")
    sim.clear_log()
    sim.launch_app("caller")
    assert _at_list(sim) == "[OPEN] list .aa always=1: hand_a (default) | hand_c (new)"
    sim.keypress("esc")
    sim.wait_for_exit(timeout=30)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "caller open false cancelled",
                           "hand_a start file=/files/x.aa returned=false", "hand_a end",
                           *CALLER_RETURNED]
    assert len(_os(sim, "[OPEN] list .")) == 1
    store = _store(sd)["aa"]
    assert store["default"] == "com.test.hand_a"
    assert store["seen"] == ["com.test.hand_a", "com.test.hand_c"]


def test_ask_option_lists_a_single_handler_unticked(sim_factory, test_sd_card):
    sd = test_sd_card; _file(sd, "files/x.aa")
    _caller(sd, OPEN("caller", "/files/x.aa", ", {ask = true}"))
    _handler(sd, "hand_a", ["aa"])
    sim = sim_factory(sd)
    sim.launch_app("caller")
    assert _at_list(sim) == "[OPEN] list .aa always=0: hand_a (from the store)"
    sim.keypress_sequence([" ", "enter"])
    sim.wait_for_exit(timeout=30)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "hand_a start file=/files/x.aa returned=false", "hand_a end",
                           *CALLER_RETURNED]
    assert _store(sd)["aa"]["default"] == "com.test.hand_a"


def _blue_gone(sim, timeout=10.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if sim.screenshot_pil().convert("RGB").getpixel((2, 2)) != (0, 0, 255):
            return
        time.sleep(0.05)
    raise AssertionError("the system menu did not appear")


def test_open_from_a_menu_item(sim_factory, test_sd_card):
    sd = test_sd_card; _file(sd, "files/x.aa")
    _caller(sd, 'picocalc.sys.addMenuItem("Open", function() '
                'picocalc.sys.open("/files/x.aa") end)\n'
                'local d = picocalc.display\n'
                'd.clear(d.BLUE) d.flush() d.clear(d.BLUE) d.flush()\n'
                'picocalc.sys.log("NODE caller ready")\n'
                'while true do picocalc.sys.sleep(20) end')
    _handler(sd, "hand_a", ["aa"])
    sim = sim_factory(sd)
    sim.launch_app("caller")
    sim.wait_for_log(r"^NODE caller ready$", timeout=20, src="lua")
    sim.keypress("f10")
    _blue_gone(sim)
    sim.keypress("enter")   # the first row is the app's own item
    sim.wait_for_exit(timeout=30)
    assert _nodes(sim) == ["caller start file=nil returned=false", "caller ready",
                           "hand_a start file=/files/x.aa returned=false", "hand_a end",
                           *CALLER_RETURNED]


# ── Held keys and sessions that do not end ──────────────────────────────────


@pytest.fixture
def host_enter(hold_shim, monkeypatch):  # noqa: F811
    """The shim holds the host's Enter for 2 s, repeating as a desktop does
    (list this before the simulator)."""
    monkeypatch.setenv("KEYHOLD_SYM", "13")  # SDLK_RETURN
    monkeypatch.setenv("KEYHOLD_MS", "2000")
    return hold_shim


def test_held_enter_does_not_answer_the_list(host_enter, sim_factory, test_sd_card):
    """The list is opened by an Enter (the File Manager's). Held, Enter repeats
    as fresh presses, each with a '\\n': without the hiding at the list's entry
    they answered it (with "Always use" ticked, saving row 0 as the default)."""
    sd = test_sd_card; _file(sd, "files/x.aa")
    _caller(sd, 'local input = picocalc.input\n'
                'picocalc.sys.log("NODE caller ready")\n'
                'while true do\n'
                '  input.update()\n'
                '  if input.getButtonsPressed() & input.BTN_ENTER ~= 0 then break end\n'
                '  picocalc.sys.sleep(10)\n'
                'end\n' + OPEN("caller", "/files/x.aa"))
    _handler(sd, "hand_a", ["aa"])
    _handler(sd, "hand_b", ["aa"])
    sim = sim_factory(sd)
    sim.launch_app("caller")
    sim.wait_for_log(r"^NODE caller ready$", timeout=20, src="lua")
    host_enter.write_text("go")          # Enter goes down: the caller opens the list
    _at_list(sim)
    up = Path(str(host_enter) + ".up")
    deadline = time.monotonic() + 10
    while not up.exists():
        assert time.monotonic() < deadline, "the held Enter never came up"
        time.sleep(0.05)
    time.sleep(0.3)                      # past the repeats and the release
    assert not [n for n in _nodes(sim) if n.startswith("hand_")], \
        "the held Enter's repeats answered the list"
    sim.keypress("esc")                  # the list is still up, and takes a key
    sim.wait_for_exit(timeout=30)
    assert _nodes(sim) == ["caller start file=nil returned=false", "caller ready",
                           "caller open false cancelled", "caller end"]
    assert _store(sd)["aa"]["default"] == ""


def _cycling(sd, before_open=""):
    """A handler that opens its own file at every start, returned or not.
    `before_open` runs in the caller just before its open."""
    _file(sd, "files/x.aa")
    _caller(sd, before_open + "\n" + OPEN("caller", "/files/x.aa"))
    again = OPEN("hand_a", "/files/x.aa")
    stage_lua_app(sd, "hand_a", node("hand_a", start=again, back=again),
                  hidden=False, opens=["aa"])


def test_apps_that_keep_opening_each_other_are_stopped(sim_factory, test_sd_card):
    """Nobody presses anything: eight opens in a row, each at once, stop it."""
    sd = test_sd_card
    _cycling(sd)
    sim = sim_factory(sd)
    out = _run(sim)
    assert out["result"] == "load_failed" and "kept opening" in (out["error"] or ""), out
    # The caller's open and seven of hand_a's, each at once: the eighth ends it.
    assert _nodes(sim) == (["caller start file=nil returned=false"] +
                           ["hand_a start file=/files/x.aa returned=false"] * 7)
    assert _os(sim, "[LAUNCHER] Session ended: ") == [
        "[LAUNCHER] Session ended: apps kept opening each other"]
    assert SimTarget(sim).status()["app"] == "launcher"
    log = (sd / "system" / "error.log").read_text()
    assert "apps kept opening each other" in log and "hand_a" in log
    # The launcher took over: the same caller runs again, from a fresh session.
    sim.clear_log()
    _run(sim)
    assert _os(sim, "[LAUNCHER] Session ended: ") == [
        "[LAUNCHER] Session ended: apps kept opening each other"]


def _release(gate, timeout=10.0):
    """Open the named pipe `gate` for writing once its reader is there, and
    close it: the reader's open returns, and its read finds the end."""
    deadline = time.monotonic() + timeout
    while True:
        try:
            fd = os.open(gate, os.O_WRONLY | os.O_NONBLOCK)
            break
        except OSError as e:  # ENXIO: nobody has it open for reading yet
            if e.errno != errno.ENXIO:
                raise
            assert time.monotonic() < deadline, f"nothing opened {gate} to read"
            time.sleep(0.01)
    os.close(fd)


def test_menu_key_ends_a_session_that_keeps_opening(sim_factory, test_sd_card):
    """F10 between two apps ends the session at once. The press goes in while
    the caller waits on a named pipe just before its open: the simulator's
    count hook first fires after LUA_HOOK_COUNT (128) instructions, so the
    caller has had no service pass to take the press, and after the open its
    service pass raises its exit before it looks at the menu key. The pass
    between the two apps takes it. Waiting for a log line instead raced the
    hops: unpaced (CI) all eight take ~30 ms, and the loop guard ended the
    session first."""
    sd = test_sd_card
    gate = sd / "files" / "gate"
    _cycling(sd, before_open='picocalc.fs.readFile("/files/gate")')
    os.mkfifo(gate)
    try:
        sim = sim_factory(sd)
        sim.launch_app("caller")
        sim.wait_for_log(r"^NODE caller start ", timeout=20, src="lua")
        sim.keypress("f10")
        _release(gate)
        sim.wait_for_exit(timeout=30)
    finally:
        gate.unlink()
    assert _os(sim, "[LAUNCHER] Session ended: ") == [
        "[LAUNCHER] Session ended: menu key"]
    assert _nodes(sim) == ["caller start file=nil returned=false"]
    assert SimTarget(sim).status()["app"] == "launcher"


def _wait_count(sim, text, n, timeout=20):
    deadline = time.monotonic() + timeout
    while _nodes(sim).count(text) < n:
        assert time.monotonic() < deadline, f"{text!r} seen {_nodes(sim).count(text)} of {n} times"
        time.sleep(0.02)


def test_a_quick_person_is_never_stopped(sim_factory, test_sd_card):
    """A File Manager trip at speed: Enter on a file within 2 s of every
    restart, the viewer left at once (it opens nothing), ten times. Each open
    follows a key pressed in the app that asks, so none counts towards the
    loop guard and the trip ends as the person ends it."""
    sd = test_sd_card; _file(sd, "files/x.aa")
    wait = ('local input = picocalc.input\n'
            'picocalc.sys.log("NODE caller wait")\n'
            'while true do\n'
            '  input.update()\n'
            '  local p = input.getButtonsPressed()\n'
            '  if p & input.BTN_ESC ~= 0 then break end\n'
            '  if p & input.BTN_ENTER ~= 0 then ' + OPEN("caller", "/files/x.aa") + ' end\n'
            '  picocalc.sys.sleep(10)\n'
            'end\n')
    _caller(sd, wait, back=wait)
    _handler(sd, "hand_a", ["aa"])
    sim = sim_factory(sd)
    sim.launch_app("caller")
    rounds = 10
    for i in range(1, rounds + 1):
        _wait_count(sim, "caller wait", i)
        sim.keypress("enter")
        _wait_count(sim, "hand_a end", i)
    _wait_count(sim, "caller wait", rounds + 1)
    sim.keypress("esc")
    sim.wait_for_exit(timeout=30)
    want = ["caller start file=nil returned=false", "caller wait"]
    for _ in range(rounds):
        want += ["hand_a start file=/files/x.aa returned=false", "hand_a end",
                 "caller start file=nil returned=true", "caller wait"]
    assert _nodes(sim) == want + ["caller end"]
    assert _os(sim, "[LAUNCHER] Session ended: ") == []
