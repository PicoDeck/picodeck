"""Guest firmware (UF2) in the launcher: listing, checking and refusing.

/pico2-apps/*.uf2 and /apps/<dir>/main.uf2 are listed as apps
(src/os/launcher.c). Launching one runs uf2_runner.c, the same code as the
firmware's up to the point where a good file would be written to flash, which
the simulator refuses as "needs hardware". The checks themselves are unit
tested (tests/unit/test_uf2_plan.c), as is the order of the flash writes
(test_guest_write.c); starting a guest needs a device.
"""

from __future__ import annotations

import json
import re
import struct
import time

import pytest

import uf2gen
from dialog_text import dialog_text
from helpers import launcher_app_cap, new_simulator, stage_lua_app
from hw_target import E2E_DIR, SimTarget

NEEDS_HARDWARE = "This program is fine, but starting it needs hardware"
# A real program that saves with the SDK's flash functions.
SAVES = (E2E_DIR / "fixtures" / "uf2_guest" / "guest_save.uf2").read_bytes()


def _put(sd, name, data=None):
    folder = sd / "pico2-apps"
    folder.mkdir(exist_ok=True)
    (folder / name).write_bytes(uf2gen.valid() if data is None else data)


def _app(sd, name, files, manifest=None):
    folder = sd / "apps" / name
    folder.mkdir(parents=True)
    for file, data in files.items():
        (folder / file).write_bytes(data)
    if manifest is not None:
        (folder / "app.json").write_text(json.dumps(manifest))


def _boot(sim_factory, sd):
    sim = sim_factory(sd)
    SimTarget(sim).command("ping", timeout=30.0)  # answered after the boot scan
    return sim


def _listing(sim):
    seq = sim.get_log_buffer(tail=1).get("next_seq", 0)  # it prints to the log
    SimTarget(sim).command("list", timeout=30.0)
    return "\n".join(e["text"] for e in sim.get_log_lines(seq))


def _launch(sim, name):
    sim.launch_app(name, hidden=False)
    return sim.wait_for_exit(timeout=30.0)


def _logs(sim):
    return "\n".join(e["text"] for e in sim.get_log_lines(0))


@pytest.mark.sd(fixtures=[])
def test_both_places_are_listed(sim_factory, test_sd_card):
    sd = test_sd_card
    _put(sd, "Rogue v1.3.UF2")
    _put(sd, "caf\u00e9.uf2")
    _put(sd, "._Rogue.uf2")
    _put(sd, "notes.txt", b"hello")
    (sd / "pico2-apps" / "folder.uf2").mkdir()
    (sd / "pico2-apps" / "more").mkdir()
    (sd / "pico2-apps" / "more" / "deep.uf2").write_bytes(uf2gen.valid())
    _app(sd, "boy", {"main.uf2": uf2gen.valid()},
         {"id": "com.test.boy", "name": "Boy Emulator", "version": "2.1"})
    _app(sd, "bare", {"main.uf2": uf2gen.valid()})
    listing = _listing(_boot(sim_factory, sd))
    for want in ("Rogue v1.3", "caf\u00e9", "Boy Emulator", "bare"):
        assert want in listing, listing
    for not_an_app in ("._Rogue", "notes", "folder", "deep", "more"):
        assert not_an_app not in listing, listing


@pytest.mark.sd(fixtures=[])
@pytest.mark.parametrize("name", ["Rogue v1.3", "uf2.rogue_v1.3", "caf\u00e9",
                                  "boy", "com.test.boy", "Boy Emulator"])
def test_a_good_guest_needs_hardware(sim_factory, test_sd_card, name):
    sd = test_sd_card
    _put(sd, "Rogue v1.3.uf2")
    _put(sd, "caf\u00e9.uf2")
    _app(sd, "boy", {"main.uf2": uf2gen.valid()},
         {"id": "com.test.boy", "name": "Boy Emulator"})
    sim = _boot(sim_factory, sd)
    outcome = _launch(sim, name)
    assert outcome["result"] == "load_failed", outcome
    assert NEEDS_HARDWARE in outcome["error"], outcome
    # Never returning is normal for a guest: no dirty-exit marker, ever.
    assert not (sd / "system" / "running.txt").exists()


@pytest.mark.sd(fixtures=[])
def test_elf_and_lua_win_over_uf2(sim_factory, test_sd_card):
    sd = test_sd_card
    lua = b'picocalc.sys.log("RAN:LUA")\n'
    _app(sd, "both", {"main.uf2": uf2gen.valid(), "main.lua": lua})
    _app(sd, "elf", {"main.uf2": uf2gen.valid(), "main.elf": b"not an ELF" * 10})
    sim = _boot(sim_factory, sd)
    assert _launch(sim, "both")["result"] == "returned"
    assert "RAN:LUA" in _logs(sim)
    outcome = _launch(sim, "elf")
    assert outcome["result"] == "load_failed"
    assert "ELF" in outcome["error"], outcome


