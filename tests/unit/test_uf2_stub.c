// Unit tests for src/os/uf2_stub.c.  tools/uf2_stub_check.py runs the stub on
// real guests; here its bytes are compared with the assembler's.
#include "start_stub_image.h"

#include "check.h"

#define CAP   0x3c000u
#define LEN   0x1500u  // 0xb00 bytes left in the last sector
#define ENTRY (UF2_IMAGE_BASE + SS_ENTRY)

static uint8_t s_img[CAP], s_was[CAP];
static uint32_t s_len, s_cap;

static void build(uint32_t len) {
  memset(s_img, 0xA5, CAP);  // what is past the image is not the module's
  ss_build(s_img, len);
  s_len = len;
  s_cap = CAP;
}

static uf2_err_t run(uint32_t mode, uint32_t clkdiv) {
  memcpy(s_was, s_img, CAP);
  return uf2_add_start_stub(s_img, &s_len, s_cap, mode, clkdiv);
}

#define REFUSED(want) do { uint32_t len_was = s_len; \
  CHECK_EQ_INT(run(3, 3), want); CHECK_EQ_U32(s_len, len_was); \
  CHECK(memcmp(s_was, s_img, CAP) == 0); } while (0)

// Refused after the edits to a good image.
#define REFUSE_IF(want, ...) do { build(LEN); __VA_ARGS__; REFUSED(want); } while (0)

#define PUT(at, v) ss_put(s_img + (at), (v))

// uf2_stub.h's listing through arm-none-eabi-as; test_uf2_stub_asm.py compares
// the two again where there is an assembler.
static const uint8_t s_code[20] = {
  0x03, 0xb4,              // push {r0, r1}
  0x04, 0x48,              // ldr r0, [pc, #16]
  0x04, 0x49,              // ldr r1, [pc, #16]
  0x01, 0x60,              // str r1, [r0, #0]
  0x04, 0x49,              // ldr r1, [pc, #16]
  0x41, 0x60,              // str r1, [r0, #4]
  0x03, 0xbc,              // pop {r0, r1}
  0xdf, 0xf8, 0x10, 0xf0,  // ldr.w pc, [pc, #16]
  0x00, 0xbf,              // nop
};

// The stub at at, and nothing changed but size bytes there and the reset vector.
static void check_changes(uint32_t at, uint32_t size, uint32_t mode,
                          uint32_t clkdiv) {
  const uint8_t *stub = s_img + at;
  CHECK_EQ_U32(at % 4, 0);  // or the code's literal loads would miss
  CHECK_EQ_U32(ss_get(s_img + 4), (UF2_IMAGE_BASE + at) | 1);
  CHECK(memcmp(stub, s_code, sizeof(s_code)) == 0);
  CHECK_EQ_U32(ss_get(stub + 20), 0x400e000cu);
  CHECK_EQ_U32(ss_get(stub + 24), mode);
  CHECK_EQ_U32(ss_get(stub + 28), clkdiv);
  CHECK_EQ_U32(ss_get(stub + 32), ENTRY | 1);
  for (uint32_t i = UF2_STUB_BYTES; i < size; i++)
    CHECK(stub[i] == 0xFF);
  memcpy(s_was + 4, s_img + 4, 4);
  memcpy(s_was + at, stub, size);
  CHECK(memcmp(s_was, s_img, CAP) == 0);
}

// In a page added to an image of len bytes.
static void check_stub(uint32_t len, uint32_t mode, uint32_t clkdiv) {
  CHECK_EQ_U32(s_len, len + UF2_PAGE_SIZE);
  check_changes(len, UF2_PAGE_SIZE, mode, clkdiv);
}

