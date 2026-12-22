#pragma once

// The image that goes into a guest's slot, made from the one in its file.
// Pure: no SDK, no I/O, no allocation.
//
// A program that saves to flash is patched for its slot (uf2_patch.h) and given
// a start stub (uf2_stub.h); any other goes in as it is.

#include <stdbool.h>
#include <stdint.h>

#include "guest_slot.h"
#include "uf2_plan.h"

typedef struct {
    bool saves;
    uint32_t len;       // of the image as it is to be written
    uint32_t crc;       // guest_crc32 of it
    uint32_t mode, clkdiv;  // the stub's words, if saves
    // To put the stub in again.
    uint32_t plain_len;
    uint8_t entry[4];
} guest_image_t;

// image holds a program of len bytes that uf2_plan_finish() accepted, in cap
// bytes.  mode and clkdiv must be uf2_xip_words_ok().  UF2_ERR_NO_MEMORY: cap
// has no room for the stub.  After any error image may have been changed.
uf2_err_t guest_image_adapt(guest_image_t *g, uint8_t *image, uint32_t len,
                            uint32_t cap, int slot, uint32_t mode,
                            uint32_t clkdiv);

// After guest_image_adapt() for the slot of rec: whether it holds this very
// program (guest_record_is_program()).  The words this boot found may differ
// from those the slot's stub was made with, which is no change of the program:
// that is tried as well, and image and g are then as before.
bool guest_image_in_slot(guest_image_t *g, uint8_t *image, uint32_t cap,
                         const guest_record_t *rec, const char *path,
                         guest_match_t match);

// For guest_record_make().
uint32_t guest_image_flags(const guest_image_t *g);
