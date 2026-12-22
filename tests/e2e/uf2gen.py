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
FAMILY_RP2350_ARM_NS = 0xE48BFF5B
FAMILY_SAMD51 = 0x55114460
PAGE = 256

TYPE_ARM_S_EXE = 0x1021
TYPE_RISCV_EXE = 0x1101

# movw r0, #0x4552 ("RE"): looks up the bootrom's flash_range_erase.
FLASH_WRITER = bytes.fromhex("44f25250")

BLOCK_AT, PARTITION_AT, INFO_AT = 0x138, 0x180, 0x1C0


def _block(items: list[int], link: int) -> bytes:
    """A picobin block: marker, item words, LAST, link to the next, marker."""
    return struct.pack(f"<I{len(items)}IIII", 0xFFFFDED3, *items,
                       0xFF | len(items) << 8, link & 0xFFFFFFFF, 0xAB123579)


def image(size: int = 2048, *, image_def: bool = True, code: bytes = b"",
          image_type: int = TYPE_ARM_S_EXE, partition: bool = False,
          name: str = "") -> bytes:
    img = bytearray(b"\x00\xbf" * (size // 2))  # nop

    def put(at: int, data: bytes) -> None:
        img[at:at + len(data)] = data

    put(0, struct.pack("<II", 0x20082000, FLASH_BASE + 0x401))
    if image_def:
        link = PARTITION_AT - BLOCK_AT if partition else 0
        put(BLOCK_AT, _block([image_type << 16 | 0x0142], link))
    if partition:  # one partition: count, unpartitioned flags, place, flags
        put(PARTITION_AT, _block([0x0100040A, 0xFC000000, 0xFC002000, 0xFC000000],
                                 BLOCK_AT - PARTITION_AT))
    if name:  # Binary Info: header, one entry pointer, the entry, its string
        at = FLASH_BASE + INFO_AT
        put(INFO_AT, struct.pack("<5I", 0x7188EBF2, at + 24, at + 28, at + 20,
                                 0xE71AA390))
        put(INFO_AT + 20, struct.pack("<IIHHII", 0, at + 28, 6, 0x5052,
                                      0x02031C86, at + 40))
        put(INFO_AT + 40, name.encode() + b"\0")
    put(0x400, code)
    return bytes(img)


def uf2(img: bytes, *, family: int | None = FAMILY_RP2350_ARM_S,
        base: int = FLASH_BASE) -> bytes:
    """family None: blocks that name none."""
    pages = [img[i:i + PAGE].ljust(PAGE, b"\xff") for i in range(0, len(img), PAGE)]
    out = bytearray()
    for n, page in enumerate(pages):
        out += struct.pack("<8I", 0x0A324655, 0x9E5D5157,
                           0 if family is None else 0x2000,
                           base + n * PAGE, PAGE, n, len(pages), family or 0)
        out += page.ljust(476, b"\0") + struct.pack("<I", 0x0AB16F30)
    return bytes(out)


def overlap() -> bytes:
    """Two blocks for one address, with different data."""
    out = bytearray(valid())
    out[512 + 12:512 + 16] = struct.pack("<I", FLASH_BASE)
    return bytes(out)


def valid() -> bytes:
    return uf2(image())
