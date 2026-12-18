#include "file_types.h"
#include "app_manifest.h"
#include "../drivers/sdcard.h"
#include "sd_atomic.h"
#include "umm_malloc.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

// ── The store ───────────────────────────────────────────────────────────────
// One umm block: a pool of the distinct app ids the types mention, and the
// types sorted by extension, each with its default (a pool index, or -1) and
// a bitmap of the pool ids it has already shown.

#define ID_MAX 80                        // app_entry_t.id: 79 characters + NUL
#define SEEN_BYTES ((FT_IDS_MAX + 7) / 8)

typedef struct {
    char ext[FT_EXT_MAX + 1];
    int8_t def;                          // pool index, -1 none
    uint8_t seen[SEEN_BYTES];
} ft_type_t;

struct ft_store {
    int n_ids;
    int n_types;
    char ids[FT_IDS_MAX][ID_MAX];
    ft_type_t types[FT_TYPES_MAX];       // sorted by ext (strcmp)
};

static bool ext_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

// 1-FT_EXT_MAX of [a-z0-9_-], the same rule as an `opens` entry.
static bool ext_valid(const char *e) {
    if (!e)
        return false;
    size_t n = strlen(e);
    if (n < 1 || n > FT_EXT_MAX)
        return false;
    for (size_t i = 0; i < n; i++)
        if (!ext_char(e[i]))
            return false;
    return true;
}

static bool id_valid(const char *id) {
    return id && (strcmp(id, FT_RUN_SCRIPT_ID) == 0 || app_manifest_id_valid(id));
}

ft_store_t *ft_store_new(void) {
    ft_store_t *s = umm_malloc(sizeof(*s));
    if (s)
        memset(s, 0, sizeof(*s));
    return s;
}

void ft_store_free(ft_store_t *s) {
    if (s)
        umm_free(s);
}

static void store_clear(ft_store_t *s) {
    memset(s, 0, sizeof(*s));
}

static int type_find(const ft_store_t *s, const char *ext) {
    if (!ext)
        return -1;
    for (int i = 0; i < s->n_types; i++)
        if (strcmp(s->types[i].ext, ext) == 0)
            return i;
    return -1;
}

// The index of `ext`, adding it (sorted) when new; -1 if invalid or full.
static int type_ensure(ft_store_t *s, const char *ext) {
    if (!ext_valid(ext))
        return -1;
    int at = 0;
    while (at < s->n_types) {
        int c = strcmp(s->types[at].ext, ext);
        if (c == 0)
            return at;
        if (c > 0)
            break;
        at++;
    }
    if (s->n_types >= FT_TYPES_MAX)
        return -1;
    memmove(&s->types[at + 1], &s->types[at],
            (size_t)(s->n_types - at) * sizeof(ft_type_t));
    memset(&s->types[at], 0, sizeof(ft_type_t));
    memcpy(s->types[at].ext, ext, strlen(ext) + 1);
    s->types[at].def = -1;
    s->n_types++;
    return at;
}

static int id_find(const ft_store_t *s, const char *id) {
    for (int i = 0; i < s->n_ids; i++)
        if (strcmp(s->ids[i], id) == 0)
            return i;
    return -1;
}

// The pool index of a valid id, adding it when new; -1 when the pool is full.
static int id_intern(ft_store_t *s, const char *id) {
    int i = id_find(s, id);
    if (i >= 0)
        return i;
    if (s->n_ids >= FT_IDS_MAX || strlen(id) >= ID_MAX)
        return -1;
    memcpy(s->ids[s->n_ids], id, strlen(id) + 1);
    return s->n_ids++;
}

static bool bit_get(const uint8_t *b, int i) { return (b[i >> 3] >> (i & 7)) & 1; }
static void bit_set(uint8_t *b, int i) { b[i >> 3] |= (uint8_t)(1u << (i & 7)); }

bool ft_store_has_type(const ft_store_t *s, const char *ext) {
    return s && type_find(s, ext) >= 0;
}

const char *ft_store_default(const ft_store_t *s, const char *ext) {
    int t = s ? type_find(s, ext) : -1;
    if (t < 0 || s->types[t].def < 0)
        return "";
    return s->ids[s->types[t].def];
}

bool ft_store_set_default(ft_store_t *s, const char *ext, const char *id) {
    if (!s || !ext_valid(ext) || !id || (*id && !id_valid(id)))
        return false;
    if (*id && type_find(s, ext) < 0 && s->n_types >= FT_TYPES_MAX)
        return false;
    int idx = -1;
    if (*id) {
        idx = id_intern(s, id);
        if (idx < 0)
            return false;
    }
    int t = type_ensure(s, ext);
    if (t < 0)
        return false;
    s->types[t].def = (int8_t)idx;
    return true;
}

