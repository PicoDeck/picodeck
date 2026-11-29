// File types: which app opens which extension, and what the user chose.
//
// Apps declare the extensions they open (`opens` in app.json, app_entry_t
// .opens); the launcher's Run script is a built-in handler of "lua".  The
// user's choices live in /system/file-types.json, one entry per extension:
// the default app and the apps already shown (seen) for it.  Everything here
// is pure apart from ft_store_load / ft_store_save.
//
// The store is ONE umm block (10,504 B: a pool of up to FT_IDS_MAX app
// ids, and per type its default as a pool index and a bitmap of seen ids).
// A ft_resolution_t is 592 B (FT_ROWS_MAX rows): callers keep it off
// small stacks.
//
// Resolution rules (see ft_resolve): the effective default of an extension is
// the stored default when that app is still a handler of it, else Run script
// when it handles it, else none.  An app that opens an extension and was
// never offered it (not "seen") is "new": with a default set it makes the
// list show once, with the default ticked "Always use".
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define FT_EXT_MAX 8
#define FT_TYPES_MAX 128
#define FT_IDS_MAX 96
#define FT_ROWS_MAX 72
#define FT_STORE_PATH "/system/file-types.json"
// Handlers trim each type's seen list to the ids that still open it
// (ft_note_handlers), so a store a scan produces stays under ~102 KB: 1040
// handler/type pairs x 83 B + 128 types x 121 B.
#define FT_STORE_MAX_BYTES 131072
#define FT_RUN_SCRIPT_ID "builtin:run-script"
#define FT_RUN_SCRIPT_NAME "Run script"

typedef struct { const char *id; const char *name; const char *opens; } ft_handler_t;  // opens: space-separated
typedef struct ft_store ft_store_t;                       // opaque, one umm block

ft_store_t *ft_store_new(void);                           // empty; NULL on no memory
void ft_store_free(ft_store_t *s);
// false: damaged, s left empty.  `json` need not be NUL-terminated.  Entries
// whose key is not a valid extension, and ids that are neither a valid app id
// nor FT_RUN_SCRIPT_ID, are skipped; types and ids past the limits too.
bool ft_store_parse(ft_store_t *s, const char *json, size_t len);
// The file's bytes (umm buffer, NUL-terminated, *len without the NUL), types
// sorted by extension, ids sorted.  NULL on no memory, or (logged) when the
// result would pass FT_STORE_MAX_BYTES: it is never cut short, so a save
// then writes nothing and the card keeps its file.
char *ft_store_format(const ft_store_t *s, int *len);
// missing / empty / damaged / > FT_STORE_MAX_BYTES -> empty store; NULL on no
// memory or a file that is there but unreadable (the caller must not save).
ft_store_t *ft_store_load(void);
bool ft_store_save(const ft_store_t *s);                  // sd_atomic_write(FT_STORE_PATH)
bool ft_store_has_type(const ft_store_t *s, const char *ext);
// "" for none.  The pointer lives until the store next changes.
const char *ft_store_default(const ft_store_t *s, const char *ext);
bool ft_store_set_default(ft_store_t *s, const char *ext, const char *id); // "" clears; adds the type
bool ft_store_is_seen(const ft_store_t *s, const char *ext, const char *id);
bool ft_store_add_seen(ft_store_t *s, const char *ext, const char *id);    // adds the type

// The lower-cased extension of the file name in `path` (1-8 of [a-z0-9_-]);
// a name that only starts with a dot has none.
bool ft_ext_of(const char *path, char out[FT_EXT_MAX + 1]);
const char *ft_kind_name(const char *ext);                // NULL when unknown
bool ft_is_first_party(const char *id);

// Spec 5.3, first sight: each extension some handler opens that has no entry gets
// one, with every handler that opens it as seen and no default.  Also, every
// type's seen list is cut to the ids that are a handler of it now (stored
// defaults stay), and pool ids nothing refers to are dropped.  True if it changed.
bool ft_note_handlers(ft_store_t *s, const ft_handler_t *h, int n);

typedef enum { FT_NONE, FT_USE, FT_ASK } ft_verdict_t;
// is_new: the type has an entry and the handler is not in its seen list (the UI decides what to show).
typedef struct { int handler; bool is_default; bool is_new; } ft_row_t;
typedef struct {
    ft_verdict_t verdict;
    int use;                 // FT_USE: index into h
    bool always;             // FT_ASK: "Always use" starts ticked
    int n_rows;
    ft_row_t rows[FT_ROWS_MAX];
} ft_resolution_t;
void ft_resolve(const ft_store_t *s, const ft_handler_t *h, int n, const char *ext,
                bool force_ask, ft_resolution_t *out);
// After a shown list: every handler of ext becomes seen; with always and chosen >= 0, h[chosen] becomes the default.
void ft_apply_choice(ft_store_t *s, const ft_handler_t *h, int n, const char *ext, int chosen, bool always);

typedef struct { char ext[FT_EXT_MAX + 1]; const char *kind; const char *label; int handler; } ft_type_row_t;
// Settings -> Default apps, By type: one row per extension any handler opens, sorted by extension.
int ft_type_rows(const ft_store_t *s, const ft_handler_t *h, int n, ft_type_row_t *out, int max);
