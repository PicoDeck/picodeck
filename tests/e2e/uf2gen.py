"""Build small synthetic RP2350 UF2 files, valid or deliberately broken, for
the guest firmware tests (test_uf2_guests.py).

image() is the smallest program src/os/uf2_plan.c accepts: a vector table and,
at 0x138, a picobin block holding one IMAGE_DEF (an Arm secure RP2350 EXE) that
links to itself. It is never run: the simulator starts no guests.
"""

from __future__ import annotations

import struct

FLASH_BASE = 0x10000000
FAMILY_RP2040 = 0xE48BFF56
FAMILY_RP2350_ARM_S = 0xE48BFF59
FAMILY_RP2350_RISCV = 0xE48BFF5A
PAGE = 256

# movw r0, #0x4552 ("RE"): looks up the bootrom's flash_range_erase.
FLASH_WRITER = bytes.fromhex("44f25250")


def image(size: int = 2048, *, image_def: bool = True, code: bytes = b"") -> bytes:
    img = bytearray(b"\x00\xbf" * (size // 2))  # nop
    img[0:8] = struct.pack("<II", 0x20082000, FLASH_BASE + 0x401)
    if image_def:
        img[0x138:0x138 + 20] = struct.pack(
            "<IIIII", 0xFFFFDED3, 0x10210142, 0x000001FF, 0, 0xAB123579)
    img[0x400:0x400 + len(code)] = code
    return bytes(img)


def uf2(img: bytes, *, family: int = FAMILY_RP2350_ARM_S,
        base: int = FLASH_BASE) -> bytes:
    pages = [img[i:i + PAGE].ljust(PAGE, b"\xff") for i in range(0, len(img), PAGE)]
    out = bytearray()
    for n, page in enumerate(pages):
        out += struct.pack("<8I", 0x0A324655, 0x9E5D5157, 0x2000,
                           base + n * PAGE, PAGE, n, len(pages), family)
        out += page.ljust(476, b"\0") + struct.pack("<I", 0x0AB16F30)
    return bytes(out)


def valid() -> bytes:
    return uf2(image())