bool ft_store_is_seen(const ft_store_t *s, const char *ext, const char *id) {
    int t = s ? type_find(s, ext) : -1;
    if (t < 0 || !id)
        return false;
    int i = id_find(s, id);
    return i >= 0 && bit_get(s->types[t].seen, i);
}

bool ft_store_add_seen(ft_store_t *s, const char *ext, const char *id) {
    if (!s || !ext_valid(ext) || !id_valid(id))
        return false;
    if (type_find(s, ext) < 0 && s->n_types >= FT_TYPES_MAX)
        return false;
    int idx = id_intern(s, id);
    if (idx < 0)
        return false;
    int t = type_ensure(s, ext);
    if (t < 0)
        return false;
    bit_set(s->types[t].seen, idx);
    return true;
}

// ── JSON reading ────────────────────────────────────────────────────────────
// Small hand-written readers over [p, end): the bytes are not NUL-terminated.

typedef struct { const char *p, *end; } rd_t;

#define SKIP_DEPTH 8

static void ws(rd_t *r) {
    while (r->p < r->end && (*r->p == ' ' || *r->p == '\t' || *r->p == '\n' || *r->p == '\r'))
        r->p++;
}

static bool eat(rd_t *r, char c) {
    ws(r);
    if (r->p < r->end && *r->p == c) {
        r->p++;
        return true;
    }
    return false;
}

// A string, the opening quote at r->p.  Copies up to cap-1 bytes to out;
// *usable is false when it had an escape or did not fit.  False: malformed.
static bool read_str(rd_t *r, char *out, size_t cap, bool *usable) {
    ws(r);
    if (r->p >= r->end || *r->p != '"')
        return false;
    r->p++;
    size_t n = 0;
    *usable = true;
    for (;;) {
        if (r->p >= r->end)
            return false;
        unsigned char c = (unsigned char)*r->p++;
        if (c == '"')
            break;
        if (c < 0x20)
            return false;
        if (c == '\\') {
            *usable = false;
            if (r->p >= r->end)
                return false;
            char e = *r->p++;
            if (e == 'u') {
                for (int i = 0; i < 4; i++) {
                    if (r->p >= r->end)
                        return false;
                    char h = *r->p++;
                    if (!((h >= '0' && h <= '9') || (h >= 'a' && h <= 'f') || (h >= 'A' && h <= 'F')))
                        return false;
                }
            } else if (!strchr("\"\\/bfnrt", e) || e == 0) {
                return false;
            }
            continue;
        }
        if (n + 1 < cap)
            out[n++] = (char)c;
        else
            *usable = false;
    }
    out[n] = '\0';
    return true;
}

// JSON number: -? (0 | [1-9][0-9]*) (. [0-9]+)? ([eE] [+-]? [0-9]+)?
static bool json_number(const char *b, size_t n) {
    size_t i = 0;
    if (i < n && b[i] == '-')
        i++;
    if (i >= n || b[i] < '0' || b[i] > '9')
        return false;
    if (b[i] == '0')
        i++;
    else
        while (i < n && b[i] >= '0' && b[i] <= '9')
            i++;
    if (i < n && b[i] == '.') {
        i++;
        size_t d = i;
        while (i < n && b[i] >= '0' && b[i] <= '9')
            i++;
        if (i == d)
            return false;
    }
    if (i < n && (b[i] == 'e' || b[i] == 'E')) {
        i++;
        if (i < n && (b[i] == '+' || b[i] == '-'))
            i++;
        size_t d = i;
        while (i < n && b[i] >= '0' && b[i] <= '9')
            i++;
        if (i == d)
            return false;
    }
    return i == n;
}

static bool skip_value(rd_t *r, int depth);

static bool skip_container(rd_t *r, char close, bool object, int depth) {
    if (depth <= 0)
        return false;
    if (eat(r, close))
        return true;
    char tmp[8];
    bool u;
    for (;;) {
        if (object) {
            // keys are skipped through a tiny buffer; only their syntax matters
            if (!read_str(r, tmp, sizeof(tmp), &u) || !eat(r, ':'))
                return false;
        }
        if (!skip_value(r, depth - 1))
            return false;
        if (eat(r, ','))
            continue;
        return eat(r, close);
    }
}

