#ifndef SIM_NATIVE_API_H
#define SIM_NATIVE_API_H

// The simulator's native-app state, shared by the two ways it runs a native
// app: Unicorn on the desktop (unicorn_trampolines.c) and, in the web build,
// a WebAssembly side module that calls g_api directly (PicoDeck/web-sim's
// platform/web_native.c).

#include <stdbool.h>
#include <stdint.h>

// A native app's sys->poll(): poll the keyboard, run a queued dev command,
// then take an exit request (the system menu's Exit App, or the dev `exit`
// command).
void sim_native_poll(void);

// A native app's sys->shouldExit(): true once per exit request (it clears
// the request), as on firmware.
bool sim_native_should_exit(void);

// A native app's sys->getClockKhz(): what the simulator's clock_get_hz says, as its
// audiostat does (125 MHz). Nothing here changes with system_clock_khz.
uint32_t sim_native_clock_khz(void);

// A native app's sys->openFile / openedFile / wasReturned (API 12), as
// src/main.c's: openFile returns file_open_request's status and, on 0, makes
// the next sim_native_should_exit() true. openedFile is NULL for no file and
// points into the app's identity (valid until it returns).
int sim_native_open_file(const char *path, uint32_t flags);
const char *sim_native_opened_file(void);
bool sim_native_was_returned(void);

// Around one native app run: each clears the exit request.
void sim_native_app_begin(void);
void sim_native_app_end(void);

#include "os.h"

// Point api's display, sys, input, perf, fs, audio, psram and gfx3d tables at the
// simulator's host implementations (sim_native_api.c). The other tables are
// left as they are.
void sim_native_api_wire(PicoCalcAPI *api);

#endif