// The result as a UF2 file, through all of uf2_plan.
static uf2_err_t plan_again(void) {
  static uf2_plan_t plan;
  static uint8_t out[CAP];
  uint8_t block[UF2_BLOCK_SIZE];
  uf2_plan_init(&plan);
  for (uint32_t off = 0; off < s_len; off += UF2_PAGE_SIZE) {
    const uint32_t head[8] = {0x0A324655u, 0x9E5D5157u, 0x2000u,
                              UF2_IMAGE_BASE + off, UF2_PAGE_SIZE,
                              off / UF2_PAGE_SIZE, s_len / UF2_PAGE_SIZE,
                              0xe48bff59u};
    memset(block, 0, sizeof(block));
    for (int i = 0; i < 8; i++)
      ss_put(block + i * 4, head[i]);
    memcpy(block + 32, s_img + off, UF2_PAGE_SIZE);
    ss_put(block + 508, 0x0AB16F30u);
    CHECK_EQ_INT(uf2_plan_block(&plan, block, out, CAP), UF2_OK);
  }
  CHECK_EQ_U32(plan.image_len, s_len);
  return uf2_plan_finish(&plan, out);
}

static void test_adds_the_stub(void) {
  // From the first page of a sector to its last, and an image under 4 KB.
  // The last is pshell's.
  static const uint32_t lens[] = {0x300, 0xf00, 0x1100, LEN, 0x1f00, 0x2100,
                                  0x3af00};
  for (unsigned i = 0; i < sizeof(lens) / sizeof(lens[0]); i++) {
    build(lens[i]);
    CHECK_EQ_INT(run(3, 3), UF2_OK);
    check_stub(lens[i], 3, 3);
    CHECK_EQ_U32(lens[i] / 4096, (s_len - 1) / 4096);  // the sector it had
    CHECK_EQ_INT(plan_again(), UF2_OK);
  }
  build(LEN);
  CHECK_EQ_INT(run(1, 24), UF2_OK);
  check_stub(LEN, 1, 24);
}

static void test_a_second_time(void) {
  build(LEN);
  CHECK_EQ_INT(run(3, 3), UF2_OK);
  REFUSED(UF2_ERR_START_UNKNOWN);
  build(0x1000);
  CHECK_EQ_INT(run(3, 3), UF2_OK);
  REFUSED(UF2_ERR_START_UNKNOWN);
}

// No page left in the last sector: the zeros after the end block, if they
// are enough.  The longest is pshell's image with one more page.
static void test_full_sector(void) {
  static const uint32_t lens[] = {0x1000, 0x2000, 0x3b000};
  for (unsigned i = 0; i < sizeof(lens) / sizeof(lens[0]); i++)
    for (uint32_t tail = 0; tail < UF2_PAGE_SIZE; tail += 4) {
      uint32_t len = lens[i];
      build(len);
      ss_build_tail(s_img, len, tail);
      s_cap = len;  // it does not grow, so it needs no more
      if (tail < UF2_STUB_BYTES) {
        REFUSED(UF2_ERR_NO_ROOM);
        continue;
      }
      CHECK_EQ_INT(run(2, 5), UF2_OK);
      CHECK_EQ_U32(s_len, len);
      check_changes(len - tail, UF2_STUB_BYTES, 2, 5);
      CHECK_EQ_INT(plan_again(), UF2_OK);
      REFUSED(UF2_ERR_START_UNKNOWN);
    }
  // Not zeros: not padding.
  for (uint32_t at = 0x1000 - SS_TAIL; at < 0x1000; at++) {
    build(0x1000);
    s_img[at] = 0xFF;
    REFUSED(UF2_ERR_START_UNKNOWN);
  }
}

static void test_room(void) {
  REFUSE_IF(UF2_ERR_NO_MEMORY, s_cap = LEN);
  REFUSE_IF(UF2_ERR_NO_MEMORY, s_cap = LEN + UF2_PAGE_SIZE - 1);
  build(LEN);
  s_cap = LEN + UF2_PAGE_SIZE;
  CHECK_EQ_INT(run(3, 3), UF2_OK);
  check_stub(LEN, 3, 3);
}

static void test_words(void) {
  for (uint32_t mode = 0; mode < 6; mode++)
    for (uint32_t div = 0; div < 300; div++) {
      bool ok = mode <= 3 && div >= 3 && div <= 24;
      CHECK(uf2_xip_words_ok(mode, div) == ok);
      build(0x300);
      CHECK_EQ_INT(run(mode, div), ok ? UF2_OK : UF2_ERR_START_UNKNOWN);
      CHECK(ok || memcmp(s_was, s_img, CAP) == 0);
      CHECK_EQ_U32(s_len, ok ? 0x400 : 0x300);
    }
  CHECK(!uf2_xip_words_ok(0xffffffffu, 3));
  CHECK(!uf2_xip_words_ok(3, 0xffffffffu));
}

