// Unit tests for src/os/guest_image.c: what goes into a slot, and whether a
// slot already holds it, with the hardware tests' real guests.
#include "guest_image.h"

#include "check.h"
#include "uf2_patch.h"
#include "uf2_stub.h"

#include <stdlib.h>

#define FIXTURES PICODECK_ROOT "/tests/e2e/fixtures/uf2_guest/"
#define FILE_A   "/pico2-apps/a.uf2"

static uint8_t *s_file, *s_img, *s_was;  // as loaded; worked on; before a call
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

static uf2_err_t adapt(guest_image_t *g, int slot, uint32_t mode, uint32_t clkdiv) {
  memset(s_img, 0xFF, UF2_SLOT_SIZE);
  memcpy(s_img, s_file, s_len);
  return guest_image_adapt(g, s_img, s_len, UF2_SLOT_SIZE, slot, mode, clkdiv);
}

static guest_record_t record(const guest_image_t *g) {
  guest_record_t r;
  CHECK(guest_record_make(&r, FILE_A, 1, 1000, 77, g->len, g->crc,
                          guest_image_flags(g)));
  guest_record_complete(&r);
  return r;
}

static bool in_slot(guest_image_t *g, const guest_record_t *r, const char *path,
                    guest_match_t m) {
  guest_image_t was = *g;
  memcpy(s_was, s_img, UF2_SLOT_SIZE);
  bool yes = guest_image_in_slot(g, s_img, UF2_SLOT_SIZE, r, path, m);
  CHECK(memcmp(s_was, s_img, UF2_SLOT_SIZE) == 0);
  CHECK(was.len == g->len && was.crc == g->crc && was.mode == g->mode &&
        was.clkdiv == g->clkdiv && was.saves == g->saves);
  return yes;
}

// Byte for byte what the file holds.
static void test_a_program_that_does_not_save(void) {
  load(FIXTURES "guest.uf2");
  guest_image_t g;
  CHECK_EQ_INT(adapt(&g, 1, 3, 3), UF2_OK);
  CHECK(!g.saves);
  CHECK_EQ_U32(g.len, s_len);
  CHECK(memcmp(s_img, s_file, s_len) == 0);
  CHECK_EQ_U32(g.crc, guest_crc32(0, s_file, s_len));
  CHECK_EQ_U32(guest_image_flags(&g), 0);
  guest_record_t r = record(&g);
  CHECK(in_slot(&g, &r, FILE_A, GUEST_MATCH_IMAGE));
  CHECK(!in_slot(&g, &r, FILE_A, GUEST_MATCH_NONE));
}

static void test_a_program_that_saves(void) {
  for (int full = 0; full < 2; full++) {
    load(FIXTURES "guest_save.uf2");
    if (full) fill_sector();
    for (int slot = 0; slot < GUEST_SLOT_COUNT; slot++) {
      guest_image_t g;
      CHECK_EQ_INT(adapt(&g, slot, 3, 6), UF2_OK);
      CHECK(g.saves);
      CHECK_EQ_U32(g.len, full ? s_len : s_len + UF2_PAGE_SIZE);
      CHECK_EQ_U32(g.crc, guest_crc32(0, s_img, g.len));
      CHECK_EQ_U32(guest_image_flags(&g), guest_flags_saves(3, 6));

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

static void test_in_slot(void) {
  for (int full = 0; full < 2; full++) {
    load(FIXTURES "guest_save.uf2");
    if (full) fill_sector();
    guest_image_t g;
    CHECK_EQ_INT(adapt(&g, 0, 3, 3), UF2_OK);
    const guest_record_t r = record(&g);
    CHECK(in_slot(&g, &r, FILE_A, GUEST_MATCH_IMAGE));
    CHECK(in_slot(&g, &r, FILE_A, GUEST_MATCH_NONE));  // the same, redated
    CHECK(!in_slot(&g, &r, "/pico2-apps/b.uf2", GUEST_MATCH_NONE));

    // This boot found other words than the one that copied it.
    CHECK_EQ_INT(adapt(&g, 0, 2, 12), UF2_OK);
    CHECK(g.crc != r.image_crc);
    CHECK(in_slot(&g, &r, FILE_A, GUEST_MATCH_IMAGE));
    CHECK(!in_slot(&g, &r, "/pico2-apps/b.uf2", GUEST_MATCH_NONE));
    // Words that cannot be right are not tried.
    guest_record_t odd = r;
    odd.flags = guest_flags_saves(3, 0);
    odd.crc = guest_crc32(0, &odd, offsetof(guest_record_t, crc));
    CHECK(!in_slot(&g, &odd, FILE_A, GUEST_MATCH_IMAGE));

    // Patched for the other slot it is another image.
    CHECK_EQ_INT(adapt(&g, 1, 3, 3), UF2_OK);
    CHECK(!in_slot(&g, &r, FILE_A, GUEST_MATCH_IMAGE));

    // A changed file is not in the slot, whichever words are tried.
    for (uint32_t clkdiv = 3; clkdiv < 5; clkdiv++) {
      s_file[0x400] ^= 1;
      CHECK_EQ_INT(adapt(&g, 0, 3, clkdiv), UF2_OK);
      CHECK(!in_slot(&g, &r, FILE_A, GUEST_MATCH_IMAGE));
      s_file[0x400] ^= 1;
    }
  }
}

static void test_refusals(void) {
  guest_image_t g;
  load(FIXTURES "guest_save.uf2");
  // No room for the stub's page: the caller tries again with a larger buffer.
  memcpy(s_img, s_file, s_len);
  CHECK_EQ_INT(guest_image_adapt(&g, s_img, s_len, s_len, 0, 3, 3), UF2_ERR_NO_MEMORY);
  // A writer the patcher does not know: movw r0, "RE" on its own.
  load(FIXTURES "guest.uf2");
  static const uint8_t k_lookup[] = {0x44, 0xf2, 0x52, 0x50};
  memcpy(s_file + 0x400, k_lookup, sizeof k_lookup);
  CHECK_EQ_INT(adapt(&g, 0, 3, 3), UF2_ERR_WRITER_UNKNOWN);
}

int main(void) {
  s_file = malloc(UF2_SLOT_SIZE);
  s_img = malloc(UF2_SLOT_SIZE);
  s_was = malloc(UF2_SLOT_SIZE);
  test_a_program_that_does_not_save();
  test_a_program_that_saves();
  test_in_slot();
  test_refusals();
  free(s_file);
  free(s_img);
  free(s_was);
  return check_report("test_guest_image");
}
