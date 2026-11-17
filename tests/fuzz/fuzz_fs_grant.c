// libFuzzer target for the file grants in src/os/fs_path.c.  The input is a
// granted file path, a NUL, then the path an app asks for.  With only the
// grant (grant_file and its folder as grant_dir), a write may be allowed for
// the granted file alone, and a read only for that file, its folder, a direct
// child of the folder or something under /system/lib/.
#include "fs_path.h"
#include "mv_path.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  const uint8_t *nul = memchr(data, 0, size);
  if (!nul)
    return 0;
  char grant_in[256], path[256], file[256], dir[256];
  size_t gl = (size_t)(nul - data), pl = size - gl - 1;
  if (gl >= sizeof(grant_in) || pl >= sizeof(path))
    return 0;
  memcpy(grant_in, data, gl);
  grant_in[gl] = '\0';
  memcpy(path, nul + 1, pl);
  path[pl] = '\0';

  if (!mv_path_canon(grant_in, file, sizeof(file)))
    return 0;
  strcpy(dir, file);
  char *slash = strrchr(dir, '/');
  if (slash == dir)
    dir[1] = '\0';  // a root file's folder is "/"
  else
    *slash = '\0';

  fs_access_t a = { .grant_dir = dir, .grant_file = file };
  if (fs_path_allowed_ex(path, true, &a) && strcasecmp(path, file) != 0)
    abort();
  if (fs_path_allowed_ex(path, false, &a)) {
    size_t dn = strlen(dir);
    const char *name = NULL;
    if (dn == 1)
      name = path + 1;
    else if (strncasecmp(path, dir, dn) == 0 && path[dn] == '/')
      name = path + dn + 1;
    bool ok = strcasecmp(path, file) == 0 || strcasecmp(path, dir) == 0 ||
              strncasecmp(path, "/system/lib/", 12) == 0 ||
              (name && name[0] && !strpbrk(name, "/\\"));
    if (!ok)
      abort();
  }
  return 0;
}
