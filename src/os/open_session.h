#pragma once

// The open session: the pending "open this file in that app" request, the
// list of where to return to (4 deep) and the caller check (spec 6.2).
// Pure: host-tested in tests/unit/test_open_session.c.

#include "fs_path.h"

#include <stdbool.h>
#include <stdint.h>

#define OPEN_PATH_MAX 192          // a path sys.open accepts, NUL included
#define OPEN_RETURN_DEPTH 4

typedef enum { OPEN_HOP_APP = 0, OPEN_HOP_SCRIPT = 1 } open_hop_kind_t;

// An APP hop's opened app always reads `file` (and its folder's direct
// children); it writes `file` only with file_rw, set when the app that asked
// could write it itself (file_open_request) or by the owner's tools (the first
// hop of run_session: launch-file, the simulator's launch_app(file=)). A hop on
// the return list keeps its own file and bit, so a return never widens them.
typedef struct {
    open_hop_kind_t kind;
    char path[OPEN_PATH_MAX];      // APP: the app's directory; SCRIPT: the script file
    char file[OPEN_PATH_MAX];      // APP: the file it was opened with, "" for none
    bool file_rw;                  // APP: the opened app may also write `file`
} open_hop_t;

bool open_session_init(void);      // one umm block, once per boot (idempotent); false on no memory
void open_session_reset(void);     // empty list, no request
bool open_session_set_request(const open_hop_t *next);   // replaces a pending one; false before init
// The same, recording how long after its app started the request was made
// and whether input reached that app before it (the session's guard against
// apps that keep opening each other, launcher.c). set_request records 0 and
// no input: "at once", which the guard counts.
bool open_session_set_request_after(const open_hop_t *next, uint32_t ms_after_start,
                                    bool input_since_start);
uint32_t open_session_request_ms(void);  // the last request's, taken or not; 0 for none
bool open_session_request_input(void);   // the last request's; false for none
bool open_session_take_request(open_hop_t *out);         // false when none
bool open_session_pending(void);
void open_session_push_return(const open_hop_t *hop);    // full: the oldest entry is dropped
bool open_session_pop_return(open_hop_t *out);           // newest first; false when empty
int  open_session_depth(void);
// Two scratch hops inside the session's umm block, for the launcher's session
// loop, which runs on the 4 KB main stack and so holds no open_hop_t (392 B)
// of its own: the hop running now and the one taken or popped next. NULL
// before init. Nothing here reads or clears them (reset leaves them as they are).
open_hop_t *open_session_cur(void);
open_hop_t *open_session_next(void);

bool open_canon(const char *in, char out[OPEN_PATH_MAX]); // mv_path_canon; false = "bad path"

typedef enum { OPEN_CHECK_OK = 0, OPEN_CHECK_DENIED, OPEN_CHECK_APP_FOLDER } open_check_t;
// Spec 6.2: the caller must be able to read `canon` itself, and an app folder needs root_fs.
open_check_t open_check(const fs_access_t *caller, const char *canon, bool app_folder);