static void test_lengths(void) {
  REFUSE_IF(UF2_ERR_START_UNKNOWN, s_len = 0);
  REFUSE_IF(UF2_ERR_START_UNKNOWN, s_len = 4);
  REFUSE_IF(UF2_ERR_START_UNKNOWN, s_len = LEN - 1);
  REFUSE_IF(UF2_ERR_START_UNKNOWN, s_len = LEN - 4);
  REFUSE_IF(UF2_ERR_START_UNKNOWN, s_cap = LEN - UF2_PAGE_SIZE);
  REFUSE_IF(UF2_ERR_START_UNKNOWN, s_len = UF2_SLOT_SIZE + UF2_PAGE_SIZE;
            s_cap = 0xffffffffu);
}

static void test_vector_table(void) {
  static const uint32_t sps[] = {0, 0x20000000u, 0x20000004u, 0x20081ffcu,
                                 0x20082008u, 0x10001000u, 0xffffffffu};
  static const uint32_t good[] = {0x20000008u, 0x20080000u, 0x20082000u};
  static const uint32_t pcs[] = {
    0, 0xffffffffu, ENTRY,                      // no Thumb bit
    UF2_IMAGE_BASE | 1, UF2_IMAGE_BASE + 7,     // in the vector table's start
    UF2_IMAGE_BASE - 1, 0x20000101u, 0x101u,
    (UF2_IMAGE_BASE + LEN - SS_TAIL) | 1,       // past the end block
    (UF2_IMAGE_BASE + LEN) | 1};
  for (unsigned i = 0; i < sizeof(sps) / sizeof(sps[0]); i++)
    REFUSE_IF(UF2_ERR_START_UNKNOWN, PUT(0, sps[i]));
  for (unsigned i = 0; i < sizeof(pcs) / sizeof(pcs[0]); i++)
    REFUSE_IF(UF2_ERR_START_UNKNOWN, PUT(4, pcs[i]));
  for (unsigned i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
    build(LEN);
    PUT(0, good[i]);
    CHECK_EQ_INT(run(3, 3), UF2_OK);
    check_stub(LEN, 3, 3);
  }
}

// The IMAGE_DEF, or the end block, with these item words.
static void items(bool end, const uint32_t *w, uint32_t n) {
  uint32_t at = ss_end_block(LEN);
  if (end) {
    at -= 4 * (n - 1);  // so that it ends where it did
    ss_block(s_img, SS_DEF, (const uint32_t[]){SS_PLAIN}, 1, at);
    ss_block(s_img, at, w, n, SS_DEF);
  } else {
    ss_block(s_img, SS_DEF, w, n, at);
    ss_block(s_img, at, (const uint32_t[]){SS_IGNORED}, 1, SS_DEF);
  }
}

