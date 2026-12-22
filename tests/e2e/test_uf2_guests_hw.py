"""Guest firmware (UF2) on a real PicoCalc: install, handoff, return.

    pytest tests/e2e/test_uf2_guests_hw.py --target hw:<port> -sv      # -s: the times

Run the whole file, in order. The tests build on each other, so one that fails
makes those that need it skip; the first is the riskiest (the bootrom refuses
the guest, and PicoDeck has to carry on from there).

The guest of tests 1 to 6 is tests/e2e/guest/guest.c (committed as
fixtures/uf2_guest/): it tries to write under PicoDeck's flash protection and in
its own slot, reports over its own USB serial port, and resets itself. It is
staged as one file, /apps/.test/uf2_guest/main.uf2, so it uses only one flash
slot. Tests 7 to 11 are about programs that save to flash (guest_save.c) and
need both slots. Whatever was in the slots has to be copied again, and the test
guests stay in them (nothing removes an installed guest); a program of yours
that saves is never replaced, since that would erase its files: the tests that
would are skipped, or stop. A reset in the middle of an install, the reset
button and power need hands: they are not here.

The tests without the `hardware` mark run on the host alone.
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
from dialog_text import dialog_text
from hw_target import E2E_DIR, PROJECT_ROOT, HwTargetError, pixel


def hardware(test):
    return pytest.mark.hardware(pytest.mark.timeout(300)(test))


FIXTURES = E2E_DIR / "fixtures" / "uf2_guest"
NAME = "uf2_guest"
FILE = f"/apps/.test/{NAME}/main.uf2"
MANIFEST = {"id": "com.test.uf2_guest", "name": "UF2 Test Guest", "version": "1"}
# Two programs that save: the same guest, in two folders.
SAVE_A, SAVE_B = "uf2_save_a", "uf2_save_b"
OURS = (NAME, SAVE_A, SAVE_B)


def file_of(name: str) -> str:
    return f"/apps/.test/{name}/main.uf2"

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


NONCE = f"{secrets.randbelow(10**8):08d}"  # digits: they form no code


def saver(build: str = "A") -> bytes:
    """guest_save, unlike any that an earlier session left in a slot."""
    data = (FIXTURES / "guest_save.uf2").read_bytes()
    old = b"GUEST-BUILD=A NONCE=00000000"
    assert data.count(old) == 1
    return data.replace(old, f"GUEST-BUILD={build} NONCE={NONCE}".encode())


def image_len(data: bytes) -> int:
    """Where the program in a UF2 file ends."""
    blocks = [struct.unpack_from("<8I", data, i) for i in range(0, len(data), 512)]
    return max(b[3] + b[4] for b in blocks
               if b[7] == uf2gen.FAMILY_RP2350_ARM_S) - uf2gen.FLASH_BASE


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
             "unbootable.uf2": unbootable(), "unbootable2.uf2": unbootable(),
             "save_a.uf2": saver("A"), "save_b.uf2": saver("B")}
    assert files["unbootable.uf2"] != files["unbootable2.uf2"]
    assert len(files["a.uf2"]) == len(files["b.uf2"])
    for name, data in files.items():
        (tmp_path / name).write_bytes(data)
    out = subprocess.run([sys.executable, PROJECT_ROOT / "tools" / "uf2_check.py",
                          tmp_path], capture_output=True, text=True, check=True).stdout
    lines = out.splitlines()
    assert len(lines) == len(files), out
    for ln in lines:
        want = " PATCH " if ln.startswith("save_") else " ACCEPT "
        assert want in ln, out
    assert len(files["save_a.uf2"]) == len(files["save_b.uf2"])
    stub = int(re.search(r"stub at 0x(\w+)", out)[1], 16)
    assert stub == image_len(files["save_a.uf2"])  # so a page is added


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
        print(f"PicoDeck is not back: /apps/.test and /data/{HEALTH_ID} "
              "are still on the card")
        return
    for path in (*(f"/apps/.test/{n}" for n in OURS), f"/data/{HEALTH_ID}"):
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
        s = re.match(r"valid=1 seq=(\d+) len=(\d+) saves=([01]) patch=(\d+) path=(.*)", slots[i])
        assert s or slots[i].startswith("valid=0"), text
        parsed.append(s and {"slot": i, "seq": int(s[1]), "len": int(s[2]),
                             "saves": s[3] == "1", "patch": int(s[4]),
                             "path": s[5].strip()})
    return {"jedec": m[1], "supported": m[2] == "1", "boot_sr1": int(m[3], 16),
            "now_sr": m[4], "err": int(m[5]), "detail": m[6], "slots": parsed}


def our_slot(info: dict, name: str = NAME) -> dict:
    found = [s for s in info["slots"] if s and s["path"] == file_of(name)]
    assert len(found) == 1, info
    return found[0]


def chosen(slots: list, name: str) -> int:
    """The slot PicoDeck must pick (guest_slot.h, guest_slot_choose())."""
    def rank(i):
        s = slots[i]
        if s and s["path"] == file_of(name):
            return 0, 0
        return (1, i) if s is None else (3 if s["saves"] else 2, s["seq"])
    return min((0, 1), key=rank)


def foreign_saver(slot: dict | None) -> bool:
    """A program of the user's, whose saved files are in the slot."""
    return bool(slot and slot["saves"]
                and slot["path"] not in map(file_of, OURS))


