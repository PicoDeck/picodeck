// A small guest image laid out as the SDK's linker script does it, for the
// uf2_stub tests and fuzz target.
#pragma once

#include "uf2_stub.h"

#include <string.h>

#define SS_DEF     0x138u   // IMAGE_DEF, where the SDK puts it
#define SS_ENTRY   0x15cu   // the reset handler
#define SS_TAIL    40u      // bytes left after the end block
#define SS_PLAIN   0x10210142u
#define SS_IGNORED 0x000001feu

static inline uint32_t ss_get(const uint8_t *p) {
  return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline void ss_put(uint8_t *p, uint32_t v) {
  for (int i = 0; i < 4; i++)
    p[i] = (uint8_t)(v >> (8 * i));
}

// A picobin block of n item words, linked to the block at next; returns its end.
static inline uint32_t ss_block(uint8_t *img, uint32_t at, const uint32_t *items,
                                uint32_t n, uint32_t next) {
  ss_put(img + at, 0xffffded3u);
  for (uint32_t i = 0; i < n; i++)
    ss_put(img + at + 4 + i * 4, items[i]);
  uint32_t last = at + 4 + n * 4;
  ss_put(img + last, 0xffu | n << 8);
  ss_put(img + last + 4, next - at);
  ss_put(img + last + 8, 0xab123579u);
  return last + 12;
}

static inline uint32_t ss_end_block(uint32_t len) { return len - SS_TAIL - 20; }

// len: whole pages, three or more; tail: zeros after the end block, a multiple
// of 4 up to 252.
static inline void ss_build_tail(uint8_t *img, uint32_t len, uint32_t tail) {
  static const uint32_t def = SS_PLAIN, ignored = SS_IGNORED;
  for (uint32_t i = 0; i < len; i++)
    img[i] = (uint8_t)(i * 7 + 1);
  uint32_t end_block = len - tail - 20;
  memset(img + len - tail, 0, tail);
  ss_put(img, 0x20082000u);
  ss_put(img + 4, (UF2_IMAGE_BASE + SS_ENTRY) | 1);
  ss_block(img, SS_DEF, &def, 1, end_block);
  ss_block(img, end_block, &ignored, 1, SS_DEF);
}

static inline void ss_build(uint8_t *img, uint32_t len) {
  ss_build_tail(img, len, SS_TAIL);
}
