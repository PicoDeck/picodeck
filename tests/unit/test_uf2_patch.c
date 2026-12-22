// Unit tests for src/os/uf2_patch.c: hand-assembled flash writers, patched and
// then run on a small interpreter (flash_writer_image.h).
//
//   test_uf2_patch      every single-bit change, and a sample of the others
//   test_uf2_patch all  every value of every halfword (minutes)
#include "uf2_patch.h"

#include "check.h"
#include "flash_writer_image.h"

#define SLOT0 0x400000u
#define SLOT1 0x800000u

static fw_image_t s_f;     // the image under test
static uint8_t s_was[FW_LEN];

static uf2_err_t run(uint32_t slot) {
  memcpy(s_was, s_f.img, FW_LEN);
  return uf2_patch_flash_writers(s_f.img, s_f.len, slot);
}

static bool untouched(void) { return memcmp(s_was, s_f.img, FW_LEN) == 0; }

// The image as it stands is refused, and left alone.
#define REFUSED() do { \
  CHECK_EQ_INT(run(SLOT0), UF2_ERR_WRITER_UNKNOWN); CHECK(untouched()); } while (0)

// Refused after the edits, in all shapes; the edits see i (shape) and s.
#define REFUSE_IF(...) do { for (int i = 0; i < 3; i++) { \
  const fw_shape_t *s = &fw_shapes[i]; (void)s; \
  fw_build(&s_f, s); __VA_ARGS__; REFUSED(); } } while (0)

#define PUT(at, v) fw_put(s_f.img, (at), (v))
#define APPEND(v)  fw_emit(&s_f, (v))

static void append_word(uint32_t v) {
  if (s_f.len & 2)
    APPEND(0xbf00);
  APPEND(v & 0xffff);
  APPEND(v >> 16);
}

static void test_patches_each_shape(void) {
  for (int i = 0; i < 3; i++) {
    for (uint32_t slot = SLOT0; slot <= SLOT1; slot += SLOT0) {
      fw_build(&s_f, &fw_shapes[i]);
      CHECK_EQ_INT(run(slot), UF2_OK);
      uint32_t off = fw_shapes[i].off, cnt = fw_shapes[i].cnt;
      for (int k = 0; k < 2; k++) {
        const uint8_t *img = s_f.img;
        uint32_t p = s_f.patch[k];
        CHECK_EQ_U32(fw_get(img, p), 0xea40u | off);  // orr.w r1, off, cnt
        CHECK_EQ_U32(fw_get(img, p + 2), 0x0100u | cnt);
        CHECK_EQ_U32(fw_get(img, p + 4), 0x0dc9u);    // lsrs r1, r1, #23
        CHECK_EQ_U32(fw_get(img, p + 6) & 0xff00u, 0xd100u);  // bne
        CHECK_EQ_U32(fw_get(img, p + 8), 0xf500u | off);  // add.w off, #slot
        CHECK_EQ_U32(fw_get(img, p + 10),
                     (slot == SLOT0 ? 0x80u : 0u) | off << 8);
        CHECK_EQ_U32(fw_get(img, p + 12), 0x2104u);   // movs r1, #4
        memcpy(s_was + p, img + p, UF2_PATCH_BYTES);
      }
      CHECK(untouched());  // but for the two sequences
      CHECK(fw_all_behave(&s_f, slot, 0x400000));
      REFUSED();           // a second time
    }
  }
}

// Why the patch checks the arguments again: the SDK's own check lets a sum
// that wraps through.
static void test_the_unpatched_check_wraps(void) {
  for (int i = 0; i < 3; i++) {
    fw_build(&s_f, &fw_shapes[i]);
    fw_run_t r = fw_call(s_f.img, s_f.len, s_f.entry[0], s_f.veneer,
                         0xfffff000u, 0x2000, 0);
    CHECK(r.end == FW_RETURNED && r.calls == 1);
    CHECK_EQ_U32(r.arg[0], 0xfffff000u);
    r = fw_call(s_f.img, s_f.len, s_f.entry[0], s_f.veneer, 0x3ff000, 0x2000, 0);
    CHECK(r.end == FW_ASSERTED);
  }
}

