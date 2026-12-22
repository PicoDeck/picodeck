"""Guest firmware (UF2) on a real PicoCalc: install, handoff, return.

    pytest tests/e2e/test_uf2_guests_hw.py --target hw:<port> -sv      # -s: the times

Run the whole file, in order. The tests build on each other, so one that fails
makes those that need it skip; the first is the riskiest (the bootrom refuses
the guest, and PicoDeck has to carry on from there).

The guest is tests/e2e/guest/guest.c (committed as fixtures/uf2_guest/): it
tries to write under PicoDeck's flash protection and in its own slot, reports
over its own USB serial port, and resets itself. Everything is staged as one
file, /apps/.test/uf2_guest/main.uf2, so only one flash slot is used; a guest
that was installed there has to be installed again, and the test guest stays
in it (nothing removes an installed guest). A reset in the middle of an
install, the reset button and power need hands: they are not here.

test_the_checker_accepts_them and test_psram_verdict run without a device.
"""

from __future__ import annotations

import glob
import io
import json
import re
import secrets
import struct
import subprocess
import sys
import tempfile
import time
import types
from pathlib import Path

import pytest
from PIL import Image

import uf2gen
from hw_target import E2E_DIR, PROJECT_ROOT, HwTargetError, pixel


def hardware(test):
    return pytest.mark.hardware(pytest.mark.timeout(300)(test))


FIXTURES = E2E_DIR / "fixtures" / "uf2_guest"
NAME = "uf2_guest"
FILE = f"/apps/.test/{NAME}/main.uf2"
MANIFEST = {"id": "com.test.uf2_guest", "name": "UF2 Test Guest", "version": "1"}

ERR_START = 4             # guest_token.h, GUEST_ERR_START
NOT_PERMITTED = "fffffffc"  # the bootrom's BOOTROM_ERROR_NOT_PERMITTED, -4
UNPROTECTED = "00,02"
SR1_LOW_4MB = 0x34        # flash_protect.c
LOW_SECTOR = 0x3F0000     # guest.c
IN_SLOT = 0x3F0000

DIALOG_BORDER = (80, 100, 150)  # ui.c DLG_BORDER, at x = DLG_X


# ── The files ───────────────────────────────────────────────────────────────


def guest(build: str = "A") -> bytes:
    """The guest that resets; another build letter gives another program of
    the same size."""
    data = (FIXTURES / "guest.uf2").read_bytes()
    assert data.count(b"GUEST-BUILD=A") == 1
    return data.replace(b"GUEST-BUILD=A", b"GUEST-BUILD=" + build.encode())


# Resets the chip (psm.wdsel, then watchdog.ctrl's trigger), in case a bootrom
# ever does start this image: the test then fails on a missing error instead
# of on a hung device.
_RESET_CODE = struct.pack(
    "<12H",
    0xF248, 0x0008, 0xF2C4, 0x0001,   # movw/movt r0, #0x40018008
    0xF64F, 0x71F3, 0xF2C0, 0x11FF,   # movw/movt r1, #0x01fffff3
    0x6001,                           # str  r1, [r0]
    0xF04F, 0x4100,                   # mov.w r1, #0x80000000
    0xBF00) + struct.pack(
    "<6H",
    0xF248, 0x0000, 0xF2C4, 0x000D,   # movw/movt r0, #0x400d8000
    0x6001,                           # str  r1, [r0]
    0xE7FE)                           # b    .


def unbootable() -> bytes:
    """A UF2 that PicoDeck accepts and the bootrom will not start.

    Its IMAGE_DEF holds a HASH_VALUE item and no HASH_DEF. A hash value makes
    the bootrom check the hash; with no hash type to check it by, it marks the
    image unverified before it reads or runs any of it, and rom_chain_image()
    returns BOOTROM_ERROR_NOT_PERMITTED (pico-bootrom-rp2350, A2 to A4:
    s_varm_crit_ram_trash_verify_block, "Block needs hashing, but no hash
    type"; s_varm_crit_ram_trash_verify_and_launch_image, "can't launch
    unverified image").

    Its last 16 bytes, which nothing reads or runs, differ every time: the
    same image again would start without the question. They are lower-case hex
    digits, since those can form no block marker, no flash-writer lookup and
    no load into r0, whatever the draw."""
    img = bytearray(uf2gen.image(code=_RESET_CODE))
    img[-16:] = secrets.token_hex(8).encode()
    block = struct.pack("<7I", 0xFFFFDED3, 0x10210142,
                        0x0000024B, 0,   # HASH_VALUE, 2 words: this and one of hash
                        0x000003FF, 0,   # LAST after 3 words; the only block
                        0xAB123579)
    img[0x138:0x138 + len(block)] = block
    return uf2gen.uf2(bytes(img))