static bool skip_value(rd_t *r, int depth) {
    ws(r);
    if (r->p >= r->end)
        return false;
    char c = *r->p;
    if (c == '"') {
        char tmp[8];
        bool u;
        return read_str(r, tmp, sizeof(tmp), &u);
    }
    if (c == '{') {
        r->p++;
        return skip_container(r, '}', true, depth);
    }
    if (c == '[') {
        r->p++;
        return skip_container(r, ']', false, depth);
    }
    const char *b = r->p;
    while (r->p < r->end && !strchr(",}] \t\r\n", *r->p) && *r->p != 0)
        r->p++;
    size_t n = (size_t)(r->p - b);
    if (n == 0)
        return false;
    if ((n == 4 && !memcmp(b, "true", 4)) || (n == 5 && !memcmp(b, "false", 5)) ||
        (n == 4 && !memcmp(b, "null", 4)))
        return true;
    return json_number(b, n);
}

// One type's object; the type's key `ext` is valid (or not: then only checked).
static bool parse_entry(rd_t *r, ft_store_t *s, const char *ext, bool ext_ok) {
    if (!eat(r, '{'))
        return false;
    if (ext_ok)
        (void)type_ensure(s, ext);       // an entry with no members is still a type
    if (eat(r, '}'))
        return true;
    char key[16], val[96];
    bool ku, vu;
    for (;;) {
        if (!read_str(r, key, sizeof(key), &ku) || !eat(r, ':'))
            return false;
        if (ku && strcmp(key, "default") == 0) {
            if (!read_str(r, val, sizeof(val), &vu))
                return false;
            if (ext_ok && vu && (!*val || id_valid(val)))
                (void)ft_store_set_default(s, ext, val);
        } else if (ku && strcmp(key, "seen") == 0) {
            if (!eat(r, '['))
                return false;
            if (!eat(r, ']')) {
                for (;;) {
                    if (!read_str(r, val, sizeof(val), &vu))
                        return false;
                    if (ext_ok && vu && id_valid(val))
                        (void)ft_store_add_seen(s, ext, val);
                    if (eat(r, ','))
                        continue;
                    if (!eat(r, ']'))
                        return false;
                    break;
                }
            }
        } else if (!skip_value(r, SKIP_DEPTH)) {
            return false;
        }
        if (eat(r, ','))
            continue;
        return eat(r, '}');
    }
}

bool ft_store_parse(ft_store_t *s, const char *json, size_t len) {
    if (!s)
        return false;
    store_clear(s);
    if (!json)
        return false;
    rd_t r = {json, json + len};
    bool ok = eat(&r, '{');
    if (ok && !eat(&r, '}')) {
        char key[16];
        bool ku;
        for (;;) {
            if (!read_str(&r, key, sizeof(key), &ku) || !eat(&r, ':')) {
                ok = false;
                break;
            }
            if (!parse_entry(&r, s, key, ku && ext_valid(key))) {
                ok = false;
                break;
            }
            if (eat(&r, ','))
                continue;
            ok = eat(&r, '}');
            break;
        }
    }
    if (ok) {
        ws(&r);
        ok = r.p == r.end;
    }
    if (!ok)
        store_clear(s);
    return ok;
}

// ── Writing ─────────────────────────────────────────────────────────────────

typedef struct { char *buf; int len; } wr_t;   // buf NULL: only count

static void w_str(wr_t *w, const char *s) {
    size_t n = strlen(s);
    if (w->buf)
        memcpy(w->buf + w->len, s, n);
    w->len += (int)n;
}

// `"ext": {"default": "id", "seen": ["a", "b"]}`, ids sorted.  Ids hold only
// [A-Za-z0-9._:-], so nothing needs escaping.
static void w_type(wr_t *w, const ft_store_t *s, const ft_type_t *t) {
    uint8_t order[FT_IDS_MAX];
    int n = 0;
    for (int i = 0; i < s->n_ids; i++) {
        if (!bit_get(t->seen, i))
            continue;
        int j = n++;
        while (j > 0 && strcmp(s->ids[order[j - 1]], s->ids[i]) > 0) {
            order[j] = order[j - 1];
            j--;
        }
        order[j] = (uint8_t)i;
    }
    w_str(w, "\"");
    w_str(w, t->ext);
    w_str(w, "\": {\"default\": \"");
    if (t->def >= 0)
        w_str(w, s->ids[t->def]);
    w_str(w, "\", \"seen\": [");
    for (int i = 0; i < n; i++) {
        w_str(w, i ? ", \"" : "\"");
        w_str(w, s->ids[order[i]]);
        w_str(w, "\"");
    }
    w_str(w, "]}");
}

