// Unit tests for src/os/uf2_plan.c over small synthetic UF2s.
#include "uf2_plan.h"

#include "check.h"

#include <stdlib.h>

#define BASE    UF2_IMAGE_BASE
#define ARM_S   0xe48bff59u
#define ABSOL   0xe48bff57u
#define RP2040  0xe48bff56u
#define RISCV   0xe48bff5au
#define ARM_NS  0xe48bff5bu
#define DATA    0xe48bff58u

#define IMG_PAGES 24u
#define IMG_SIZE  (IMG_PAGES * 256u)
#define BD_OFF    0x138u   // picobin IMAGE_DEF, where the SDK puts it
#define BI_OFF    0x124u   // binary info header
#define END_OFF   0x1200u  // second block of the loop, past the first 4 KB

static uint8_t s_img[IMG_SIZE];            // the program
static uint8_t s_out[IMG_SIZE + 512];      // what the module builds
static uint8_t s_uf2[IMG_PAGES + 4][512];  // the file
static uf2_plan_t s_plan;

static void wr16(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
}

static void wr32(uint8_t *p, uint32_t v) {
  wr16(p, v);
  wr16(p + 2, v >> 16);
}

// A picobin block of n words of items and LAST; next_off closes the link.
static void put_items(uint32_t off, const uint32_t *items, uint32_t n,
                      uint32_t next_off) {
  wr32(s_img + off, 0xffffded3u);
  for (uint32_t i = 0; i < n; i++)
    wr32(s_img + off + 4 + i * 4, items[i]);
  uint8_t *last = s_img + off + 4 + n * 4;
  wr32(last, 0xffu | (n << 8));
  wr32(last + 4, next_off - off);
  wr32(last + 8, 0xab123579u);
}

static void put_block(uint32_t off, uint32_t item, uint32_t next_off) {
  put_items(off, &item, 1, next_off);
}

#define IMAGE_TYPE(flags) (0x00000142u | ((uint32_t)(flags) << 16))
#define EXE_ARM_S_RP2350  0x1021u
#define IGNORED_ITEM      0x000001feu

// Binary info naming the program; pointers as linked (flash addresses).
static void put_name(const char *name) {
  wr32(s_img + BI_OFF, 0x7188ebf2u);
  wr32(s_img + BI_OFF + 4, BASE + 0x200);   // entry pointers
  wr32(s_img + BI_OFF + 8, BASE + 0x208);
  wr32(s_img + BI_OFF + 12, BASE + 0x240);  // copy table
  wr32(s_img + BI_OFF + 16, 0xe71aa390u);
  wr32(s_img + 0x200, BASE + 0x260);        // something else first
  wr32(s_img + 0x204, BASE + 0x210);
  wr16(s_img + 0x210, 6);                   // ID_AND_STRING
  wr16(s_img + 0x212, 0x5052);              // tag 'RP'
  wr32(s_img + 0x214, 0x02031c86u);         // program name
  wr32(s_img + 0x218, BASE + 0x280);
  wr32(s_img + 0x240, 0);                   // copy table terminator
  wr32(s_img + 0x260, 0);
  strcpy((char *)s_img + 0x280, name);
}

static void new_image(void) {
  for (uint32_t i = 0; i < IMG_SIZE; i++)
    s_img[i] = (uint8_t)(i * 7);
  memset(s_img, 0, 0x300);
  put_block(BD_OFF, IMAGE_TYPE(EXE_ARM_S_RP2350), END_OFF);
  put_block(END_OFF, IGNORED_ITEM, BD_OFF);
  put_name("rogue");
}

static void make_block(uint8_t *b, uint32_t family, uint32_t addr,
                       uint32_t no, uint32_t num, const uint8_t *data) {
  memset(b, 0, 512);
  wr32(b, 0x0A324655u);
  wr32(b + 4, 0x9E5D5157u);
  wr32(b + 8, 0x2000u);  // family id present
  wr32(b + 12, addr);
  wr32(b + 16, 256);
  wr32(b + 20, no);
  wr32(b + 24, num);
  wr32(b + 28, family);
  if (data)
    memcpy(b + 32, data, 256);
  wr32(b + 508, 0x0AB16F30u);
}

