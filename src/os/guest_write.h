#pragma once

// The flash writes that install a guest, in the order that keeps an
// interrupted install harmless: its record goes first and comes back last.
// Pure (no Pico SDK, no allocation, no lock): the flash is behind
// guest_flash_ops_t, so the host tests can cut the power after any operation.

#include <stdbool.h>
#include <stdint.h>

#include "guest_slot.h"
#include "guest_token.h"

#define GUEST_ERASE_BLOCK 0x10000u  // the chip's fast erase unit
#define GUEST_PAGE_SIZE   256u

// Offsets are from the start of flash.  erase gets whole sectors, program whole
// pages from the staging buffer.  read must not return cached data.
typedef struct {
    void (*erase)(void *ctx, uint32_t off, uint32_t len);
    void (*program)(void *ctx, uint32_t off, const uint8_t *data, uint32_t len);
    void (*read)(void *ctx, uint32_t off, void *dst, uint32_t len);
    // Called before the first of the above, then between any that take long.
    void (*progress)(void *ctx, uint32_t done, uint32_t total);
    void *ctx;
} guest_flash_ops_t;

// Whether an install into slot may erase or program [off, off + len): only
// inside the slot or its own record sector, and never below GUEST_SLOT0_OFFSET.
bool guest_write_allowed(int slot, uint32_t off, uint32_t len);

// Writes image and then rec (from guest_record_make(), for this image) into
// slot.  For a program that saves (GUEST_FLAG_SAVES) the whole slot is erased
// and checked blank first, else only what the image needs is erased.  staging is
// GUEST_SECTOR_SIZE bytes, word aligned, that the flash can be programmed from;
// only it is written to.  GUEST_ERR_NONE only when all of it read back right;
// else the slot has no valid record and *detail is the offset that failed.
// GUEST_ERR_REFUSED: guest_write_allowed() said no; nothing more was written.
guest_err_t guest_write_install(const guest_flash_ops_t *ops, int slot,
                                const uint8_t *image, const guest_record_t *rec,
                                uint8_t *staging, uint32_t *detail);
