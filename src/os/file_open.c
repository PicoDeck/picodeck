#include "file_open.h"

#include "app_identity.h"
#include "app_manifest.h"
#include "app_stack.h"
#include "file_types.h"
#include "launcher.h"
#include "open_session.h"
#include "open_with.h"
#include "sim_hooks.h"
#include "toast.h"
#include "../drivers/sdcard.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

// The handler list: every listed app (MAX_APPS, 64) fits, with room for the
// built-in handlers.
#define FO_HANDLERS_MAX FT_ROWS_MAX

// One line to the serial console and to the simulator's test log (the E2E
// tests read it there; sim_log_os is nothing on the firmware). Long lines
// are cut at the buffer.
static void open_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void open_log(const char *fmt, ...) {
  char line[384];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(line, sizeof(line), fmt, ap);
  va_end(ap);
  printf("%s\n", line);
  sim_log_os("%s", line);
}

static file_open_status_t fail(file_open_status_t st, char *why, size_t why_len,
                               const char *reason) {
  if (why && why_len)
    snprintf(why, why_len, "%s", reason);
  return st;
}

// The row's tag (spec 8.1): the default, a new handler, or one from the store.
static const char *row_tag(const ft_handler_t *h, const ft_row_t *row) {
  if (row->is_default)
    return "default";
  if (row->is_new)
    return "new";
  if (!ft_is_first_party(h[row->handler].id))
    return "from the store";
  return NULL;
}

// `[OPEN] list .<ext> always=<0|1>: <label>[ (tag)] | ...`
static void log_list(const char *ext, const open_with_view_t *v) {
  char line[320];
  int n = snprintf(line, sizeof(line), "list .%s always=%d: ", ext, v->always ? 1 : 0);
  for (int i = 0; i < v->n_rows && n > 0 && n < (int)sizeof(line); i++) {
    n += snprintf(line + n, sizeof(line) - (size_t)n, "%s%s%s%s%s", i ? " | " : "",
                  v->labels[i], v->tags[i] ? " (" : "", v->tags[i] ? v->tags[i] : "",
                  v->tags[i] ? ")" : "");
  }
  open_log("[OPEN] %s", line);
}

// A folder: an app folder (spec 6.3) runs as that app, anything else is "not
// a file". Because it runs with whatever its app.json asks for, only a caller
// with root-filesystem may (spec 6.2). The id is checked here, before the
// caller ends, as the launcher would refuse it afterwards. Touches none of
// the launcher's slots: the caller may be in one (launcher_app_folder_id).
static file_open_status_t open_app_folder(const fs_access_t *access, const char *canon,
                                          char *why, size_t why_len) {
  char id[80];
  if (!launcher_app_folder_id(canon, id, sizeof(id)))
    return fail(FILE_OPEN_NOT_A_FILE, why, why_len, "not a file");
  if (open_check(access, canon, true) != OPEN_CHECK_OK)
    return fail(FILE_OPEN_APP_FOLDER, why, why_len,
                "opening an app folder needs root-filesystem");
  // The app entry's path holds 127 characters.
  if (strlen(canon) >= sizeof(((app_entry_t *)0)->path))
    return fail(FILE_OPEN_BAD_PATH, why, why_len, "bad path");
  const char *bad = NULL;
  const char *other = NULL;
  if (!app_manifest_id_valid(id))
    bad = APP_ID_INVALID_REASON;
  else if (app_manifest_id_reserved(id))
    bad = APP_ID_RESERVED_REASON;
  else if ((other = launcher_app_path(id)) != NULL && strcmp(other, canon) != 0) {
    // Another folder with an installed app's id would share its /data folder.
    char reason[128];
    snprintf(reason, sizeof(reason), "an installed app already has the id %s", id);
    char msg[160];
    snprintf(msg, sizeof(msg), "Can't run it: %s", reason);
    toast_push(msg, TOAST_STYLE_INFO);
    open_log("[OPEN] toast: %s", msg);
    return fail(FILE_OPEN_ID_CLASH, why, why_len, reason);
  }
  if (bad) {
    char msg[160];
    snprintf(msg, sizeof(msg), "Can't run it: %s", bad);
    toast_push(msg, TOAST_STYLE_INFO);
    open_log("[OPEN] toast: %s", msg);
    return fail(FILE_OPEN_ID_CLASH, why, why_len, bad);
  }
  open_hop_t hop;
  memset(&hop, 0, sizeof(hop));
  hop.kind = OPEN_HOP_APP;
  snprintf(hop.path, sizeof(hop.path), "%s", canon);
  open_log("[OPEN] app folder %s -> %s", canon, id);
  if (!open_session_set_request_after(&hop, launcher_get_app_uptime_ms(),
                                      launcher_app_input_since_start()))
    return fail(FILE_OPEN_NO_MEMORY, why, why_len, "out of memory");
  return FILE_OPEN_OK;
}