// s_img as IMG_PAGES blocks; returns the count.
static uint32_t make_uf2(void) {
  for (uint32_t i = 0; i < IMG_PAGES; i++)
    make_block(s_uf2[i], ARM_S, BASE + i * 256, i, IMG_PAGES, s_img + i * 256);
  return IMG_PAGES;
}

static uf2_err_t feed(uint32_t i) {
  return uf2_plan_block(&s_plan, s_uf2[i], s_out, IMG_SIZE);
}

static void start(void) {
  memset(s_out, 0xAA, sizeof(s_out));
  uf2_plan_init(&s_plan);
}

// Whole-file verdict.
static uf2_err_t run(uint32_t n) {
  start();
  for (uint32_t i = 0; i < n; i++) {
    uf2_err_t e = feed(i);
    if (e != UF2_OK)
      return e;
  }
  return uf2_plan_finish(&s_plan, s_out);
}

static uf2_err_t run_image(void) { return run(make_uf2()); }

// Verdict with one header word of block `i` changed.
static uf2_err_t run_patched(uint32_t i, uint32_t field, uint32_t value) {
  uint32_t n = make_uf2();
  wr32(s_uf2[i] + field, value);
  return run(n);
}

static void test_valid(void) {
  new_image();
  CHECK_EQ_INT(run_image(), UF2_OK);
  CHECK_EQ_U32(s_plan.image_len, IMG_SIZE);
  CHECK(memcmp(s_out, s_img, IMG_SIZE) == 0);
  CHECK_EQ_U32(s_out[IMG_SIZE], 0xAA);  // nothing written past the image
}

static void test_out_of_order_and_gaps(void) {
  new_image();
  uint32_t n = make_uf2();
  start();
  for (uint32_t i = n; i-- > 0;)
    CHECK_EQ_INT(feed(i), UF2_OK);
  CHECK_EQ_INT(uf2_plan_finish(&s_plan, s_out), UF2_OK);
  CHECK(memcmp(s_out, s_img, IMG_SIZE) == 0);

  // Pages 0..22 and then one at page 30: the hole reads as erased flash.
  new_image();
  static uint8_t big[31 * 256];
  n = make_uf2();
  wr32(s_uf2[n - 1] + 12, BASE + 30 * 256);
  memset(big, 0, sizeof(big));
  uf2_plan_init(&s_plan);
  for (uint32_t i = 0; i < n; i++)
    CHECK_EQ_INT(uf2_plan_block(&s_plan, s_uf2[i], big, sizeof(big)), UF2_OK);
  CHECK_EQ_INT(uf2_plan_finish(&s_plan, big), UF2_OK);
  CHECK_EQ_U32(s_plan.image_len, 31 * 256);
  CHECK_EQ_U32(big[23 * 256], 0xFF);
  CHECK_EQ_U32(big[30 * 256 - 1], 0xFF);
}

static void test_skipped_blocks(void) {
  new_image();
  uint32_t n = make_uf2();
  // The E10 workaround block: its own numbering, far outside the slot.
  make_block(s_uf2[n], ABSOL, 0x10ffff00u, 0, 2, NULL);
  uint8_t tmp[512];
  memcpy(tmp, s_uf2[0], 512);
  memcpy(s_uf2[0], s_uf2[n], 512);
  memcpy(s_uf2[n], tmp, 512);
  CHECK_EQ_INT(run(n + 1), UF2_OK);
  CHECK_EQ_U32(s_plan.image_len, IMG_SIZE);
  // Not-for-main-flash, whatever else it says.
  make_block(s_uf2[n + 1], RP2040, 0x20000000u, 9, 1, NULL);
  wr32(s_uf2[n + 1] + 8, 0x2001u);
  CHECK_EQ_INT(run(n + 2), UF2_OK);
}

static void test_magic_and_layout(void) {
  new_image();
  CHECK_EQ_INT(run_patched(3, 0, 0), UF2_ERR_MAGIC);
  CHECK_EQ_INT(run_patched(3, 4, 0), UF2_ERR_MAGIC);
  CHECK_EQ_INT(run_patched(3, 508, 0), UF2_ERR_MAGIC);
  CHECK_EQ_INT(run_patched(3, 16, 128), UF2_ERR_PAGE);
  CHECK_EQ_INT(run_patched(3, 16, 476), UF2_ERR_PAGE);
  CHECK_EQ_INT(run_patched(3, 16, 0xffffffffu), UF2_ERR_PAGE);
  CHECK_EQ_INT(run_patched(3, 12, BASE + 3 * 256 + 4), UF2_ERR_PAGE);
}

