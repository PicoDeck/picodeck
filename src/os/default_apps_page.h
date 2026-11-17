#pragma once
#include <stdbool.h>

// System menu -> Settings -> Default apps: which app opens each file type
// (/system/file-types.json, file_types.h). Two tabs, switched by Left/Right
// or Tab: By type (Enter picks the default for the type in an "Open with..."
// list, Del goes back to the automatic choice) and By app (what each app
// opens; view only). Up/Down move, Esc goes back, the menu key closes the
// whole menu.
//
// Runs on the menu's stack (the launcher's 4 KB MSP): the page's state is one
// umm block, the store another, and the SD work runs on an OS stack. Logs
// `[DEFAULTS] ...` lines (rows on every draw, `.ext -> id|auto` on a change).
// Returns true when the menu key left the page (the caller closes the menu).
bool default_apps_run(void);
