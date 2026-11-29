#pragma once

// Filesystem sandbox predicate: may an app touch `path`?
//
// Pure (no Lua, no SD): the Lua bridge's fs_sandbox_check() gathers the
// app's identity and calls this.  Host-tested in tests/unit/test_fs_path.c.
//
// Rules (unchanged from the original fs_sandbox_check):
//   - path must be absolute and contain no ".." anywhere;
//   - reads of /system/lib/... (shared Lua libraries) are always allowed;
//   - root_fs ("root-filesystem" requirement) allows everything else;
//   - data_dir ("/data/<app id>") and everything under it: read + write;
//   - app_dir ("/apps/<dir>") and everything under it: read only.
//
// fs_path_allowed_ex() adds grants for opening a file (fs_access_t):
//   - app_dir_flat: app_dir's direct children only, read only (a Run
//     script's folder): a subfolder is a child and can be read or listed,
//     what is inside it is refused;
//   - grant_dir: it and its direct children, read only (an opened file's
//     folder, for a playlist or the next picture);
//   - grant_file: exactly that path, read + write (the opened file, given
//     only when the app that asked could write it: app_identity.h; a
//     read-only opened file is a direct child of grant_dir instead).
// A direct child is dir, '/', then a non-empty name with no '/', '\\' or byte
// below 0x20 and not "." (FatFS resolves those to the folder itself); for
// dir "/" the name follows the single '/'.  Grants come after the base rules
// (absolute, no "..", /system/lib/), so they never relax them.  Directories
// are given without a trailing '/' (except "/"): a grant_dir or flat app_dir
// ending in '/' grants nothing at all.  NULL or "" grants nothing.
//
// A directory matches only at a component boundary, so "/data/com.a" does
// not grant "/data/com.abc".  NULL or empty app_dir / data_dir grant nothing.
// Prefixes compare case-insensitively, as FatFS resolves names.

#include <stdbool.h>
#include <stddef.h>

bool fs_path_allowed(const char *path, bool write, const char *app_dir,
                     const char *data_dir, bool root_fs);

typedef struct {
    const char *app_dir;     // read: it and everything under it, or with app_dir_flat its direct children only
    bool app_dir_flat;       // Run script's folder
    const char *data_dir;    // read + write: it and everything under it
    const char *grant_dir;   // read: it and its direct children (an opened file's folder)
    const char *grant_file;  // read + write: exactly this path (the opened file, if the asking app could write it)
    bool root_fs;            // everything (still no relative paths, no "..")
} fs_access_t;

// fs_path_allowed with the grants above; a NULL `a` grants nothing.
bool fs_path_allowed_ex(const char *path, bool write, const fs_access_t *a);

// Is name[0..len) a safe single path component an app may choose (a
// game.save slot)?  1..max_len bytes of [A-Za-z0-9._-], no "..", no leading
// "." (so neither "." nor hidden names).  `len` is the caller's byte count,
// so an embedded NUL is refused rather than silently truncating the name.
bool fs_name_valid(const char *name, size_t len, size_t max_len);
