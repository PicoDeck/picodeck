#pragma once

// The guest slots in flash (firmware only): their records, and copying a
// checked image into one.  The order of the writes is guest_write.c's; this is
// the hardware around it.

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "guest_slot.h"
#include "../drivers/sdcard.h"

// The file time as guest_record_t.mtime holds it.
static inline uint32_t guest_mtime(const sdcard_stat_t *st) {
    return (uint32_t)st->fdate << 16 | st->ftime;
}

#ifndef PICODECK_SIMULATOR

void guest_records_read(guest_record_t recs[GUEST_SLOT_COUNT]);

// Writes image and rec (from guest_record_make(), for this image and slot) and
// reboots into it, or into PicoDeck with an error for the launcher to show.
// Returns, with the reason, only when nothing was changed.  From the launcher
// on the main stack: an app stack is in PSRAM.
const char *guest_install(const char *name, int slot, const uint8_t *image,
                          const guest_record_t *rec);

#else  // the simulator has no slots: they are always empty

static inline void guest_records_read(guest_record_t recs[GUEST_SLOT_COUNT]) {
    memset(recs, 0xFF, GUEST_SLOT_COUNT * sizeof(recs[0]));
}

#endif
