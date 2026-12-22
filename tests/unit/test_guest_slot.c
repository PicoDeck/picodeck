// Unit tests for src/os/guest_slot.c (guest slot records).
#include "guest_slot.h"

#include "check.h"

#define PATH_A "/pico2-apps/nes.uf2"
#define PATH_B "/pico2-apps/rogue.uf2"
#define PATH_C "/apps/tetris/main.uf2"

static guest_record_t complete_rec(const char *path, uint32_t seq) {
  guest_record_t r;
  CHECK(guest_record_make(&r, path, seq, 1000, 0x5B961234u, 4096,
                          0xDEADBEEFu, 0));
  guest_record_complete(&r);
  return r;
}

static guest_record_t erased_rec(void) {
  guest_record_t r;
  memset(&r, 0xFF, sizeof r);
  return r;
}

// Recompute the record CRC after a test edits a field.
static void reseal(guest_record_t *r) {
  r->crc = guest_crc32(0, r, offsetof(guest_record_t, crc));
}

static void test_layout(void) {
  CHECK_EQ_INT(GUEST_SLOT_COUNT, 2);
  CHECK_EQ_U32(guest_slot_offset(0), 0x400000u);
  CHECK_EQ_U32(guest_slot_offset(1), 0x800000u);
  CHECK_EQ_U32(guest_record_offset(0), 0xC00000u);
  CHECK_EQ_U32(guest_record_offset(1), 0xC01000u);
  CHECK_EQ_INT(sizeof(guest_record_t), 256);
  CHECK(GUEST_PATH_MAX >= 200);
}

static void test_crc32(void) {
  CHECK_EQ_U32(guest_crc32(0, "123456789", 9), 0xCBF43926u);
  uint32_t c = guest_crc32(0, "1234", 4);
  c = guest_crc32(c, NULL, 0);
  c = guest_crc32(c, "", 0);
  CHECK_EQ_U32(guest_crc32(c, "56789", 5), 0xCBF43926u);
  CHECK_EQ_U32(guest_crc32(0, NULL, 0), 0u);
}

static void test_make(void) {
  guest_record_t r;
  CHECK(guest_record_make(&r, PATH_A, 7, 1000, 0x5B961234u, 4096,
                          0xDEADBEEFu, GUEST_FLAG_PATCHED));
  CHECK_EQ_U32(r.magic, GUEST_RECORD_MAGIC);
  CHECK_EQ_U32(r.version, GUEST_RECORD_VERSION);
  CHECK_EQ_U32(r.seq, 7);
  CHECK_EQ_U32(r.file_size, 1000);
  CHECK_EQ_U32(r.mtime, 0x5B961234u);
  CHECK_EQ_U32(r.image_len, 4096);
  CHECK_EQ_U32(r.image_crc, 0xDEADBEEFu);
  CHECK_EQ_U32(r.flags, GUEST_FLAG_PATCHED);
  CHECK_STR(r.path, PATH_A);
  CHECK_EQ_U32(r.complete, 0xFFFFFFFFu);
  CHECK(!guest_record_valid(&r));

  // The second program only clears bits of `complete`.
  guest_record_t done = r;
  guest_record_complete(&done);
  CHECK(guest_record_valid(&done));
  CHECK(memcmp(&done, &r, offsetof(guest_record_t, complete)) == 0);
}

static void test_path_fit(void) {
  char path[GUEST_PATH_MAX + 1];
  memset(path, 'a', sizeof path);
  path[GUEST_PATH_MAX - 1] = '\0';
  guest_record_t r;
  CHECK(guest_record_make(&r, path, 1, 1, 1, 1, 1, 0));
  guest_record_complete(&r);
  CHECK(guest_record_valid(&r));
  CHECK_STR(r.path, path);

  path[GUEST_PATH_MAX - 1] = 'a';
  path[GUEST_PATH_MAX] = '\0';
  CHECK(!guest_record_make(&r, path, 1, 1, 1, 1, 1, 0));
  guest_record_complete(&r);
  CHECK(!guest_record_valid(&r));
}

