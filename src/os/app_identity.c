#include "app_identity.h"

#include "app_manifest.h"
#include "appconfig.h"
#include "umm_malloc.h"
#include "../drivers/sdcard.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

static app_identity_t *s_identity = NULL;

// The next launch's file, its write bit and the return flag (set_next_launch,
// taken by begin), in one PSRAM block allocated on first use and kept for the
// boot; the pointer is the only static.  The path is canonicalised straight
// into the block (no stack buffer: this runs on the 4 KB main stack).
typedef struct {
    char file[OPEN_PATH_MAX];   // "" for none
    bool file_rw;               // the app may write `file` (grant_file)
    bool returned;
} next_launch_t;
static next_launch_t *s_next = NULL;

void app_identity_set_next_launch(const char *opened_file, bool file_rw, bool returned) {
    bool has_file = opened_file && opened_file[0];
    if (!s_next) {
        if (!has_file && !returned)
            return;                      // nothing to record, nothing stale
        s_next = (next_launch_t *)umm_malloc(sizeof(*s_next));
        if (!s_next) {
            printf("[IDENTITY] no memory for the next launch; launching without a file\n");
            return;
        }
        s_next->file[0] = '\0';
    }
    s_next->returned = returned;
    s_next->file_rw = false;
    s_next->file[0] = '\0';
    if (!has_file)
        return;
    if (!open_canon(opened_file, s_next->file) ||
        strcmp(s_next->file, opened_file) != 0) {
        printf("[IDENTITY] refused a non-canonical open file; launching without it\n");
        s_next->file[0] = '\0';
        s_next->returned = false;        // never a return with a refused file
        return;
    }
    s_next->file_rw = file_rw;
}

// Copy at most n-1 bytes (the display name is deliberately truncated).
static void copy_trunc(char *dst, size_t n, const char *src) {
    size_t len = strnlen(src, n - 1);
    memcpy(dst, src, len);
    dst[len] = '\0';
}

bool app_identity_begin(const app_entry_t *app) {
    app_identity_end();  // never inherit a previous app's identity
    if (!app || !app_manifest_id_valid(app->id))
        return false;
    app_identity_t *me = (app_identity_t *)umm_malloc(sizeof(*me));
    if (!me)
        return false;
    memset(me, 0, sizeof(*me));
    copy_trunc(me->id, sizeof(me->id), app->id);
    copy_trunc(me->dir, sizeof(me->dir), app->path);
    snprintf(me->data_dir, sizeof(me->data_dir), "/data/%s", me->id);
    copy_trunc(me->name, sizeof(me->name), app->name);
    copy_trunc(me->requirements, sizeof(me->requirements), app->requirements);
    me->is_native = (app->type == APP_TYPE_NATIVE);
    me->root_fs = app->has_root_filesystem;
    me->dir_flat = app->is_script;
    me->http = app->has_http;
    me->audio = app->has_audio;
    if (s_next) {
        me->returned = s_next->returned;
        if (s_next->file[0]) {
            copy_trunc(me->opened_file, sizeof(me->opened_file), s_next->file);
            me->file_rw = s_next->file_rw;
            // Its parent: "/" for a file at the root.  The path is canonical
            // (absolute, no trailing '/'), so a '/' always exists; one with
            // none would be a bug upstream, and gets no grant at all.
            char *slash = strrchr(me->opened_file, '/');
            size_t plen = slash ? (size_t)(slash - me->opened_file) : 0;
            if (!slash) {
                me->opened_file[0] = '\0';
                me->grant_dir[0] = '\0';
                me->file_rw = false;
            } else if (plen == 0) {
                me->grant_dir[0] = '/';
                me->grant_dir[1] = '\0';
            } else {
                memcpy(me->grant_dir, me->opened_file, plen);
                me->grant_dir[plen] = '\0';
            }
        }
        // One launch only: never reaches the next.
        s_next->returned = false;
        s_next->file_rw = false;
        s_next->file[0] = '\0';
    }
    s_identity = me;
    return true;
}

void app_identity_end(void) {
    appconfig_unbind();
    if (s_identity) {
        // Normally empty by now (the runner closes leftovers after the app
        // is torn down); never let a file outlive its app's identity.
        int n = app_files_close_all();
        if (n)
            printf("[APP] closed %d file(s) left open by '%s'\n", n,
                   s_identity->name);
        if (s_identity->n_res)
            printf("[APP] WARNING: %d handle(s) of '%s' never released\n",
                   s_identity->n_res, s_identity->name);
        if (s_identity->res)
            umm_free(s_identity->res);
        umm_free(s_identity);
        s_identity = NULL;
    }
}

const app_identity_t *app_identity_current(void) {
    return s_identity;
}

bool app_identity_has_requirement(const char *name) {
    return s_identity && app_requirements_has(s_identity->requirements, name);
}