static void test_numbering(void) {
  new_image();
  CHECK_EQ_INT(run_patched(3, 20, IMG_PAGES), UF2_ERR_NUMBERING);
  CHECK_EQ_INT(run_patched(3, 24, IMG_PAGES + 1), UF2_ERR_NUMBERING);
  CHECK_EQ_INT(run_patched(0, 24, 0), UF2_ERR_NUMBERING);
  CHECK_EQ_INT(run_patched(3, 20, 2), UF2_ERR_NUMBERING);  // 2 used twice
  CHECK_EQ_INT(run_patched(0, 24, UF2_MAX_PAGES + 1), UF2_ERR_NUMBERING);
}

static void test_missing_and_overlap(void) {
  new_image();
  uint32_t n = make_uf2();
  CHECK_EQ_INT(run(n - 1), UF2_ERR_MISSING);
  // An exact duplicate is harmless, and does not stand in for a lost block.
  memcpy(s_uf2[n], s_uf2[5], 512);
  CHECK_EQ_INT(run(n + 1), UF2_OK);
  memcpy(s_uf2[7], s_uf2[5], 512);
  CHECK_EQ_INT(run(n), UF2_ERR_MISSING);
  // Same address, different content.
  make_uf2();
  memcpy(s_uf2[n], s_uf2[5], 512);
  s_uf2[n][32 + 200] ^= 1;
  CHECK_EQ_INT(run(n + 1), UF2_ERR_OVERLAP);
  // The error sticks: finish cannot pass after a refused block.
  CHECK_EQ_INT(uf2_plan_finish(&s_plan, s_out), UF2_ERR_OVERLAP);
  CHECK_EQ_INT(feed(0), UF2_ERR_OVERLAP);
  CHECK_EQ_INT(run(0), UF2_ERR_EMPTY);
  make_block(s_uf2[0], ABSOL, 0x10ffff00u, 0, 2, NULL);
  CHECK_EQ_INT(run(1), UF2_ERR_EMPTY);
}

static void test_range_and_cap(void) {
  new_image();
  CHECK_EQ_INT(run_patched(3, 12, BASE + UF2_SLOT_SIZE), UF2_ERR_RANGE);
  CHECK_EQ_INT(run_patched(3, 12, BASE + 0xffff00u), UF2_ERR_RANGE);
  // Not flash at all: below it, the PSRAM window, XIP SRAM, anywhere else.
  CHECK_EQ_INT(run_patched(3, 12, BASE - 256), UF2_ERR_NOT_FLASH);
  CHECK_EQ_INT(run_patched(3, 12, BASE + 0x1000000u), UF2_ERR_NOT_FLASH);
  CHECK_EQ_INT(run_patched(3, 12, 0x13ffc000u), UF2_ERR_NOT_FLASH);
  CHECK_EQ_INT(run_patched(3, 12, 0xffffff00u), UF2_ERR_NOT_FLASH);
  CHECK_EQ_INT(run_patched(3, 12, BASE + IMG_SIZE), UF2_ERR_NO_MEMORY);
  CHECK_EQ_INT(run_patched(3, 12, BASE + UF2_SLOT_SIZE - 256),
               UF2_ERR_NO_MEMORY);
  CHECK_EQ_INT(run_patched(3, 12, 0x20000000u), UF2_ERR_RAM_ONLY);
  CHECK_EQ_INT(run_patched(3, 12, 0x20081f00u), UF2_ERR_RAM_ONLY);
  // A cap that ends inside a page.
  uf2_plan_init(&s_plan);
  make_uf2();
  CHECK_EQ_INT(uf2_plan_block(&s_plan, s_uf2[0], s_out, 255),
               UF2_ERR_NO_MEMORY);
}

static void test_family(void) {
  new_image();
  CHECK_EQ_INT(run_patched(0, 28, RP2040), UF2_ERR_RP2040);
  CHECK_EQ_INT(run_patched(0, 28, RISCV), UF2_ERR_RISCV);
  CHECK_EQ_INT(run_patched(0, 28, ARM_NS), UF2_ERR_NONSECURE);
  CHECK_EQ_INT(run_patched(0, 28, DATA), UF2_ERR_FAMILY);
  CHECK_EQ_INT(run_patched(0, 8, 0), UF2_ERR_NO_FAMILY);
}

