// Unit tests for src/os/guest_write.c: the install sequence over a fake NOR
// flash that can lose power after (or in the middle of) any operation.
#include "guest_write.h"

#include "check.h"

#include <stdlib.h>

#define FLASH_SIZE 0x1000000u
#define OLD_PATH   "/pico2-apps/old.uf2"
#define NEW_PATH   "/pico2-apps/new.uf2"

typedef struct {
  uint8_t *mem;
  uint32_t ops;        // erase and program calls so far
  uint32_t cut_after;  // power is lost after this many
  bool torn;           // ... and the last of them only gets half way
  uint32_t bad_off;    // this byte never programs (0: none)
  uint32_t stuck_off;  // the sector here never erases (0: none)
  int slot;
  uint32_t outside;    // operations outside the slot and its record
  uint32_t erases, small_erases;
  uint32_t max_gap, last_done, total, calls;
  bool shown_first;    // the progress screen came before the first operation
} flash_t;

static flash_t s_f;
static uint8_t s_image[3 * GUEST_ERASE_BLOCK];
static _Alignas(4) uint8_t s_staging[GUEST_SECTOR_SIZE];

static void note_range(uint32_t off, uint32_t len) {
  uint32_t s = guest_slot_offset(s_f.slot), r = guest_record_offset(s_f.slot);
  bool in = (off >= s && off + len <= s + GUEST_SLOT_SIZE) ||
            (off >= r && off + len <= r + GUEST_SECTOR_SIZE);
  if (!in) s_f.outside++;
}

// How much of this operation happens.
static uint32_t powered(uint32_t len) {
  if (s_f.ops >= s_f.cut_after) return 0;
  s_f.ops++;
  return s_f.ops == s_f.cut_after && s_f.torn ? len / 2 : len;
}

static void f_erase(void *ctx, uint32_t off, uint32_t len) {
  (void)ctx;
  CHECK(off % GUEST_SECTOR_SIZE == 0 && len % GUEST_SECTOR_SIZE == 0 && len);
  note_range(off, len);
  s_f.erases++;
  if (len < GUEST_ERASE_BLOCK) s_f.small_erases++;
  if (off == s_f.stuck_off) return;
  if (off + len <= FLASH_SIZE) memset(s_f.mem + off, 0xFF, powered(len));
}

static void f_program(void *ctx, uint32_t off, const uint8_t *data, uint32_t len) {
  (void)ctx;
  CHECK(off % GUEST_PAGE_SIZE == 0 && len % GUEST_PAGE_SIZE == 0 && len);
  CHECK(data >= s_staging && data + len <= s_staging + sizeof s_staging);
  note_range(off, len);
  uint32_t n = powered(len);
  for (uint32_t i = 0; i < n; i++)
    if (off + i != s_f.bad_off) s_f.mem[off + i] &= data[i];
}

static void f_read(void *ctx, uint32_t off, void *dst, uint32_t len) {
  (void)ctx;
  memcpy(dst, s_f.mem + off, len);
}

static void f_progress(void *ctx, uint32_t done, uint32_t total) {
  (void)ctx;
  CHECK(done >= s_f.last_done && done <= total);
  if (done == 0 && s_f.ops == 0) s_f.shown_first = true;
  if (done - s_f.last_done > s_f.max_gap) s_f.max_gap = done - s_f.last_done;
  s_f.last_done = done;
  s_f.total = total;
  s_f.calls++;
}

static const guest_flash_ops_t k_ops = {f_erase, f_program, f_read, f_progress, NULL};

static const guest_record_t *rec_at(int slot) {
  return (const guest_record_t *)(s_f.mem + guest_record_offset(slot));
}

static bool s_saves;  // what the installed program is

static guest_record_t new_rec(uint32_t len) {
  guest_record_t r;
  CHECK(guest_record_make(&r, NEW_PATH, 9, 1000, 77, len,
                          guest_crc32(0, s_image, len), 0xF11Eu,
                          s_saves ? GUEST_FLAGS_SAVES : 0));
  return r;
}