def test_the_checker_accepts_them(tmp_path):
    """PicoDeck's own check, on the host: a refusal here would mean that none
    of the tests below reaches the flash chip or the bootrom."""
    files = {"a.uf2": guest("A"), "b.uf2": guest("B"),
             "hold.uf2": (FIXTURES / "guest_hold.uf2").read_bytes(),
             "unbootable.uf2": unbootable(), "unbootable2.uf2": unbootable()}
    assert files["unbootable.uf2"] != files["unbootable2.uf2"]
    assert len(files["a.uf2"]) == len(files["b.uf2"])
    for name, data in files.items():
        (tmp_path / name).write_bytes(data)
    out = subprocess.run([sys.executable, PROJECT_ROOT / "tools" / "uf2_check.py",
                          tmp_path], capture_output=True, text=True, check=True).stdout
    lines = out.splitlines()
    assert len(lines) == len(files), out
    assert all(" ACCEPT " in ln for ln in lines), out


# ── The device ──────────────────────────────────────────────────────────────

S = types.SimpleNamespace(done=set())  # what the tests hand on


def needs(*steps):
    missing = [s for s in steps if s not in S.done]
    if missing:
        pytest.skip(f"needs the earlier test(s) to pass first: {missing}; "
                    "run the whole file")


@pytest.fixture(scope="module", autouse=True)
def _tidy(request):
    yield
    t = getattr(request.config, "_picodeck_hw", None)
    if t is None:
        return
    # A failed test can leave the guest running: it resets itself in 20 s.
    if not t.wait_back(40.0):
        print(f"PicoDeck is not back: /apps/.test/{NAME} and /data/{HEALTH_ID} "
              "are still on the card")
        return
    for path in (f"/apps/.test/{NAME}", f"/data/{HEALTH_ID}"):
        try:
            t.delete_file(path)
        except (HwTargetError, OSError) as e:
            print(f"could not remove {path}: {e}")


def guest_info(target) -> dict:
    """The `guest` dev command; retried, since a line can be dropped."""
    for _ in range(4):
        text = "\n".join(target.command("guest", timeout=4.0))
        m = re.search(r"Guest: jedec=(\w+) supported=(\d) boot_sr=(\w\w),\S+ "
                      r"now_sr=(\S+) err=(\d+) detail=0x(\w+)", text)
        slots = {int(n): rest for n, rest in
                 re.findall(r"slot (\d): (valid=.*)", text)}
        if m and set(slots) == {0, 1}:
            break
    else:
        raise HwTargetError(f"no complete `guest` reply: {text}")
    parsed = []
    for i in (0, 1):
        s = re.match(r"valid=1 seq=(\d+) len=(\d+) path=(.*)", slots[i])
        parsed.append(s and {"slot": i, "seq": int(s[1]), "len": int(s[2]),
                             "path": s[3].strip()})
    return {"jedec": m[1], "supported": m[2] == "1", "boot_sr1": int(m[3], 16),
            "now_sr": m[4], "err": int(m[5]), "detail": m[6], "slots": parsed}


def our_slot(info: dict) -> dict:
    found = [s for s in info["slots"] if s and s["path"] == FILE]
    assert len(found) == 1, info
    return found[0]


def error_log(target) -> bytes:
    try:
        return target.read_file("/system/error.log")
    except FileNotFoundError:
        return b""


def read_some(ser) -> bytes:
    """What has arrived, or one byte within the timeout: a longer read()
    drops what it has collected when the device disconnects."""
    return ser.read(ser.in_waiting or 1)


