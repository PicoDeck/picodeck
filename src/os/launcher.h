#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "file_types.h"
#include "launcher_types.h"

// Allocates the app table and scans /apps/ (app.json, icons) and /pico2-apps.
// main() calls it before the boot splash hands over, so the scan runs during
// the animation; launcher_run() calls it when nothing has. Once per boot.
void launcher_prepare(void);

// Runs the app launcher loop (never returns).
// Renders a scrollable menu of the scanned apps and launches selected apps.
void launcher_run(void);

// Re-scans the SD card for apps and resets the selection.
void launcher_refresh_apps(void);

// List all installed apps to serial output (shows name and ID). `all` adds
// the hidden apps under /apps/.test and /apps/.dev, tagged with their root.
void launcher_list_apps(bool all);

// Launch an app by ID. Returns true if app was found and launched.
// Returns false if app not found.
bool launcher_launch_by_id(const char *id);

// Launch an app by name or ID. Returns true if app was found and launched.
// Tries ID match first, then falls back to name match, then the directory
// name, then the hidden roots (/apps/.test, /apps/.dev; dev console only).
// Returns false if app not found.
bool launcher_launch_by_name(const char *name);

// The same lookup, with `file` (canonical, from open_canon; NULL for none)
// installed as the opened file for this launch only: the app gets APP_FILE,
// its folder and write to the file (the owner's tool: launch-file, the
// simulator's launch_app(file=); see app_identity.h).
bool launcher_launch_by_name_file(const char *name, const char *file);

// The handlers of file types (spec 5.2): every listed app with a non-empty
// `opens` and a valid, unreserved id (script. ids are skipped), as {id, name,
// opens}, at most `max`; hidden apps never are. Run script is appended last.
// The pointers are into the launcher's table (Run script's are constants) and
// stay valid until the next scan. Returns the count.
int launcher_handlers(ft_handler_t *out, int max);

// Is `canon` (canonical) a folder holding app.json and main.lua or main.elf
// (spec 6.3)? Then `id` gets the id app_manifest_parse reads from it (not yet
// checked: app_manifest_id_valid / _reserved are the caller's). Touches no
// launcher slot: the caller may be an app the session runs. Holds two umm
// blocks (the app.json buffer and a temporary app entry) for the length of
// the call.
bool launcher_app_folder_id(const char *canon, char *id, size_t n);

// A listed app's directory ("/apps/<dir>") by id, or NULL.
const char *launcher_app_path(const char *id);

// Get the name of the currently running app (NULL if no app running)
const char* launcher_get_running_app_name(void);

// Did input (a key or a pad button, and on the device a stick: idle dim's
// activity; an injected char, inject_char or a one-character keypress, never
// counts, nor does a stick in the simulator) come
// after the running app started? False when none is running. An app's own
// sys.resetIdleTimer and video playback count too. The open session's guard
// against apps that keep opening each other uses it.
bool launcher_app_input_since_start(void);

// Get milliseconds since the current app was launched (0 if no app running)
uint32_t launcher_get_app_uptime_ms(void);

// Refuse a launch: error.log entry, test-channel outcome, and a screen with
// the reason held for 3 s (skipped in --test-mode). reason and detail wrap;
// heap and hint are one line each. From the launcher's side only (the runner).
void launcher_refuse(const app_entry_t *app, const char *title,
                     const char *reason, const char *detail,
                     const char *heap, const char *hint);

// Change system clock (handles voltage, peripherals, Core 1 pause).
// khz=0 resets to the default 200 MHz.
void launcher_apply_clock(uint32_t khz);
