"""The start stub's bytes (src/os/uf2_stub.c) against the real assembler's."""

import os
import re
import shutil
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
AS = "arm-none-eabi-as"

TAIL = """
    nop
    .word 0x400e000c, 3, 3, 0x1000015d
"""


def header_listing():
    """The listing in uf2_stub.h, its =symbols as the literals after the code."""
    text = (ROOT / "src/os/uf2_stub.h").read_text().split("#include")[0]
    lines = [m[1].split(";")[0].rstrip()
             for m in re.finditer(r"^//     (\S.*)$", text, re.M)]
    literals = {"0x400e000c": 0, "mode": 1, "clkdiv": 2, "entry": 3}
    return "\n".join(re.sub(r"=(\w+)", lambda m: f"lits + {4 * literals[m[1]]}", s)
                     for s in lines)


@pytest.mark.skipif(not shutil.which(AS), reason=f"{AS} not installed")
def test_stub_matches_the_assembler(tmp_path):
    exe = tmp_path / "stub"
    subprocess.run([os.environ.get("CC", "cc"), "-I", ROOT / "src/os",
                    ROOT / "tests/unit/test_uf2_stub.c", ROOT / "src/os/uf2_stub.c",
                    ROOT / "src/os/uf2_plan.c", "-o", exe], check=True)
    ours = subprocess.run([exe, "dump"], check=True, capture_output=True,
                          text=True).stdout.strip()
    src = (".syntax unified\n.cpu cortex-m33\n.thumb\n" + header_listing() +
           TAIL.replace("    .word", "lits: .word"))
    (tmp_path / "s.s").write_text(src)
    subprocess.run([AS, tmp_path / "s.s", "-o", tmp_path / "s.o"], check=True)
    subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", "-j", ".text",
                    tmp_path / "s.o", tmp_path / "s.bin"], check=True)
    assert ours == (tmp_path / "s.bin").read_bytes().hex()