static void test_image_def(void) {
  new_image();
  memset(s_img + BD_OFF, 0, 20);
  memset(s_img + END_OFF, 0, 20);
  CHECK_EQ_INT(run_image(), UF2_ERR_NO_IMAGE_DEF);

  // Only past the first 4 KB.
  new_image();
  memset(s_img + BD_OFF, 0, 20);
  put_block(END_OFF, IMAGE_TYPE(EXE_ARM_S_RP2350), END_OFF);
  CHECK_EQ_INT(run_image(), UF2_ERR_NO_IMAGE_DEF);

  static const uint16_t bad[] = {
      0x1022,  // data image
      0x1001,  // no security stated
      0x1011,  // non-secure
      0x1121,  // RISC-V
      0x0021,  // RP2040
      0x9021,  // "try before you buy": rom_chain_image() will not boot it
  };
  for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
    new_image();
    put_block(BD_OFF, IMAGE_TYPE(bad[i]), END_OFF);
    CHECK_EQ_INT(run_image(), UF2_ERR_IMAGE_TYPE);
  }
  // A second IMAGE_DEF later in the loop counts too.
  new_image();
  put_block(END_OFF, IMAGE_TYPE(0x1101), BD_OFF);
  CHECK_EQ_INT(run_image(), UF2_ERR_IMAGE_TYPE);

  // A single self-linked block is a whole loop.
  new_image();
  put_block(BD_OFF, IMAGE_TYPE(EXE_ARM_S_RP2350), BD_OFF);
  CHECK_EQ_INT(run_image(), UF2_OK);
}

// Only a block's first item, one word long, makes it an IMAGE_DEF.
static void test_image_def_shape(void) {
  static const uint32_t second[] = {IGNORED_ITEM,
                                    IMAGE_TYPE(EXE_ARM_S_RP2350)};
  new_image();
  put_items(BD_OFF, second, 2, END_OFF);
  CHECK_EQ_INT(run_image(), UF2_ERR_NO_IMAGE_DEF);

  static const uint32_t two_words[] = {0x10210242u, 0};
  new_image();
  put_items(BD_OFF, two_words, 2, END_OFF);
  CHECK_EQ_INT(run_image(), UF2_ERR_NO_IMAGE_DEF);

  // At most 0x180 bytes, markers and all: 92 words of items.
  static uint32_t items[93];
  for (uint32_t extra = 0; extra < 2; extra++) {
    uint32_t n = 92 + extra;
    memset(items, 0, sizeof(items));
    items[0] = IMAGE_TYPE(EXE_ARM_S_RP2350);
    items[1] = 0xfeu | ((n - 1) << 8);
    new_image();
    memset(s_img + BD_OFF, 0, 20);
    put_items(0x800, items, n, 0x800);
    CHECK_EQ_INT(run_image(), extra ? UF2_ERR_IMAGE_TYPE : UF2_OK);
  }

  // The bootrom parses an oversized one too: second in the loop it still counts,
  // whatever type it claims.
  static const uint16_t types[] = {0x1021, 0x9021, 0x1121, 0x1011};
  for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
    memset(items, 0, sizeof(items));
    items[0] = IMAGE_TYPE(types[i]);
    items[1] = 0xfeu | (92u << 8);
    new_image();
    put_block(BD_OFF, IMAGE_TYPE(EXE_ARM_S_RP2350), 0x800);
    put_items(0x800, items, 93, BD_OFF);
    CHECK_EQ_INT(run_image(), UF2_ERR_IMAGE_TYPE);
  }
}

// An item of type 0x7f makes the bootrom reject a block, unless it is the one
// word just before LAST.
static void test_item_7f(void) {
  static const uint32_t middle[] = {IMAGE_TYPE(EXE_ARM_S_RP2350), 0x0000017fu,
                                    IGNORED_ITEM};
  new_image();
  put_items(BD_OFF, middle, 3, END_OFF);
  CHECK_EQ_INT(run_image(), UF2_ERR_BOOT_INFO);

  static const uint32_t wide[] = {IMAGE_TYPE(EXE_ARM_S_RP2350), 0x0000027fu, 0};
  new_image();
  put_items(BD_OFF, wide, 3, END_OFF);
  CHECK_EQ_INT(run_image(), UF2_ERR_BOOT_INFO);

  static const uint32_t final[] = {IMAGE_TYPE(EXE_ARM_S_RP2350), 0x0000017fu};
  new_image();
  put_items(BD_OFF, final, 2, END_OFF);
  CHECK_EQ_INT(run_image(), UF2_OK);

  // It does not turn an overrunning block into a malformed one.
  new_image();
  wr32(s_img + 0x100, 0xffffded3u);
  wr32(s_img + 0x104, 0x0000017fu);
  wr32(s_img + 0x108, 0x0000ff01u);
  CHECK_EQ_INT(run_image(), UF2_OK);
}

