#include "app_manifest.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

// All scanning is bounded by [p, end); end is json + len or the first NUL.

static const char *find_bytes(const char *p, const char *end, const char *s,
                              size_t n) {
    for (; p && (size_t)(end - p) >= n; p++) {
        if (memcmp(p, s, n) == 0)
            return p;
    }
    return NULL;
}

// Next occurrence of "key" (with its quotes) at or after p; returns the
// position just past the closing quote, or NULL.
static const char *find_key(const char *p, const char *end, const char *key) {
    char search[64];
    int n = snprintf(search, sizeof(search), "\"%s\"", key);
    if (n <= 0 || (size_t)n >= sizeof(search))
        return NULL;
    const char *hit = find_bytes(p, end, search, (size_t)n);
    return hit ? hit + n : NULL;
}

static const char *skip_sep(const char *q, const char *end) {
    while (q < end && (*q == ' ' || *q == ':' || *q == '\t' || *q == '\r' ||
                       *q == '\n'))
        q++;
    return q;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Decode the string body starting just after its opening quote. True when it
// did not fit and out holds only the start of it.
static bool read_string(const char *q, const char *end, char *out,
                        size_t out_len) {
    size_t i = 0;
    while (q < end && *q != '"' && i + 1 < out_len) {
        char c = *q++;
        if (c == '\\' && q < end) {
            char e = *q++;
            switch (e) {
            case 'n': c = '\n'; break;
            case 't': c = '\t'; break;
            case 'r': c = '\r'; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case 'u': {
                uint32_t cp = 0;
                int k = 0;
                for (; k < 4 && q < end; k++, q++) {
                    int h = hex_val(*q);
                    if (h < 0)
                        break;
                    cp = cp * 16u + (uint32_t)h;
                }
                c = (k == 4 && cp > 0 && cp < 0x80) ? (char)cp : '?';
                break;
            }
            default: c = e; break;  // \" \\ \/ and anything else literally
            }
        }
        out[i++] = c;
    }
    out[i] = '\0';
    return q < end && *q != '"';
}

// String value of "key".  A match whose value is not a string (e.g. the key
// text appearing inside another value) is skipped and the search continues.
// *cut (may be NULL) says whether the value was longer than out.
static bool json_get_string_cut(const char *json, const char *end,
                                const char *key, char *out, size_t out_len,
                                bool *cut) {
    const char *p = json;
    while ((p = find_key(p, end, key)) != NULL) {
        const char *q = skip_sep(p, end);
        if (q < end && *q == '"') {
            bool c = read_string(q + 1, end, out, out_len);
            if (cut)
                *cut = c;
            return true;
        }
    }
    return false;
}

static bool json_get_string(const char *json, const char *end,
                            const char *key, char *out, size_t out_len) {
    return json_get_string_cut(json, end, key, out, out_len, NULL);
}

// Integer value of the first "key" (atoi semantics: leading '-' allowed,
// stops at the first non-digit, no digits = 0).
static bool json_get_int(const char *json, const char *end, const char *key,
                         uint32_t *out) {
    const char *p = find_key(json, end, key);
    if (!p)
        return false;
    p = skip_sep(p, end);
    bool neg = false;
    if (p < end && (*p == '-' || *p == '+')) {
        neg = (*p == '-');
        p++;
    }
    uint32_t v = 0;
    while (p < end && *p >= '0' && *p <= '9')
        v = v * 10u + (uint32_t)(*p++ - '0');
    *out = neg ? (uint32_t)(0u - v) : v;
    return true;
}

static bool id_char_ok(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
}

static void fold_lower(char *s) {
    for (; *s; s++) {
        if (*s >= 'A' && *s <= 'Z')
            *s = (char)(*s - 'A' + 'a');
    }
}

// The "requirements" array as a space-separated list of folded names.
// Non-string elements and names outside [a-z0-9._-] are skipped; a name that
// does not fit is dropped whole.  An unterminated or non-array value gives
// an empty list.
static void json_get_requirements(const char *json, const char *end,
                                  char *out, size_t out_len) {
    out[0] = '\0';
    const char *p = find_key(json, end, "requirements");
    if (!p)
        return;
    p = skip_sep(p, end);
    if (p >= end || *p != '[')
        return;
    const char *close = p;
    while (close < end && *close != ']')
        close++;
    if (close >= end)
        return;  // unterminated array

    size_t used = 0;
    for (p++; p < close; p++) {
        if (*p != '"')
            continue;
        const char *q = p + 1;  // find the closing quote, skipping escapes
        while (q < close && *q != '"')
            q += (*q == '\\' && q + 1 < close) ? 2 : 1;
        char name[48];
        read_string(p + 1, q, name, sizeof(name));
        bool truncated = (size_t)(q - (p + 1)) >= sizeof(name);
        p = q;  // loop increment steps past the closing quote
        fold_lower(name);
        size_t n = strlen(name);
        bool ok = n > 0 && !truncated;
        for (size_t i = 0; ok && i < n; i++)
            ok = id_char_ok(name[i]);
        if (!ok || used + (used ? 1 : 0) + n + 1 > out_len)
            continue;
        if (used)
            out[used++] = ' ';
        memcpy(out + used, name, n + 1);
        used += n;
    }
}

static bool opens_char_ok(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
           c == '-';
}

// The "opens" array as a space-separated list of folded extensions.  One
// leading '.' is dropped; entries that are not strings, are empty, longer
// than APP_OPENS_EXT_MAX or hold anything outside [a-z0-9_-] are skipped, as
// are duplicates.  Stops after APP_OPENS_MAX kept.  An unterminated or
// non-array value gives an empty list.
static void json_get_opens(const char *json, const char *end, char *out,
                           size_t out_len) {
    out[0] = '\0';
    const char *p = find_key(json, end, "opens");
    if (!p)
        return;
    p = skip_sep(p, end);
    if (p >= end || *p != '[')
        return;
    const char *close = p;
    while (close < end && *close != ']')
        close++;
    if (close >= end)
        return;  // unterminated array

    size_t used = 0;
    int kept = 0;
    for (p++; p < close && kept < APP_OPENS_MAX; p++) {
        if (*p != '"')
            continue;
        const char *q = p + 1;  // find the closing quote, skipping escapes
        while (q < close && *q != '"')
            q += (*q == '\\' && q + 1 < close) ? 2 : 1;
        char name[APP_OPENS_EXT_MAX + 4];
        read_string(p + 1, q, name, sizeof(name));
        bool truncated = (size_t)(q - (p + 1)) >= sizeof(name);
        p = q;  // loop increment steps past the closing quote
        fold_lower(name);
        const char *ext = name[0] == '.' ? name + 1 : name;
        size_t n = strlen(ext);
        bool ok = n > 0 && n <= APP_OPENS_EXT_MAX && !truncated;
        for (size_t i = 0; ok && i < n; i++)
            ok = opens_char_ok(ext[i]);
        if (!ok || app_requirements_has(out, ext) ||
            used + (used ? 1 : 0) + n + 1 > out_len)
            continue;
        if (used)
            out[used++] = ' ';
        memcpy(out + used, ext, n + 1);
        used += n;
        kept++;
    }
}

bool app_requirements_has(const char *list, const char *name) {
    if (!list || !name || !name[0])
        return false;
    size_t n = strlen(name);
    for (const char *p = list; *p;) {
        const char *sp = strchr(p, ' ');
        size_t len = sp ? (size_t)(sp - p) : strlen(p);
        if (len == n && memcmp(p, name, n) == 0)
            return true;
        if (!sp)
            break;
        p = sp + 1;
    }
    return false;
}

// "local.<dir>" with every byte outside [A-Za-z0-9._-] (and the second dot
// of a "..") replaced by '_', then folded: always a valid id.
static void default_id(const char *dir_name, char *out, size_t out_len) {
    int n = snprintf(out, out_len, "local.%s", dir_name ? dir_name : "");
    if (n < 0)
        out[0] = '\0';
    for (size_t i = 6; out[i]; i++) {
        if (!id_char_ok(out[i]) || (out[i] == '.' && out[i - 1] == '.'))
            out[i] = '_';
    }
    // FatFS strips a trailing dot (see app_manifest_id_valid).
    size_t len = strlen(out);
    if (len > 6 && out[len - 1] == '.')
        out[len - 1] = '_';
    fold_lower(out);
}

static size_t bounded_len(const char *s, size_t max) {
    size_t n = 0;
    while (n < max && s[n])
        n++;
    return n;
}

static void copy_str(char *dst, size_t n, const char *src) {
    snprintf(dst, n, "%s", src ? src : "");
}

// A name is shown on one line, or in front of a question's text, which newlines
// in it would push off the screen.
static void clean_name(char *s) {
    for (; *s; s++)
        if ((unsigned char)*s < 0x20 || *s == 0x7f)
            *s = ' ';
}

// The clocks launcher_apply_clock has been validated at (VREG step, PLL
// solution, QMI/PIO PSRAM and LCD timing), plus 0 = the OS default.
bool app_manifest_clock_valid(uint32_t khz) {
    static const uint32_t k_clocks[] = {0, 125000, 150000, 200000, 250000,
                                        266000, 300000};
    for (size_t i = 0; i < sizeof(k_clocks) / sizeof(k_clocks[0]); i++)
        if (khz == k_clocks[i])
            return true;
    return false;
}

void app_manifest_parse(const char *json, size_t len, const char *dir_name,
                        app_entry_t *app) {
    const char *end = json ? json + bounded_len(json, len) : json;

    bool id_cut = false;
    if (!json || !json_get_string_cut(json, end, "id", app->id, sizeof(app->id),
                                      &id_cut))
        default_id(dir_name, app->id, sizeof(app->id));
    fold_lower(app->id);  // FatFS is case-insensitive: one spelling per app
    // Cut short it would be a valid id, and share /data/<id> with the app that
    // really has it. A trailing dot never passes app_manifest_id_valid, so the
    // launcher refuses it.
    if (id_cut)
        app->id[sizeof(app->id) - 2] = '.';
    if (!json || !json_get_string(json, end, "name", app->name, sizeof(app->name)))
        copy_str(app->name, sizeof(app->name), dir_name);
    clean_name(app->name);
    if (!json || !json_get_string(json, end, "description", app->description,
                                  sizeof(app->description)))
        app->description[0] = '\0';
    if (!json || !json_get_string(json, end, "version", app->version,
                                  sizeof(app->version)))
        copy_str(app->version, sizeof(app->version), "1.0");

    if (json)
        json_get_requirements(json, end, app->requirements,
                              sizeof(app->requirements));
    else
        app->requirements[0] = '\0';
    if (json)
        json_get_opens(json, end, app->opens, sizeof(app->opens));
    else
        app->opens[0] = '\0';
    app->has_root_filesystem =
        app_requirements_has(app->requirements, "root-filesystem");
    app->has_http = app_requirements_has(app->requirements, "http");
    app->has_audio = app_requirements_has(app->requirements, "audio");
    app->system_clock_khz = 0;
    app->min_psram_kb = 0;
    if (json) {
        json_get_int(json, end, "system_clock_khz", &app->system_clock_khz);
        json_get_int(json, end, "min_psram_kb", &app->min_psram_kb);
    }
    if (!app_manifest_clock_valid(app->system_clock_khz)) {
        printf("[MANIFEST] %s: system_clock_khz %ld is not a supported clock "
               "(125000/150000/200000/250000/266000/300000); using the default\n",
               dir_name ? dir_name : "?", (long)(int32_t)app->system_clock_khz);
        app->system_clock_khz = 0;
    }
    if (!json || !json_get_string(json, end, "category", app->category,
                                  sizeof(app->category)))
        app->category[0] = '\0';
}

void app_manifest_defaults(const char *dir_name, app_entry_t *app) {
    default_id(dir_name, app->id, sizeof(app->id));
    app->requirements[0] = '\0';
    app->opens[0] = '\0';
    copy_str(app->name, sizeof(app->name), dir_name);
    clean_name(app->name);
    app->description[0] = '\0';
    copy_str(app->version, sizeof(app->version), "?");
    app->category[0] = '\0';
    app->has_root_filesystem = false;
    app->has_http = false;
    app->has_audio = false;
    app->system_clock_khz = 0;
    app->min_psram_kb = 0;
}

// prefix (ending in '.') then name[0..len), each byte outside [A-Za-z0-9._-]
// (and a dot after a dot, or the first character's) replaced by '_', at most 72
// characters of it, folded: always a valid id.
static void prefixed_id(const char *prefix, const char *name, size_t len,
                        char id[80]) {
    size_t at = strlen(prefix);
    memcpy(id, prefix, at);
    size_t n = len < 72 ? len : 72;
    for (size_t i = 0; i < n; i++) {
        char c = name[i];
        if (!id_char_ok(c) || (c == '.' && id[at + i - 1] == '.'))
            c = '_';
        id[at + i] = c;
    }
    if (n && id[at + n - 1] == '.')
        id[at + n - 1] = '_';
    id[at + n] = '\0';
    fold_lower(id);
}

// The checks and the id of app_manifest_script_entry, with no entry: the
// name's length in *name_len and the file name's start in *file.
static bool script_parse(const char *script_path, char id[80], const char **file,
                         size_t *name_len, size_t *dir_len) {
    if (!script_path || script_path[0] != '/')
        return false;
    const char *slash = strrchr(script_path, '/');
    const char *f = slash + 1;
    size_t flen = strlen(f);
    if (flen <= 4 || strcasecmp(f + flen - 4, ".lua") != 0)
        return false;
    size_t nlen = flen - 4;
    size_t dlen = (size_t)(slash - script_path);  // 0 for the root
    if (flen >= sizeof(((app_entry_t *)0)->main_file) ||
        (dlen ? dlen : 1) >= sizeof(((app_entry_t *)0)->path) ||
        nlen >= sizeof(((app_entry_t *)0)->name))
        return false;
    prefixed_id("script.", f, nlen, id);
    *file = f;
    *name_len = nlen;
    *dir_len = dlen;
    return true;
}

bool app_manifest_script_id(const char *script_path, char id[80]) {
    const char *f;
    size_t nlen, dlen;
    return script_parse(script_path, id, &f, &nlen, &dlen);
}

bool app_manifest_script_entry(const char *script_path, app_entry_t *app) {
    char id[80];
    const char *file;
    size_t nlen, dlen;
    if (!app || !script_parse(script_path, id, &file, &nlen, &dlen))
        return false;
    memset(app, 0, sizeof(*app));
    memcpy(app->id, id, sizeof(id));
    if (dlen)
        memcpy(app->path, script_path, dlen);
    else
        app->path[0] = '/';
    memcpy(app->main_file, file, strlen(file) + 1);
    memcpy(app->name, file, nlen);
    app->is_script = true;
    app->type = APP_TYPE_LUA;
    copy_str(app->version, sizeof(app->version), "1.0");
    return true;
}

bool app_manifest_uf2_entry(const char *file, app_entry_t *app) {
    size_t len = file ? strlen(file) : 0;
    if (!app || len <= 4 || file[0] == '.' || len >= sizeof(app->main_file) ||
        strcasecmp(file + len - 4, ".uf2") != 0)
        return false;
    memset(app, 0, sizeof(*app));
    prefixed_id("uf2.", file, len - 4, app->id);
    memcpy(app->name, file, len - 4);
    clean_name(app->name);
    memcpy(app->main_file, file, len + 1);
    copy_str(app->path, sizeof(app->path), UF2_DIR);
    copy_str(app->category, sizeof(app->category), "tools");
    app->type = APP_TYPE_UF2;
    return true;
}

bool app_manifest_id_reserved(const char *id) {
    return id && strncasecmp(id, "script.", 7) == 0;
}

bool app_manifest_id_valid(const char *id) {
    if (!id || !id[0])
        return false;
    size_t n = bounded_len(id, sizeof(((app_entry_t *)0)->id));
    if (n >= sizeof(((app_entry_t *)0)->id))
        return false;
    for (size_t i = 0; i < n; i++) {
        if (!id_char_ok(id[i]))
            return false;
    }
    if (strcmp(id, ".") == 0 || strstr(id, ".."))
        return false;
    // FatFS strips trailing dots from a path component, so "com.victim."
    // would name /data/com.victim — another app's data.
    if (id[n - 1] == '.')
        return false;
    return true;
}

bool app_hidden_name_valid(const char *name) {
    if (!name || !name[0] || name[0] == '.')
        return false;
    size_t n = bounded_len(name, APP_HIDDEN_NAME_MAX + 1);
    if (n > APP_HIDDEN_NAME_MAX)
        return false;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c == '/' || c == '\\' || c < 0x20 || c == 0x7f)
            return false;
    }
    return strstr(name, "..") == NULL && name[n - 1] != '.';
}