// A flash where PicoDeck is 0xA5 and both slots hold an older guest.
static void reset(int slot) {
  uint8_t *mem = s_f.mem;
  memset(&s_f, 0, sizeof s_f);
  s_f.mem = mem;
  s_f.slot = slot;
  s_f.cut_after = UINT32_MAX;
  memset(mem, 0xFF, FLASH_SIZE);
  memset(mem, 0xA5, GUEST_SLOT0_OFFSET);
  for (int i = 0; i < GUEST_SLOT_COUNT; i++) {
    memset(mem + guest_slot_offset(i), 0x11, 2 * GUEST_ERASE_BLOCK);
    guest_record_t r;
    CHECK(guest_record_make(&r, OLD_PATH, (uint32_t)i + 1, 5, 5, 4096, 0, 0, 0));
    guest_record_complete(&r);
    memcpy(mem + guest_record_offset(i), &r, sizeof r);
  }
}

static guest_err_t install(int slot, uint32_t len, uint32_t *detail) {
  guest_record_t r = new_rec(len);
  s_f.last_done = 0;
  return guest_write_install(&k_ops, slot, s_image, &r, s_staging, detail);
}

// The whole slot after len bytes is as it was erased.
static bool rest_blank(int slot, uint32_t len) {
  const uint8_t *p = s_f.mem + guest_slot_offset(slot);
  for (uint32_t i = len; i < GUEST_SLOT_SIZE; i++)
    if (p[i] != 0xFF) return false;
  return true;
}

static bool image_there(int slot, uint32_t len) {
  return memcmp(s_f.mem + guest_slot_offset(slot), s_image, len) == 0;
}

static void test_happy(void) {
  // One page; a sector and a bit; exact and uneven numbers of blocks.
  static const uint32_t k_len[] = {256, 4096 + 256, GUEST_ERASE_BLOCK,
                                   2 * GUEST_ERASE_BLOCK + 512};
  for (int slot = 0; slot < GUEST_SLOT_COUNT; slot++) {
    for (unsigned i = 0; i < sizeof k_len / sizeof k_len[0]; i++) {
      reset(slot);
      uint32_t detail = 0;
      CHECK_EQ_INT(install(slot, k_len[i], &detail), GUEST_ERR_NONE);
      CHECK(image_there(slot, k_len[i]));
      CHECK_EQ_INT(guest_record_match(rec_at(slot), NEW_PATH, 1000, 77, 0), GUEST_MATCH_FILE);
      CHECK_EQ_U32(rec_at(slot)->image_len, k_len[i]);
      CHECK_EQ_U32(s_f.outside, 0);
      // The rest of the erased blocks is blank, not the old guest.
      CHECK_EQ_INT(s_f.mem[guest_slot_offset(slot) + k_len[i]],
                   k_len[i] % GUEST_ERASE_BLOCK || k_len[i] > GUEST_ERASE_BLOCK
                       ? 0xFF : 0x11);
      // Only the record is erased by the sector.
      CHECK_EQ_U32(s_f.small_erases, 1);
      CHECK_EQ_U32(s_f.erases, 1 + (k_len[i] + GUEST_ERASE_BLOCK - 1) / GUEST_ERASE_BLOCK);
      CHECK(s_f.max_gap <= GUEST_SECTOR_SIZE);
      CHECK_EQ_U32(s_f.last_done, s_f.total);
      CHECK(s_f.shown_first);
    }
  }
}

// A program that saves finds its slot blank, whatever was there.
static void test_whole_slot(void) {
  static const uint32_t k_len[] = {256, GUEST_ERASE_BLOCK, sizeof s_image};
  s_saves = true;
  for (int slot = 0; slot < GUEST_SLOT_COUNT; slot++) {
    for (unsigned i = 0; i < sizeof k_len / sizeof k_len[0]; i++) {
      reset(slot);
      // Files of an earlier program, up to the slot's last byte.
      memset(s_f.mem + guest_slot_offset(slot) + 0x100000, 0x22, 4096);
      s_f.mem[guest_slot_offset(slot) + GUEST_SLOT_SIZE - 1] = 0;
      uint32_t detail = 0;
      CHECK_EQ_INT(install(slot, k_len[i], &detail), GUEST_ERR_NONE);
      CHECK(image_there(slot, k_len[i]));
      CHECK(rest_blank(slot, k_len[i]));
      CHECK(guest_record_saves(rec_at(slot)));
      CHECK_EQ_U32(s_f.outside, 0);
      CHECK_EQ_U32(s_f.erases, 1 + GUEST_SLOT_SIZE / GUEST_ERASE_BLOCK);
      CHECK_EQ_U32(s_f.small_erases, 1);
      // The screen moves with every block erased.
      CHECK(s_f.max_gap <= GUEST_ERASE_BLOCK);
      CHECK(s_f.calls >= GUEST_SLOT_SIZE / GUEST_ERASE_BLOCK);
      CHECK_EQ_U32(s_f.last_done, s_f.total);
      CHECK(s_f.shown_first);
    }
  }
  s_saves = false;
}

