#pragma once

// Opening a file from a running app (picocalc.sys.open; spec 4-6): the caller
// check, the choice of app (perhaps asking with "Open with…", open_with.h) and
// the hop the launcher's session loop runs next (open_session.h). The session
// itself (ending the caller, running the app, returning) is launcher.c's.

#include <stdbool.h>
#include <stddef.h>

#define FILE_OPEN_ASK 1u               // always show "Open with…" ("Always use" unticked)

typedef enum {
    FILE_OPEN_OK = 0,
    FILE_OPEN_BAD_PATH = -1,     // "bad path"
    FILE_OPEN_DENIED = -2,       // "permission denied"
    FILE_OPEN_NOT_FOUND = -3,    // "not found"
    FILE_OPEN_NOT_A_FILE = -4,   // "not a file"
    FILE_OPEN_NO_APP = -5,       // "no app opens .<ext> files" / "no app opens files without an extension"
    FILE_OPEN_CANCELLED = -6,    // "cancelled"
    FILE_OPEN_APP_FOLDER = -7,   // "opening an app folder needs root-filesystem"   (Task 9)
    FILE_OPEN_ID_CLASH = -8,     // "an installed app already has the id <id>"      (Tasks 8, 9)
    FILE_OPEN_NO_MEMORY = -9,    // "out of memory"
    FILE_OPEN_SCRIPT_NEEDS_ROOT = -10,  // "running a script needs root-filesystem"
} file_open_status_t;

// For the running app: check, resolve (maybe showing "Open with…"), and on success record the
// next hop. FILE_OPEN_OK means the caller must now end the app; otherwise `why` holds the reason.
//
// In order: open_canon (BAD_PATH); the caller must be able to read the path
// itself (DENIED, before anything about the file is looked at); the file must
// exist (NOT_FOUND); the session's block must be there (NO_MEMORY, before any
// toast, list or store save). A folder holding app.json and main.lua/main.elf
// is an app folder: APP_FOLDER unless the caller has root-filesystem, BAD_PATH
// for a path over 127 characters, ID_CLASH for an id the launcher would refuse
// (invalid or script. reserved: its reason text) or an installed app's with
// another path, else it runs as that app; any other folder is NOT_A_FILE. A
// file needs an extension (NO_APP); then NO_MEMORY if the store cannot be
// made, and /system/file-types.json and the launcher's handlers decide
// (ft_resolve), without Run script unless the caller has root-filesystem (a
// sandboxed app could plant a script to reach another script's data): no
// handler is a toast and NO_APP (a .lua file with Run script dropped and
// nothing else: SCRIPT_NEEDS_ROOT, no toast), a list is "Open with…"
// (the choice is saved; Esc is CANCELLED). The store is read fresh; one that
// cannot be read is replaced by an empty one that is never saved. Last, for
// Run script, the file name and folder must fit an app entry (BAD_PATH) and
// no listed app may have the id script.<name> (ID_CLASH); then recording the
// hop (NO_MEMORY). A native caller counts as having root-filesystem (it has
// the whole card anyway). The hop carries whether the caller could write the
// file itself (open_hop_t.file_rw, with the same access as the read check):
// the opened app always reads the file, and writes it only then.
//
// Runs on the calling app's stack (the 64 KB Lua stack): it keeps the
// resolution (~600 B) and the handler list there. Logs `[OPEN] ...` lines to
// the serial console and the simulator's test log.
file_open_status_t file_open_request(const char *path, unsigned flags, char *why, size_t why_len);

// After every launcher scan: ft_note_handlers over launcher_handlers, saving if it changed.
// Runs its work on app_stack_run_os. A store that cannot be read is left alone.
void file_open_note_scan(void);