char *ft_store_format(const ft_store_t *s, int *len) {
    if (!s)
        return NULL;
    wr_t c = {NULL, 2};                  // "{\n"
    for (int i = 0; i < s->n_types; i++) {
        w_type(&c, s, &s->types[i]);
        c.len += 2;                      // ",\n", or the last one's "\n" and "}\n" below
    }
    int total = s->n_types ? c.len - 2 + 3 : 4;   // drop the last ",\n", add "\n}\n"; empty: "{\n}\n"
    if (total > FT_STORE_MAX_BYTES) {
        printf("[FILETYPES] store would be %d bytes (limit %d): not written\n", total,
               FT_STORE_MAX_BYTES);
        return NULL;
    }
    char *out = umm_malloc((size_t)total + 1);
    if (!out)
        return NULL;
    wr_t w = {out, 0};
    w_str(&w, "{\n");
    for (int i = 0; i < s->n_types; i++) {
        w_type(&w, s, &s->types[i]);
        w_str(&w, i + 1 < s->n_types ? ",\n" : "\n");
    }
    w_str(&w, "}\n");
    out[w.len] = '\0';
    if (len)
        *len = w.len;
    return out;
}

ft_store_t *ft_store_load(void) {
    ft_store_t *s = ft_store_new();
    if (!s)
        return NULL;
    sd_atomic_recover(FT_STORE_PATH);
    int size = sdcard_fsize(FT_STORE_PATH);
    if (size <= 0 || size > FT_STORE_MAX_BYTES)
        return s;                        // missing, empty or too big: start empty
    int n = 0;
    char *buf = sdcard_read_file(FT_STORE_PATH, &n);
    if (!buf) {                          // there, but unreadable: never overwrite it
        printf("[FILETYPES] %s: cannot read\n", FT_STORE_PATH);
        ft_store_free(s);
        return NULL;
    }
    if (n > 0 && n <= FT_STORE_MAX_BYTES && !ft_store_parse(s, buf, (size_t)n))
        printf("[FILETYPES] %s damaged: starting empty\n", FT_STORE_PATH);
    umm_free(buf);
    return s;
}

bool ft_store_save(const ft_store_t *s) {
    int n = 0;
    char *b = ft_store_format(s, &n);
    if (!b)
        return false;
    bool ok = sd_atomic_write(FT_STORE_PATH, b, n);
    umm_free(b);
    return ok;
}

// ── Extensions and kinds ────────────────────────────────────────────────────

bool ft_ext_of(const char *path, char out[FT_EXT_MAX + 1]) {
    if (!path)
        return false;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    const char *dot = strrchr(base, '.');
    if (!dot || dot == base)
        return false;
    size_t n = strlen(dot + 1);
    if (n < 1 || n > FT_EXT_MAX)
        return false;
    char tmp[FT_EXT_MAX + 1];
    for (size_t i = 0; i < n; i++) {
        char c = dot[1 + i];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        if (!ext_char(c))
            return false;
        tmp[i] = c;
    }
    tmp[n] = '\0';
    memcpy(out, tmp, n + 1);
    return true;
}

const char *ft_kind_name(const char *ext) {
    static const struct { const char *exts; const char *kind; } k_kinds[] = {
        {" jpg jpeg png bmp gif ", "picture"},
        {" mp3 wav qoa mod ", "music"},
        {" avi ", "video"},
        {" txt md log ", "text"},
        {" json ", "JSON"},
        {" csv ", "table"},
        {" ini cfg ", "settings"},
        {" lua ", "Lua script"},
        {" gb ", "Game Boy ROM"},
        {" gbc ", "Game Boy Color ROM"},
        {" tic ", "TIC-80 cart"},
        {" prg ", "C64 program"},
        {" d64 ", "C64 disk"},
        {" t64 ", "C64 tape"},
        {" crt ", "C64 cartridge"},
        {" bas ", "BASIC"},
        {" img ima ", "disk image"},
        {" zip ", "archive"},
    };
    if (!ext_valid(ext))
        return NULL;
    char key[FT_EXT_MAX + 3];
    snprintf(key, sizeof(key), " %s ", ext);
    for (size_t i = 0; i < sizeof(k_kinds) / sizeof(k_kinds[0]); i++)
        if (strstr(k_kinds[i].exts, key))
            return k_kinds[i].kind;
    return NULL;
}