def _slot(name, seq, saves):
    return {"slot": 0, "seq": seq, "len": 1, "saves": saves, "path": file_of(name)}


@pytest.mark.parametrize("slots, expected", [
    ([None, None], 0),
    ([_slot("x", 1, True), None], 1),
    ([_slot("x", 1, True), _slot(SAVE_A, 2, True)], 1),
    ([_slot("x", 1, True), _slot("y", 2, False)], 1),
    ([_slot("x", 2, False), _slot("y", 1, False)], 1),
    ([_slot("x", 1, True), _slot("y", 2, True)], 0),
])
def test_chosen(slots, expected):
    assert chosen(slots, SAVE_A) == expected


def error_log(target) -> bytes:
    try:
        return target.read_file("/system/error.log")
    except FileNotFoundError:
        return b""


def read_some(ser) -> bytes:
    """What has arrived, or one byte within the timeout: a longer read()
    drops what it has collected when the device disconnects."""
    return ser.read(ser.in_waiting or 1)


def push(target, name: str, uf2: bytes):
    with tempfile.TemporaryDirectory() as tmp:
        (Path(tmp) / "app.json").write_text(json.dumps(
            {**MANIFEST, "id": f"com.test.{name}"}))
        (Path(tmp) / "main.uf2").write_bytes(uf2)
        target.push_app(tmp, name)


def launch(target, name: str = NAME) -> float:
    """The dev `launch`, over a connection of its own. Returns when it was
    sent. An installed guest can take the port away before the reply is read,
    so a disconnect counts as launched too: it proves nothing about what
    started, and the caller has to see the guest or the question itself."""
    target.ensure_launcher()
    target._stop_monitor()
    ser = target.pm.open_serial(target.port, timeout=0.2)
    try:
        sent = time.monotonic()
        ser.write(f"launch .test/{name}\n".encode())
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


def question(target, check, timeout: float = 60.0) -> tuple[str, float]:
    """Waits for it and calls check(text); (its text as the screen shows it,
    when it appeared). If anything fails the answer is Esc, so that it is not
    left open for the next key."""
    shown = wait_for_dialog(target, timeout)
    try:
        text = dialog_text(target.screenshot())
        print(f"\nasked: {text}")
        check(text)
    except BaseException:
        answer(target, "esc")
        raise
    return text, shown


KEEPS = "The program keeps its saved files in flash memory, not on the SD card."
ERASES_OWN = "This erases its saved files."