static void test_invalid(void) {
  const guest_record_t good = complete_rec(PATH_A, 1);
  CHECK(guest_record_valid(&good));

  guest_record_t r = erased_rec();
  CHECK(!guest_record_valid(&r));
  memset(&r, 0, sizeof r);
  CHECK(!guest_record_valid(&r));

  r = good;
  r.magic ^= 1;
  reseal(&r);
  CHECK(!guest_record_valid(&r));

  r = good;
  r.version++;
  reseal(&r);
  CHECK(!guest_record_valid(&r));

  r = good;
  r.image_crc ^= 1; // record CRC no longer matches
  CHECK(!guest_record_valid(&r));

  r = good;
  r.complete = 0xFFFFFFFFu;
  CHECK(!guest_record_valid(&r));
  r.complete = 0;
  CHECK(!guest_record_valid(&r));

  r = good;
  memset(r.path, 'a', sizeof r.path); // no NUL
  reseal(&r);
  CHECK(!guest_record_valid(&r));

  r = good;
  r.image_len = 0;
  reseal(&r);
  CHECK(!guest_record_valid(&r));
  r.image_len = GUEST_SLOT_SIZE;
  reseal(&r);
  CHECK(guest_record_valid(&r));
  r.image_len = GUEST_SLOT_SIZE + 1;
  reseal(&r);
  CHECK(!guest_record_valid(&r));
}

// Either program of the page stopping after any word leaves no record.
static void test_torn(void) {
  guest_record_t first;
  CHECK(guest_record_make(&first, PATH_A, 1, 1000, 1, 4096, 2, 0));
  guest_record_t second = first;
  guest_record_complete(&second);
  for (size_t words = 0; words < sizeof first / 4; words++) {
    guest_record_t r = erased_rec();
    memcpy(&r, &first, words * 4);
    CHECK(!guest_record_valid(&r));
    r = erased_rec();
    memcpy(&r, &second, words * 4);
    CHECK(!guest_record_valid(&r));
  }
}

#define T_FILE  0x5B961234u  // a computer's time
#define T_NORTC 0x5A210000u  // what PicoDeck stamps every file it writes with

static void test_match(void) {
  const guest_record_t r = complete_rec(PATH_A, 1);
  CHECK_EQ_INT(guest_record_match(&r, PATH_A, 1000, T_FILE, T_NORTC), GUEST_MATCH_FILE);
  CHECK_EQ_INT(guest_record_match(&r, "/PICO2-APPS/NES.UF2", 1000, T_FILE, T_NORTC),
               GUEST_MATCH_FILE);
  CHECK_EQ_INT(guest_record_match(&r, PATH_B, 1000, T_FILE, T_NORTC), GUEST_MATCH_NONE);
  CHECK_EQ_INT(guest_record_match(&r, "/pico2-apps/nes.uf", 1000, T_FILE, T_NORTC),
               GUEST_MATCH_NONE);
  CHECK_EQ_INT(guest_record_match(&r, PATH_A "x", 1000, T_FILE, T_NORTC), GUEST_MATCH_NONE);
  CHECK_EQ_INT(guest_record_match(&r, PATH_A, 1001, T_FILE, T_NORTC), GUEST_MATCH_NONE);
  CHECK_EQ_INT(guest_record_match(&r, PATH_A, 1000, T_FILE + 1, T_NORTC), GUEST_MATCH_NONE);

  // Only letters fold: '@' and '`' differ by the same bit.
  const guest_record_t at = complete_rec("/a@.uf2", 1);
  CHECK_EQ_INT(guest_record_match(&at, "/a`.uf2", 1000, T_FILE, T_NORTC), GUEST_MATCH_NONE);

  guest_record_t bad = r;
  bad.complete = 0xFFFFFFFFu;
  CHECK_EQ_INT(guest_record_match(&bad, PATH_A, 1000, T_FILE, T_NORTC), GUEST_MATCH_NONE);
  CHECK_EQ_INT(guest_record_match(&bad, PATH_A, 1000, T_NORTC, T_NORTC), GUEST_MATCH_NONE);
}

