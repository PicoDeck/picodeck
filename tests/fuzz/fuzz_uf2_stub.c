// libFuzzer target for src/os/uf2_stub.c.  Byte 0: flash mode (3 bits) and
// clock divider; byte 1: the image's length in pages and, in bit 7, how to read
// the rest; byte 2: room past the image.  The rest are edits to a good image
// (tests/unit/start_stub_image.h), four bytes each: an offset and a halfword.
// Or, with bit 7, the image itself.  A refusal must leave everything alone; an
// acceptance may change only the reset vector and the added page, and must
// leave an image with sound boot information.
#include "start_stub_image.h"

#include <stdlib.h>

#define MAX_LEN (64u * 1024u)

static void require(bool ok) {
  if (!ok)
    abort();
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size < 3 || size > MAX_LEN)
    return 0;
  uint32_t mode = data[0] & 7u, clkdiv = data[0] >> 3;
  bool raw = data[1] & 0x80;
  uint32_t len = ((data[1] & 0x7fu) % 40 + 2) * UF2_PAGE_SIZE;
  uint32_t room = data[2] * 2u;
  data += 3, size -= 3;
  if (raw)
    len = (uint32_t)size;

  // Exactly sized, so ASan sees any overrun.
  uint32_t cap = len + room;
  uint8_t *now = malloc(cap ? cap : 1), *was = malloc(cap ? cap : 1);
  memset(now, 0xA5, cap);
  if (raw) {
    memcpy(now, data, len);
  } else {
    ss_build(now, len);
    for (; size >= 4; data += 4, size -= 4)
      memcpy(now + (data[0] | (uint32_t)data[1] << 8) % (len / 2) * 2, data + 2, 2);
  }
  memcpy(was, now, cap);

  uint32_t n = len;
  if (uf2_add_start_stub(now, &n, cap, mode, clkdiv) == UF2_OK) {
    require(uf2_xip_words_ok(mode, clkdiv));
    require(n == len + UF2_PAGE_SIZE && n <= cap);
    require(len % 4096 != 0);
    uint32_t entry = ss_get(was + 4);
    require(ss_get(now + 4) == ((UF2_IMAGE_BASE + len) | 1));
    require((entry & 1) && entry - UF2_IMAGE_BASE < len);
    require(ss_get(now + len + 20) == 0x400e000cu);
    require(ss_get(now + len + 24) == mode);
    require(ss_get(now + len + 28) == clkdiv);
    require(ss_get(now + len + 32) == entry);
    uf2_boot_t boot;
    require(uf2_boot_info(now, n, &boot) == UF2_OK);
    require(boot.plain && !boot.sealed && boot.end <= len);
    require(uf2_add_start_stub(now, &n, cap, mode, clkdiv) != UF2_OK);
    memcpy(was + 4, now + 4, 4);
    memcpy(was + len, now + len, UF2_PAGE_SIZE);
  } else {
    require(n == len);
  }
  require(memcmp(was, now, cap) == 0);
  free(was);
  free(now);
  return 0;
}