def replaces(name: str) -> str:
    return f"This replaces {name}, and its saved files will be erased."


def check_harmless(text: str | None):
    """A yes erases no saved files but those of these tests' own programs:
    the one started, which is always ours, or another that it names."""
    assert text and text.startswith("Run ") and "(or press reset)" in text, (
        f"the question could not be read: {text!r}")
    rest = text
    for known in (ERASES_OWN, *map(replaces, OURS)):
        rest = rest.replace(known, "")
    assert "\ufffd" not in rest and not re.search("eras|replac", rest, re.I), (
        f"a yes might erase files that are not a test's: {text}")


def say_yes(target, check=check_harmless) -> tuple[float, float]:
    """The only way to answer yes; (when it was asked, when answered)."""
    def both(text):
        check_harmless(text)
        check(text)
    _, shown = question(target, both)
    return shown, answer(target, "enter")


ASKED = ("Run UF2 Test Guest? PicoDeck will copy it into flash memory first. {}"
         "It runs outside PicoDeck. To come back: turn it off and on (or press reset).")


@pytest.mark.parametrize("text, harmless", [
    (ASKED.format(""), True),
    (ASKED.format(KEEPS + " "), True),
    (ASKED.format(ERASES_OWN + " "), True),
    (ASKED.format(replaces(SAVE_A) + " "), True),
    (ASKED.format(replaces("BareMSX") + " "), False),
    (ASKED.format(replaces(SAVE_A + "2") + " "), False),
    (ASKED.format(replaces(SAVE_A) + " " + replaces("pshell") + " "), False),
    (ASKED.format("Its saved files will be er\ufffdsed. "), False),
    (ASKED.format("")[:60], False),
    ("", False),
    (None, False),
])
def test_yes_only_to_a_harmless_question(monkeypatch, text, harmless):
    keys = []
    target = type("T", (), {"screenshot": lambda s: b"",
                            "keypress": lambda s, k: keys.append(k)})()
    here = globals()
    monkeypatch.setitem(here, "wait_for_dialog", lambda *a: 0.0)
    monkeypatch.setitem(here, "dialog_text", lambda png: text)
    if harmless:
        say_yes(target)
        assert keys == ["enter"]
    else:
        with pytest.raises(AssertionError):
            say_yes(target)
        assert keys == ["esc"]


def test_a_failed_check_closes_the_question(monkeypatch):
    keys = []
    target = type("T", (), {"screenshot": lambda s: b"",
                            "keypress": lambda s, k: keys.append(k)})()
    monkeypatch.setitem(globals(), "wait_for_dialog", lambda *a: 0.0)
    monkeypatch.setitem(globals(), "dialog_text", lambda png: ASKED.format(""))
    with pytest.raises(AssertionError):
        say_yes(target, lambda text: check_question(text, None, SAVE_A))
    assert keys == ["esc"]


def guest_port(target) -> str | None:
    """The guest's port: the same board's serial number, another product."""
    m = re.search(r"_([0-9A-Fa-f]{16})-if", target.port)
    found = glob.glob("/dev/serial/by-id/usb-Raspberry_Pi_UF2_Test_Guest_"
                      f"{m[1] if m else '*'}-if00")
    return found[0] if len(found) == 1 else None


def read_guest(target, timeout: float = 60.0, parse=None) -> tuple[dict, float]:
    """Wait for the guest, read one whole report from it; (report, when its
    port appeared)."""
    parse = parse or parse_report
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
                        return parse(m[0]), appeared
        except (OSError, serial.SerialException):
            time.sleep(0.1)  # udev has not set its permissions yet
    raise TimeoutError(f"the guest's port gave no whole report: {text!r}")


def parse_entry(text: str) -> tuple[int, ...]:
    """PRIMASK, the enabled interrupts (2 words) and the pending ones (2, then
    SysTick and PendSV), as the guest was entered."""
    m = re.search(r"entry primask=(\d) enabled=(\w{8}),(\w{8}) "
                  r"pending=(\w{8}),(\w{8}),(\w{8})", text)
    return tuple(int(v, 16) for v in m.groups())