bool ft_is_first_party(const char *id) {
    if (!id)
        return false;
    return strncmp(id, "net.picodeck.", 13) == 0 || strncmp(id, "com.picocalc.", 13) == 0 ||
           strcmp(id, FT_RUN_SCRIPT_ID) == 0;
}

// ── Handlers, first sight and resolution ────────────────────────────────────

static bool handler_opens(const ft_handler_t *h, const char *ext) {
    return h->opens && app_requirements_has(h->opens, ext);
}

// The next extension token of a space-separated list, valid or not.
static const char *next_token(const char *p, char out[FT_EXT_MAX + 1], bool *valid) {
    while (*p == ' ')
        p++;
    if (!*p)
        return NULL;
    size_t n = 0;
    const char *b = p;
    while (*p && *p != ' ')
        p++;
    n = (size_t)(p - b);
    *valid = n >= 1 && n <= FT_EXT_MAX;
    if (*valid) {
        memcpy(out, b, n);
        out[n] = '\0';
        *valid = ext_valid(out);
    }
    return p;
}

// Drop the pool ids no seen list and no default refers to; the bitmaps and
// defaults are remapped.  True if any id went.
static bool pool_compact(ft_store_t *s) {
    int map[FT_IDS_MAX];
    int keep = 0;
    for (int i = 0; i < s->n_ids; i++) {
        bool used = false;
        for (int t = 0; t < s->n_types && !used; t++)
            used = s->types[t].def == i || bit_get(s->types[t].seen, i);
        map[i] = used ? keep++ : -1;
    }
    if (keep == s->n_ids)
        return false;
    for (int i = 0; i < s->n_ids; i++)
        if (map[i] >= 0 && map[i] != i)
            memcpy(s->ids[map[i]], s->ids[i], ID_MAX);
    for (int t = 0; t < s->n_types; t++) {
        ft_type_t *ty = &s->types[t];
        uint8_t ns[SEEN_BYTES] = {0};
        for (int i = 0; i < s->n_ids; i++)
            if (map[i] >= 0 && bit_get(ty->seen, i))
                bit_set(ns, map[i]);
        memcpy(ty->seen, ns, sizeof(ns));
        ty->def = (ty->def >= 0) ? (int8_t)map[ty->def] : (int8_t)-1;
    }
    for (int i = keep; i < s->n_ids; i++)
        memset(s->ids[i], 0, ID_MAX);
    s->n_ids = keep;
    return true;
}

bool ft_note_handlers(ft_store_t *s, const ft_handler_t *h, int n) {
    if (!s || !h)
        return false;
    bool changed = false;
    // Each type remembers only the ids that are a handler of it now; stored
    // defaults stay (one per type; resolution ignores a stale one).
    for (int ti = 0; ti < s->n_types; ti++) {
        ft_type_t *ty = &s->types[ti];
        for (int i = 0; i < s->n_ids; i++) {
            if (!bit_get(ty->seen, i))
                continue;
            bool live = false;
            for (int j = 0; j < n && !live; j++)
                live = h[j].id && strcmp(h[j].id, s->ids[i]) == 0 && handler_opens(&h[j], ty->ext);
            if (!live) {
                ty->seen[i >> 3] &= (uint8_t)~(1u << (i & 7));
                changed = true;
            }
        }
    }
    if (pool_compact(s))
        changed = true;
    for (int i = 0; i < n; i++) {
        char ext[FT_EXT_MAX + 1];
        bool valid;
        const char *p = h[i].opens;
        while (p && (p = next_token(p, ext, &valid)) != NULL) {
            if (!valid || type_find(s, ext) >= 0)
                continue;
            if (type_ensure(s, ext) < 0)
                continue;
            changed = true;
            for (int j = 0; j < n; j++)
                if (handler_opens(&h[j], ext))
                    (void)ft_store_add_seen(s, ext, h[j].id);
        }
    }
    return changed;
}

// The index of the effective default handler of ext, or -1.
static int effective_default(const ft_store_t *s, const ft_handler_t *h, int n, const char *ext) {
    const char *d = ft_store_default(s, ext);
    if (*d)
        for (int i = 0; i < n; i++)
            if (h[i].id && strcmp(h[i].id, d) == 0 && handler_opens(&h[i], ext))
                return i;
    for (int i = 0; i < n; i++)
        if (h[i].id && strcmp(h[i].id, FT_RUN_SCRIPT_ID) == 0 && handler_opens(&h[i], ext))
            return i;
    return -1;
}