// What the bootrom does after a start marker: a block that is malformed fails
// the whole image; only items running past its 640-byte buffer are passed over.
static void test_malformed_blocks(void) {
  new_image();
  wr32(s_img + 0x100, 0xffffded3u);  // then zeros: a zero-sized item
  CHECK_EQ_INT(run_image(), UF2_ERR_BOOT_INFO);

  new_image();
  put_block(0x100, IGNORED_ITEM, 0x100);
  wr32(s_img + 0x108, 0x000002ffu);  // LAST with the wrong size
  CHECK_EQ_INT(run_image(), UF2_ERR_BOOT_INFO);

  new_image();
  put_block(0x100, IGNORED_ITEM, 0x100);
  wr32(s_img + 0x110, 0);  // no end marker
  CHECK_EQ_INT(run_image(), UF2_ERR_BOOT_INFO);

  static const uint32_t overrun[] = {0x0000ff01u,    // 1-byte size, 255 words
                                     0x000100feu};   // 2-byte size, 256 words
  for (int i = 0; i < 2; i++) {
    new_image();
    wr32(s_img + 0x100, 0xffffded3u);
    wr32(s_img + 0x104, overrun[i]);
    CHECK_EQ_INT(run_image(), UF2_OK);  // the real block is further on

    // The same as a linked block is an error.
    new_image();
    put_block(BD_OFF, IMAGE_TYPE(EXE_ARM_S_RP2350), END_OFF);
    wr32(s_img + END_OFF + 4, overrun[i]);
    CHECK_EQ_INT(run_image(), UF2_ERR_BOOT_INFO);
  }
}

// Nothing at 0x10000000: there is no vector table to start.
static void test_page_zero(void) {
  new_image();
  uint32_t n = make_uf2();
  wr32(s_uf2[0] + 12, BASE + IMG_SIZE - 256);
  wr32(s_uf2[n - 1] + 12, BASE + IMG_SIZE);
  static uint8_t big[IMG_SIZE + 256];
  uf2_plan_init(&s_plan);
  for (uint32_t i = 0; i < n; i++)
    CHECK_EQ_INT(uf2_plan_block(&s_plan, s_uf2[i], big, sizeof(big)), UF2_OK);
  CHECK_EQ_INT(uf2_plan_finish(&s_plan, big), UF2_ERR_BOOT_INFO);
}

static void test_block_loop(void) {
  // Link outside the image, unaligned, to nothing, or to a self-loop that
  // never comes back.
  static const uint32_t bad[] = {IMG_SIZE + 0x100, END_OFF + 2, 0x1000,
                                 0xfffff000u};
  for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
    new_image();
    put_block(BD_OFF, IMAGE_TYPE(EXE_ARM_S_RP2350), bad[i]);
    CHECK_EQ_INT(run_image(), UF2_ERR_BOOT_INFO);
  }
  new_image();
  put_block(END_OFF, IGNORED_ITEM, END_OFF);
  CHECK_EQ_INT(run_image(), UF2_ERR_BOOT_INFO);
}

static void test_partition_table(void) {
  // One partition: header (count 1), unpartitioned flags, location, flags;
  // then the same with a 2-byte size.
  static const uint32_t tables[][4] = {
      {0x0100040au, 0xfc000000u, 0xfc002000u, 0xfc000000u},
      {0x0100048au, 0xfc000000u, 0xfc002000u, 0xfc000000u},
  };
  for (int i = 0; i < 2; i++) {
    new_image();
    put_items(BD_OFF, tables[i], 4, END_OFF);
    put_block(END_OFF, IMAGE_TYPE(EXE_ARM_S_RP2350), BD_OFF);
    CHECK_EQ_INT(run_image(), UF2_ERR_PARTITION);
    // Elsewhere in the loop, and after another item.
    new_image();
    put_items(END_OFF, tables[i], 4, BD_OFF);
    CHECK_EQ_INT(run_image(), UF2_ERR_PARTITION);
    uint32_t after[5] = {IGNORED_ITEM};
    memcpy(after + 1, tables[i], sizeof(tables[i]));
    new_image();
    put_items(END_OFF, after, 5, BD_OFF);
    CHECK_EQ_INT(run_image(), UF2_ERR_PARTITION);
  }
}

