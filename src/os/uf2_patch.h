#pragma once

// Pure patcher for guest firmware that saves to flash.
//
// A guest runs from a flash slot through address translation, but the SDK's
// flash_range_erase() and flash_range_program() hand the boot ROM physical
// offsets.  This edits those two functions, in the image, to add the slot's
// offset.  No SDK, no I/O, no allocation.
//
// It accepts only an image it can account for completely:
//   - one erase and one program function, every instruction of both understood,
//     and the offset traced from entry to the boot ROM call;
//   - both check offset + count against at most 4 MB, and a failed check ends
//     in the SDK's hard_assertion_failure(), which never returns;
//   - no other sign of code that writes to flash, or that already allows for
//     address translation; no direct branch into either function past its
//     entry.
// What it cannot see:
//   - flash chip commands sent through the QMI's plain base address, which
//     every guest's helpers use, or a computed one.  The SDK's boot2_w25q080 is
//     such a case, in MicroPython: at start-up and after every erase and
//     program it rewrites the chip's status registers, PicoDeck's write
//     protection with them, unless SR2 is exactly 02h.  So no guest is started
//     with another SR2 (drivers/flash_protect.h);
//   - boot ROM functions whose codes are computed, or stored as halfwords
//     with no other flash function's code beside them;
//   - a jump to a stored address in the middle of a function.
//
// The first of each function's "am I secure?" sequences (14 bytes, and the
// answer is always yes) becomes:
//
//     orr.w  r1, offset, count
//     lsrs   r1, r1, #23         ; either is 8 MB or more
//     bne.n  <the bounds check's failure call>
//     add.w  offset, offset, #slot_offset
//     movs   r1, #4              ; secure
//
// The first three are needed because the SDK's sum wraps: offset -4096 with
// count 8192 passes its check, and would land below the slot.

#include "uf2_plan.h"

#include <stdint.h>

#define UF2_PATCH_BYTES 14u  // changed in each function, as one run

// slot_offset is 0x400000 or 0x800000.  Returns UF2_OK, or
// UF2_ERR_WRITER_UNKNOWN with the image untouched.  Run it once, on an image
// uf2_plan_finish() accepted: a patched image is refused.
uf2_err_t uf2_patch_flash_writers(uint8_t *image, uint32_t len,
                                  uint32_t slot_offset);