file_open_status_t file_open_request(const char *path, unsigned flags, char *why,
                                     size_t why_len) {
  char canon[OPEN_PATH_MAX];
  if (!open_canon(path, canon))
    return fail(FILE_OPEN_BAD_PATH, why, why_len, "bad path");

  // The caller hands over only what it could read itself (spec 6.2), and
  // learns nothing else about a path it may not read.
  // A native app already has the whole card (spec 6.2: the app-folder rule
  // is for Lua callers), so it counts as root-filesystem here: for the read
  // rule, the app-folder rule and Run script. Set on this copy only; the Lua
  // sandbox's access (app_identity_access) is untouched.
  fs_access_t access;
  app_identity_access(&access);
  const app_identity_t *me = app_identity_current();
  const bool root = me && (me->root_fs || me->is_native);
  if (root)
    access.root_fs = true;
  if (open_check(&access, canon, false) != OPEN_CHECK_OK)
    return fail(FILE_OPEN_DENIED, why, why_len, "permission denied");

  sdcard_stat_t st;
  if (!sdcard_stat(canon, &st))
    return fail(FILE_OPEN_NOT_FOUND, why, why_len, "not found");
  // Without the session's block the hop cannot be recorded: say so before
  // any toast, list or store save (it is there from launcher_prepare on).
  if (!open_session_cur())
    return fail(FILE_OPEN_NO_MEMORY, why, why_len, "out of memory");
  if (st.is_dir)
    return open_app_folder(&access, canon, why, why_len);

  char ext[FT_EXT_MAX + 1];
  if (!ft_ext_of(canon, ext))
    return fail(FILE_OPEN_NO_APP, why, why_len, "no app opens files without an extension");

  // The user's choices. One that is there but cannot be read is not lost:
  // this open works from an empty store and never saves it.
  ft_store_t *store = ft_store_load();
  bool can_save = store != NULL;
  if (!store)
    store = ft_store_new();
  if (!store)
    return fail(FILE_OPEN_NO_MEMORY, why, why_len, "out of memory");

  ft_handler_t h[FO_HANDLERS_MAX];
  int n = launcher_handlers(h, FO_HANDLERS_MAX);

  // Run script only for a caller with root-filesystem (spec 6.2's reasoning
  // for app folders): else it could plant a script, which runs as
  // script.<name> with that name's data folder. Dropped here, before the
  // resolution, so it is never the default and never listed. It is the
  // last handler.
  bool script_dropped = false;
  bool script_was_default = false;  // of the full list: the hidden default
  ft_resolution_t res;
  if (!root && n > 0 && strcmp(h[n - 1].id, FT_RUN_SCRIPT_ID) == 0) {
    if (strcmp(ext, "lua") == 0) {  // Run script handles only lua
      ft_resolve(store, h, n, ext, false, &res);
      if (res.verdict == FT_USE)
        script_was_default = res.use == n - 1;
      for (int i = 0; i < res.n_rows && res.verdict == FT_ASK; i++)
        if (res.rows[i].handler == n - 1 && res.rows[i].is_default)
          script_was_default = true;
    }
    n--;
    script_dropped = true;
  }

  ft_resolve(store, h, n, ext, (flags & FILE_OPEN_ASK) != 0, &res);

  int use = -1;
  if (res.verdict == FT_NONE) {
    ft_store_free(store);
    if (script_dropped && strcmp(ext, "lua") == 0)
      return fail(FILE_OPEN_SCRIPT_NEEDS_ROOT, why, why_len,
                  "running a script needs root-filesystem");
    char msg[64];
    snprintf(msg, sizeof(msg), "No app opens .%s files. The App Store may have one.", ext);
    toast_push(msg, TOAST_STYLE_INFO);
    open_log("[OPEN] toast: %s", msg);  // the tests' view of the toast
    char reason[48];
    snprintf(reason, sizeof(reason), "no app opens .%s files", ext);
    return fail(FILE_OPEN_NO_APP, why, why_len, reason);
  }
  if (res.verdict == FT_USE) {
    use = res.use;
  } else {
    const char *labels[FT_ROWS_MAX];
    const char *tags[FT_ROWS_MAX];
    for (int i = 0; i < res.n_rows; i++) {
      const ft_handler_t *hh = &h[res.rows[i].handler];
      labels[i] = hh->name && hh->name[0] ? hh->name : hh->id;
      tags[i] = row_tag(h, &res.rows[i]);
    }
    const char *base = strrchr(canon, '/');
    char always_label[48];
    snprintf(always_label, sizeof(always_label), "Always use this app for .%s", ext);
    open_with_view_t view = {
        .title = "Open with\xE2\x80\xA6",
        .subtitle = base ? base + 1 : canon,
        .labels = labels,
        .tags = tags,
        .n_rows = res.n_rows,
        .selected = 0,
        .show_always = true,
        .always_label = always_label,
        // A list the caller sees must not silently replace the default it
        // cannot see (Run script, dropped for it): unticked then.
        .always = res.always && !script_was_default,
    };
    log_list(ext, &view);
    int row = open_with_run(&view);
    use = row >= 0 ? res.rows[row].handler : -1;
    // A shown list counts as seen whatever the answer (Esc too).
    ft_apply_choice(store, h, n, ext, use, view.always);
    if (can_save && !ft_store_save(store))
      open_log("[OPEN] could not save %s", FT_STORE_PATH);
    if (use < 0) {
      ft_store_free(store);
      open_log("[OPEN] .%s: cancelled", ext);
      return fail(FILE_OPEN_CANCELLED, why, why_len, "cancelled");
    }
  }

  const char *id = h[use].id;
  open_hop_t hop;
  memset(&hop, 0, sizeof(hop));
  bool ok;
  if (strcmp(id, FT_RUN_SCRIPT_ID) == 0) {
    // The script runs as an app of its own: id script.<name>. An installed
    // app with that id would share its /data folder: refused.
    char sid[80];
    if (!app_manifest_script_id(canon, sid)) {
      ft_store_free(store);
      return fail(FILE_OPEN_BAD_PATH, why, why_len, "bad path");
    }
    if (launcher_app_path(sid)) {
      ft_store_free(store);
      char reason[128];
      snprintf(reason, sizeof(reason), "an installed app already has the id %s", sid);
      char msg[160];
      snprintf(msg, sizeof(msg), "Can't run it: %s", reason);
      toast_push(msg, TOAST_STYLE_INFO);
      open_log("[OPEN] toast: %s", msg);
      return fail(FILE_OPEN_ID_CLASH, why, why_len, reason);
    }
    hop.kind = OPEN_HOP_SCRIPT;
    ok = snprintf(hop.path, sizeof(hop.path), "%s", canon) < (int)sizeof(hop.path);
  } else {
    const char *dir = launcher_app_path(id);
    hop.kind = OPEN_HOP_APP;
    ok = dir && snprintf(hop.path, sizeof(hop.path), "%s", dir) < (int)sizeof(hop.path);
    snprintf(hop.file, sizeof(hop.file), "%s", canon);
    // The opened app always reads the file; it writes it only if the caller
    // could write it itself (with the same access as the read check, so a
    // native caller counts as root-filesystem). Else a handler given one file
    // could hand each of its folder's files on, writable, to the next.
    hop.file_rw = fs_path_allowed_ex(canon, true, &access);
  }
  if (!ok) {
    ft_store_free(store);
    char reason[48];
    snprintf(reason, sizeof(reason), "no app opens .%s files", ext);
    return fail(FILE_OPEN_NO_APP, why, why_len, reason);
  }
  open_log("[OPEN] .%s -> %s", ext, id);
  ft_store_free(store);  // h[] points into the launcher's table, not the store
  // With how long after its app's start it was made, and whether input came
  // first: the session stops apps that keep opening each other at once, with
  // nobody pressing anything (launcher.c, run_session).
  if (!open_session_set_request_after(&hop, launcher_get_app_uptime_ms(),
                                      launcher_app_input_since_start()))
    return fail(FILE_OPEN_NO_MEMORY, why, why_len, "out of memory");
  return FILE_OPEN_OK;
}

// ── At every scan ───────────────────────────────────────────────────────────

static void note_scan_body(void *arg) {
  const char **outcome = arg;
  ft_store_t *store = ft_store_load();
  if (!store) {
    *outcome = "left alone";  // no memory, or a store that is there but unreadable
    return;
  }
  ft_handler_t h[FO_HANDLERS_MAX];
  int n = launcher_handlers(h, FO_HANDLERS_MAX);
  if (!ft_note_handlers(store, h, n)) {
    *outcome = "unchanged";
  } else if (ft_store_save(store)) {
    *outcome = "saved";
  } else {
    *outcome = "not saved";
    printf("[OPEN] could not save %s\n", FT_STORE_PATH);
  }
  ft_store_free(store);
}

void file_open_note_scan(void) {
  const char *outcome = "not noted";
  if (!app_stack_run_os(note_scan_body, &outcome))
    printf("[OPEN] no memory for the OS stack: file types not noted\n");
  // The scan's last step, to the simulator's test log only (nothing on the
  // firmware): a test that compares the card waits for it, since on a fresh
  // card this scan writes the store (test_native_malformed.py).
  sim_log_os("[OPEN] file types noted: %s", outcome);
}