static void test_items(void) {
  static const struct { uint32_t item; uf2_err_t want; } more[] = {
    {0x00000247, UF2_ERR_SEALED},         // HASH_DEF
    {0x0000024b, UF2_ERR_SEALED},         // HASH_VALUE
    {0x000002cb, UF2_ERR_SEALED},         // ... with a 16-bit size
    {0x00000209, UF2_ERR_SEALED},         // SIGNATURE
    {0x00000289, UF2_ERR_SEALED},
    {0x0000020c, UF2_ERR_SEALED},         // SALT
    {0x00000203, UF2_ERR_START_UNKNOWN},  // VECTOR_TABLE
    {0x00000244, UF2_ERR_START_UNKNOWN},  // ENTRY_POINT
    {0x00000205, UF2_ERR_START_UNKNOWN},  // ROLLING_WINDOW_DELTA
    {0x00000206, UF2_ERR_START_UNKNOWN},  // LOAD_MAP
    {0x00000248, UF2_OK},                 // VERSION, as the SDK emits it
    {0x01000248, UF2_ERR_START_UNKNOWN},  // ... counting an OTP row
    {0x00010248, UF2_ERR_START_UNKNOWN},  // ... with the pad byte set
    {0x000002c8, UF2_ERR_START_UNKNOWN},  // ... with a 16-bit size
    {0x00000242, UF2_ERR_START_UNKNOWN},  // a second IMAGE_TYPE
    {0x00000230, UF2_ERR_START_UNKNOWN},  // not known
    {0x000002fe, UF2_OK},                 // IGNORED
  };
  for (unsigned i = 0; i < sizeof(more) / sizeof(more[0]); i++)
    for (int end = 0; end < 2; end++) {
      uint32_t w[3] = {end ? SS_IGNORED : SS_PLAIN, more[i].item, 0};
      build(LEN);
      items(end, w, 3);
      if (more[i].want == UF2_OK) {
        CHECK_EQ_INT(run(3, 3), UF2_OK);
        check_stub(LEN, 3, 3);
      } else {
        REFUSED(more[i].want);
      }
    }
  // VERSION of other sizes: none, and a rollback version with its OTP row.
  const uint32_t bare[2] = {SS_PLAIN, 0x00000148};
  REFUSE_IF(UF2_ERR_START_UNKNOWN, items(false, bare, 2));
  const uint32_t rollback[4] = {SS_PLAIN, 0x01000348, 0x00010002, 0x00400001};
  REFUSE_IF(UF2_ERR_START_UNKNOWN, items(false, rollback, 4));
  // The rare IMAGE_TYPE options uf2_plan lets through.
  uint32_t w = SS_PLAIN | 0x0800u << 16;  // extra security
  REFUSE_IF(UF2_ERR_START_UNKNOWN, items(false, &w, 1));
}

static void test_the_last_block_ends_the_image(void) {
  // Data after it, in its own page or in later ones.
  REFUSE_IF(UF2_ERR_START_UNKNOWN, s_img[LEN - 1] = 1);
  REFUSE_IF(UF2_ERR_START_UNKNOWN, s_img[LEN - SS_TAIL] = 0xFF);
  build(LEN);
  memset(s_img + LEN, 0, UF2_PAGE_SIZE);
  s_len += UF2_PAGE_SIZE;
  REFUSED(UF2_ERR_START_UNKNOWN);
  // No end block: the IMAGE_DEF is a loop by itself, far from the end.
  uint32_t w = SS_PLAIN;
  REFUSE_IF(UF2_ERR_START_UNKNOWN, ss_block(s_img, SS_DEF, &w, 1, SS_DEF));
  // Flush with the end of the image.
  build(LEN);
  uint32_t ign = SS_IGNORED;
  ss_block(s_img, LEN - 20, &ign, 1, SS_DEF);
  ss_block(s_img, SS_DEF, &w, 1, LEN - 20);
  CHECK_EQ_INT(run(3, 3), UF2_OK);
  check_stub(LEN, 3, 3);
}

static void test_boot_info_errors(void) {
  REFUSE_IF(UF2_ERR_NO_IMAGE_DEF, memset(s_img + SS_DEF, 0, 20));
  REFUSE_IF(UF2_ERR_BOOT_INFO, PUT(ss_end_block(LEN), 0));
  REFUSE_IF(UF2_ERR_IMAGE_TYPE, PUT(SS_DEF + 4, 0x11210142u));
  uint32_t w[3] = {0x0000020a, 0, SS_IGNORED};
  REFUSE_IF(UF2_ERR_PARTITION, items(true, w, 3));
}

int main(int argc, char **argv) {
  if (argc > 1) {  // the stub, for test_uf2_stub_asm.py
    build(LEN);
    if (run(3, 3) != UF2_OK)
      return 1;
    for (uint32_t i = 0; i < UF2_STUB_BYTES; i++)
      printf("%02x", s_img[LEN + i]);
    printf("\n");
    return 0;
  }
  (void)argv;
  test_adds_the_stub();
  test_a_second_time();
  test_full_sector();
  test_room();
  test_words();
  test_lengths();
  test_vector_table();
  test_items();
  test_the_last_block_ends_the_image();
  test_boot_info_errors();
  return check_report("test_uf2_stub");
}
