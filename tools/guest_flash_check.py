#!/usr/bin/env python3
"""Did a UF2 guest change PicoDeck's half of the flash?  (0 - 4 MB)

    python3 tools/guest_flash_check.py before.bin
    ... run guests ...
    python3 tools/guest_flash_check.py after.bin --compare before.bin

Reads the region with `picotool save` into the file, prints its SHA-256 and,
with --compare, every 4 KB sector that differs.  Exit status: 0 the same (or
nothing to compare), 1 a sector differs, 2 an error, so nothing is known.
The Pico must be in BOOTSEL mode: `reboot-flash` on PicoDeck's console, or hold
BOOTSEL while it resets.  Let PicoDeck boot once after a guest first.
`picotool reboot` starts PicoDeck again afterwards.

It never writes the flash: `picotool save` is the only command it runs.  An
update of PicoDeck between the two runs changes the region too.
"""

import argparse
import hashlib
import subprocess
import sys
from pathlib import Path

BASE = 0x10000000
SIZE = 0x400000
SECTOR = 4096


def fail(why: str):
    print(why, file=sys.stderr)
    sys.exit(2)


def read_region(out: Path):
    if out.exists():
        fail(f"{out} exists: give another name, it may be your only 'before'")
    if out.suffix != ".bin":
        fail(f"{out}: the name must end in .bin")
    cmd = ["picotool", "save", "-r", f"{BASE:x}", f"{BASE + SIZE:x}", str(out)]
    print("+", " ".join(cmd), flush=True)
    try:
        code = subprocess.run(cmd).returncode
    except FileNotFoundError:
        fail("picotool is not installed")
    except OSError as e:
        fail(f"picotool: {e}")
    if code != 0 or not out.exists():
        fail("picotool could not read the flash. Is the Pico in BOOTSEL mode?")


def load(path: Path) -> bytes:
    try:
        data = path.read_bytes()
    except OSError as e:
        fail(str(e))
    if len(data) != SIZE:
        fail(f"{path}: {len(data)} bytes, not {SIZE}")
    return data


def differing_sectors(a: bytes, b: bytes) -> list:
    return [off for off in range(0, SIZE, SECTOR)
            if a[off:off + SECTOR] != b[off:off + SECTOR]]


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out", type=Path, help="where to save the region (.bin)")
    ap.add_argument("--compare", type=Path, metavar="BEFORE",
                    help="a file from an earlier run")
    args = ap.parse_args(argv)
    before = load(args.compare) if args.compare else None  # before the long read
    read_region(args.out)
    data = load(args.out)
    print(f"sha256 {hashlib.sha256(data).hexdigest()}  {args.out}")
    if before is None:
        return 0
    print(f"sha256 {hashlib.sha256(before).hexdigest()}  {args.compare}")
    bad = differing_sectors(before, data)
    for off in bad:
        print(f"DIFFERENT: sector 0x{off:06x}")
    print("SAME" if not bad else f"{len(bad)} sector(s) changed")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