// A rebuilt program of the same size, written by PicoDeck both times, has the
// same path, size and time: only its contents tell.
static void test_match_time_unknown(void) {
  guest_record_t r;
  CHECK(guest_record_make(&r, PATH_A, 1, 1000, T_NORTC, 512, 0xCAFE, 0));
  guest_record_complete(&r);
  CHECK_EQ_INT(guest_record_match(&r, PATH_A, 1000, T_NORTC, T_NORTC), GUEST_MATCH_IMAGE);
  CHECK(guest_record_has_image(&r, 512, 0xCAFE));
  CHECK(!guest_record_has_image(&r, 512, 0xCAFF));
  CHECK(!guest_record_has_image(&r, 768, 0xCAFE));
  // Not another file, nor one with a real time.
  CHECK_EQ_INT(guest_record_match(&r, PATH_B, 1000, T_NORTC, T_NORTC), GUEST_MATCH_NONE);
  CHECK_EQ_INT(guest_record_match(&r, PATH_A, 1001, T_NORTC, T_NORTC), GUEST_MATCH_NONE);
  CHECK_EQ_INT(guest_record_match(&r, PATH_A, 1000, T_FILE, T_NORTC), GUEST_MATCH_NONE);
  // Installed from a computer's copy, then written again by PicoDeck.
  const guest_record_t host = complete_rec(PATH_A, 1);
  CHECK_EQ_INT(guest_record_match(&host, PATH_A, 1000, T_NORTC, T_NORTC), GUEST_MATCH_IMAGE);
  // No date at all is no time either.
  CHECK(guest_record_make(&r, PATH_A, 1, 1000, 0, 512, 0xCAFE, 0));
  guest_record_complete(&r);
  CHECK_EQ_INT(guest_record_match(&r, PATH_A, 1000, 0, T_NORTC), GUEST_MATCH_IMAGE);
  r.complete = 0;
  CHECK(!guest_record_has_image(&r, 512, 0xCAFE));
}

static void test_choose(void) {
  guest_record_t recs[2] = {erased_rec(), erased_rec()};
  CHECK_EQ_INT(guest_slot_choose(recs, PATH_A), 0);

  // The empty one, whichever it is.
  recs[0] = complete_rec(PATH_A, 5);
  CHECK_EQ_INT(guest_slot_choose(recs, PATH_B), 1);
  recs[1] = recs[0];
  recs[0] = erased_rec();
  CHECK_EQ_INT(guest_slot_choose(recs, PATH_B), 0);

  // The same file beats an empty slot, whatever its size and time were.
  CHECK_EQ_INT(guest_slot_choose(recs, PATH_A), 1);
  CHECK_EQ_INT(guest_slot_choose(recs, "/Pico2-Apps/Nes.uf2"), 1);

  // Else the oldest install.
  recs[0] = complete_rec(PATH_A, 5);
  recs[1] = complete_rec(PATH_B, 6);
  CHECK_EQ_INT(guest_slot_choose(recs, PATH_C), 0);
  CHECK_EQ_INT(guest_slot_choose(recs, PATH_B), 1);
  recs[0].seq = 7;
  reseal(&recs[0]);
  CHECK_EQ_INT(guest_slot_choose(recs, PATH_C), 1);

  // An invalid record's path does not count.
  recs[0] = complete_rec(PATH_A, 5);
  recs[1] = complete_rec(PATH_B, 6);
  recs[1].complete = 0xFFFFFFFFu;
  recs[0].complete = 0xFFFFFFFFu;
  CHECK_EQ_INT(guest_slot_choose(recs, PATH_B), 0);
}

static void test_seq(void) {
  guest_record_t recs[2] = {erased_rec(), erased_rec()};
  CHECK_EQ_U32(guest_next_seq(recs), 1);
  recs[1] = complete_rec(PATH_A, 41);
  CHECK_EQ_U32(guest_next_seq(recs), 42);
  recs[0] = complete_rec(PATH_B, 7);
  CHECK_EQ_U32(guest_next_seq(recs), 42);

  // Wrap: 0xFFFFFFFF then 0, and 0 is the newer.
  recs[0] = complete_rec(PATH_A, 0xFFFFFFFFu);
  recs[1] = erased_rec();
  CHECK_EQ_U32(guest_next_seq(recs), 0);
  recs[1] = complete_rec(PATH_B, 0);
  CHECK_EQ_U32(guest_next_seq(recs), 1);
  CHECK_EQ_INT(guest_slot_choose(recs, PATH_C), 0);
  recs[0] = complete_rec(PATH_A, 0);
  recs[1] = complete_rec(PATH_B, 0xFFFFFFFFu);
  CHECK_EQ_INT(guest_slot_choose(recs, PATH_C), 1);
}

int main(void) {
  test_layout();
  test_crc32();
  test_make();
  test_path_fit();
  test_invalid();
  test_torn();
  test_match();
  test_match_time_unknown();
  test_choose();
  test_seq();
  return check_report("test_guest_slot");
}
