#include "guest_slot.h"

#include <string.h>

#include "miniz.h"
#include "uf2_plan.h"

_Static_assert(GUEST_SLOT_SIZE == UF2_SLOT_SIZE, "slot size");

uint32_t guest_crc32(uint32_t crc, const void *data, uint32_t len) {
    // mz_crc32 restarts on a NULL pointer.
    if (len == 0) return crc;
    return (uint32_t)mz_crc32(crc, data, len);
}

static uint32_t record_crc(const guest_record_t *rec) {
    return guest_crc32(0, rec, offsetof(guest_record_t, crc));
}

bool guest_record_make(guest_record_t *rec, const char *path, uint32_t seq,
                       uint32_t file_size, uint32_t mtime, uint32_t image_len,
                       uint32_t image_crc, uint32_t flags) {
    memset(rec, 0xFF, sizeof *rec); // erased, so invalid, if the path is too long
    size_t n = strlen(path);
    if (n >= GUEST_PATH_MAX) return false;

    rec->magic = GUEST_RECORD_MAGIC;
    rec->version = GUEST_RECORD_VERSION;
    rec->seq = seq;
    rec->file_size = file_size;
    rec->mtime = mtime;
    rec->image_len = image_len;
    rec->image_crc = image_crc;
    rec->flags = flags;
    memset(rec->path, 0, sizeof rec->path);
    memcpy(rec->path, path, n);
    rec->crc = record_crc(rec);
    return true;
}

void guest_record_complete(guest_record_t *rec) {
    rec->complete = GUEST_RECORD_COMPLETE;
}

bool guest_record_valid(const guest_record_t *rec) {
    return rec->magic == GUEST_RECORD_MAGIC &&
           rec->version == GUEST_RECORD_VERSION &&
           rec->complete == GUEST_RECORD_COMPLETE &&
           rec->crc == record_crc(rec) &&
           memchr(rec->path, '\0', sizeof rec->path) != NULL &&
           rec->image_len >= 1 && rec->image_len <= GUEST_SLOT_SIZE;
}

static char fold(char c) {
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

static bool same_path(const char *a, const char *b) {
    while (*a && fold(*a) == fold(*b)) a++, b++;
    return *a == *b;
}

guest_match_t guest_record_match(const guest_record_t *rec, const char *path,
                                 uint32_t size, uint32_t mtime,
                                 uint32_t no_rtc_time) {
    if (!guest_record_valid(rec) || rec->file_size != size ||
        !same_path(rec->path, path))
        return GUEST_MATCH_NONE;
    if (mtime == 0 || mtime == no_rtc_time)
        return GUEST_MATCH_IMAGE;
    return rec->mtime == mtime ? GUEST_MATCH_FILE : GUEST_MATCH_NONE;
}

bool guest_record_has_image(const guest_record_t *rec, uint32_t image_len,
                            uint32_t image_crc) {
    return guest_record_valid(rec) && rec->image_len == image_len &&
           rec->image_crc == image_crc;
}

// Whether a was installed after b.
static bool seq_newer(uint32_t a, uint32_t b) {
    return (int32_t)(a - b) > 0;
}

bool guest_record_saves(const guest_record_t *rec) {
    return guest_record_valid(rec) && (rec->flags & GUEST_FLAG_SAVES);
}

bool guest_record_xip_words(const guest_record_t *rec, uint32_t *mode,
                            uint32_t *clkdiv) {
    if (!guest_record_saves(rec)) return false;
    *mode = rec->flags >> 8 & 0xffu;
    *clkdiv = rec->flags >> 16 & 0xffu;
    return true;
}

bool guest_record_is_program(const guest_record_t *rec, const char *path,
                             uint32_t image_len, uint32_t image_crc,
                             guest_match_t match) {
    return guest_record_has_image(rec, image_len, image_crc) &&
           same_path(rec->path, path) &&
           (match != GUEST_MATCH_NONE || guest_record_saves(rec));
}

guest_loss_t guest_slot_loss(const guest_record_t *rec, const char *path) {
    if (!guest_record_saves(rec)) return GUEST_LOSS_NONE;
    return same_path(rec->path, path) ? GUEST_LOSS_OWN : GUEST_LOSS_OTHER;
}

// Whether a should be replaced before b; both valid.
static bool goes_first(const guest_record_t *a, const guest_record_t *b) {
    bool saves = guest_record_saves(a);
    if (saves != guest_record_saves(b)) return !saves;
    return seq_newer(b->seq, a->seq);
}

int guest_slot_choose(const guest_record_t recs[GUEST_SLOT_COUNT],
                      const char *path) {
    int empty = -1, first = -1;
    for (int i = 0; i < GUEST_SLOT_COUNT; i++) {
        if (!guest_record_valid(&recs[i])) {
            if (empty < 0) empty = i;
            continue;
        }
        if (same_path(recs[i].path, path)) return i;
        if (first < 0 || goes_first(&recs[i], &recs[first])) first = i;
    }
    return empty >= 0 ? empty : first;
}

uint32_t guest_next_seq(const guest_record_t recs[GUEST_SLOT_COUNT]) {
    uint32_t newest = 0;
    bool any = false;
    for (int i = 0; i < GUEST_SLOT_COUNT; i++) {
        if (!guest_record_valid(&recs[i])) continue;
        if (!any || seq_newer(recs[i].seq, newest)) newest = recs[i].seq;
        any = true;
    }
    return any ? newest + 1 : 1;
}