def launch(target) -> float:
    """The dev `launch`, over a connection of its own. Returns when it was
    sent. An installed guest can take the port away before the reply is read,
    so a disconnect counts as launched too: it proves nothing about what
    started, and the caller has to see the guest or the question itself."""
    target.ensure_launcher()
    target._stop_monitor()
    ser = target.pm.open_serial(target.port, timeout=0.2)
    try:
        sent = time.monotonic()
        ser.write(f"launch .test/{NAME}\n".encode())
        ser.flush()
        seen = b""
        while time.monotonic() < sent + 10:
            try:
                seen += read_some(ser)
            except OSError:  # SerialException is one
                return sent
            if b"Launching app from /apps/.test:" in seen:
                return sent
            assert b"[DEV] Error:" not in seen, seen
        raise HwTargetError(f"no reply to launch: {seen!r}")
    finally:
        try:
            ser.close()
        except OSError:
            pass


def dialog_open(png: bytes) -> bool:
    got = pixel(png, 20, 160)
    return all(abs(a - b) <= 8 for a, b in zip(got, DIALOG_BORDER))


def wait_for_dialog(target, timeout: float = 60.0) -> float:
    """The install question is on the screen. Dev commands wait while the file
    is read, so a screenshot can time out first."""
    deadline = time.monotonic() + timeout
    last = None
    while time.monotonic() < deadline:
        try:
            if dialog_open(target.screenshot()):
                shown = time.monotonic()
                time.sleep(0.5)  # it ignores keys for a moment
                return shown
        except (HwTargetError, OSError) as e:
            last = e
        time.sleep(0.2)
    raise TimeoutError(f"no install question within {timeout:g} s (last: {last})")


def answer(target, key: str) -> float:
    target.keypress(key)
    return time.monotonic()


def guest_port(target) -> str | None:
    """The guest's port: the same board's serial number, another product."""
    m = re.search(r"_([0-9A-Fa-f]{16})-if", target.port)
    found = glob.glob("/dev/serial/by-id/usb-Raspberry_Pi_UF2_Test_Guest_"
                      f"{m[1] if m else '*'}-if00")
    return found[0] if len(found) == 1 else None


def read_guest(target, timeout: float = 60.0) -> tuple[dict, float]:
    """Wait for the guest, read one whole report from it; (report, when its
    port appeared)."""
    import serial
    deadline = time.monotonic() + timeout
    while not (port := guest_port(target)):
        if time.monotonic() >= deadline:
            raise TimeoutError(
                f"no UF2 Test Guest on USB within {timeout:g} s; PicoDeck's port is "
                + ("there" if target._port_present() else "gone"))
        time.sleep(0.02)
    appeared = time.monotonic()
    while time.monotonic() < appeared + 15:
        text = ""  # no report pieced together from two connections
        try:
            with serial.Serial(port, 115200, timeout=0.5) as ser:
                while time.monotonic() < appeared + 15:
                    text += read_some(ser).decode(errors="replace")
                    m = re.search(r"GUEST start.*?GUEST end", text, re.S)
                    if m:
                        print("\n" + m[0].replace("\r", ""))
                        return parse_report(m[0]), appeared
        except (OSError, serial.SerialException):
            time.sleep(0.1)  # udev has not set its permissions yet
    raise TimeoutError(f"the guest's port gave no whole report: {text!r}")


def parse_report(text: str) -> dict:
    r = {"build": re.search(r"build=(\w)", text)[1],
         "base": int(re.search(r"atrans base=0x(\w+)", text)[1], 16),
         "refused": re.search(r"refused n=(\d) of 3", text)[1]}
    m = re.search(r"flash jedec=(\w+) sr=(\w\w),(\w\w)", text)
    r["jedec"], r["sr1"] = m[1], int(m[2], 16)
    for name in ("low", "slot"):
        m = re.search(
            rf"GUEST {name} off=0x(\w+) blank=(\d) before=(\w+) after=(\w+) "
            r"program refused=(\d) ran=(\d) changed=(\d) sr1=\w+ "
            r"erase refused=(\d) ran=(\d) changed=(\d)", text)
        r[name] = {"off": int(m[1], 16), "blank": int(m[2]),
                   "before": int(m[3], 16), "after": int(m[4], 16),
                   "program": tuple(map(int, m.group(5, 6, 7))),  # refused, ran,
                   "erase": tuple(map(int, m.group(8, 9, 10)))}   # changed
    return r