static void test_smaller_flash(void) {
  for (int i = 0; i < 3; i++) {
    fw_build(&s_f, &fw_shapes[i]);
    for (int k = 0; k < 2; k++)
      PUT(s_f.bound[k] + 2, 0x1f00);  // cmp.w r3, #0x200000
    CHECK_EQ_INT(run(SLOT1), UF2_OK);
    CHECK(fw_all_behave(&s_f, SLOT1, 0x200000));
  }
}

static void test_arguments(void) {
  static const uint32_t bad[] = {0, 1, 0x1000, 0x3ff000, 0x401000, 0x600000,
                                 0xc00000, 0x1000000, 0xffffffff};
  fw_build(&s_f, &fw_shapes[0]);
  for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
    CHECK_EQ_INT(run(bad[i]), UF2_ERR_WRITER_UNKNOWN);
    CHECK(untouched());
  }
  CHECK_EQ_INT(uf2_patch_flash_writers(s_f.img, 0, SLOT0),
               UF2_ERR_WRITER_UNKNOWN);
  for (int i = 0; i < 3; i++) {  // cut short anywhere
    fw_build(&s_f, &fw_shapes[i]);
    memcpy(s_was, s_f.img, FW_LEN);
    for (uint32_t len = 0; len < s_f.end[1]; len++)
      CHECK_EQ_INT(uf2_patch_flash_writers(s_f.img, len, SLOT0),
                   UF2_ERR_WRITER_UNKNOWN);
    CHECK(untouched());
  }
}

static void test_refuses_the_bound(void) {
  for (int k = 0; k < 2; k++) {
    REFUSE_IF(PUT(s_f.bound[k], 0xf1b3); PUT(s_f.bound[k] + 2, 0x7f80));  // 16 MB
    REFUSE_IF(PUT(s_f.bound[k] + 2, 0x0f00));  // 8 MB
    REFUSE_IF(PUT(s_f.bound[k] + 2, 0x1f00));  // 2 MB, in one only
    // Compiled out: every instruction of it a harmless one.
    REFUSE_IF(PUT(s_f.bound[k] - 2, 0x2300); PUT(s_f.bound[k], 0x2300);
              PUT(s_f.bound[k] + 2, 0x2300));
  }
  // 16 MB in both.
  REFUSE_IF(for (int k = 0; k < 2; k++) {
    PUT(s_f.bound[k], 0xf1b3); PUT(s_f.bound[k] + 2, 0x7f80); });
  // Built without PICO_FLASH_SIZE_BYTES: no sum, comparison or branch at all.
  REFUSE_IF(for (int k = 0; k < 2; k++) {
    uint32_t at = s_f.bound[k] - 2, n = 8;
    memmove(s_f.img + at, s_f.img + at + n, s_f.len - at - n); });
}

static void test_refuses_other_failures(void) {
  // A failure call that may return is no bounds check.
  REFUSE_IF(PUT(FW_HARD, 0x4770));
  REFUSE_IF(s_f.img[FW_TEXT] = 'h');
  REFUSE_IF(s_f.img[FW_TEXT + 11] = '!');
  REFUSE_IF(PUT(FW_HARD + 4, 0xbf00));
  REFUSE_IF(PUT(s_f.veneer, 0x4770));
  REFUSE_IF(PUT(s_f.veneer + (s->long_veneer ? 12 : 4), FW_HARD));  // not Thumb
  REFUSE_IF(PUT(s_f.veneer + (s->long_veneer ? 14 : 6), 0x2000));   // in RAM
}

