#include "fs_path.h"

#include <string.h>
#include <strings.h>

// FatFS names are case-insensitive, so every prefix test is too: "/DATA/X"
// is the same directory as "/data/x", and an allow-list compared
// case-sensitively would only refuse legitimate spellings.

// path is dir itself or lies beneath it.
static bool path_under(const char *path, const char *dir) {
    if (!dir || !dir[0])
        return false;
    size_t n = strlen(dir);
    return strncasecmp(path, dir, n) == 0 && (path[n] == '\0' || path[n] == '/');
}

// path is a direct child of dir: dir, a '/', then a non-empty name with no
// '/' or '\\' (FatFS reads a backslash as a separator) or byte below 0x20 (it ends
// a name there), and not "." (the folder itself).  dir "/" is followed
// by the one '/' it already ends in.  dir itself is not a child.
static bool path_child(const char *path, const char *dir) {
    if (!dir || !dir[0])
        return false;
    size_t n = strlen(dir);
    if (n > 1 && dir[n - 1] == '/')
        return false;  // "dir//name" would collapse to a child: grant nothing
    const char *name;
    if (n == 1 && dir[0] == '/') {
        name = path + 1;
    } else {
        if (strncasecmp(path, dir, n) != 0 || path[n] != '/')
            return false;
        name = path + n + 1;
    }
    if (name[0] == '\0' || (name[0] == '.' && name[1] == '\0'))
        return false;  // "." is the folder itself (FF_FS_RPATH)
    for (const char *p = name; *p; p++)
        if (*p == '/' || *p == '\\' || (unsigned char)*p < 0x20)
            return false;  // FatFS ends a name at a byte below 0x20
    return true;
}

static bool trailing_slash(const char *dir) {
    size_t n = strlen(dir);
    return n > 1 && dir[n - 1] == '/';
}

// path is exactly file (case-insensitively).
static bool path_is(const char *path, const char *file) {
    return file && file[0] && strcasecmp(path, file) == 0;
}

bool fs_path_allowed_ex(const char *path, bool write, const fs_access_t *a) {
    if (!path || path[0] != '/')
        return false;  // require absolute paths
    if (strstr(path, ".."))
        return false;  // reject traversal

    // Read-only shared libraries for every app.
    if (!write && strncasecmp(path, "/system/lib/", 12) == 0)
        return true;

    if (!a)
        return false;
    if (a->root_fs)
        return true;

    if (path_under(path, a->data_dir) || path_is(path, a->grant_file))
        return true;
    if (write)
        return false;
    if (a->app_dir_flat ? path_child(path, a->app_dir)
                        : path_under(path, a->app_dir))
        return true;
    return (path_is(path, a->grant_dir) && !trailing_slash(a->grant_dir)) ||
           path_child(path, a->grant_dir);
}

bool fs_path_allowed(const char *path, bool write, const char *app_dir,
                     const char *data_dir, bool root_fs) {
    fs_access_t a = { .app_dir = app_dir, .data_dir = data_dir, .root_fs = root_fs };
    return fs_path_allowed_ex(path, write, &a);
}

bool fs_name_valid(const char *name, size_t len, size_t max_len) {
    if (!name || len == 0 || len > max_len || name[0] == '.')
        return false;
    for (size_t i = 0; i < len; i++) {
        char c = name[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!ok)
            return false;
        if (c == '.' && i + 1 < len && name[i + 1] == '.')
            return false;
    }
    return true;
}
