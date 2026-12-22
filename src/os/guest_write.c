#include "guest_write.h"

#include <string.h>

static bool within(uint32_t off, uint32_t len, uint32_t start, uint32_t size) {
    return off >= start && off - start < size && len <= size - (off - start);
}

bool guest_write_allowed(int slot, uint32_t off, uint32_t len) {
    if (slot < 0 || slot >= GUEST_SLOT_COUNT || off < GUEST_SLOT0_OFFSET || !len)
        return false;
    return within(off, len, guest_slot_offset(slot), GUEST_SLOT_SIZE) ||
           within(off, len, guest_record_offset(slot), GUEST_SECTOR_SIZE);
}

// Every erase and program goes through these two.
static bool erase(const guest_flash_ops_t *ops, int slot, uint32_t off,
                  uint32_t len) {
    if (!guest_write_allowed(slot, off, len))
        return false;
    ops->erase(ops->ctx, off, len);
    return true;
}

static bool program(const guest_flash_ops_t *ops, int slot, uint32_t off,
                    const uint8_t *data, uint32_t len) {
    if (!guest_write_allowed(slot, off, len))
        return false;
    ops->program(ops->ctx, off, data, len);
    return true;
}

static uint32_t min_u32(uint32_t a, uint32_t b) { return a < b ? a : b; }

static bool blank(const guest_flash_ops_t *ops, uint32_t off, uint32_t len,
                  uint8_t *staging) {
    for (uint32_t at = 0; at < len; at += GUEST_SECTOR_SIZE) {
        ops->read(ops->ctx, off + at, staging, GUEST_SECTOR_SIZE);
        const uint32_t *w = (const uint32_t *)(const void *)staging;
        for (uint32_t i = 0; i < GUEST_SECTOR_SIZE / 4; i++)
            if (w[i] != 0xFFFFFFFFu)
                return false;
    }
    return true;
}

guest_err_t guest_write_install(const guest_flash_ops_t *ops, int slot,
                                const uint8_t *image, const guest_record_t *rec,
                                uint8_t *staging, uint32_t *detail) {
    const uint32_t len = rec->image_len;
    const uint32_t base = guest_slot_offset(slot);
    const uint32_t rec_off = guest_record_offset(slot);
    // A program that saves gets a blank slot, not just room for its image.
    const uint32_t wipe = rec->flags & GUEST_FLAG_SAVES ? GUEST_SLOT_SIZE : 0;
    const uint32_t total = wipe + 2 * len;

    // The old record goes before the image it vouches for.
    *detail = rec_off;
    if (len == 0 || len > GUEST_SLOT_SIZE ||
        !guest_write_allowed(slot, rec_off, GUEST_SECTOR_SIZE))
        return GUEST_ERR_REFUSED;
    ops->progress(ops->ctx, 0, total);
    if (!erase(ops, slot, rec_off, GUEST_SECTOR_SIZE))
        return GUEST_ERR_REFUSED;
    ops->read(ops->ctx, rec_off, staging, sizeof *rec);
    if (guest_record_valid((const guest_record_t *)(const void *)staging))
        return GUEST_ERR_VERIFY;

    // Read back at once: the CRC below covers the image only, and the program
    // would take anything left after it for its own files.
    for (uint32_t off = 0; off < wipe; off += GUEST_ERASE_BLOCK) {
        *detail = base + off;
        if (!erase(ops, slot, base + off, GUEST_ERASE_BLOCK))
            return GUEST_ERR_REFUSED;
        if (!blank(ops, base + off, GUEST_ERASE_BLOCK, staging))
            return GUEST_ERR_VERIFY;
        ops->progress(ops->ctx, off + GUEST_ERASE_BLOCK, total);
    }

    for (uint32_t off = 0; off < len; off += GUEST_SECTOR_SIZE) {
        *detail = base + off;
        if (!wipe && off % GUEST_ERASE_BLOCK == 0 &&
            !erase(ops, slot, base + off, GUEST_ERASE_BLOCK))
            return GUEST_ERR_REFUSED;
        uint32_t n = min_u32(len - off, GUEST_SECTOR_SIZE);
        uint32_t padded = (n + GUEST_PAGE_SIZE - 1) & ~(GUEST_PAGE_SIZE - 1);
        memcpy(staging, image + off, n);
        memset(staging + n, 0xFF, padded - n);
        if (!program(ops, slot, base + off, staging, padded))
            return GUEST_ERR_REFUSED;
        ops->progress(ops->ctx, wipe + off + n, total);
    }

    uint32_t crc = 0;
    for (uint32_t off = 0; off < len; off += GUEST_SECTOR_SIZE) {
        uint32_t n = min_u32(len - off, GUEST_SECTOR_SIZE);
        ops->read(ops->ctx, base + off, staging, n);
        crc = guest_crc32(crc, staging, n);
        ops->progress(ops->ctx, wipe + len + off + n, total);
    }
    *detail = base;
    if (crc != rec->image_crc)
        return GUEST_ERR_VERIFY;

    // The record, then the same page again with `complete` set.  Made up in
    // staging, and read back next to it: rec is in PSRAM, which the installer
    // no longer writes.
    guest_record_t *want = (guest_record_t *)(void *)staging;
    guest_record_t *got = want + 1;
    *detail = rec_off;
    *want = *rec;
    if (!program(ops, slot, rec_off, staging, sizeof *want))
        return GUEST_ERR_REFUSED;
    guest_record_complete(want);
    if (!program(ops, slot, rec_off, staging, sizeof *want))
        return GUEST_ERR_REFUSED;
    ops->read(ops->ctx, rec_off, got, sizeof *got);
    if (memcmp(got, want, sizeof *want) != 0 || !guest_record_valid(got))
        return GUEST_ERR_VERIFY;
    *detail = 0;
    return GUEST_ERR_NONE;
}