// Saving program, then one that does not save, then another that does: the
// first one's files must not turn up in the last one's storage.
static void test_old_files_are_not_handed_on(void) {
  uint8_t *file = s_f.mem + guest_slot_offset(0) + 0x200000;
  uint32_t detail;
  reset(0);
  s_saves = true;
  CHECK_EQ_INT(install(0, 4096, &detail), GUEST_ERR_NONE);
  memset(file, 0x33, 4096);
  s_saves = false;
  CHECK_EQ_INT(install(0, 4096, &detail), GUEST_ERR_NONE);
  CHECK_EQ_INT(file[0], 0x33);  // only what it needs is erased for this one
  CHECK(!guest_record_saves(rec_at(0)));
  s_saves = true;
  CHECK_EQ_INT(install(0, 4096, &detail), GUEST_ERR_NONE);
  CHECK(rest_blank(0, 4096));
  s_saves = false;
}

// Storage that would not erase is a failed copy: the program would take what
// is left there for its own files.
static void test_storage_that_does_not_erase(void) {
  s_saves = true;
  static const uint32_t k_at[] = {GUEST_ERASE_BLOCK, GUEST_SLOT_SIZE - GUEST_ERASE_BLOCK};
  for (unsigned i = 0; i < 2; i++) {
    reset(1);
    s_f.stuck_off = guest_slot_offset(1) + k_at[i];
    s_f.mem[s_f.stuck_off + GUEST_ERASE_BLOCK - 1] = 0x7F;
    uint32_t detail = 0;
    CHECK_EQ_INT(install(1, 4096, &detail), GUEST_ERR_VERIFY);
    CHECK_EQ_U32(detail, s_f.stuck_off);
    CHECK(!guest_record_valid(rec_at(1)));
    CHECK(guest_record_valid(rec_at(0)));
  }
  s_saves = false;
}

static void test_leaves_the_rest_alone(void) {
  reset(1);
  uint8_t *before = malloc(FLASH_SIZE);
  memcpy(before, s_f.mem, FLASH_SIZE);
  uint32_t detail;
  CHECK_EQ_INT(install(1, sizeof s_image, &detail), GUEST_ERR_NONE);
  uint32_t rec = guest_record_offset(1);
  CHECK(memcmp(before, s_f.mem, guest_slot_offset(1)) == 0);
  CHECK(memcmp(before + guest_slot_offset(1) + GUEST_SLOT_SIZE,
               s_f.mem + guest_slot_offset(1) + GUEST_SLOT_SIZE,
               rec - (guest_slot_offset(1) + GUEST_SLOT_SIZE)) == 0);
  CHECK(memcmp(before + rec + GUEST_SECTOR_SIZE, s_f.mem + rec + GUEST_SECTOR_SIZE,
               FLASH_SIZE - rec - GUEST_SECTOR_SIZE) == 0);
  free(before);
}

static void test_verify_failure(void) {
  reset(0);
  s_f.bad_off = guest_slot_offset(0) + 5000;
  uint32_t detail = 0;
  CHECK_EQ_INT(install(0, 2 * 4096, &detail), GUEST_ERR_VERIFY);
  CHECK_EQ_U32(detail, guest_slot_offset(0));
  CHECK(!guest_record_valid(rec_at(0)));

  // The record itself.
  reset(0);
  s_f.bad_off = guest_record_offset(0) + 40;
  CHECK_EQ_INT(install(0, 4096, &detail), GUEST_ERR_VERIFY);
  CHECK_EQ_U32(detail, guest_record_offset(0));
  CHECK(!guest_record_valid(rec_at(0)));
}

// A record that would not go must not end up vouching for another image.
static void test_record_that_does_not_erase(void) {
  reset(0);
  s_f.stuck_off = guest_record_offset(0);
  uint32_t detail = 0;
  CHECK_EQ_INT(install(0, 4096, &detail), GUEST_ERR_VERIFY);
  CHECK_EQ_U32(detail, guest_record_offset(0));
  CHECK_EQ_INT(s_f.mem[guest_slot_offset(0)], 0x11);
}

