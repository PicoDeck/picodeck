// Unit tests for src/os/guest_image.c: what goes into a slot, and whether a
// slot already holds it, with the hardware tests' real guests.
#include "guest_image.h"

#include "check.h"
#include "uf2_patch.h"
#include "uf2_stub.h"

#include <stdlib.h>

#define FIXTURES PICODECK_ROOT "/tests/e2e/fixtures/uf2_guest/"
#define FILE_A   "/pico2-apps/a.uf2"

static uint8_t *s_file, *s_img, *s_was;  // as loaded; worked on; expected
static uint32_t s_len;

static void load(const char *name) {
  uint8_t block[UF2_BLOCK_SIZE];
  uf2_plan_t *plan = malloc(sizeof *plan);
  FILE *f = fopen(name, "rb");
  CHECK(f != NULL);
  if (!f) exit(1);
  uf2_plan_init(plan);
  while (fread(block, 1, sizeof block, f) == sizeof block)
    CHECK_EQ_INT(uf2_plan_block(plan, block, s_file, UF2_SLOT_SIZE), UF2_OK);
  fclose(f);
  CHECK_EQ_INT(uf2_plan_finish(plan, s_file), UF2_OK);
  s_len = plan->image_len;
  free(plan);
}

static uint32_t wd(const uint8_t *img, uint32_t off) {
  uint32_t v;
  memcpy(&v, img + off, 4);
  return v;
}

// Moves the end block so that the image fills its last sector, with just room
// for the stub after it: then the stub goes inside the image.
static void fill_sector(void) {
  uint32_t def = 0x100, len = (s_len + 4095) & ~4095u;
  while (wd(s_file, def) != 0xffffded3u) def += 4;
  uint32_t end = def + wd(s_file, def + 12), to = len - UF2_STUB_BYTES - 20;
  uint8_t block[20];
  memcpy(block, s_file + end, 20);
  memset(s_file + end, 0xA5, len - end);
  memset(s_file + to, 0, len - to);
  memcpy(s_file + to, block, 20);
  uint32_t link = to - def, back = def - to;
  memcpy(s_file + def + 12, &link, 4);
  memcpy(s_file + to + 12, &back, 4);
  s_len = len;
}

// As the runner does it: the file as loaded, for the slot that rec is of.
static uf2_err_t prepare(guest_image_t *g, int slot, const guest_record_t *rec,
                         const char *path, guest_match_t m) {
  memset(s_img, 0xFF, UF2_SLOT_SIZE);
  memcpy(s_img, s_file, s_len);
  return guest_image_prepare(g, s_img, s_len, UF2_SLOT_SIZE, slot, 3, 6, rec,
                             path, m);
}

static guest_record_t erased(void) {
  guest_record_t r;
  memset(&r, 0xFF, sizeof r);
  return r;
}

static uf2_err_t first_copy(guest_image_t *g, int slot) {
  const guest_record_t none = erased();
  return prepare(g, slot, &none, FILE_A, GUEST_MATCH_NONE);
}

static guest_record_t record(const guest_image_t *g) {
  guest_record_t r;
  CHECK(guest_record_make(&r, FILE_A, 1, 1000, 77, g->len, g->crc, g->file_crc,
                          guest_image_flags(g)));
  guest_record_complete(&r);
  return r;
}

static void reseal(guest_record_t *r) {
  r->crc = guest_crc32(0, r, offsetof(guest_record_t, crc));
}

// Byte for byte what the file holds.
static void test_a_program_that_does_not_save(void) {
  load(FIXTURES "guest.uf2");
  guest_image_t g;
  CHECK_EQ_INT(first_copy(&g, 1), UF2_OK);
  CHECK(!g.saves && !g.there);
  CHECK_EQ_U32(g.len, s_len);
  CHECK(memcmp(s_img, s_file, s_len) == 0);
  CHECK_EQ_U32(g.crc, guest_crc32(0, s_file, s_len));
  CHECK_EQ_U32(g.file_crc, g.crc);
  CHECK_EQ_U32(guest_image_flags(&g), 0);

  guest_record_t r = record(&g);
  for (int stage1 = 0; stage1 < 2; stage1++) {
    CHECK_EQ_INT(prepare(&g, 1, &r, FILE_A, GUEST_MATCH_IMAGE), UF2_OK);
    CHECK(g.there);
    CHECK_EQ_INT(prepare(&g, 1, &r, FILE_A, GUEST_MATCH_NONE), UF2_OK);
    CHECK(!g.there);
    r.file_crc = 0;  // as stage 1 firmware left it
    reseal(&r);
  }
  s_file[0x400] ^= 1;
  CHECK_EQ_INT(prepare(&g, 1, &r, FILE_A, GUEST_MATCH_IMAGE), UF2_OK);
  CHECK(!g.there);
}

