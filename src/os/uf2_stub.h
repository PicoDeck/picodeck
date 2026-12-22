#pragma once

// Start stub for patched guest firmware.  Pure: no SDK, no I/O, no allocation.
//
// The SDK's flash functions end by running the XIP setup code in boot RAM.
// rom_chain_image() leaves that code's two data words, flash mode and clock
// divider, at 0, so a guest's flash reads become 255 times slower after its
// first save.  The stub writes the two words, then goes on to the guest's own
// entry point:
//
//     push  {r0, r1}
//     ldr   r0, =0x400e000c      ; boot RAM word 3
//     ldr   r1, =mode
//     str   r1, [r0]
//     ldr   r1, =clkdiv
//     str   r1, [r0, #4]
//     pop   {r0, r1}
//     ldr.w pc, =entry
//
// The boot ROM takes SP and the entry point from the vector table at the image's
// start, sets VTOR and MSPLIM (0) and enters with blx.  The stub changes no
// register, flag or VTOR, only the 8 bytes below SP, which the guest's own
// start-up code overwrites next.  Running it again rewrites the same two words.
//
// It goes in a page added after the image, in the image's last 4 KB sector.
// The guest's file holds nothing there, and a guest that keeps files in the
// sectors after its image leaves that one alone.  If the image fills the sector,
// the stub goes in the zeros between the SDK's end block, the last thing the
// linker places, and the end of the image's last page.

#include "uf2_plan.h"

#include <stdbool.h>
#include <stdint.h>

#define UF2_STUB_BYTES 36u  // the rest of an added page is 0xFF

// Whether a flash mode and clock divider read from boot RAM can be right.
bool uf2_xip_words_ok(uint32_t mode, uint32_t clkdiv);

// On UF2_OK the reset vector (offset 4) holds the stub's address, and either
//   - *len has grown by UF2_PAGE_SIZE, and only that page has changed besides; or
//   - the image filled its last sector: *len is as it was, and only the
//     UF2_STUB_BYTES at the stub's address have changed besides.
// Otherwise image and *len are as they were:
//   UF2_ERR_SEALED         a hash, signature or salt in the boot information
//   UF2_ERR_START_UNKNOWN  not laid out as the SDK does it: anything but the
//                          plain IMAGE_DEF (a version is allowed) and end
//                          block, an end block that is
//                          not the last thing in the image, or an odd vector
//                          table.  Also for words uf2_xip_words_ok() refuses.
//   UF2_ERR_NO_ROOM        the image fills its last sector, and fewer than
//                          UF2_STUB_BYTES follow the end block
//   UF2_ERR_NO_MEMORY      no room for the page within cap
//   or what uf2_boot_info() finds wrong.
// Run it after uf2_patch_flash_writers(), once: a second time is refused.
uf2_err_t uf2_add_start_stub(uint8_t *image, uint32_t *len, uint32_t cap,
                             uint32_t mode, uint32_t clkdiv);