static void test_refuses_other_writers(void) {
  static const uint32_t movw[][2] = {
      {0xf244, 0x5052}, {0xf245, 0x0052}, {0xf644, 0x7046},  // RE, RP, FO
      {0xf244, 0x1046}, {0xf244, 0x2045},                    // FA, EB
      {0xf244, 0x6049}, {0xf645, 0x0045},                    // IF, EX
  };
  for (unsigned n = 0; n < sizeof(movw) / sizeof(movw[0]); n++)
    for (uint32_t rd = 0; rd < 13; rd++)
      REFUSE_IF(APPEND(movw[n][0]); APPEND(movw[n][1] | rd << 8));
  static const uint32_t words[] = {0x4552, 0x5052, 0x4f46, 0x4146, 0x4245,
                                   0x4649, 0x5845, 0x400d0004, 0x400d1000,
                                   0x400d2000, 0x400d3000};
  for (unsigned n = 0; n < sizeof(words) / sizeof(words[0]); n++)
    REFUSE_IF(append_word(words[n]));
  // A table of 16-bit codes, at either alignment.
  static const uint32_t pairs[][2] = {
      {0x4552, 0x5052}, {0x5052, 0x4552}, {0x4552, 0x4346}, {0x4346, 0x5052},
      {0x4649, 0x5845}, {0x4f46, 0x4346}, {0x4146, 0x4552}, {0x4245, 0x4649}};
  for (unsigned n = 0; n < sizeof(pairs) / sizeof(pairs[0]); n++)
    for (int shift = 0; shift < 2; shift++)
      REFUSE_IF(if ((s_f.len >> 1 & 1) != (unsigned)shift) APPEND(0xbf00);
                APPEND(pairs[n][0]); APPEND(pairs[n][1]); APPEND(0x1234));
  // What the save and restore helpers of every guest have is fine.
  fw_build(&s_f, &fw_shapes[0]);
  append_word(0x400d0000);
  CHECK_EQ_INT(run(SLOT0), UF2_OK);
}

static void test_refuses_a_missing_function(void) {
  REFUSE_IF(s_f.len = s_f.entry[1]);
  REFUSE_IF(memset(s_f.img + s_f.entry[0], 0, s_f.end[0] - s_f.entry[0]));
}

static void test_refuses_reuse_of_the_offset(void) {
  for (int k = 0; k < 2; k++) {
    uint32_t c = 0;
    // Another register gets it: mov r1, off in place of mov r1, count/data.
    REFUSE_IF(c = s_f.call[k] - 4; PUT(c, 0x4601 | s->off << 3));
    // Saved twice, the second time in place of the count.
    REFUSE_IF(PUT(s_f.save[k] + 2, 0x4600 | (s->cnt & 8) << 4 | (s->cnt & 7)));
    // Never saved: read from r0 at the end.
    REFUSE_IF(PUT(s_f.save[k], 0xbf00));
    // The call's r0 from elsewhere, or not set.
    REFUSE_IF(PUT(s_f.call[k] - 2, 0x4600 | s->cnt << 3));
    REFUSE_IF(PUT(s_f.call[k] - 2, 0xbf00));
    // Overwritten between the patch and the call.
    REFUSE_IF(PUT(s_f.patch[k] + 22, 0x4600 | (s->off & 8) << 4 | (s->off & 7)));
    // Used after the call: the cache flush takes it as its function.
    REFUSE_IF(PUT(s_f.call[k] + 2, 0x4780 | s->off << 3));
  }
}