static void power_cut(void) {
  const uint32_t len = GUEST_ERASE_BLOCK + 3 * 4096;
  reset(0);
  uint32_t detail;
  CHECK_EQ_INT(install(0, len, &detail), GUEST_ERR_NONE);
  const uint32_t total = s_f.ops;
  CHECK(total > 20);
  uint32_t valid = 0;
  for (int torn = 0; torn < 2; torn++) {
    for (uint32_t cut = 1; cut <= total; cut++) {
      reset(0);
      s_f.cut_after = cut;
      s_f.torn = torn;
      (void)install(0, len, &detail);
      if (guest_record_valid(rec_at(0))) {
        valid++;
        CHECK_STR(rec_at(0)->path, NEW_PATH);
        CHECK(image_there(0, len));
        CHECK(!s_saves || rest_blank(0, len));
      }
      CHECK(guest_record_valid(rec_at(1)));
      CHECK_EQ_U32(s_f.outside, 0);
    }
  }
  CHECK_EQ_U32(valid, 1);  // only when nothing was cut
}

static void test_power_cut(void) {
  power_cut();
  s_saves = true;
  power_cut();
  s_saves = false;
}

static void test_guard(void) {
  const uint32_t s0 = guest_slot_offset(0), s1 = guest_slot_offset(1);
  CHECK(guest_write_allowed(0, s0, GUEST_SLOT_SIZE));
  CHECK(guest_write_allowed(1, s1, GUEST_SLOT_SIZE));
  CHECK(guest_write_allowed(0, s1 - 4096, 4096));
  CHECK(guest_write_allowed(0, guest_record_offset(0), 4096));
  CHECK(guest_write_allowed(1, guest_record_offset(1), 256));

  CHECK(!guest_write_allowed(0, 0, 4096));
  CHECK(!guest_write_allowed(0, s0 - 4096, 4096));
  CHECK(!guest_write_allowed(0, s0 - 4096, 8192));
  CHECK(!guest_write_allowed(0, s1, 4096));
  CHECK(!guest_write_allowed(1, s0, 4096));
  CHECK(!guest_write_allowed(0, s1 - 4096, 8192));
  CHECK(!guest_write_allowed(0, guest_record_offset(1), 4096));
  CHECK(!guest_write_allowed(1, guest_record_offset(0), 8192));
  CHECK(!guest_write_allowed(0, guest_record_offset(0), 8192));
  CHECK(!guest_write_allowed(0, s0, 0));
  CHECK(!guest_write_allowed(0, s0 + 4096, 0xFFFFF000u));  // wraps
  CHECK(!guest_write_allowed(-1, 0, 4096));                // "slot -1" is PicoDeck
  CHECK(!guest_write_allowed(-1, guest_record_offset(-1), 4096));
  CHECK(!guest_write_allowed(2, guest_slot_offset(2), 4096));
  CHECK(!guest_write_allowed(0x7FFFFFFF, s0, 4096));
}

// A caller's mistake never reaches the flash.
static void test_bad_arguments(void) {
  static const int k_slots[] = {-1, 2, 1023};
  for (unsigned i = 0; i < 3; i++) {
    reset(0);
    uint32_t detail;
    CHECK_EQ_INT(install(k_slots[i], 4096, &detail), GUEST_ERR_REFUSED);
    CHECK_EQ_U32(s_f.ops, 0);
  }
  static const uint32_t k_lens[] = {0, GUEST_SLOT_SIZE + 256, 0xFFFFFF00u};
  for (unsigned i = 0; i < 3; i++) {
    reset(0);
    guest_record_t r = new_rec(4096);
    r.image_len = k_lens[i];
    uint32_t detail;
    CHECK_EQ_INT(guest_write_install(&k_ops, 0, s_image, &r, s_staging, &detail),
                 GUEST_ERR_REFUSED);
    CHECK_EQ_U32(s_f.ops, 0);
  }
}

int main(void) {
  s_f.mem = malloc(FLASH_SIZE);
  for (uint32_t i = 0; i < sizeof s_image; i++)
    s_image[i] = (uint8_t)(i * 31 + (i >> 8) * 7);
  test_happy();
  test_whole_slot();
  test_old_files_are_not_handed_on();
  test_storage_that_does_not_erase();
  test_leaves_the_rest_alone();
  s_saves = true;
  test_leaves_the_rest_alone();
  s_saves = false;
  test_verify_failure();
  test_record_that_does_not_erase();
  test_power_cut();
  test_guard();
  test_bad_arguments();
  free(s_f.mem);
  return check_report("test_guest_write");
}
