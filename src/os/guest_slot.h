#pragma once

// Guest firmware slots and their records.
//
// Two 4 MB flash slots hold installed guests; each has one record in its own
// sector.  Pure: no Pico SDK, no I/O, no allocation.  Offsets are from the
// start of flash.
//
// Writing a record (a page program can be torn):
//   1. guest_record_make()      - `complete` left erased, so not yet valid
//   2. erase the slot's record sector and program the page
//   3. guest_record_complete()  - sets `complete` and nothing else
//   4. program the same page again (NOR flash clears bits without an erase)

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GUEST_SLOT_COUNT     2
#define GUEST_SLOT_SIZE      0x400000u
#define GUEST_SLOT0_OFFSET   0x400000u  // slot 1 follows it
#define GUEST_RECORD0_OFFSET 0xC00000u  // slot 1's is the next sector
#define GUEST_SECTOR_SIZE    4096u

static inline uint32_t guest_slot_offset(int slot) {
    return GUEST_SLOT0_OFFSET + (uint32_t)slot * GUEST_SLOT_SIZE;
}

static inline uint32_t guest_record_offset(int slot) {
    return GUEST_RECORD0_OFFSET + (uint32_t)slot * GUEST_SECTOR_SIZE;
}

#define GUEST_RECORD_MAGIC    0x54534750u  // "PGST"
// A record of another version is not valid, so its slot counts as empty and is
// copied over without the warning about saved files.  Raise this only together
// with code that still knows the old version.
#define GUEST_RECORD_VERSION  1u
#define GUEST_RECORD_COMPLETE 0x454E4F44u  // "DONE"
#define GUEST_PATH_MAX        212          // including the NUL

// The program saves files in its slot, so its image was patched to write there
// and has a start stub (guest_image.h).  Firmware before saving programs wrote
// 0 here: those programs do not save.
#define GUEST_FLAG_SAVES 0x1u  // and which patch, in bits 8-15

// Add one when what uf2_patch.c or uf2_stub.c writes changes.  Only the `guest`
// dev command reads it: a program that saves stays as it was copied, as another
// copy would erase its files.
#define GUEST_PATCH_VERSION 1u
#define GUEST_FLAGS_SAVES   (GUEST_FLAG_SAVES | GUEST_PATCH_VERSION << 8)

// Exactly one flash page.
typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t seq;       // install sequence number
    uint32_t file_size; // of the UF2
    uint32_t mtime;     // of the UF2: FAT date << 16 | FAT time
    uint32_t image_len;
    uint32_t image_crc; // guest_crc32 of the image
    uint32_t flags;     // GUEST_FLAG_*
    char path[GUEST_PATH_MAX];
    // guest_crc32 of the program as it is in the file, before any patch.  0 if
    // the record is from before saving programs: those bytes ended path, whose
    // text never reached them.  image_crc is then the same sum.
    uint32_t file_crc;
    uint32_t crc;       // of everything above
    uint32_t complete;  // GUEST_RECORD_COMPLETE, programmed last
} guest_record_t;

_Static_assert(sizeof(guest_record_t) == 256, "one flash page");
_Static_assert(offsetof(guest_record_t, path) == 32, "no padding");
_Static_assert(offsetof(guest_record_t, file_crc) == 244, "no padding");
_Static_assert(offsetof(guest_record_t, crc) == 248, "no padding");

// The zlib CRC-32.  Start with 0 and feed chunks in order.
uint32_t guest_crc32(uint32_t crc, const void *data, uint32_t len);

// False if path does not fit (rec is then invalid).  The record is not valid
// until guest_record_complete().
bool guest_record_make(guest_record_t *rec, const char *path, uint32_t seq,
                       uint32_t file_size, uint32_t mtime, uint32_t image_len,
                       uint32_t image_crc, uint32_t file_crc, uint32_t flags);
void guest_record_complete(guest_record_t *rec);

bool guest_record_valid(const guest_record_t *rec);

typedef enum {
    GUEST_MATCH_NONE,
    GUEST_MATCH_FILE,  // a valid record of this very file: start it
    GUEST_MATCH_IMAGE, // perhaps: read it and ask guest_record_is_program()
} guest_match_t;

// Whether rec is of the file with this path, size and time.  Paths compare
// ignoring ASCII case (FAT).  no_rtc_time is the one time PicoDeck, which sets
// no clock for its files, gives everything it writes: a file with it, or with
// none (0), can have changed without showing it.
guest_match_t guest_record_match(const guest_record_t *rec, const char *path,
                                 uint32_t size, uint32_t mtime,
                                 uint32_t no_rtc_time);

// A valid record of a program that saves files in its slot.
bool guest_record_saves(const guest_record_t *rec);

// The GUEST_PATCH_VERSION it was copied with; 0 if it does not save.
uint32_t guest_record_patch(const guest_record_t *rec);

// Whether the slot already holds the program just read from path: start it, and
// write nothing.  file_crc is guest_crc32 of the program as the file has it, so
// that no change to the patcher or the stub can make a file look changed; match
// is guest_record_match()'s answer.  A file with another date but the same
// contents counts only for a program that saves: copying it again would erase
// its files for nothing.
bool guest_record_is_program(const guest_record_t *rec, const char *path,
                             uint32_t file_crc, guest_match_t match);

// Whose saved files go if path is copied into the slot of rec.
typedef enum {
    GUEST_LOSS_NONE,
    GUEST_LOSS_OWN,    // an older copy of the same program
    GUEST_LOSS_OTHER,  // the program at rec->path
} guest_loss_t;

guest_loss_t guest_slot_loss(const guest_record_t *rec, const char *path);

// The slot to install path into: the one already holding that path, else an
// empty one, else the oldest program that does not save, else the oldest.
int guest_slot_choose(const guest_record_t recs[GUEST_SLOT_COUNT],
                      const char *path);

// The sequence number for the next install.  Numbers compare modulo 2^32.
uint32_t guest_next_seq(const guest_record_t recs[GUEST_SLOT_COUNT]);
