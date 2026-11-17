// libFuzzer target for src/os/file_types.c: the /system/file-types.json
// reader over arbitrary bytes (not NUL-terminated: the buffer is exactly
// `size` bytes).  A store that parses must format, and the format must parse
// and format to the same bytes.
#include "file_types.h"
#include "umm_malloc.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  char *in = malloc(size ? size : 1);
  if (!in)
    return 0;
  if (size)
    memcpy(in, data, size);
  ft_store_t *a = ft_store_new();
  ft_store_t *b = ft_store_new();
  if (a && b && ft_store_parse(a, in, size)) {
    int la = 0, lb = 0;
    char *fa = ft_store_format(a, &la);
    if (!fa)
      abort();
    if (la > FT_STORE_MAX_BYTES || (int)strlen(fa) != la)
      abort();
    if (!ft_store_parse(b, fa, (size_t)la))
      abort();
    char *fb = ft_store_format(b, &lb);
    if (!fb || la != lb || memcmp(fa, fb, (size_t)la) != 0)
      abort();
    umm_free(fa);
    umm_free(fb);
  }
  ft_store_free(a);
  ft_store_free(b);
  free(in);
  return 0;
}