def wait_for_picodeck(target):
    assert target.wait_back(), (
        f"PicoDeck did not answer within {target.boot_timeout:g} s. Look at the "
        "screen, then press reset; if that does not help, unplug USB and turn "
        "the PicoCalc off and on.")


HEALTH_ID = "com.test.uf2_health"
HEALTH_APP = """
local T = picocalc.sys.loadlib("picotest")
T.case("sd_and_heap", function()
    local s = string.rep("PicoDeck", 32768)
    local f = picocalc.fs.open(picocalc.fs.appPath("big.txt"), "w")
    picocalc.fs.write(f, s)
    picocalc.fs.close(f)
    T.ok(picocalc.fs.readFile(picocalc.fs.appPath("big.txt")) == s, "read back")
end)
T.done()
"""


PSRAM_KNOWN_MAX = 32


def psram_verdict(text: str) -> tuple[bool, int]:
    """(acceptable, bad bytes) from the `psram` command's output.

    In QPI mode some units misread a few bytes at the end of a 1 KB page, with
    one extra bit set; firmware from before guests does it too, and it comes
    and goes between sweeps. So exactly that, in small numbers, is no damage
    by a guest. The device prints only the first few mismatches, hence the
    limit on the total as well."""
    if "[PSRAM] integrity OK" in text:
        return True, 0
    total = re.search(r"integrity FAIL: (\d+) bad bytes", text)
    bad = int(total[1]) if total else 0
    seen = [[int(v, 16) for v in m] for m in
            re.findall(r"mismatch @(\w+) exp (\w\w) got (\w\w)\b", text)]
    known = all(addr & 0x3FF in (0x3FD, 0x3FE) and got != exp
                and got in (exp | 0x40, exp | 0x04) for addr, exp, got in seen)
    ok = (re.search(r"\[PSRAM\] mode=qpi\b", text, re.I) is not None
          and 0 < bad <= PSRAM_KNOWN_MAX
          and 0 < len(seen) == text.count("mismatch")  # none unreadable
          and known)
    return ok, bad


def psram_text(*mismatches: str, total: int | None = None, mode: str = "qpi") -> str:
    lines = [f"[PSRAM] mode={mode}", "[PSRAM] spi_clock=33333 kHz"]
    lines += [f"[PSRAM]   mismatch @{m}" for m in mismatches]
    n = len(mismatches) if total is None else total
    lines.append(f"[PSRAM] integrity FAIL: {n} bad bytes, first at 0583FE" if n
                 else "[PSRAM] integrity OK")
    return "\n".join(lines)


KNOWN = ("0583FE exp A3 got E3", "1323FD exp 58 got 5C")


@pytest.mark.parametrize("text, expected", [
    (psram_text(), (True, 0)),
    (psram_text(*KNOWN), (True, 2)),
    (psram_text(*KNOWN, total=32), (True, 32)),
    (psram_text(*KNOWN, total=33), (False, 33)),
    (psram_text(*KNOWN, "0583FC exp A3 got E3"), (False, 3)),   # address
    (psram_text(*KNOWN, "0583FE exp A3 got AB"), (False, 3)),   # another bit
    (psram_text(*KNOWN, "0583FE exp A3 got E7"), (False, 3)),   # two bits
    (psram_text(*KNOWN, "0583FE exp E3 got A3"), (False, 3)),   # bit cleared
    (psram_text(*KNOWN, "0583FE exp A3 g"), (False, 3)),        # cut short
    (psram_text(total=5), (False, 5)),                          # none printed
    (psram_text(*KNOWN, mode="serial"), (False, 2)),
    ("[PSRAM] mode=none", (False, 0)),
    ("", (False, 0)),
], ids=["ok", "known", "most", "too_many", "address", "bit", "two_bits", "cleared",
        "cut", "no_lines", "serial", "none", "no_output"])
