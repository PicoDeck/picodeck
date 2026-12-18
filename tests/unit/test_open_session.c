// Host tests for the open session: the return list, the pending request and
// the caller check (open_session.c, pure).
#include "check.h"
#include "open_session.h"
#include "fs_path.h"

#include <stdbool.h>
#include <stdio.h>

void umm_fake_fail(bool fail);

static open_hop_t hop(const char *p) {
  open_hop_t h = {.kind = OPEN_HOP_APP};
  snprintf(h.path, sizeof h.path, "%s", p);
  return h;
}

// Must run before any successful init: the block is allocated once per boot.
static void test_init_out_of_memory(void) {
  CHECK(open_session_cur() == NULL);   // no block yet: no scratch hops
  CHECK(open_session_next() == NULL);
  umm_fake_fail(true);
  CHECK(!open_session_init());
  CHECK(open_session_cur() == NULL);
  open_hop_t x = hop("/apps/x");
  CHECK(!open_session_set_request(&x));
  CHECK(!open_session_set_request_after(&x, 5, true));
  CHECK(!open_session_pending());
  CHECK_EQ_INT((int)open_session_request_ms(), 0);
  CHECK(!open_session_request_input());
  umm_fake_fail(false);
  CHECK(open_session_init());
  CHECK(open_session_init());  // idempotent
}

static void test_return_list_is_newest_first(void) {
  open_session_reset();
  open_hop_t a = hop("/apps/a"), b = hop("/apps/b"), o;
  open_session_push_return(&a);
  open_session_push_return(&b);
  CHECK_EQ_INT(open_session_depth(), 2);
  CHECK(open_session_pop_return(&o)); CHECK_STR(o.path, "/apps/b");
  CHECK(open_session_pop_return(&o)); CHECK_STR(o.path, "/apps/a");
  CHECK(!open_session_pop_return(&o));
}

static void test_return_list_drops_the_oldest(void) {
  open_session_reset();
  const char *n[] = {"/a", "/b", "/c", "/d", "/e"};
  for (int i = 0; i < 5; i++) { open_hop_t h = hop(n[i]); open_session_push_return(&h); }
  CHECK_EQ_INT(open_session_depth(), OPEN_RETURN_DEPTH);
  open_hop_t o;
  for (int i = 4; i >= 1; i--) { CHECK(open_session_pop_return(&o)); CHECK_STR(o.path, n[i]); }
  CHECK(!open_session_pop_return(&o));
}

static void test_request_is_taken_once(void) {
  open_session_reset();
  open_hop_t x = hop("/apps/x"), y = hop("/apps/y"), o;
  CHECK(!open_session_pending());
  CHECK(open_session_set_request(&x));
  CHECK(open_session_set_request(&y));  // replaces
  CHECK(open_session_pending());
  CHECK(open_session_take_request(&o)); CHECK_STR(o.path, "/apps/y");
  CHECK(!open_session_pending());
  CHECK(!open_session_take_request(&o));
}

// The request's age travels with it, and outlives the take (the session
// loop reads it after taking the hop).
static void test_request_age(void) {
  open_session_reset();
  open_hop_t x = hop("/apps/x"), o;
  CHECK(open_session_set_request_after(&x, 2500, true));
  CHECK_EQ_INT((int)open_session_request_ms(), 2500);
  CHECK(open_session_request_input());
  CHECK(open_session_take_request(&o));
  CHECK_EQ_INT((int)open_session_request_ms(), 2500);
  CHECK(open_session_request_input());
  CHECK(open_session_set_request(&x));  // plain: "at once", no input
  CHECK_EQ_INT((int)open_session_request_ms(), 0);
  CHECK(!open_session_request_input());
  CHECK(open_session_set_request_after(&x, 1999, true));
  CHECK(open_session_set_request_after(&x, 40, false));  // replaces, both
  CHECK(open_session_take_request(&o));
  CHECK_EQ_INT((int)open_session_request_ms(), 40);
  CHECK(!open_session_request_input());
}

static void test_reset_clears_both(void) {
  open_hop_t x = hop("/apps/x"), o;
  open_session_push_return(&x);
  open_session_set_request(&x);
  open_session_reset();
  CHECK_EQ_INT(open_session_depth(), 0);
  CHECK(!open_session_pending());
  CHECK(!open_session_take_request(&o));
  CHECK(!open_session_pop_return(&o));
}

