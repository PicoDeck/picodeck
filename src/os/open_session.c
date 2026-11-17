#include "open_session.h"

#include "mv_path.h"
#include "umm_malloc.h"

#include <string.h>

typedef struct {
  open_hop_t hops[OPEN_RETURN_DEPTH];  // [0] oldest .. [count-1] newest
  int count;
  bool pending;
  open_hop_t request;
  uint32_t request_ms;                 // how long after its app's start it was made
  bool request_input;                  // input reached that app before it
  open_hop_t cur, next;                // the launcher's scratch (open_session_cur/next)
} session_t;

static session_t *s_s;  // the module's only static

bool open_session_init(void) {
  if (s_s) return true;
  s_s = (session_t *)umm_malloc(sizeof *s_s);
  if (!s_s) return false;
  memset(s_s, 0, sizeof *s_s);
  return true;
}

void open_session_reset(void) {
  if (!s_s) return;
  s_s->count = 0;
  s_s->pending = false;
}

bool open_session_set_request_after(const open_hop_t *next, uint32_t ms_after_start,
                                    bool input_since_start) {
  if (!s_s || !next) return false;
  s_s->request = *next;
  s_s->request_ms = ms_after_start;
  s_s->request_input = input_since_start;
  s_s->pending = true;
  return true;
}

bool open_session_set_request(const open_hop_t *next) {
  return open_session_set_request_after(next, 0, false);
}

uint32_t open_session_request_ms(void) { return s_s ? s_s->request_ms : 0; }
bool open_session_request_input(void) { return s_s && s_s->request_input; }

bool open_session_take_request(open_hop_t *out) {
  if (!s_s || !s_s->pending) return false;
  if (out) *out = s_s->request;
  s_s->pending = false;
  return true;
}

bool open_session_pending(void) { return s_s && s_s->pending; }

void open_session_push_return(const open_hop_t *hop) {
  if (!s_s || !hop) return;
  if (s_s->count == OPEN_RETURN_DEPTH) {
    memmove(&s_s->hops[0], &s_s->hops[1], (OPEN_RETURN_DEPTH - 1) * sizeof s_s->hops[0]);
    s_s->count--;
  }
  s_s->hops[s_s->count++] = *hop;
}

bool open_session_pop_return(open_hop_t *out) {
  if (!s_s || s_s->count == 0) return false;
  s_s->count--;
  if (out) *out = s_s->hops[s_s->count];
  return true;
}

int open_session_depth(void) { return s_s ? s_s->count : 0; }

open_hop_t *open_session_cur(void) { return s_s ? &s_s->cur : NULL; }
open_hop_t *open_session_next(void) { return s_s ? &s_s->next : NULL; }

bool open_canon(const char *in, char out[OPEN_PATH_MAX]) {
  return in && mv_path_canon(in, out, OPEN_PATH_MAX);
}

open_check_t open_check(const fs_access_t *caller, const char *canon, bool app_folder) {
  // Readability first: a path the caller cannot see is DENIED whatever it is,
  // so the folder rule never reveals anything about it.
  if (!caller || !canon || !fs_path_allowed_ex(canon, false, caller)) return OPEN_CHECK_DENIED;
  if (app_folder && !caller->root_fs) return OPEN_CHECK_APP_FOLDER;
  return OPEN_CHECK_OK;
}