def test_psram_verdict(text, expected):
    assert psram_verdict(text) == expected


def assert_healthy(target, crashlog: str):
    """SD card, both PSRAMs, an app, no crash, and the protection lifted."""
    st = target.status()
    assert (st["app"], st["sd"]) == ("launcher", "mounted"), st
    info = guest_info(target)
    assert info["now_sr"] == UNPROTECTED, info
    assert target.crash_evidence()["crashlog"] == crashlog, "a crash was logged"
    # Its last line comes after a second or two of silence.
    text = "\n".join(target.pm.do_command_hardware("psram", target.port, 20.0, idle=6.0))
    ok, bad = psram_verdict(text)
    assert ok, f"mainboard PSRAM: {text or 'no reply'}"
    if bad:
        print(f"NOTE: mainboard PSRAM: {bad} byte(s) misread at a page's end, "
              "the known fault that is not the guest's")
    if not getattr(S, "health_pushed", False):
        target.stage_lua_app("uf2_health", HEALTH_APP, id=HEALTH_ID)
        S.health_pushed = True
    run = target.run_lua_app("uf2_health", timeout=30)
    run.assert_clean_exit()
    assert run.cases["sd_and_heap"]["status"] == "PASS", run.describe()


def error_screen(png: bytes) -> bool:
    """The red title of the launcher's guest error."""
    title = Image.open(io.BytesIO(png)).convert("RGB").crop((8, 8, 60, 16))
    return any(r > 200 and g < 60 and b < 60
               for _, (r, g, b) in title.getcolors(maxcolors=1 << 16))


@hardware
def test_1_a_guest_the_bootrom_refuses(target):
    """rom_chain_image() returns: PicoDeck boots on, unprotected, shows the
    error and logs it."""
    before = guest_info(target)
    assert before["supported"], f"not a flash chip that runs guests: {before}"
    assert before["now_sr"] == UNPROTECTED, before
    S.crashlog = target.crash_evidence()["crashlog"]
    log = error_log(target)
    with tempfile.TemporaryDirectory() as tmp:
        (Path(tmp) / "app.json").write_text(json.dumps(MANIFEST))
        (Path(tmp) / "main.uf2").write_bytes(unbootable())
        target.push_app(tmp, NAME)

    launch(target)
    wait_for_dialog(target)
    answer(target, "enter")
    assert target.wait_gone(30.0), "it did not reboot after the install"
    wait_for_picodeck(target)

    # The error is on the screen for 3 s, and the console answers meanwhile.
    try:
        shown = error_screen(target.screenshot())
    except HwTargetError as e:
        shown = f"no screenshot: {e}"
    print(f"\nerror screen seen: {shown}")
    info = guest_info(target)
    assert (info["err"], info["detail"]) == (ERR_START, NOT_PERMITTED), info
    assert info["now_sr"] == UNPROTECTED, info
    our_slot(info)
    now = error_log(target)
    new = (now[len(log):] if now.startswith(log) else now).decode(errors="replace")
    assert "GUEST FAILED" in new and "boot ROM refused it" in new, new
    for s in before["slots"]:
        if s and s["path"] != FILE and s not in info["slots"]:
            print(f"NOTE: slot {s['slot']} held {s['path']}: install it again")
    assert_healthy(target, S.crashlog)
    S.done.add("refused")
    assert shown is True, (
        "everything else passed, but the error screen was not caught: look for "
        f"it by eye ({shown})")


