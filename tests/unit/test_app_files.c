// Host unit tests for the per-app open-file list in src/os/app_identity.c
// (app_files_track / untrack / close_all), over the in-memory SD fake; the
// native handle registry (app_res_*) and the own-id appconfig gate.
// ASan (the unit build's default) turns a double close into a report: the
// fake's sdcard_fclose frees the handle.
#include "check.h"
#include "app_identity.h"
#include "fakes/sdcard_fake.h"
#include "../../src/drivers/sdcard.h"
#include "appconfig.h"

#include <string.h>

static app_entry_t make_app(const char *id) {
  app_entry_t a;
  memset(&a, 0, sizeof(a));
  snprintf(a.id, sizeof(a.id), "%s", id);
  snprintf(a.name, sizeof(a.name), "%s", id);
  snprintf(a.path, sizeof(a.path), "/apps/x");
  a.type = APP_TYPE_LUA;
  return a;
}

static sdfile_t open_new(const char *path) {
  return sdcard_fopen(path, "w");
}

static void test_no_app(void) {
  app_identity_end();
  sdfile_t f = open_new("/data/a.txt");
  CHECK(f != NULL);
  CHECK(!app_files_track(f));  // nothing running: refused
  CHECK(!app_files_untrack(f));
  CHECK_EQ_INT(app_files_close_all(), 0);
  CHECK_EQ_INT(app_files_open_count(), 0);
  sdcard_fclose(f);
}

static void test_track_untrack(void) {
  app_entry_t app = make_app("com.test.files");
  CHECK(app_identity_begin(&app));
  sdfile_t a = open_new("/data/a.txt"), b = open_new("/data/b.txt");
  CHECK(app_files_track(a));
  CHECK(app_files_track(b));
  CHECK_EQ_INT(app_files_open_count(), 2);
  CHECK(!app_files_track(NULL));
  // The app closes a: it owns the close only on the first untrack.
  CHECK(app_files_untrack(a));
  CHECK(!app_files_untrack(a));
  sdcard_fclose(a);
  CHECK_EQ_INT(app_files_open_count(), 1);
  // b is left open: the sweep closes it (ASan: exactly once).
  CHECK_EQ_INT(app_files_close_all(), 1);
  CHECK(!app_files_untrack(b));  // a late app-side close does nothing
  CHECK_EQ_INT(app_files_close_all(), 0);
  app_identity_end();
}

static void test_capacity(void) {
  app_entry_t app = make_app("com.test.cap");
  CHECK(app_identity_begin(&app));
  // One path, many handles (the fake's file table is small).
  for (int i = 0; i < APP_FILES_MAX; i++)
    CHECK(app_files_track(open_new("/data/many")));
  sdfile_t extra = open_new("/data/many");
  CHECK(!app_files_track(extra));  // full: the caller closes and fails
  sdcard_fclose(extra);
  CHECK_EQ_INT(app_files_open_count(), APP_FILES_MAX);
  // Ending the app (or starting the next) closes every leftover.
  app_entry_t next = make_app("com.test.next");
  CHECK(app_identity_begin(&next));
  CHECK_EQ_INT(app_files_open_count(), 0);
  app_identity_end();
}

// ── app_res_* ───────────────────────────────────────────────────────────────

static int s_released[64];
static void *s_released_h[64];
static int s_n_released;

static void record_release(int kind, void *h) {
  s_released[s_n_released] = kind;
  s_released_h[s_n_released++] = h;
}

static void test_res_no_app(void) {
  app_identity_end();
  int x;
  CHECK(!app_res_track(1, &x));
  CHECK(!app_res_untrack(1, &x));
  CHECK_EQ_INT(app_res_count(), 0);
  CHECK_EQ_INT(app_res_release_all(record_release), 0);
}

