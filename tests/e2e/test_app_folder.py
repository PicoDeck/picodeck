"""App folders anywhere on the card: opening a folder that holds app.json and
main.lua (or main.elf) runs it as that app (its own id, /data/<id> and
app.json requirements), unlisted. Only a caller with root-filesystem may
(spec 6.2: else a sandboxed app could plant a folder asking for more).
src/os/file_open.c, launcher.c (launcher_app_folder_id, run_session)."""

import json

import pytest

from helpers import stage_lua_app
from hw_target import SimTarget
from test_open_files import (CALLER_RETURNED, OPEN, _caller, _file, _handler,
                             _nodes, _os, _run, node)
from test_menu_key_hold import hold_shim  # noqa: F401 (a fixture)

pytestmark = [pytest.mark.timeout(120),
              pytest.mark.sd(fixtures=[], reserve=6)]

FOLDER_CODE = r"""
local fs, sys = picocalc.fs, picocalc.sys
sys.log("NODE folder id=" .. APP_ID .. " dir=" .. APP_DIR ..
        " read=" .. tostring(fs.readFile("/files/x.aa") ~= nil) ..
        " file=" .. tostring(APP_FILE))
"""


def _folder(sd, rel, app_id="com.test.folder", requirements=("root-filesystem",),
            code=FOLDER_CODE, main="main.lua"):
    d = sd / rel
    d.mkdir(parents=True, exist_ok=True)
    (d / "app.json").write_text(json.dumps({
        "id": app_id, "name": "folder", "version": "1.0",
        "requirements": list(requirements)}))
    (d / main).write_text(code)


def test_root_fs_caller_runs_an_app_folder(sim_factory, test_sd_card):
    sd = test_sd_card
    _file(sd, "files/x.aa")
    _folder(sd, "games/my-app")
    _caller(sd, OPEN("caller", "/games/my-app"))
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == [
        "caller start file=nil returned=false",
        "folder id=com.test.folder dir=/games/my-app read=true file=nil",
        *CALLER_RETURNED]
    assert (sd / "data/com.test.folder").exists()
    reply = SimTarget(sim).command("list all", timeout=30.0)
    assert "com.test.folder" not in str(reply)
    assert _os(sim, "[LAUNCHER] Opening ") == ["[LAUNCHER] Opening /games/my-app"]


def test_folder_at_the_card_root_runs(sim_factory, test_sd_card):
    sd = test_sd_card
    _file(sd, "files/x.aa")
    _folder(sd, "rootapp")
    _caller(sd, OPEN("caller", "/rootapp"))
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim)[1] == "folder id=com.test.folder dir=/rootapp read=true file=nil"


def test_sandboxed_caller_cannot_open_an_app_folder(sim_factory, test_sd_card):
    sd = test_sd_card
    for spelled in ("/data/com.test.caller/evil", "/data/com.test.caller//evil/",
                    "/data/com.test.caller/evil/"):
        _folder(sd, "data/com.test.caller/evil")
        _caller(sd, OPEN("caller", spelled), requirements=())
        sim = sim_factory(sd)
        _run(sim)
        assert _nodes(sim) == [
            "caller start file=nil returned=false",
            "caller open false opening an app folder needs root-filesystem",
            "caller end"], spelled
        assert not (sd / "data/com.test.folder").exists()


def test_sandboxed_caller_cannot_open_a_folder_under_its_apps_dir(sim_factory, test_sd_card):
    sd = test_sd_card
    stage_lua_app(sd, "caller", node("caller", start=OPEN("caller", "/apps/caller/sub")),
                  hidden=False, requirements=[])
    _folder(sd, "apps/caller/sub")
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim)[1] == "caller open false opening an app folder needs root-filesystem"


def test_plain_folder_is_not_a_file(sim_factory, test_sd_card):
    sd = test_sd_card
    _file(sd, "plain/readme.txt")
    _caller(sd, OPEN("caller", "/plain"))
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim)[1] == "caller open false not a file"


def test_app_folder_id_clash_refused(sim_factory, test_sd_card):
    sd = test_sd_card
    stage_lua_app(sd, "other", "", hidden=False, id="com.test.folder")
    _folder(sd, "games/my-app")
    _caller(sd, OPEN("caller", "/games/my-app"))
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim)[1] == ("caller open false an installed app already has the id "
                              "com.test.folder")
    assert _os(sim, "[OPEN] toast: ") == [
        "[OPEN] toast: Can't run it: an installed app already has the id com.test.folder"]
    assert len(_nodes(sim)) == 3


def test_installed_app_folder_opens_itself(sim_factory, test_sd_card):
    sd = test_sd_card
    stage_lua_app(sd, "listed", node("listed"), hidden=False)
    _caller(sd, OPEN("caller", "/apps/listed"))
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "listed start file=nil returned=false", "listed end",
                           *CALLER_RETURNED]


@pytest.mark.parametrize("app_id,reason", [
    ("script.evil", "the id prefix script. is reserved for Run script"),
    ("Script.Evil", "the id prefix script. is reserved for Run script"),
    ("../evil", "invalid app id in app.json"),
])
def test_bad_app_folder_id_is_refused_before_the_caller_ends(
        sim_factory, test_sd_card, app_id, reason):
    sd = test_sd_card
    _folder(sd, "games/my-app", app_id=app_id)
    _caller(sd, OPEN("caller", "/games/my-app"))
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           f"caller open false {reason}", "caller end"]
    assert _os(sim, "[OPEN] toast: ") == [f"[OPEN] toast: Can't run it: {reason}"]


def test_folder_without_requirements_does_not_inherit_root_fs(sim_factory, test_sd_card):
    sd = test_sd_card
    _file(sd, "files/x.aa")
    _folder(sd, "games/my-app", requirements=())
    _caller(sd, OPEN("caller", "/games/my-app"))
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim)[1] == "folder id=com.test.folder dir=/games/my-app read=false file=nil"


def test_app_folder_path_over_127_characters_is_bad_path(sim_factory, test_sd_card):
    sd = test_sd_card
    rel = "/".join(["d" * 30] * 4 + ["app"])
    assert len("/" + rel) > 127
    _folder(sd, rel)
    _caller(sd, OPEN("caller", "/" + rel))
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == ["caller start file=nil returned=false",
                           "caller open false bad path", "caller end"]


def test_folder_changed_during_the_session_is_not_returned_to(sim_factory, test_sd_card):
    sd = test_sd_card
    _file(sd, "files/x.aa")
    # The folder opens a handler, which (root-filesystem) rewrites the folder's
    # app.json to a reserved id before the return to it.
    code = ('picocalc.sys.log("NODE folder start returned=" .. tostring(APP_RETURNED))\n'
            'if not APP_RETURNED then ' + OPEN("folder", "/files/x.aa") + ' end\n')
    _folder(sd, "games/my-app", code=code)
    _handler(sd, "hand", ["aa"], requirements=["root-filesystem"], start=(
        'local f = picocalc.fs.open("/games/my-app/app.json", "w") '
        'f:write(\'{"id":"script.evil","name":"x"}\') picocalc.fs.close(f)'))
    _caller(sd, OPEN("caller", "/games/my-app"))
    sim = sim_factory(sd)
    _run(sim)
    assert _nodes(sim) == [
        "caller start file=nil returned=false", "folder start returned=false",
        "hand start file=/files/x.aa returned=false", "hand end", *CALLER_RETURNED]
    assert _os(sim, "[LAUNCHER] Return to ") == [
        "[LAUNCHER] Return to /games/my-app skipped: "
        "the id prefix script. is reserved for Run script"]