typedef struct {
  const uint8_t *p;
  uint32_t len, reads;
} mem_t;

static bool mem_read(void *ctx, uint32_t off, void *dst, uint32_t n) {
  mem_t *m = ctx;
  m->reads++;
  if (off > m->len || n > m->len - off)
    return false;
  memcpy(dst, m->p + off, n);
  return true;
}

static bool name_of(char *out, size_t cap) {
  mem_t m = {s_img, IMG_SIZE, 0};
  bool ok = uf2_program_name(mem_read, &m, out, cap);
  CHECK(m.reads < 40);
  return ok;
}

static void test_program_name(void) {
  char name[32];
  new_image();
  CHECK(name_of(name, sizeof(name)));
  CHECK_STR(name, "rogue");
  CHECK(name_of(name, 4));
  CHECK_STR(name, "rog");

  put_name("a\x01\xff" "b");
  CHECK(name_of(name, sizeof(name)));
  CHECK_STR(name, "a??b");

  // Name in RAM, reached through the copy table (copy_to_ram builds).
  put_name("ramname");
  wr32(s_img + 0x218, 0x20000010u);
  wr32(s_img + 0x240, BASE + 0x270);  // source
  wr32(s_img + 0x244, 0x20000000u);   // dest
  wr32(s_img + 0x248, 0x20000100u);   // dest end
  wr32(s_img + 0x24c, 0);
  CHECK(name_of(name, sizeof(name)));
  CHECK_STR(name, "ramname");

  // A string running to the last byte of the image.
  put_name("x");
  strcpy((char *)s_img + IMG_SIZE - 3, "ab");
  wr32(s_img + 0x218, BASE + IMG_SIZE - 3);
  CHECK(name_of(name, sizeof(name)));
  CHECK_STR(name, "ab");

  // Untrusted pointers.
  static const uint32_t wild[] = {0, 0xffffffffu, BASE - 4, BASE + IMG_SIZE,
                                  BASE + UF2_SLOT_SIZE, 0x20000000u};
  for (size_t i = 0; i < sizeof(wild) / sizeof(wild[0]); i++) {
    static const uint32_t at[] = {BI_OFF + 4, 0x204, 0x218};
    for (size_t j = 0; j < 3; j++) {
      put_name("rogue");
      wr32(s_img + at[j], wild[i]);
      CHECK(!name_of(name, sizeof(name)));
    }
  }
  put_name("rogue");
  wr32(s_img + BI_OFF + 8, BASE + UF2_SLOT_SIZE - 4);  // a huge array
  mem_t m = {s_img, IMG_SIZE, 0};
  uf2_program_name(mem_read, &m, name, sizeof(name));
  CHECK(m.reads < 600);

  put_name("");
  CHECK(!name_of(name, sizeof(name)));
  wr32(s_img + BI_OFF, 0);
  CHECK(!name_of(name, sizeof(name)));
}

static void test_picodeck_refused(void) {
  new_image();
  put_name("picodeck");
  CHECK_EQ_INT(run_image(), UF2_ERR_PICODECK);
  put_name("PicoDeck");
  CHECK_EQ_INT(run_image(), UF2_ERR_PICODECK);
  put_name("picodeck2");
  CHECK_EQ_INT(run_image(), UF2_OK);
  put_name("picodec");
  CHECK_EQ_INT(run_image(), UF2_OK);
}

// ---- flash-writer scan ----

static uint32_t scan(const uint16_t *hw, uint32_t n) {
  return uf2_scan_flash_writers((const uint8_t *)hw, n * 2);
}

static void movw(uint16_t *hw, unsigned rd, uint32_t imm) {
  hw[0] = (uint16_t)(0xf240u | ((imm >> 11 & 1u) << 10) | (imm >> 12));
  hw[1] = (uint16_t)(((imm >> 8 & 7u) << 12) | (rd << 8) | (imm & 0xffu));
}

