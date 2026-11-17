// Host unit tests for src/os/fs_path.c (the fs sandbox predicate).
// Cases follow specs/test-audit-2026-09-24.md §3.1.
#include "check.h"
#include "fs_path.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <strings.h>

#define APP  "/apps/sandbox_test"
#define DATA "/data/com.test.sandbox"

typedef struct {
  const char *path;
  bool write;
  bool root;
  bool want;
} case_t;

static const case_t k_cases[] = {
    // Baseline (no requirements)
    {"/apps/sandbox_test/main.lua", false, false, true},
    {"/apps/sandbox_test", false, false, true},
    {"/apps/sandbox_test/main.lua", true, false, false},  // bundle is read-only
    {"/data/com.test.sandbox/x", true, false, true},
    {"/data/com.test.sandbox/x", false, false, true},
    {"/data/com.test.sandbox", true, false, true},
    {"/data/com.test.sandbox/sub/dir/f", true, false, true},
    {"/system/config.json", false, false, false},
    {"/system/config.json", true, false, false},
    {"/data/com.other/x", true, false, false},
    {"/data/com.other/x", false, false, false},
    {"/apps/fs_test/main.lua", false, false, false},
    {"apps/sandbox_test/main.lua", false, false, false},  // relative
    {"", false, false, false},
    {"/data/com.test.sandboxEVIL/x", true, false, false},  // prefix confusion
    {"/data/com.test.sandboxEVIL/x", false, false, false},
    {"/apps/sandbox_testEVIL/x", false, false, false},
    {"/data/com.test.sandbox/../com.other/x", true, false, false},  // traversal
    {"/data/com.test.sandbox/a..b", true, false, false},  // any ".." is refused
    {"/apps/sandbox_test/../fs_test/main.lua", false, false, false},
    {"/data", true, false, false},
    {"/", false, false, false},
    // Shared libraries: read-only for everyone
    {"/system/lib/download.lua", false, false, true},
    {"/system/lib/download.lua", true, false, false},
    {"/system/lib/../config.json", false, false, false},
    {"/system/libX/y", false, false, false},
    // root-filesystem
    {"/system/config.json", false, true, true},
    {"/system/config.json", true, true, true},
    {"/data/com.other/x", true, true, true},
    {"/system/lib/download.lua", true, true, true},
    {"/../etc/passwd", false, true, false},  // ".." refused even with root
    {"relative", false, true, false},
    // FatFS is case-insensitive: another spelling of an allowed tree is the
    // same tree, and another spelling of a denied one is still denied.
    {"/DATA/COM.TEST.SANDBOX/x", true, false, true},
    {"/Data/Com.Test.Sandbox", true, false, true},
    {"/Apps/Sandbox_Test/main.lua", false, false, true},
    {"/APPS/SANDBOX_TEST/main.lua", true, false, false},
    {"/SYSTEM/LIB/download.lua", false, false, true},
    {"/System/Lib/download.lua", true, false, false},
    {"/DATA/COM.TEST.SANDBOXEVIL/x", true, false, false},
    {"/DATA/COM.OTHER/x", false, false, false},
    {"/SYSTEM/config.json", false, false, false},
};

// The body of fs_path_allowed before grants existed (f90e13bb), kept as the
// reference the extended predicate must match with no grants.
static bool path_under_ref(const char *path, const char *dir) {
  if (!dir || !dir[0]) return false;
  size_t n = strlen(dir);
  return strncasecmp(path, dir, n) == 0 && (path[n] == '\0' || path[n] == '/');
}
static bool old_fs_path_allowed(const char *path, bool write, const char *app_dir,
                                const char *data_dir, bool root_fs) {
  if (!path || path[0] != '/') return false;
  if (strstr(path, "..")) return false;
  if (!write && strncasecmp(path, "/system/lib/", 12) == 0) return true;
  if (root_fs) return true;
  bool in_data = path_under_ref(path, data_dir);
  if (write) return in_data;
  return in_data || path_under_ref(path, app_dir);
}

static void test_table(void) {
  for (size_t i = 0; i < sizeof(k_cases) / sizeof(k_cases[0]); i++) {
    const case_t *c = &k_cases[i];
    bool got = fs_path_allowed(c->path, c->write, APP, DATA, c->root);
    if (got != c->want)
      printf("  case %zu: '%s' write=%d root=%d -> %d, want %d\n", i, c->path,
             c->write, c->root, got, c->want);
    CHECK(got == c->want);
  }
}

static void test_missing_identity(void) {
  CHECK(!fs_path_allowed(NULL, false, APP, DATA, true));
  CHECK(!fs_path_allowed("/data/com.test.sandbox/x", true, APP, NULL, false));
  CHECK(!fs_path_allowed("/data/com.test.sandbox/x", true, APP, "", false));
  CHECK(!fs_path_allowed("/apps/sandbox_test/x", false, NULL, DATA, false));
  CHECK(!fs_path_allowed("/apps/sandbox_test/x", false, "", DATA, false));
  // An empty dir must not match everything at a boundary ("" + '/').
  CHECK(!fs_path_allowed("/x", true, "", "", false));
  CHECK(fs_path_allowed("/system/lib/x.lua", false, NULL, NULL, false));
}

