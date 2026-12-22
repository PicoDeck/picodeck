#pragma once

// Installs a checked guest image into a flash slot (firmware only).  The order
// of the writes is guest_write.c's; this is the hardware around it.

#include <stdint.h>

#include "../drivers/sdcard.h"

// The file time as guest_record_t.mtime holds it.
static inline uint32_t guest_mtime(const sdcard_stat_t *st) {
    return (uint32_t)st->fdate << 16 | st->ftime;
}

// The slot that holds this very file, or -1.
int guest_installed_slot(const char *path, uint32_t file_size, uint32_t mtime);

// Writes image and reboots into it, or into PicoDeck with an error for the
// launcher to show.  Returns, with the reason, only when nothing was changed.
// From the launcher on the main stack: an app stack is in PSRAM.
const char *guest_install(const char *name, const char *path,
                          uint32_t file_size, uint32_t mtime,
                          const uint8_t *image, uint32_t image_len);