static void test_a_program_that_saves(void) {
  for (int full = 0; full < 2; full++) {
    load(FIXTURES "guest_save.uf2");
    if (full) fill_sector();
    for (int slot = 0; slot < GUEST_SLOT_COUNT; slot++) {
      guest_image_t g;
      CHECK_EQ_INT(first_copy(&g, slot), UF2_OK);
      CHECK(g.saves && !g.there);
      CHECK_EQ_U32(g.len, full ? s_len : s_len + UF2_PAGE_SIZE);
      CHECK_EQ_U32(g.crc, guest_crc32(0, s_img, g.len));
      CHECK_EQ_U32(g.file_crc, guest_crc32(0, s_file, s_len));
      CHECK_EQ_U32(guest_image_flags(&g), GUEST_FLAGS_SAVES);

      // The two steps by hand, in their order.
      uint8_t *want = s_was;
      uint32_t len = s_len;
      memset(want, 0xFF, UF2_SLOT_SIZE);
      memcpy(want, s_file, s_len);
      CHECK_EQ_INT(uf2_patch_flash_writers(want, len, guest_slot_offset(slot)), UF2_OK);
      CHECK_EQ_INT(uf2_add_start_stub(want, &len, UF2_SLOT_SIZE, 3, 6), UF2_OK);
      CHECK(memcmp(s_img, want, UF2_SLOT_SIZE) == 0);
    }
  }
}

// Whatever this firmware's patcher and stub would make of it, a program that
// saves is recognised by its file, and starts: its files depend on it.
static void test_there(void) {
  load(FIXTURES "guest_save.uf2");
  guest_image_t g;
  CHECK_EQ_INT(first_copy(&g, 0), UF2_OK);
  guest_record_t r = record(&g);
  r.image_crc ^= 0x1234;  // made by another release
  r.image_len += 256;
  r.flags = GUEST_FLAG_SAVES | 77u << 8;
  reseal(&r);
  CHECK_EQ_INT(prepare(&g, 0, &r, FILE_A, GUEST_MATCH_IMAGE), UF2_OK);
  CHECK(g.there);
  CHECK_EQ_INT(prepare(&g, 0, &r, FILE_A, GUEST_MATCH_NONE), UF2_OK);  // redated
  CHECK(g.there);

  CHECK_EQ_INT(prepare(&g, 0, &r, "/pico2-apps/b.uf2", GUEST_MATCH_NONE), UF2_OK);
  CHECK(!g.there);
  // A real change: the image to be written is ready, and the user is asked.
  s_file[0x400] ^= 1;
  CHECK_EQ_INT(prepare(&g, 0, &r, FILE_A, GUEST_MATCH_IMAGE), UF2_OK);
  CHECK(!g.there && g.saves);
  CHECK_EQ_U32(g.crc, guest_crc32(0, s_img, g.len));
  CHECK_EQ_INT(guest_slot_loss(&r, FILE_A), GUEST_LOSS_OWN);
}

// movw r0, "RE" on its own: a writer the patcher does not know.
static void add_unknown_writer(void) {
  static const uint8_t k_lookup[] = {0x44, 0xf2, 0x52, 0x50};
  memcpy(s_file + 0x400, k_lookup, sizeof k_lookup);
}

static void test_refusals(void) {
  guest_image_t g;
  guest_record_t r = erased();
  load(FIXTURES "guest_save.uf2");
  // No room for the stub's page: the caller tries again with a larger buffer.
  memcpy(s_img, s_file, s_len);
  CHECK_EQ_INT(guest_image_prepare(&g, s_img, s_len, s_len, 0, 3, 3, &r, FILE_A,
                                   GUEST_MATCH_NONE), UF2_ERR_NO_MEMORY);

  load(FIXTURES "guest.uf2");
  add_unknown_writer();
  CHECK_EQ_INT(first_copy(&g, 0), UF2_ERR_WRITER_UNKNOWN);
  // But an earlier release knew it and copied it: it still starts.
  CHECK(guest_record_make(&r, FILE_A, 1, 1000, 77, s_len + 256, 0x1234,
                          guest_crc32(0, s_file, s_len), GUEST_FLAGS_SAVES));
  guest_record_complete(&r);
  CHECK_EQ_INT(prepare(&g, 0, &r, FILE_A, GUEST_MATCH_IMAGE), UF2_OK);
  CHECK(g.there);
  // Not if it went in unpatched, as a program that does not save.
  CHECK(guest_record_make(&r, FILE_A, 1, 1000, 77, s_len,
                          guest_crc32(0, s_file, s_len),
                          guest_crc32(0, s_file, s_len), 0));
  guest_record_complete(&r);
  CHECK_EQ_INT(prepare(&g, 0, &r, FILE_A, GUEST_MATCH_IMAGE), UF2_ERR_WRITER_UNKNOWN);
  CHECK(!g.there);
}

int main(void) {
  s_file = malloc(UF2_SLOT_SIZE);
  s_img = malloc(UF2_SLOT_SIZE);
  s_was = malloc(UF2_SLOT_SIZE);
  test_a_program_that_does_not_save();
  test_a_program_that_saves();
  test_there();
  test_refusals();
  free(s_file);
  free(s_img);
  free(s_was);
  return check_report("test_guest_image");
}