// The identity's own spelling does not matter either (ids are folded to lower
// case by the manifest reader, app dirs keep the SD's spelling).
static void test_identity_case(void) {
  CHECK(fs_path_allowed("/data/com.a/x", true, "/apps/A", "/data/COM.A", false));
  CHECK(fs_path_allowed("/apps/a/main.lua", false, "/apps/A", "/data/com.a",
                        false));
  CHECK(!fs_path_allowed("/apps/ab/main.lua", false, "/apps/A", "/data/com.a",
                         false));
}

// A single path component an app may name (game.save slots).
static void test_name_valid(void) {
  static const struct { const char *s; bool want; } k[] = {
    {"slot1", true},       {"A-z_0.9", true},     {"a.b.c", true},
    {"high_score", true},  {"x.", true},
    {"", false},           {".", false},          {"..", false},
    {".hidden", false},    {"a..b", false},       {"../x", false},
    {"a/b", false},        {"a\\b", false},       {"a b", false},
    {"a:b", false},        {"caf\xc3\xa9", false}, {"a*", false},
  };
  for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
    bool got = fs_name_valid(k[i].s, strlen(k[i].s), 16);
    if (got != k[i].want)
      printf("  name '%s' -> %d, want %d\n", k[i].s, got, k[i].want);
    CHECK(got == k[i].want);
  }
  // Embedded NUL: the Lua length counts it, strlen would not.
  CHECK(!fs_name_valid("a\0b", 3, 16));
  // Length limit is inclusive.
  CHECK(fs_name_valid("abcdefghijklmnop", 16, 16));
  CHECK(!fs_name_valid("abcdefghijklmnopq", 17, 16));
  CHECK(!fs_name_valid(NULL, 0, 16));
}