static void test_scan(void) {
  static const struct { uint32_t code, flag; } codes[] = {
      {0x4552, UF2_WRITER_RE}, {0x5052, UF2_WRITER_RP}, {0x4f46, UF2_WRITER_FO}};
  uint16_t hw[16];
  for (int i = 0; i < 3; i++) {
    uint32_t code = codes[i].code, flag = codes[i].flag;
    movw(hw, 0, code);
    CHECK_EQ_U32(scan(hw, 2), flag);
    movw(hw, 2, code);  // PicoC64: the constant, but not as a lookup argument
    CHECK_EQ_U32(scan(hw, 2), 0);

    // ldr r0, [pc, #4] at offset 2: target ((2 + 4) & ~3) + 4 = 8.
    memset(hw, 0, sizeof(hw));
    hw[1] = 0x4801;
    hw[4] = (uint16_t)code;
    CHECK_EQ_U32(scan(hw, 6), flag);
    CHECK_EQ_U32(scan(hw, 5), 0);  // literal cut off
    hw[5] = 1;                     // not exactly the code
    CHECK_EQ_U32(scan(hw, 6), 0);
    hw[5] = 0;
    hw[1] = 0x4a01;  // ldr r2
    CHECK_EQ_U32(scan(hw, 6), 0);

    // ldr.w r0, [pc, #8] at offset 2: target 4 + 8 = 12.
    memset(hw, 0, sizeof(hw));
    hw[1] = 0xf8df;
    hw[2] = 0x0008;
    hw[6] = (uint16_t)code;
    CHECK_EQ_U32(scan(hw, 8), flag);
    hw[2] = 0x2008;  // ldr.w r2
    CHECK_EQ_U32(scan(hw, 8), 0);

    // ldr.w r0, [pc, #-8] at offset 8: target 12 - 8 = 4.
    memset(hw, 0, sizeof(hw));
    hw[2] = (uint16_t)code;
    hw[4] = 0xf85f;
    hw[5] = 0x0008;
    CHECK_EQ_U32(scan(hw, 6), flag);
  }
  movw(hw, 0, 0x4552);
  movw(hw + 2, 0, 0x5052);
  movw(hw + 4, 0, 0x4f46);
  CHECK_EQ_U32(scan(hw, 6), UF2_WRITER_RE | UF2_WRITER_RP | UF2_WRITER_FO);
  CHECK_EQ_U32(scan(hw, 1), 0);
  CHECK_EQ_U32(scan(hw, 0), 0);
  // An instruction pointing before the image.
  hw[0] = 0xf85f;
  hw[1] = 0x0fff;
  CHECK_EQ_U32(scan(hw, 2), 0);
  // finish does not scan: stage 2 patches such guests instead.
  new_image();
  movw(hw, 0, 0x4552);
  memcpy(s_img + 0x400, hw, 4);
  CHECK_EQ_INT(run_image(), UF2_OK);
  CHECK_EQ_U32(uf2_scan_flash_writers(s_out, s_plan.image_len), UF2_WRITER_RE);
}

static void test_texts(void) {
  CHECK_STR(uf2_err_text(UF2_ERR_SAVES_TO_FLASH),
            "This program saves to flash, which PicoDeck can't run yet.");
  CHECK_STR(uf2_err_text(UF2_ERR_WRITER_UNKNOWN),
            "PicoDeck doesn't recognise how this program saves to flash.");
  for (int e = UF2_OK; e <= UF2_ERR_WRITER_UNKNOWN; e++) {
    const char *t = uf2_err_text((uf2_err_t)e);
    CHECK(strlen(t) > 0 && strlen(t) <= 100);
    for (int o = UF2_OK; o < e; o++)
      CHECK(strcmp(t, uf2_err_text((uf2_err_t)o)) != 0);
  }
}

int main(void) {
  test_valid();
  test_out_of_order_and_gaps();
  test_skipped_blocks();
  test_magic_and_layout();
  test_numbering();
  test_missing_and_overlap();
  test_range_and_cap();
  test_family();
  test_image_def();
  test_image_def_shape();
  test_item_7f();
  test_malformed_blocks();
  test_page_zero();
  test_block_loop();
  test_partition_table();
  test_program_name();
  test_picodeck_refused();
  test_scan();
  test_texts();
  return check_report("test_uf2_plan");
}