static void test_res_track_release(void) {
  app_entry_t app = make_app("com.test.res");
  app.type = APP_TYPE_NATIVE;
  CHECK(app_identity_begin(&app));
  // More than the initial capacity: the list grows.
  static int objs[40];
  for (int i = 0; i < 40; i++)
    CHECK(app_res_track(i % 3, &objs[i]));
  CHECK(!app_res_track(0, NULL));
  CHECK_EQ_INT(app_res_count(), 40);
  // The app frees one: only the first untrack, and only as its own kind.
  CHECK(!app_res_untrack(2, &objs[0]));  // objs[0] is kind 0
  CHECK(app_res_untrack(0, &objs[0]));
  CHECK(!app_res_untrack(0, &objs[0]));  // double free: no-op
  int stray;
  CHECK(!app_res_untrack(0, &stray));    // never tracked
  CHECK_EQ_INT(app_res_count(), 39);
  // The sweep releases the other 39 exactly once each, kinds intact.
  s_n_released = 0;
  CHECK_EQ_INT(app_res_release_all(record_release), 39);
  CHECK_EQ_INT(s_n_released, 39);
  for (int i = 0; i < s_n_released; i++) {
    int idx = (int)((int *)s_released_h[i] - objs);
    CHECK(idx >= 1 && idx < 40);
    CHECK_EQ_INT(s_released[i], idx % 3);
    for (int j = 0; j < i; j++)
      CHECK(s_released_h[j] != s_released_h[i]);
  }
  CHECK_EQ_INT(app_res_count(), 0);
  CHECK(!app_res_untrack(1, &objs[1]));  // late app-side free: no-op
  CHECK_EQ_INT(app_res_release_all(record_release), 0);
  // Still usable after a sweep; app_identity_end drops (and frees) the list.
  CHECK(app_res_track(5, &objs[5]));
  app_identity_end();
  CHECK_EQ_INT(app_res_count(), 0);
}

// ── app_config_load_own ─────────────────────────────────────────────────────

// Nothing of the list is left among a burst of handles once they are freed: the entries pack into
// the oldest chunks, which never move, and a chunk goes as soon as it empties. A list that grew
// (or shrank) by copying ended wherever it last moved, among a level's freed meshes, splitting
// the heap the app got back (Buck Graves: the largest block 3,392 KB before a level and its
// renderer, 1,876 KB after both were freed).
static int s_n_counted;
static void count_release(int kind, void *h) {
  (void)kind, (void)h;
  s_n_counted++;
}

static void test_res_keeps_no_room_it_no_longer_needs(void) {
  app_entry_t app = make_app("com.test.chunks");
  app.type = APP_TYPE_NATIVE;
  CHECK(app_identity_begin(&app));
  static int objs[5000];
  for (int i = 0; i < 10; i++) CHECK(app_res_track(1, &objs[i]));  // held all along
  CHECK_EQ_INT(app_res_capacity(), APP_RES_CHUNK);
  const app_res_chunk_t *const oldest = app_identity_current()->res;
  for (int i = 10; i < 5000; i++) CHECK(app_res_track(1, &objs[i]));
  CHECK(app_res_capacity() >= 5000 && app_res_capacity() < 5000 + APP_RES_CHUNK);
  for (int i = 4999; i >= 2000; i--) CHECK(app_res_untrack(1, &objs[i]));  // newest first
  for (int i = 10; i < 2000; i++) CHECK(app_res_untrack(1, &objs[i]));     // oldest first
  CHECK_EQ_INT(app_res_count(), 10);
  CHECK_EQ_INT(app_res_capacity(), APP_RES_CHUNK);
  CHECK(app_identity_current()->res == oldest);  // the chunk from before the burst, unmoved
  for (int i = 0; i < 10; i++) CHECK(app_res_untrack(1, &objs[i]));  // the ten still there
  CHECK_EQ_INT(app_res_count(), 0);
  CHECK_EQ_INT(app_res_capacity(), 0);  // and none at all once empty
  for (int i = 0; i < 300; i++) CHECK(app_res_track(i % 3, &objs[i]));  // it grows again
  CHECK_EQ_INT(app_res_count(), 300);
  s_n_counted = 0;
  CHECK_EQ_INT(app_res_release_all(count_release), 300);
  CHECK_EQ_INT(s_n_counted, 300);
  CHECK_EQ_INT(app_res_capacity(), 0);
  app_identity_end();
}

static void test_config_own_id(void) {
  app_entry_t app = make_app("com.test.cfg");
  CHECK(app_identity_begin(&app));
  CHECK(appconfig_get_app_id() == NULL);  // unbound at start
  CHECK(!app_config_load_own("com.test.other"));
  CHECK(appconfig_get_app_id() == NULL);  // refused: still unbound
  CHECK(!app_config_load_own(NULL));
  app_config_load_own("COM.Test.CFG");     // no file yet: false, but bound
  CHECK(appconfig_get_app_id() != NULL);
  CHECK(strcmp(appconfig_get_app_id(), "com.test.cfg") == 0);
  CHECK(!app_config_load_own("com.test.other"));
  CHECK(strcmp(appconfig_get_app_id(), "com.test.cfg") == 0);  // unchanged
  app_identity_end();
  CHECK(appconfig_get_app_id() == NULL);
}