static const fs_access_t GRANT = { .grant_dir = "/music/a", .grant_file = "/music/a/x.mp3" };
static void test_grant_reads_the_folder_and_its_files(void) {
  CHECK(fs_path_allowed_ex("/music/a/y.mp3", false, &GRANT));
  CHECK(fs_path_allowed_ex("/music/a", false, &GRANT));
  CHECK(fs_path_allowed_ex("/MUSIC/A/Y.MP3", false, &GRANT));
  CHECK(!fs_path_allowed_ex("/music/a/sub/z.mp3", false, &GRANT));
  CHECK(!fs_path_allowed_ex("/music/a/sub\\z.mp3", false, &GRANT));
  CHECK(!fs_path_allowed_ex("/music/a//z.mp3", false, &GRANT));
  CHECK(!fs_path_allowed_ex("/music/a/", false, &GRANT));
  CHECK(!fs_path_allowed_ex("/music/ab/y.mp3", false, &GRANT));
  CHECK(!fs_path_allowed_ex("/music/a/../b/y.mp3", false, &GRANT));
  CHECK(!fs_path_allowed_ex("/music", false, &GRANT));
  CHECK(!fs_path_allowed_ex("/music/a/.", false, &GRANT));
  CHECK(!fs_path_allowed_ex("/music/a/.\x01", false, &GRANT));
  CHECK(!fs_path_allowed_ex("/music/a/y\x01", false, &GRANT));
  CHECK(fs_path_allowed_ex("/music/a/.hidden", false, &GRANT));
  fs_access_t ts = { .grant_dir = "/music/a/" };
  CHECK(!fs_path_allowed_ex("/music/a/", false, &ts));
  CHECK(!fs_path_allowed_ex("/music/a//y.mp3", false, &ts));
  CHECK(!fs_path_allowed_ex("/music/a/y.mp3", false, &ts));
  CHECK(!fs_path_allowed_ex("music/a/y.mp3", false, &GRANT));
}
static void test_grant_writes_only_the_file(void) {
  CHECK(fs_path_allowed_ex("/music/a/x.mp3", true, &GRANT));
  CHECK(fs_path_allowed_ex("/Music/A/X.MP3", true, &GRANT));
  CHECK(!fs_path_allowed_ex("/music/a/y.mp3", true, &GRANT));
  CHECK(!fs_path_allowed_ex("/music/a/x.mp3.tmp", true, &GRANT));
  CHECK(!fs_path_allowed_ex("/music/a", true, &GRANT));
  // The file grant alone reads the file but not its neighbours.
  fs_access_t f = { .grant_file = "/music/a/x.mp3" };
  CHECK(fs_path_allowed_ex("/music/a/x.mp3", false, &f));
  CHECK(!fs_path_allowed_ex("/music/a/y.mp3", false, &f));
  CHECK(!fs_path_allowed_ex("/music/a/x.mp3/y", false, &f));
}
static void test_flat_app_dir(void) {
  fs_access_t s = { .app_dir = "/scripts", .app_dir_flat = true };
  CHECK(fs_path_allowed_ex("/scripts/util.lua", false, &s));
  CHECK(!fs_path_allowed_ex("/scripts/lib/util.lua", false, &s));
  CHECK(!fs_path_allowed_ex("/scripts/util.lua", true, &s));
  fs_access_t r = { .app_dir = "/", .app_dir_flat = true };
  CHECK(fs_path_allowed_ex("/util.lua", false, &r));
  CHECK(!fs_path_allowed_ex("//util.lua", false, &r));
  CHECK(!fs_path_allowed_ex("/a/util.lua", false, &r));
  // "." and a name cut at a control byte resolve to the folder itself.
  CHECK(!fs_path_allowed_ex("/scripts", false, &s));
  CHECK(!fs_path_allowed_ex("/scripts/", false, &s));
  CHECK(!fs_path_allowed_ex("/scripts/.", false, &s));
  CHECK(!fs_path_allowed_ex("/scripts/.\x01", false, &s));
  CHECK(!fs_path_allowed_ex("/scripts/a\x01b", false, &s));
  CHECK(!fs_path_allowed_ex("/scripts/a\x1f", false, &s));
  CHECK(!fs_path_allowed_ex("/.", false, &r));
  CHECK(!fs_path_allowed_ex("/.\x01", false, &r));
  CHECK(fs_path_allowed_ex("/scripts/sub", false, &s));  // a subfolder itself
  CHECK(fs_path_allowed_ex("/scripts/.hidden", false, &s));
  // A trailing slash on the folder grants nothing.
  fs_access_t t = { .app_dir = "/scripts/", .app_dir_flat = true };
  CHECK(!fs_path_allowed_ex("/scripts//util.lua", false, &t));
  CHECK(!fs_path_allowed_ex("/scripts/util.lua", false, &t));
}
static void test_grant_root_folder(void) {
  fs_access_t g = { .grant_dir = "/", .grant_file = "/x.txt" };
  CHECK(fs_path_allowed_ex("/y.txt", false, &g));
  CHECK(!fs_path_allowed_ex("/data/com.a/k.txt", false, &g));
  CHECK(!fs_path_allowed_ex("/.", false, &g));
  CHECK(!fs_path_allowed_ex("/y.txt", true, &g));
  CHECK(fs_path_allowed_ex("/x.txt", true, &g));
}
static void test_empty_grants_grant_nothing(void) {
  fs_access_t e = { .grant_dir = "", .grant_file = "" };
  CHECK(!fs_path_allowed_ex("/x", false, &e));
  CHECK(!fs_path_allowed_ex("/", false, &e));
  CHECK(!fs_path_allowed_ex("/x", true, &e));
  CHECK(!fs_path_allowed_ex("/x", false, NULL));
  CHECK(fs_path_allowed_ex("/system/lib/x.lua", false, NULL));
}
// Grants never relax the base rules: absolute only, no "..", read-only lib.
static void test_grants_keep_base_rules(void) {
  fs_access_t g = { .grant_dir = "/music", .grant_file = "/music/..x" };
  CHECK(!fs_path_allowed_ex("/music/..x", false, &g));
  CHECK(!fs_path_allowed_ex("/music/..x", true, &g));
  CHECK(fs_path_allowed_ex("/system/lib/a.lua", false, &g));
  CHECK(!fs_path_allowed_ex("/system/lib/a.lua", true, &g));
}
static void test_ex_without_grants_matches_old_rules(void) {
  // Every table path, read and write, with the three base fields only.
  for (size_t i = 0; i < sizeof(k_cases) / sizeof(k_cases[0]); i++) {
    const case_t *c = &k_cases[i];
    for (int w = 0; w < 2; w++) {
      fs_access_t a = { .app_dir = APP, .data_dir = DATA, .root_fs = c->root };
      bool want = old_fs_path_allowed(c->path, w, APP, DATA, c->root);
      CHECK(fs_path_allowed_ex(c->path, w, &a) == want);
      CHECK(fs_path_allowed(c->path, w, APP, DATA, c->root) == want);
    }
  }
  static const char *extra[] = {"/apps/sandbox_test/", "/data/com.test.sandbox/",
      "/DATA/com.test.sandbox/x", "/system/lib/", "/system/lib", "/x", "//x",
      "/data/com.test.sandbox\\x", "/apps/sandbox_test/a/b/c"};
  for (size_t i = 0; i < sizeof(extra) / sizeof(extra[0]); i++)
    for (int w = 0; w < 2; w++)
      for (int r = 0; r < 2; r++) {
        fs_access_t a = { .app_dir = APP, .data_dir = DATA, .root_fs = r };
        bool want = old_fs_path_allowed(extra[i], w, APP, DATA, r);
        CHECK(fs_path_allowed_ex(extra[i], w, &a) == want);
        CHECK(fs_path_allowed(extra[i], w, APP, DATA, r) == want);
      }
}

int main(void) {
  test_name_valid();
  test_table();
  test_missing_identity();
  test_identity_case();
  test_grant_reads_the_folder_and_its_files();
  test_grant_writes_only_the_file();
  test_flat_app_dir();
  test_grant_root_folder();
  test_empty_grants_grant_nothing();
  test_grants_keep_base_rules();
  test_ex_without_grants_matches_old_rules();
  return check_report("test_fs_path");
}