static int row_before(const ft_handler_t *h, int a, int b) {
    int c = strcasecmp(h[a].name ? h[a].name : "", h[b].name ? h[b].name : "");
    if (c)
        return c < 0;
    return strcmp(h[a].id ? h[a].id : "", h[b].id ? h[b].id : "") < 0;
}

void ft_resolve(const ft_store_t *s, const ft_handler_t *h, int n, const char *ext,
                bool force_ask, ft_resolution_t *out) {
    memset(out, 0, sizeof(*out));
    out->verdict = FT_NONE;
    if (!s || !h || !ext_valid(ext))
        return;
    int count = 0, last = -1;
    for (int i = 0; i < n; i++)
        if (handler_opens(&h[i], ext)) {
            count++;
            last = i;
        }
    if (count == 0)
        return;
    int def = effective_default(s, h, n, ext);
    bool has_entry = ft_store_has_type(s, ext);
    bool any_new = false;
    for (int i = 0; i < n; i++)
        if (handler_opens(&h[i], ext) && has_entry && !ft_store_is_seen(s, ext, h[i].id))
            any_new = true;

    bool ask;
    bool always = true;
    if (force_ask) {
        ask = true;
        always = false;
    } else if (def >= 0 && has_entry && any_new) {
        ask = true;
    } else if (def >= 0) {
        ask = false;
    } else if (count == 1) {
        ask = false;
    } else {
        ask = true;
    }
    if (!ask) {
        out->verdict = FT_USE;
        out->use = def >= 0 ? def : last;
        return;
    }
    out->verdict = FT_ASK;
    out->always = always;
    // Rows: the effective default first, the rest by name then id.
    int n_rows = 0;
    for (int i = 0; i < n && n_rows < FT_ROWS_MAX; i++) {
        if (!handler_opens(&h[i], ext))
            continue;
        ft_row_t row = {i, i == def, has_entry && !ft_store_is_seen(s, ext, h[i].id)};
        int j = n_rows++;
        while (j > 0) {
            const ft_row_t *prev = &out->rows[j - 1];
            bool before = row.is_default || (!prev->is_default && row_before(h, row.handler, prev->handler));
            if (!before)
                break;
            out->rows[j] = out->rows[j - 1];
            j--;
        }
        out->rows[j] = row;
    }
    out->n_rows = n_rows;
}

void ft_apply_choice(ft_store_t *s, const ft_handler_t *h, int n, const char *ext, int chosen, bool always) {
    if (!s || !h || !ext_valid(ext))
        return;
    for (int i = 0; i < n; i++)
        if (handler_opens(&h[i], ext))
            (void)ft_store_add_seen(s, ext, h[i].id);
    if (always && chosen >= 0 && chosen < n && handler_opens(&h[chosen], ext))
        (void)ft_store_set_default(s, ext, h[chosen].id);
}

int ft_type_rows(const ft_store_t *s, const ft_handler_t *h, int n, ft_type_row_t *out, int max) {
    int rows = 0;
    if (!h || !out)
        return 0;
    for (int i = 0; i < n; i++) {
        char ext[FT_EXT_MAX + 1];
        bool valid;
        const char *p = h[i].opens;
        while (p && (p = next_token(p, ext, &valid)) != NULL) {
            if (!valid)
                continue;
            int at = 0;
            while (at < rows && strcmp(out[at].ext, ext) < 0)
                at++;
            if (at < rows && strcmp(out[at].ext, ext) == 0)
                continue;
            if (rows >= max) {
                // full: keep the `max` smallest
                if (at >= max)
                    continue;
                rows--;
            }
            memmove(&out[at + 1], &out[at], (size_t)(rows - at) * sizeof(out[0]));
            memcpy(out[at].ext, ext, strlen(ext) + 1);
            rows++;
        }
    }
    for (int r = 0; r < rows; r++) {
        ft_type_row_t *o = &out[r];
        o->kind = ft_kind_name(o->ext);
        int cnt = 0, last = -1;
        for (int i = 0; i < n; i++)
            if (handler_opens(&h[i], o->ext)) {
                cnt++;
                last = i;
            }
        int def = effective_default(s, h, n, o->ext);
        if (def >= 0) {
            o->handler = def;
        } else if (cnt == 1) {
            o->handler = last;
        } else {
            o->handler = -1;
        }
        o->label = o->handler >= 0 ? h[o->handler].name : "ask";
    }
    return rows;
}