void app_identity_access(fs_access_t *out) {
    memset(out, 0, sizeof(*out));
    if (!s_identity)
        return;
    out->app_dir = s_identity->dir;
    out->app_dir_flat = s_identity->dir_flat;
    out->data_dir = s_identity->data_dir;
    out->grant_dir = s_identity->grant_dir[0] ? s_identity->grant_dir : NULL;
    // Write to the opened file only when the app that asked could write it
    // (file_rw); read-only, it is still a readable direct child of grant_dir.
    out->grant_file = s_identity->opened_file[0] && s_identity->file_rw
                          ? s_identity->opened_file : NULL;
    out->root_fs = s_identity->root_fs;
}

bool app_identity_may_read(const char *path) {
    fs_access_t a;
    app_identity_access(&a);
    return fs_path_allowed_ex(path, false, &a);
}

// ── Per-app open files ───────────────────────────────────────────────────────

bool app_files_track(void *f) {
    if (!s_identity || !f || s_identity->n_open_files >= APP_FILES_MAX)
        return false;
    s_identity->open_files[s_identity->n_open_files++] = f;
    return true;
}

bool app_files_untrack(void *f) {
    if (!s_identity || !f)
        return false;
    for (int i = 0; i < s_identity->n_open_files; i++) {
        if (s_identity->open_files[i] == f) {
            s_identity->open_files[i] =
                s_identity->open_files[--s_identity->n_open_files];
            s_identity->open_files[s_identity->n_open_files] = NULL;
            return true;
        }
    }
    return false;
}

int app_files_close_all(void) {
    if (!s_identity)
        return 0;
    int n = s_identity->n_open_files;
    // Detach the list first: sdcard_fclose must never see a handle twice.
    s_identity->n_open_files = 0;
    for (int i = 0; i < n; i++) {
        sdcard_fclose((sdfile_t)s_identity->open_files[i]);
        s_identity->open_files[i] = NULL;
    }
    return n;
}

int app_files_open_count(void) {
    return s_identity ? s_identity->n_open_files : 0;
}

// ── Per-app handles (native apps) ────────────────────────────────────────────

#define APP_RES_INITIAL_CAP 16

bool app_res_track(int kind, void *h) {
    if (!s_identity || !h)
        return false;
    app_identity_t *me = s_identity;
    if (me->n_res == me->cap_res) {
        int cap = me->cap_res ? me->cap_res * 2 : APP_RES_INITIAL_CAP;
        app_res_t *grown = (app_res_t *)umm_malloc((size_t)cap * sizeof(*grown));
        if (!grown)
            return false;
        if (me->n_res)
            memcpy(grown, me->res, (size_t)me->n_res * sizeof(*grown));
        if (me->res)
            umm_free(me->res);
        me->res = grown;
        me->cap_res = cap;
    }
    me->res[me->n_res].kind = kind;
    me->res[me->n_res].handle = h;
    me->n_res++;
    return true;
}

// Halves the table once it is a quarter full. Left at its peak it would stay wherever it last
// grew: for an app that makes thousands of handles (a 3D level's meshes) that is among them, and
// once they are freed it splits the heap the app gets back. The smaller copy goes to the first
// hole that fits, low in the heap. Out of memory, the big one is kept.
static void app_res_shrink(app_identity_t *me) {
    if (me->cap_res <= APP_RES_INITIAL_CAP || me->n_res > me->cap_res / 4)
        return;
    int cap = me->cap_res / 2;
    app_res_t *smaller = (app_res_t *)umm_malloc((size_t)cap * sizeof(*smaller));
    if (!smaller)
        return;
    if (me->n_res)
        memcpy(smaller, me->res, (size_t)me->n_res * sizeof(*smaller));
    umm_free(me->res);
    me->res = smaller;
    me->cap_res = cap;
}

bool app_res_untrack(int kind, void *h) {
    if (!s_identity || !h)
        return false;
    app_identity_t *me = s_identity;
    // Newest first: apps usually free what they made last.
    for (int i = me->n_res - 1; i >= 0; i--) {
        if (me->res[i].handle == h && me->res[i].kind == kind) {
            me->res[i] = me->res[--me->n_res];
            app_res_shrink(me);
            return true;
        }
    }
    return false;
}

int app_res_release_all(void (*release)(int kind, void *h)) {
    if (!s_identity || !s_identity->n_res)
        return 0;
    // Detach first: release() must never see a handle twice, and anything it
    // tracks or untracks lands on a fresh list.
    app_res_t *list = s_identity->res;
    int n = s_identity->n_res;
    s_identity->res = NULL;
    s_identity->n_res = s_identity->cap_res = 0;
    for (int i = n - 1; i >= 0; i--)
        release(list[i].kind, list[i].handle);
    umm_free(list);
    return n;
}

int app_res_count(void) {
    return s_identity ? s_identity->n_res : 0;
}

int app_res_capacity(void) {
    return s_identity ? s_identity->cap_res : 0;
}

// ── Per-app config store ─────────────────────────────────────────────────────

bool app_config_load_own(const char *app_id) {
    if (!s_identity)
        return appconfig_load(app_id);
    if (!app_id || strcasecmp(app_id, s_identity->id) != 0) {
        printf("[APPCONFIG] '%s' may not load another app's config ('%s')\n",
               s_identity->name, app_id ? app_id : "(null)");
        return false;
    }
    return appconfig_load(s_identity->id);
}