static void test_refuses_branches_in(void) {
  for (int k = 0; k < 2; k++) {
    for (uint32_t to = 2; to < 0x90; to += 2) {
      // Not right behind the failure call, where a branch back is normal.
      REFUSE_IF(APPEND(0xbf00); fw_emit_bl(&s_f, s_f.entry[k] + to));
      REFUSE_IF(  // b.w
          APPEND(0xbf00); uint32_t at = s_f.len; fw_emit_bl(&s_f, s_f.entry[k] + to);
          PUT(at + 2, fw_get(s_f.img, at + 2) & ~0x4000u));
      REFUSE_IF(APPEND(0xbf00); APPEND(0xe000 | ((s_f.entry[k] + to - s_f.len - 4) >> 1 & 0x7ff)));
    }
    // From just before: conditional, short and long, and cbz.
    REFUSE_IF(uint32_t at = s_f.entry[0] - 4;
              PUT(at, 0xd000 | (s_f.patch[0] + 2 - at - 4) >> 1));
    REFUSE_IF(uint32_t at = s_f.entry[0] - 4;
              PUT(at, 0xb100 | ((s_f.patch[0] + 2 - at - 4) >> 1) << 3));
    REFUSE_IF(uint32_t at = s_f.entry[0] - 4, d = s_f.patch[k] + 4 - at - 4;
              PUT(at, 0xf000); PUT(at + 2, 0x8000 | d >> 1));
  }
  // Calling a function at its entry is what guests do.
  fw_build(&s_f, &fw_shapes[1]);
  fw_emit_bl(&s_f, s_f.entry[0]);
  fw_emit_bl(&s_f, s_f.entry[1]);
  CHECK_EQ_INT(run(SLOT0), UF2_OK);
}

static unsigned s_kept;

// Refused, or provably still right: the result is run.
static void mutant(int shape, uint32_t at, uint32_t v) {
  static fw_image_t good[3];
  if (!good[shape].len)
    fw_build(&good[shape], &fw_shapes[shape]);
  s_f = good[shape];
  if (fw_get(s_f.img, at) == v)
    return;
  PUT(at, v);
  if (run(SLOT1) != UF2_OK) {
    if (!untouched())
      CHECK(!"refused, but changed");
    return;
  }
  s_kept++;
  if (!fw_all_behave(&s_f, SLOT1, 0x400000)) {
    printf("shape %d, 0x%x: %04x -> %04x\n", shape, (unsigned)at,
           (unsigned)fw_get(good[shape].img, at), (unsigned)v);
    CHECK(!"accepted, but wrong");
  }
}

static void test_mutations(bool all) {
  // One of each kind of instruction, over each halfword.
  static const uint32_t common[] = {
      0x0000, 0xbf00, 0x4770, 0x2000, 0x2100, 0x2304, 0x2410, 0x4600, 0x4680,
      0x4604, 0x4640, 0x4620, 0x4601, 0x4641, 0x1843, 0x1883, 0x3001, 0x3401,
      0x6800, 0x9801, 0x9001, 0xa801, 0xb081, 0xb001, 0x4780, 0x47a0, 0x47b8,
      0xd800, 0xd900, 0xe000, 0xe7fe, 0xb108, 0x8adb, 0x8ada, 0xbd10, 0xbf54};
  unsigned total = 0;
  for (int i = 0; i < 3; i++) {
    fw_build(&s_f, &fw_shapes[i]);
    uint32_t from = s_f.entry[0], to = s_f.len;
    for (uint32_t at = from; at < to; at += 2) {
      fw_build(&s_f, &fw_shapes[i]);
      uint32_t was = fw_get(s_f.img, at);
      if (all) {
        for (uint32_t v = 0; v < 0x10000; v++, total++)
          mutant(i, at, v);
        continue;
      }
      for (uint32_t b = 0; b < 16; b++, total++)
        mutant(i, at, was ^ 1u << b);
      for (unsigned n = 0; n < sizeof(common) / sizeof(common[0]); n++, total++)
        mutant(i, at, common[n]);
    }
  }
  printf("%u mutants, %u accepted and run\n", total, s_kept);
  CHECK(s_kept < total / 50);
}

int main(int argc, char **argv) {
  test_patches_each_shape();
  test_the_unpatched_check_wraps();
  test_smaller_flash();
  test_arguments();
  test_refuses_the_bound();
  test_refuses_other_failures();
  test_refuses_other_writers();
  test_refuses_a_missing_function();
  test_refuses_reuse_of_the_offset();
  test_refuses_branches_in();
  test_mutations(argc > 1 && strcmp(argv[1], "all") == 0);
  return check_report("test_uf2_patch");
}
