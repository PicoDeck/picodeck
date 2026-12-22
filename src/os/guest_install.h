#pragma once

// Installs a checked guest image into a flash slot (firmware only).  The order
// of the writes is guest_write.c's; this is the hardware around it.

#include <stdbool.h>
#include <stdint.h>

#include "guest_slot.h"
#include "../drivers/sdcard.h"

// The file time as guest_record_t.mtime holds it.
static inline uint32_t guest_mtime(const sdcard_stat_t *st) {
    return (uint32_t)st->fdate << 16 | st->ftime;
}

// Whether a slot holds this file (guest_slot.h), and which: *slot, unless
// GUEST_MATCH_NONE.
guest_match_t guest_installed(const char *path, uint32_t file_size,
                              uint32_t mtime, int *slot);

// After GUEST_MATCH_IMAGE: whether that slot holds exactly this image.
bool guest_slot_has_image(int slot, uint32_t image_len, uint32_t image_crc);

// guest_crc32 of a whole image, feeding the watchdog.
uint32_t guest_image_crc(const uint8_t *image, uint32_t image_len);

// Writes image and reboots into it, or into PicoDeck with an error for the
// launcher to show.  Returns, with the reason, only when nothing was changed.
// From the launcher on the main stack: an app stack is in PSRAM.
const char *guest_install(const char *name, const char *path,
                          uint32_t file_size, uint32_t mtime,
                          const uint8_t *image, uint32_t image_len,
                          uint32_t image_crc);
