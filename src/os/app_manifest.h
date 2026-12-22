#pragma once

// app.json reader for the launcher.
//
// A minimal, bounded reader for the flat manifest format (no cJSON: flash
// savings).  Pure: no SD access, no allocation.  Used by launcher.c;
// host-tested in tests/unit/test_app_manifest.c and fuzzed by
// tests/fuzz/fuzz_app_manifest.c.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "launcher_types.h"

// Fill the manifest fields of *app (id, name, description, version,
// category, requirements list + flags, system_clock_khz, min_psram_kb) from
// json[0..len).  Missing keys get the launcher's defaults: id
// "local.<dir_name>", name <dir_name>, version "1.0", empty description
// and category, no requirements.  Stops at len or a NUL, whichever is first.
// String values decode JSON escapes (\" \\ \/ \b \f \n \r \t \uXXXX;
// non-ASCII \u escapes become '?').  Does not touch path, type or icon.
// The id is folded to lower case (FatFS is case-insensitive, so /data/<id>
// must have one spelling); it is NOT validated here — the launcher refuses
// an app whose id fails app_manifest_id_valid().  Default ids are sanitised
// from the directory name and always valid.  requirements holds the folded
// names from the "requirements" array, space-separated.  opens holds the
// extensions from the "opens" array the same way: one leading '.' ignored,
// folded to lower case, 1..APP_OPENS_EXT_MAX characters of [a-z0-9_-],
// duplicates and invalid entries skipped, at most APP_OPENS_MAX kept
// ("mp3 wav").  Look one up with app_requirements_has(app->opens, ext).
#define APP_OPENS_MAX 16
#define APP_OPENS_EXT_MAX 8
void app_manifest_parse(const char *json, size_t len, const char *dir_name,
                        app_entry_t *app);

// system_clock_khz is one of the validated clocks: 0 (the OS default),
// 125000, 150000, 200000, 250000, 266000 or 300000. app_manifest_parse turns any
// other value (out of table, negative, huge) into 0 and logs it.
bool app_manifest_clock_valid(uint32_t khz);

// The same fields when there is no readable app.json: id "local.<dir>"
// (sanitised, folded),
// name <dir>, version "?".
void app_manifest_defaults(const char *dir_name, app_entry_t *app);

// The reasons the launcher gives for refusing an app by its id (run_app_entry),
// and file_open_request for an app folder, so that both say the same.
#define APP_ID_INVALID_REASON "invalid app id in app.json"
#define APP_ID_RESERVED_REASON "the id prefix script. is reserved for Run script"

// The entry Run script runs for the loose file `script_path` (canonical,
// absolute): id "script.<name>" (<name> is the file name without ".lua",
// sanitised as a default id is, folded, cut to 72 characters, a trailing '.'
// becoming '_'), name <name>, path the folder ("/" for the root), main_file
// the file name, is_script, type Lua, no requirements, no opens. False when
// the path has no ".lua" file name, or when the folder does not fit path or
// the file name does not fit main_file (63 characters).
bool app_manifest_script_entry(const char *script_path, app_entry_t *app);
// Only the id (and the same refusals), for a caller with no room for an entry.
bool app_manifest_script_id(const char *script_path, char id[80]);

// uf2loader's folder of loose UF2 files, listed next to /apps.
#define UF2_DIR "/pico2-apps"

// The entry for the file `file` (a name, no path) of UF2_DIR: name <file>
// without ".uf2", id "uf2.<name>" (sanitised as a script's; at most 76
// characters, so a suffix can make it unique), path UF2_DIR, main_file the file
// name, type UF2, category tools.  False when it is not a ".uf2" name (any
// case), starts with '.', or does not fit main_file (63 characters).
bool app_manifest_uf2_entry(const char *file, app_entry_t *app);

// An app id safe to use as a path component (/data/<id>/...):
// non-empty, shorter than app_entry_t.id, only [A-Za-z0-9._-], and neither
// "." nor containing "..", and not ending in "." (FatFS strips it).
bool app_manifest_id_valid(const char *id);

// Ids starting with "script." (any case) belong to Run script: an app may not
// have one (the launcher refuses it), so a script's data folder
// /data/script.<name> can never be an app's own.
bool app_manifest_id_reserved(const char *id);

// Is `name` one of the space-separated names in `list` (app_entry_t
// .requirements)?  Whole names only.
bool app_requirements_has(const char *list, const char *name);

// A directory name the launcher looks for under the hidden roots
// (/apps/.test, /apps/.dev) on a dev `launch`: 1-63 characters (the dev
// command's launch argument limit), no '/', '\\' or control characters, no
// "..", no leading '.', no trailing '.' (FatFS strips it).
#define APP_HIDDEN_NAME_MAX 63
bool app_hidden_name_valid(const char *name);
