// libFuzzer target for src/os/uf2_plan.c.  An input that starts with the UF2
// magic is fed block by block; anything else is wrapped in valid blocks as a
// flash image, so the picobin and Binary Info parsers see it too.  finish and
// the scan get exactly-sized buffers, so ASan sees any overread.  Seed corpus:
// tests/fuzz/corpus/uf2_plan (small synthetic files).
#include "uf2_plan.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define FUZZ_CAP (64u * 1024u)

static void wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, sizeof(v)); }

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size > FUZZ_CAP)
    return 0;
  uint32_t len = (uint32_t)size;
  uint8_t *image = malloc(FUZZ_CAP);
  uf2_plan_t *plan = malloc(sizeof(*plan));
  uint8_t block[UF2_BLOCK_SIZE];
  uf2_plan_init(plan);

  uint32_t magic = 0;
  if (len >= 4)
    memcpy(&magic, data, 4);
  if (magic == 0x0A324655u) {
    for (uint32_t off = 0; off + UF2_BLOCK_SIZE <= len; off += UF2_BLOCK_SIZE) {
      memcpy(block, data + off, sizeof(block));
      if (uf2_plan_block(plan, block, image, FUZZ_CAP) != UF2_OK)
        break;
    }
  } else {
    uint32_t pages = (len + UF2_PAGE_SIZE - 1) / UF2_PAGE_SIZE;
    for (uint32_t i = 0; i < pages; i++) {
      uint32_t off = i * UF2_PAGE_SIZE, n = len - off;
      memset(block, 0, sizeof(block));
      wr32(block, 0x0A324655u);
      wr32(block + 4, 0x9E5D5157u);
      wr32(block + 8, 0x2000u);
      wr32(block + 12, UF2_IMAGE_BASE + off);
      wr32(block + 16, UF2_PAGE_SIZE);
      wr32(block + 20, i);
      wr32(block + 24, pages);
      wr32(block + 28, 0xe48bff59u);
      memcpy(block + 32, data + off, n < UF2_PAGE_SIZE ? n : UF2_PAGE_SIZE);
      wr32(block + 508, 0x0AB16F30u);
      uf2_plan_block(plan, block, image, FUZZ_CAP);
    }
  }

  uint8_t *exact = malloc(plan->image_len ? plan->image_len : 1);
  memcpy(exact, image, plan->image_len);
  uf2_err_t err = uf2_plan_finish(plan, exact);
  uf2_err_text(err);
  uf2_scan_flash_writers(exact, plan->image_len);
  free(exact);

  // The scan also on the raw input, whose length need not be even.
  uint8_t *raw = malloc(len ? len : 1);
  memcpy(raw, data, len);
  uf2_scan_flash_writers(raw, len);
  free(raw);

  free(plan);
  free(image);
  return 0;
}