@hardware
def test_2_install_run_and_return(target, record_property):
    needs("refused")
    target.write_file(FILE, guest("A"))
    sent = launch(target)
    asked = wait_for_dialog(target)
    yes = answer(target, "enter")
    S.report, up = read_guest(target)
    S.times = {"read, check, ask": asked - sent, "write, start": up - yes}
    for k, v in S.times.items():
        print(f"{k}: {v:.2f} s")
        record_property(k, round(v, 2))
    wait_for_picodeck(target)

    info = guest_info(target)
    assert info["err"] == 0, info
    slot = our_slot(info)
    r = S.report
    assert r["build"] == "A", r
    assert r["base"] == 0x400000 * (1 + slot["slot"]), (r, slot)
    assert r["jedec"] == info["jedec"], (r, info)
    assert r["sr1"] & 0x7C == SR1_LOW_4MB, "the guest ran without the protection"
    # It survived the guest's watchdog reset, and PicoDeck lifted it.
    assert info["boot_sr1"] & 0x7C == SR1_LOW_4MB, info
    assert_healthy(target, S.crashlog)
    S.slot = slot
    S.done.add("installed")


@hardware
def test_3_the_protection_held(target):
    """The same commands: refused by the chip below 4 MB, obeyed in the slot."""
    needs("installed")
    low, slot = S.report["low"], S.report["slot"]
    assert slot["off"] == S.report["base"] + IN_SLOT, slot
    assert slot["program"] == slot["erase"] == (0, 1, 1), (
        f"the guest's write code does not work, so this proves nothing: {slot}")
    assert low["off"] == LOW_SECTOR, low
    assert low["blank"], f"0x{LOW_SECTOR:x} is in use: nothing was tried"
    # (tried, the chip never went busy, nothing changed)
    assert low["program"] == low["erase"] == (0, 0, 0), low
    assert low["after"] == 0xFFFFFFFF, low
    assert S.report["refused"] == "3", "the guest would write other sectors too"


@hardware
def test_4_start_again_without_installing(target, record_property):
    """No question and no flash write. Files that came over serial all carry
    the same date, so PicoDeck still reads and checks this one: the times are
    recorded, not compared by an assert. One copied to the card by a computer
    starts at once (a check by hand)."""
    needs("installed")
    sent = launch(target)
    # Nobody answers a question here: if it asked, no guest would appear.
    try:
        r, up = read_guest(target)
    except TimeoutError:
        if target._port_present() and dialog_open(target.screenshot()):
            answer(target, "esc")
            target._start_monitor()
            pytest.fail("it asked to install a program that is installed")
        raise
    print(f"start again: {up - sent:.2f} s; the install took "
          f"{sum(S.times.values()):.2f} s without the answer")
    record_property("start again", round(up - sent, 2))
    wait_for_picodeck(target)
    info = guest_info(target)
    assert info["err"] == 0, info
    assert our_slot(info) == S.slot, "the record changed"
    assert r["build"] == "A", r
    # The guest counts its runs in its slot.
    assert r["slot"]["before"] == S.report["slot"]["after"], r
    assert r["slot"]["after"] == r["slot"]["before"] + 1, r
    assert_healthy(target, S.crashlog)


@hardware
def test_5_decline(target):
    """Esc at the question for a changed file: nothing happens."""
    needs("installed")
    before, log = guest_info(target), error_log(target)
    uptime = target.status()["uptime_ms"]
    target.write_file(FILE, guest("B"))
    launch(target)
    wait_for_dialog(target)
    answer(target, "esc")
    target._start_monitor()
    # Only look: ensure_launcher() would send `exit`, which the question takes
    # for a No, and so close it in place of the Esc.
    deadline = time.monotonic() + 3
    while (st := target.status())["app"] != "launcher":
        assert time.monotonic() < deadline, f"Esc did not close the question: {st}"
        time.sleep(0.2)
    assert st["uptime_ms"] > uptime, "it rebooted"
    assert guest_info(target) == before
    assert error_log(target) == log, "declining is not an error"


@hardware
def test_6_a_changed_file_is_installed_again(target):
    """The same path, size and date with other content."""
    needs("installed")
    old = our_slot(guest_info(target))
    target.write_file(FILE, guest("B"))
    launch(target)
    wait_for_dialog(target)
    answer(target, "enter")
    r, _ = read_guest(target)
    wait_for_picodeck(target)
    info = guest_info(target)
    new = our_slot(info)
    assert r["build"] == "B", "the old copy ran"
    assert info["err"] == 0, info
    assert new == {**old, "seq": old["seq"] + 1}, (old, new)
    assert_healthy(target, S.crashlog)