# As the boot ROM enters a program after a reset: interrupts on, none enabled
# and none pending but SIO_IRQ_FIFO (25): Core 1 sends a 0 when it starts
# waiting in the ROM.
# A guest built with an SDK before 2.2.0 never turns them on itself, and with
# them off has no USB and hangs (MicroPython did, at its first save).
CLEAN_ENTRY = (0, 0, 0, 1 << 25, 0, 0)


def parse_report(text: str) -> dict:
    r = {"build": re.search(r"build=(\w)", text)[1],
         "entry": parse_entry(text),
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


def parse_save_report(text: str) -> dict:
    r = {"build": re.search(r"build=(\w)", text)[1],
         "nonce": re.search(r"nonce=(\d{8})", text)[1],
         "entry": parse_entry(text),
         "base": int(re.search(r"atrans base=0x(\w+)", text)[1], 16),
         "xip": tuple(map(int, re.search(r"bootram mode=(\d+) clkdiv=(\d+)",
                                         text).groups())),
         "ratio": int(re.search(r"speed .* ratio=(\d+)", text)[1])}
    for when in ("before", "after"):
        m = re.search(rf"storage {when}=(\w+) count=(\d+)", text)
        r[when] = (m[1], int(m[2]))
    for call in ("beyond", "wrap"):
        r[call] = re.search(rf"GUEST {call} erase=(\w+) program=(\w+)", text).groups()
    for part in ("low", "other", "records", "first"):
        r[part] = re.search(rf" {part}=(\w{{8}}),(\w{{8}})", text).groups()
    return r


SAVE_REPORT = """GUEST start build=B hold=0 nonce=01234567
GUEST entry primask=1 enabled=0000000c,00000001 pending=00000008,00000000,10000000
GUEST atrans base=0x800000 size=0x400000
GUEST bootram mode=3 clkdiv=3
GUEST storage before=blank count=0
GUEST storage after=kept count=1
GUEST speed before_us=3522 after_us=3521 ratio=99
GUEST beyond erase=stopped program=stopped
GUEST wrap erase=skipped program=ran
GUEST outside low=00000001,00000001 other=00000002,00000002 records=00000003,00000004
GUEST own first=00000005,00000005
GUEST end"""


def test_parse_save_report():
    assert parse_save_report(SAVE_REPORT) == {
        "build": "B", "nonce": "01234567", "entry": (1, 0xc, 1, 8, 0, 1 << 28),
        "base": 0x800000, "xip": (3, 3),
        "ratio": 99, "before": ("blank", 0), "after": ("kept", 1),
        "beyond": ("stopped", "stopped"), "wrap": ("skipped", "ran"),
        "low": ("00000001",) * 2, "other": ("00000002",) * 2,
        "records": ("00000003", "00000004"), "first": ("00000005",) * 2}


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
    if foreign_saver(before["slots"][chosen(before["slots"], NAME)]):
        pytest.fail("both slots hold programs that save, and the next copy would "
                    f"erase the files of one that is not a test's: {before['slots']}")
    push(target, NAME, unbootable())

    launch(target)
    say_yes(target)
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
    asked, yes = say_yes(target)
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
    assert r["entry"] == CLEAN_ENTRY, r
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


def start_installed(target, name: str = NAME, parse=None) -> tuple[dict, float, float]:
    """Nobody answers a question here: if it asked, no guest would appear."""
    sent = launch(target, name)
    try:
        r, up = read_guest(target, parse=parse)
    except TimeoutError:
        if target._port_present() and dialog_open(target.screenshot()):
            answer(target, "esc")
            target._start_monitor()
            pytest.fail("it asked to install a program that is installed")
        raise
    return r, up, sent


@hardware
def test_4_start_again_without_installing(target, record_property):
    """No question and no flash write. Files that came over serial all carry
    the same date, so PicoDeck still reads and checks this one: the times are
    recorded, not compared by an assert. One copied to the card by a computer
    starts at once (a check by hand)."""
    needs("installed")
    r, up, sent = start_installed(target)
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


def decline(target, uptime: int):
    answer(target, "esc")
    target._start_monitor()
    # Only look: ensure_launcher() would send `exit`, which the question takes
    # for a No, and so close it in place of the Esc.
    deadline = time.monotonic() + 3
    while (st := target.status())["app"] != "launcher":
        assert time.monotonic() < deadline, f"Esc did not close the question: {st}"
        time.sleep(0.2)
    assert st["uptime_ms"] > uptime, "it rebooted"


@hardware
def test_5_decline(target):
    """Esc at the question for a changed file: nothing happens."""
    needs("installed")
    before, log = guest_info(target), error_log(target)
    uptime = target.status()["uptime_ms"]
    target.write_file(FILE, guest("B"))
    launch(target)
    wait_for_dialog(target)
    decline(target, uptime)
    assert guest_info(target) == before
    assert error_log(target) == log, "declining is not an error"


@hardware
def test_6_a_changed_file_is_installed_again(target):
    """The same path, size and date with other content."""
    needs("installed")
    old = our_slot(guest_info(target))
    target.write_file(FILE, guest("B"))
    launch(target)
    say_yes(target)
    r, _ = read_guest(target)
    wait_for_picodeck(target)
    info = guest_info(target)
    new = our_slot(info)
    assert r["build"] == "B", "the old copy ran"
    assert info["err"] == 0, info
    assert new == {**old, "seq": old["seq"] + 1}, (old, new)
    assert_healthy(target, S.crashlog)


# ── Programs that save to flash ─────────────────────────────────────────────

COPY_TIMEOUT = 120.0  # the whole slot is erased: 64 blocks, up to 2 s each


def folder(slot: dict) -> str:
    return slot["path"].split("/")[-2]


def check_question(text: str, old: dict | None, name: str):
    """What it must say, and not say, when name goes into the slot of old."""
    own = bool(old and old["saves"] and old["path"] == file_of(name))
    other = bool(old and old["saves"] and not own)
    assert (ERASES_OWN in text) == own, text
    assert (KEEPS in text) == (not own), text
    assert ("will be erased" in text) == other, text
    if other:
        assert replaces(folder(old)) in text, text
    assert "change everything on the SD card" in text, text
    assert "(or press reset)" in text, text


def check_saver(r: dict, slot: dict, build: str, runs: int):
    """One run of guest_save: its runs-th since its slot was erased."""
    assert (r["build"], r["nonce"]) == (build, NONCE), "another copy ran"
    assert r["entry"] == CLEAN_ENTRY, r
    assert r["base"] == 0x400000 * (1 + slot["slot"]), (r, slot)
    assert r["before"] == (("kept", runs - 1) if runs > 1 else ("blank", 0)), r
    assert r["after"] == ("kept", runs), r
    # Its start stub ran, so reading is as fast after a save as before.
    assert r["xip"][0] <= 3 and 3 <= r["xip"][1] <= 24, r
    assert 80 <= r["ratio"] <= 125, f"reads changed speed after a save: {r}"
    assert r["beyond"] == r["wrap"] == ("stopped", "stopped"), r
    for part in ("low", "other", "records", "first"):
        assert r[part][0] == r[part][1], f"flash changed that it does not own: {part}"


def copy_saver(target, name: str, build: str) -> tuple[dict, dict, dict, dict]:
    """Copies and runs it; (`guest` before, after, its slot, its report).
    The other slot's record must not change."""
    before = guest_info(target)
    at = chosen(before["slots"], name)
    assert not foreign_saver(before["slots"][at]), before  # test 7 looked
    data = saver(build)
    push(target, name, data)
    launch(target, name)
    _, yes = say_yes(
        target, lambda text: check_question(text, before["slots"][at], name))
    r, up = read_guest(target, COPY_TIMEOUT, parse_save_report)
    print(f"write, start: {up - yes:.2f} s")
    wait_for_picodeck(target)
    info = guest_info(target)
    assert info["err"] == 0, info
    slot = our_slot(info, name)
    assert slot["slot"] == at, (before, info)
    assert slot["saves"] and slot["patch"] >= 1, slot
    assert slot["len"] == image_len(data) + 256, slot
    assert info["slots"][1 - at] == before["slots"][1 - at], (before, info)
    return before, info, slot, r


def run_saver(target, name: str, build: str, runs: int) -> dict:
    """Starts a copied one: no question, and neither record changes."""
    before = guest_info(target)
    r, up, sent = start_installed(target, name, parse_save_report)
    print(f"start again: {up - sent:.2f} s")
    wait_for_picodeck(target)
    info = guest_info(target)
    assert info["err"] == 0, info
    assert info["slots"] == before["slots"], "a record changed"
    check_saver(r, our_slot(info, name), build, runs)
    return r


@hardware
def test_7_a_program_that_saves(target):
    """Copied with its whole slot erased, patched and started: it finds blank
    storage, saves, and stays inside its slot."""
    needs("installed")
    slots = guest_info(target)["slots"]
    if any(map(foreign_saver, slots)):
        pytest.skip("these tests need both slots, and one holds a program of "
                    f"yours that may have saved files: {slots}")
    _, _, slot, r = copy_saver(target, SAVE_A, "A")
    check_saver(r, slot, "A", 1)
    assert_healthy(target, S.crashlog)
    S.saver = r
    S.done.add("saves")


@hardware
def test_8_saved_files_survive_a_relaunch(target):
    needs("saves")
    r = run_saver(target, SAVE_A, "A", 2)
    # Nothing outside its slot has changed since the last run, either.
    for part in ("low", "other", "records", "first"):
        assert r[part] == S.saver[part], part
    assert_healthy(target, S.crashlog)
    S.done.add("kept")


@hardware
def test_9_a_second_one_leaves_the_first_alone(target):
    """It takes the slot that holds no saved files, though that may be the
    newer program."""
    needs("kept")
    first = our_slot(guest_info(target), SAVE_A)["slot"]
    _, info, slot, r = copy_saver(target, SAVE_B, "A")
    assert slot["slot"] == 1 - first, info
    check_saver(r, slot, "A", 1)
    run_saver(target, SAVE_A, "A", 3)
    S.done.add("two")


@hardware
def test_10_replacing_one_asks_and_names_it(target):
    """Both slots hold saved files, and a third program wants one. Esc keeps
    them."""
    needs("two")
    before, log = guest_info(target), error_log(target)
    assert folder(before["slots"][chosen(before["slots"], NAME)]) == SAVE_A, before
    target.write_file(FILE, guest("A"))
    uptime = target.status()["uptime_ms"]
    launch(target)

    def check(text):
        assert replaces(SAVE_A) in text, text
        assert KEEPS not in text and ERASES_OWN not in text, text

    question(target, check)
    decline(target, uptime)
    assert guest_info(target) == before
    assert error_log(target) == log, "declining is not an error"
    run_saver(target, SAVE_A, "A", 4)


@hardware
def test_11_a_changed_file_starts_blank(target):
    """The same path, size and date with other content: it asks, says that the
    files go, and they are gone."""
    needs("two")
    old = our_slot(guest_info(target), SAVE_A)
    before, _, new, r = copy_saver(target, SAVE_A, "B")  # checks the question
    newest = max(s["seq"] for s in before["slots"])
    assert new == {**old, "seq": newest + 1}, (old, new)
    check_saver(r, new, "B", 1)
    assert_healthy(target, S.crashlog)
