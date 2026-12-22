#include "guest_image.h"

#include <string.h>

#include "uf2_patch.h"
#include "uf2_stub.h"

#define RESET_VECTOR 4u  // the one place outside its page the stub changes

static uf2_err_t add_stub(guest_image_t *g, uint8_t *image, uint32_t cap,
                          uint32_t mode, uint32_t clkdiv) {
    uf2_err_t err = uf2_add_start_stub(image, &g->len, cap, mode, clkdiv);
    g->crc = guest_crc32(0, image, g->len);
    return err;
}

// As before add_stub(), whether that worked or not (uf2_stub.h says what it
// changes: a page after the image, or zeros at its end).
static void remove_stub(guest_image_t *g, uint8_t *image) {
    uint32_t at;
    memcpy(&at, image + RESET_VECTOR, sizeof(at));
    at = (at & ~1u) - UF2_IMAGE_BASE;
    if (memcmp(image + RESET_VECTOR, g->entry, sizeof(g->entry)) != 0 &&
        at < g->plain_len)
        memset(image + at, 0, UF2_STUB_BYTES);
    memcpy(image + RESET_VECTOR, g->entry, sizeof(g->entry));
    g->len = g->plain_len;
}

uf2_err_t guest_image_adapt(guest_image_t *g, uint8_t *image, uint32_t len,
                            uint32_t cap, int slot, uint32_t mode,
                            uint32_t clkdiv) {
    memset(g, 0, sizeof(*g));
    g->len = g->plain_len = len;
    g->saves = uf2_scan_flash_writers(image, len) != 0;
    if (!g->saves) {
        g->crc = guest_crc32(0, image, len);
        return UF2_OK;
    }
    uf2_err_t err = uf2_patch_flash_writers(image, len, guest_slot_offset(slot));
    if (err != UF2_OK)
        return err;
    memcpy(g->entry, image + RESET_VECTOR, sizeof(g->entry));
    g->mode = mode;
    g->clkdiv = clkdiv;
    return add_stub(g, image, cap, mode, clkdiv);
}

bool guest_image_in_slot(guest_image_t *g, uint8_t *image, uint32_t cap,
                         const guest_record_t *rec, const char *path,
                         guest_match_t match) {
    if (guest_record_is_program(rec, path, g->len, g->crc, match))
        return true;
    uint32_t mode, clkdiv;
    if (!g->saves || guest_slot_loss(rec, path) != GUEST_LOSS_OWN ||
        !guest_record_xip_words(rec, &mode, &clkdiv) ||
        (mode == g->mode && clkdiv == g->clkdiv))
        return false;
    remove_stub(g, image);
    bool same = add_stub(g, image, cap, mode, clkdiv) == UF2_OK &&
                guest_record_is_program(rec, path, g->len, g->crc, match);
    remove_stub(g, image);
    (void)add_stub(g, image, cap, g->mode, g->clkdiv);  // it fitted before
    return same;
}

uint32_t guest_image_flags(const guest_image_t *g) {
    return g->saves ? guest_flags_saves(g->mode, g->clkdiv) : 0;
}
