#include "guest_image.h"

#include <string.h>

#include "uf2_patch.h"
#include "uf2_stub.h"

uf2_err_t guest_image_prepare(guest_image_t *g, uint8_t *image, uint32_t len,
                              uint32_t cap, int slot, uint32_t mode,
                              uint32_t clkdiv, const guest_record_t *rec,
                              const char *path, guest_match_t match) {
    memset(g, 0, sizeof(*g));
    g->len = len;
    g->crc = g->file_crc = guest_crc32(0, image, len);
    bool known = guest_record_is_program(rec, path, g->file_crc, match);
    if (known && guest_record_saves(rec)) {
        g->there = g->saves = true;
        return UF2_OK;
    }
    g->saves = uf2_scan_flash_writers(image, len) != 0;
    if (!g->saves) {
        g->there = known;
        return UF2_OK;
    }
    uf2_err_t err = uf2_patch_flash_writers(image, len, guest_slot_offset(slot));
    if (err == UF2_OK)
        err = uf2_add_start_stub(image, &g->len, cap, mode, clkdiv);
    if (err == UF2_OK)
        g->crc = guest_crc32(0, image, g->len);
    return err;
}

uint32_t guest_image_flags(const guest_image_t *g) {
    return g->saves ? GUEST_FLAGS_SAVES : 0;
}