GOOD = uf2gen.valid()
REFUSED = {
    "truncated": (GOOD[:-512], "This UF2 file is incomplete. Copy or download it again."),
    "partial_block": (GOOD[:-100], "This UF2 file is incomplete. Copy or download it again."),
    "empty": (b"", "This UF2 file is incomplete. Copy or download it again."),
    "not_a_uf2": (b"hello" * 1024, "This is not a UF2 file, or the file is damaged."),
    "bad_magic": (b"\0" * 1024, "This is not a UF2 file, or the file is damaged."),
    "saves_oddly": (uf2gen.uf2(uf2gen.image(code=uf2gen.FLASH_WRITER)),
                    "PicoDeck doesn't recognise how this program saves to flash."),
    "rp2040": (uf2gen.uf2(uf2gen.image(), family=uf2gen.FAMILY_RP2040),
               "This program is for the RP2040 (Pico 1), not the RP2350."),
    "riscv": (uf2gen.uf2(uf2gen.image(), family=uf2gen.FAMILY_RP2350_RISCV),
              "This program is built for RISC-V. PicoDeck runs only Arm programs."),
    "too_far": (uf2gen.uf2(uf2gen.image(), base=0x10400000),
                "This program does not fit in the 4 MB of flash PicoDeck gives it."),
    "ram": (uf2gen.uf2(uf2gen.image(), base=0x20000000),
            "This program runs only from RAM, which PicoDeck can't start."),
    "no_image_def": (uf2gen.uf2(uf2gen.image(image_def=False)),
                     "This file lacks the start-up information an RP2350 program needs."),
    "no_family": (uf2gen.uf2(uf2gen.image(), family=None),
                  "This UF2 file does not say which chip it is for."),
    "nonsecure": (uf2gen.uf2(uf2gen.image(), family=uf2gen.FAMILY_RP2350_ARM_NS),
                  "This program is built for Arm non-secure mode, which PicoDeck can't run."),
    "other_family": (uf2gen.uf2(uf2gen.image(), family=uf2gen.FAMILY_SAMD51),
                     "This UF2 file is not an RP2350 program."),
    "overlap": (uf2gen.overlap(),
                "This UF2 file is damaged: it holds two versions of the same data."),
    "partition": (uf2gen.uf2(uf2gen.image(partition=True)),
                  "This file sets up a flash partition table, which PicoDeck can't run."),
    "image_type": (uf2gen.uf2(uf2gen.image(image_type=uf2gen.TYPE_RISCV_EXE)),
                   "This file is not marked as a program for the RP2350's Arm cores."),
    "itself": (uf2gen.uf2(uf2gen.image(name="picodeck")),
               "This is PicoDeck itself. Update it from the App Store instead."),
}


@pytest.mark.sd(fixtures=[])
@pytest.mark.parametrize("case", sorted(REFUSED))
def test_refusals(sim_factory, test_sd_card, case):
    data, text = REFUSED[case]
    sd = test_sd_card
    _put(sd, f"{case}.uf2", data)
    sim = _boot(sim_factory, sd)
    outcome = _launch(sim, case)
    assert outcome["result"] == "load_failed", outcome
    assert "needs hardware" not in outcome["error"], outcome
    assert text in outcome["error"], outcome
    log = (sd / "system" / "error.log").read_text()
    assert case in log and text in log
    assert not (sd / "system" / "running.txt").exists()
    assert case in _listing(sim)  # the launcher goes on


@pytest.mark.sd(fixtures=[])
def test_a_sparse_image_still_loads(sim_factory, test_sd_card):
    """Pages far apart: the image is much larger than the file's data."""
    img = uf2gen.image()
    near = uf2gen.uf2(img + bytes(256))
    blocks = [bytearray(near[i:i + 512]) for i in range(0, len(near), 512)]
    blocks[-1][12:16] = (0x10300000).to_bytes(4, "little")
    _put(test_sd_card, "sparse.uf2", b"".join(blocks))
    outcome = _launch(_boot(sim_factory, test_sd_card), "sparse")
    assert NEEDS_HARDWARE in outcome["error"], outcome


@pytest.mark.sd(fixtures=[])
def test_a_program_that_saves(sim_factory, test_sd_card):
    """It is patched and given a start stub, and then only lacks a slot."""
    _put(test_sd_card, "saver.uf2", SAVES)
    outcome = _launch(_boot(sim_factory, test_sd_card), "saver")
    assert NEEDS_HARDWARE in outcome["error"], outcome


