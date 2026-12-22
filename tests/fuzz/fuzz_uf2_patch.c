// libFuzzer target for src/os/uf2_patch.c.  The first byte picks a synthetic
// guest (tests/unit/flash_writer_image.h) and a slot; the rest are edits to it,
// four bytes each: an offset and a halfword.  Or, with bit 7 of it set, the rest
// is the image.  A refusal must leave the image alone; an acceptance may change
// only the two 14-byte runs the header documents, and a synthetic guest's
// patched functions are run and must still be right.
#include "uf2_patch.h"

#include "flash_writer_image.h"

#include <stdlib.h>

static void require(bool ok) {
  if (!ok)
    abort();
}

// The changes are two runs of UF2_PATCH_BYTES, each the documented code.
static void check_changes(const uint8_t *was, const uint8_t *now, uint32_t len,
                          uint32_t slot) {
  int runs = 0;
  for (uint32_t i = 0; i < len; i++) {
    if (was[i] == now[i])
      continue;
    uint32_t p = i & ~1u;
    require(p + UF2_PATCH_BYTES <= len);
    uint32_t off = fw_get(now, p) & 15, cnt = fw_get(now, p + 2) & 15;
    require(fw_get(now, p) == (0xea40u | off));
    require(fw_get(now, p + 2) == (0x0100u | cnt));
    require(fw_get(now, p + 4) == 0x0dc9u);
    require((fw_get(now, p + 6) & 0xff00u) == 0xd100u);
    require(fw_get(now, p + 8) == (0xf500u | off));
    require(fw_get(now, p + 10) == ((slot == 0x400000u ? 0x80u : 0u) | off << 8));
    require(fw_get(now, p + 12) == 0x2104u);
    require(off >= 4 && off < 12 && cnt >= 4 && cnt < 12 && off != cnt);
    require(fw_get(was, p + 8) == 0xbf54u && fw_get(was, p + 12) == 0x2104u);
    runs++;
    i = p + UF2_PATCH_BYTES - 1;
  }
  require(runs == 2);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static fw_image_t f;
  if (size < 1 || size > 64u * 1024u)
    return 0;
  uint32_t pick = data[0], slot = pick & 0x40 ? 0x800000u : 0x400000u;
  bool raw = pick & 0x80;
  data++, size--;
  uint32_t len = (uint32_t)size;
  if (!raw) {
    fw_build(&f, &fw_shapes[(pick & 0x3f) % 3]);
    for (; size >= 4; data += 4, size -= 4)
      fw_put(f.img, fw_get(data, 0) % (FW_LEN / 2) * 2, fw_get(data, 2));
    data = f.img;
    len = f.len;
  }

  // Exactly sized, so ASan sees any overread.
  uint8_t *was = malloc(len ? len : 1), *now = malloc(len ? len : 1);
  memcpy(was, data, len);
  memcpy(now, data, len);
  if (uf2_patch_flash_writers(now, len, slot) == UF2_OK) {
    check_changes(was, now, len, slot);
    require(uf2_patch_flash_writers(now, len, slot) != UF2_OK);
    if (!raw) {
      memcpy(f.img, now, len);
      // An edit may have lowered the bound; the shapes all have it at 4 MB.
      uint32_t at = f.bound[0];
      if (fw_get(was, at) == 0xf5b3u && fw_get(was, at + 2) == 0x0f80u)
        require(fw_all_behave(&f, slot, 0x400000));
    }
  } else {
    require(memcmp(was, now, len) == 0);
  }
  free(was);
  free(now);
  return 0;
}