static void test_launch_file(void) {
  app_entry_t app = make_app("com.test.file");
  // A non-canonical path installs nothing (and no return flag with it).
  app_identity_set_next_launch("/a//b", true, true);
  CHECK(app_identity_begin(&app));
  CHECK_STR(app_identity_current()->opened_file, "");
  CHECK_STR(app_identity_current()->grant_dir, "");
  CHECK(!app_identity_current()->returned);
  app_identity_end();

  // A path with no '/' at all installs no grant: neither the file nor a
  // folder (set_next_launch refuses it; begin would install nothing either).
  app_identity_set_next_launch("x.aa", true, false);
  CHECK(app_identity_begin(&app));
  CHECK_STR(app_identity_current()->opened_file, "");
  CHECK_STR(app_identity_current()->grant_dir, "");
  CHECK(!app_identity_may_read("/x.aa"));
  app_identity_end();

  // A root file: its folder is "/".
  app_identity_set_next_launch("/x.aa", true, true);
  CHECK(app_identity_begin(&app));
  CHECK_STR(app_identity_current()->opened_file, "/x.aa");
  CHECK_STR(app_identity_current()->grant_dir, "/");
  CHECK(app_identity_current()->returned);
  fs_access_t a;
  app_identity_access(&a);
  CHECK(fs_path_allowed_ex("/x.aa", true, &a));
  CHECK(app_identity_may_read("/y.aa"));
  CHECK(!app_identity_may_read("/d/y.aa"));
  app_identity_end();

  // The launch consumed it: the next gets nothing.
  CHECK(app_identity_begin(&app));
  CHECK_STR(app_identity_current()->opened_file, "");
  CHECK(!app_identity_current()->returned);
  CHECK(!app_identity_may_read("/x.aa"));
  app_identity_end();

  // A nested file: its parent folder.
  app_identity_set_next_launch("/music/a/x.aa", true, false);
  CHECK(app_identity_begin(&app));
  CHECK_STR(app_identity_current()->grant_dir, "/music/a");
  app_identity_end();
}

// The opened file's write grant follows the asking app's own write rights
// (file_rw): without it the file is readable (a direct child of its folder)
// and not writable; APP_FILE is the same either way.
static void test_launch_file_write_follows_the_caller(void) {
  app_entry_t app = make_app("com.test.rw");
  fs_access_t a;

  app_identity_set_next_launch("/music/a/x.aa", false, false);
  CHECK(app_identity_begin(&app));
  CHECK_STR(app_identity_current()->opened_file, "/music/a/x.aa");
  CHECK_STR(app_identity_current()->grant_dir, "/music/a");
  CHECK(!app_identity_current()->file_rw);
  app_identity_access(&a);
  CHECK(a.grant_file == NULL);
  CHECK(app_identity_may_read("/music/a/x.aa"));
  CHECK(app_identity_may_read("/music/a/y.aa"));
  CHECK(!fs_path_allowed_ex("/music/a/x.aa", true, &a));
  CHECK(!fs_path_allowed_ex("/music/a/y.aa", true, &a));
  app_identity_end();

  app_identity_set_next_launch("/music/a/x.aa", true, false);
  CHECK(app_identity_begin(&app));
  CHECK_STR(app_identity_current()->opened_file, "/music/a/x.aa");
  CHECK(app_identity_current()->file_rw);
  app_identity_access(&a);
  CHECK(app_identity_may_read("/music/a/x.aa"));
  CHECK(fs_path_allowed_ex("/music/a/x.aa", true, &a));
  CHECK(!fs_path_allowed_ex("/music/a/y.aa", true, &a));  // the file only
  app_identity_end();

  // Taken by that launch: the next gets neither the file nor the flag.
  CHECK(app_identity_begin(&app));
  CHECK(!app_identity_current()->file_rw);
  app_identity_access(&a);
  CHECK(!fs_path_allowed_ex("/music/a/x.aa", true, &a));
  app_identity_end();

  // A return keeps the flag it is given (the session passes the hop's own).
  app_identity_set_next_launch("/music/a/x.aa", false, true);
  CHECK(app_identity_begin(&app));
  CHECK(app_identity_current()->returned);
  CHECK(!app_identity_current()->file_rw);
  app_identity_access(&a);
  CHECK(app_identity_may_read("/music/a/x.aa"));
  CHECK(!fs_path_allowed_ex("/music/a/x.aa", true, &a));
  app_identity_end();

  // A refused (non-canonical) path keeps no flag either.
  app_identity_set_next_launch("/music//a/x.aa", true, false);
  CHECK(app_identity_begin(&app));
  CHECK_STR(app_identity_current()->opened_file, "");
  CHECK(!app_identity_current()->file_rw);
  app_identity_end();
}

int main(void) {
  sdfake_reset();
  test_launch_file();
  test_launch_file_write_follows_the_caller();
  test_no_app();
  test_track_untrack();
  test_capacity();
  test_res_no_app();
  test_res_track_release();
  test_res_keeps_no_room_it_no_longer_needs();
  test_config_own_id();
  return check_report("test_app_files");
}