@pytest.mark.sd(fixtures=[])
def test_a_program_that_saves_with_a_gap(sim_factory, test_sd_card):
    """Two pages are missing in the middle, so the buffer made for the file
    holds the image exactly, without the page the stub needs."""
    blocks = [bytearray(SAVES[i:i + 512]) for i in range(0, len(SAVES), 512)]
    keep = [b for b in blocks if struct.unpack_from("<I", b, 28)[0] ==
            uf2gen.FAMILY_RP2350_ARM_S]
    # The SDK puts one block for an erratum in front, which is no part of it.
    assert len(blocks) - len(keep) == 1
    del keep[60:62]
    for n, b in enumerate(keep):
        b[20:28] = struct.pack("<II", n, len(keep))
    last = struct.unpack_from("<I", keep[-1], 12)[0] - uf2gen.FLASH_BASE
    data = bytes(blocks[0]) + b"".join(keep)
    assert last // 256 + 1 == len(data) // 512 + 1  # the pages in the buffer
    _put(test_sd_card, "gap.uf2", data)
    outcome = _launch(_boot(sim_factory, test_sd_card), "gap")
    assert NEEDS_HARDWARE in outcome["error"], outcome


ASK = ("Run New Game v1.2 (beta)?\n\nThis replaces BareMSX, and its saved files "
       "will be erased.\n\nIt's 100% #1: {a_b} \"quoted\" ~/x|y^z`")


@pytest.mark.sd(fixtures=[])
def test_the_dialog_can_be_read(sim_factory, test_sd_card):
    """dialog_text(), with which the hardware tests read PicoDeck's questions."""
    lua = "\n".join(["picocalc.display.clear(0)", "picocalc.display.flush()",
                     "picocalc.sys.log('ASKING')",
                     f"picocalc.ui.confirm({json.dumps(ASK)})"])
    stage_lua_app(test_sd_card, "asker", lua, id="com.test.asker")
    sim = _boot(sim_factory, test_sd_card)
    assert dialog_text(sim.screenshot()) is None  # the launcher
    sim.launch_app("asker")
    sim.wait_for_log("ASKING", timeout=10)
    deadline = time.monotonic() + 10
    while not (text := dialog_text(sim.screenshot())):
        assert time.monotonic() < deadline, "no dialog"
        time.sleep(0.1)
    assert text == " ".join(ASK.split())
    sim.keypress("esc")


@pytest.mark.sd(fixtures=[])
def test_a_file_removed_after_the_scan(sim_factory, test_sd_card):
    _put(test_sd_card, "gone.uf2")
    sim = _boot(sim_factory, test_sd_card)
    (test_sd_card / "pico2-apps" / "gone.uf2").unlink()
    outcome = _launch(sim, "gone")
    assert outcome["result"] == "load_failed"
    assert "could not be read" in outcome["error"], outcome


@pytest.mark.sd(fixtures=[])
def test_names_that_do_not_fit_or_clash(sim_factory, test_sd_card):
    sd = test_sd_card
    fits, too_long = "n" * 59, "x" * 60
    _put(sd, f"{fits}.uf2")
    _put(sd, f"{too_long}.uf2")
    _put(sd, "a b.uf2")
    _put(sd, "a_b.uf2", b"\0" * 512)
    sim = _boot(sim_factory, sd)
    listing = _listing(sim)
    assert fits in listing
    assert too_long not in listing
    assert re.search(r"too long, ignoring 'x{60}\.uf2'", _logs(sim)), _logs(sim)
    # One got the id uf2.a_b, the other a suffix: each starts its own file.
    assert NEEDS_HARDWARE in _launch(sim, "a b")["error"]
    assert "not a UF2 file" in _launch(sim, "a_b")["error"]
    errors = {("not a UF2" in _launch(sim, i)["error"]) for i in ("uf2.a_b", "uf2.a_b-2")}
    assert errors == {True, False}


@pytest.mark.sd(fixtures=[])
def test_apps_come_first_under_the_cap(request, simulator_binary,
                                       test_sd_card, tmp_path):
    sd = test_sd_card
    cap = launcher_app_cap()
    for i in range(cap - 2):  # and hello, which every card has
        stage_lua_app(sd, f"app{i:02d}", "", id=f"com.test.app{i:02d}", hidden=False)
    _put(sd, "one.uf2")
    _put(sd, "two.uf2")
    # Not sim_factory: its health check fails a test that drops apps.
    sim = new_simulator(request.config, simulator_binary, sd, tmp_path / "crash.log")
    try:
        SimTarget(sim).command("ping", timeout=30.0)
        listing, logs = _listing(sim), _logs(sim)
    finally:
        sim.stop()
    for i in range(cap - 2):
        assert f"app{i:02d}" in listing
    assert ("one" in listing) != ("two" in listing), listing
    assert re.search(rf"app cap \({cap}\) reached, ignoring '(one|two)\.uf2'", logs)


@pytest.mark.sd(fixtures=[])
def test_the_folder_name_starts_nothing(sim_factory, test_sd_card):
    """`launch <dir>` matches an app's folder; pico2-apps is no app's."""
    _put(test_sd_card, "one.uf2")
    sim = _boot(sim_factory, test_sd_card)
    assert _launch(sim, "pico2-apps")["found"] is False