// The launcher's scratch hops: in the block, apart, and copied (not
// aliased) by the list and the request.
static void test_scratch_hops(void) {
  open_session_reset();
  open_hop_t *cur = open_session_cur(), *next = open_session_next();
  CHECK(cur != NULL && next != NULL && cur != next);
  CHECK(open_session_cur() == cur);  // the same two every call
  *cur = hop("/apps/caller");
  snprintf(cur->file, sizeof cur->file, "%s", "/files/x.aa");
  open_session_push_return(cur);
  open_hop_t req = hop("/apps/hand_a");
  CHECK(open_session_set_request(&req));
  CHECK(open_session_take_request(next)); CHECK_STR(next->path, "/apps/hand_a");
  *cur = *next;                      // what the session loop does
  CHECK(open_session_pop_return(next));
  CHECK_STR(next->path, "/apps/caller");
  CHECK_STR(next->file, "/files/x.aa");
  CHECK_STR(cur->path, "/apps/hand_a");
  open_session_reset();              // the list goes, the scratch stays
  CHECK_STR(cur->path, "/apps/hand_a");
  CHECK(!open_session_pop_return(next));
}

// The file's write bit travels with its hop: a caller pushed on the return
// list comes back with its own file and its own bit, whatever the hop that
// ran after it was given.
static void test_return_hop_keeps_its_own_write_bit(void) {
  open_session_reset();
  open_hop_t *cur = open_session_cur(), *next = open_session_next();
  *cur = hop("/apps/hand_a");
  snprintf(cur->file, sizeof cur->file, "%s", "/music/a/x.aa");
  cur->file_rw = false;                // opened read-only
  open_hop_t req = hop("/apps/hand_b");
  snprintf(req.file, sizeof req.file, "%s", "/music/a/y.aa");
  req.file_rw = true;
  CHECK(open_session_set_request(&req));
  CHECK(open_session_take_request(next));
  CHECK(next->file_rw);
  open_session_push_return(cur);
  *cur = *next;
  CHECK(open_session_pop_return(next));
  CHECK_STR(next->file, "/music/a/x.aa");
  CHECK(!next->file_rw);               // never widened by the return

  open_hop_t w = hop("/apps/fm");
  snprintf(w.file, sizeof w.file, "%s", "/music/a/z.aa");
  w.file_rw = true;
  open_session_push_return(&w);
  CHECK(open_session_pop_return(next));
  CHECK(next->file_rw);                // nor narrowed
}

static void test_canon(void) {
  char out[OPEN_PATH_MAX];
  CHECK(open_canon("/music//a\\x.mp3", out)); CHECK_STR(out, "/music/a/x.mp3");
  CHECK(!open_canon("music/x", out)); CHECK(!open_canon("/a/../b", out)); CHECK(!open_canon("/a/x.", out));
  CHECK(!open_canon("/a/\x01x", out));
}

static void test_check_caller_must_read(void) {
  fs_access_t me = { .app_dir = "/apps/me", .data_dir = "/data/com.me" };
  CHECK_EQ_INT(open_check(&me, "/data/com.me/x.txt", false), OPEN_CHECK_OK);
  CHECK_EQ_INT(open_check(&me, "/data/com.other/keys.txt", false), OPEN_CHECK_DENIED);
  CHECK_EQ_INT(open_check(&me, "/music/x.mp3", false), OPEN_CHECK_DENIED);
  fs_access_t mp = { .grant_dir = "/music/a", .grant_file = "/music/a/x.mp3" };
  CHECK_EQ_INT(open_check(&mp, "/music/a/cover.jpg", false), OPEN_CHECK_OK);  // its own grant counts
  fs_access_t fm = { .root_fs = true };
  CHECK_EQ_INT(open_check(&fm, "/anything/x.zz", false), OPEN_CHECK_OK);
}

static void test_check_app_folder_needs_root_fs(void) {
  fs_access_t me = { .data_dir = "/data/com.me" };
  CHECK_EQ_INT(open_check(&me, "/data/com.me/evil", true), OPEN_CHECK_APP_FOLDER);  // even its own folder
  CHECK_EQ_INT(open_check(&me, "/data/com.other/evil", true), OPEN_CHECK_DENIED);   // unreadable first
  fs_access_t fm = { .root_fs = true };
  CHECK_EQ_INT(open_check(&fm, "/games/my-app", true), OPEN_CHECK_OK);
}

int main(void) {
  test_init_out_of_memory();
  test_return_list_is_newest_first();
  test_return_list_drops_the_oldest();
  test_request_is_taken_once();
  test_request_age();
  test_reset_clears_both();
  test_scratch_hops();
  test_return_hop_keeps_its_own_write_bit();
  test_canon();
  test_check_caller_must_read();
  test_check_app_folder_needs_root_fs();
  return check_report("test_open_session");
}
