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
    bool there;         // the slot holds this program: start it, write nothing
    bool saves;
    uint32_t file_crc;  // guest_crc32 of the program as it is in the file
    // Unless there: the image as it is to be written.
    uint32_t len;
    uint32_t crc;       // guest_crc32 of it
} guest_image_t;

// image holds a program of len bytes that uf2_plan_finish() accepted, in cap
// bytes.  rec is the record of slot, match what guest_record_match() says of it
// and the file at path.  mode and clkdiv must be uf2_xip_words_ok().
//
// A program that saves and is in the slot is recognised before the patcher sees
// it, so a release that would refuse it still starts it: its files are there.
//
// UF2_ERR_NO_MEMORY: cap has no room for the stub.  After any error image may
// have been changed.
uf2_err_t guest_image_prepare(guest_image_t *g, uint8_t *image, uint32_t len,
                              uint32_t cap, int slot, uint32_t mode,
                              uint32_t clkdiv, const guest_record_t *rec,
                              const char *path, guest_match_t match);

// For guest_record_make().
uint32_t guest_image_flags(const guest_image_t *g);
