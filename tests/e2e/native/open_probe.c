// native_open_probe — sys->openFile / openedFile / wasReturned (API version
// 12) from a native app, one behaviour per mode. The mode is the app's name in
// app.json, so tests/e2e/test_native_open.py stages this one ELF under a
// different name per case (and gives the handlers an `opens` list).
//
//   opener_aa    open /files/x.aa, then wait to be asked to exit
//   opener_lua   open /files/s.lua (Run script: a native caller counts as
//                having root-filesystem), then wait
//   opener_ret   open /files/x.aa and return from picodeck_main at once, never
//                reading shouldExit() (the documented use)
//   pollhandler  log start, poll 20 times, log `end` (or `exit-seen` if
//                shouldExit() came true: a stale exit request)
//   opener_bad   open /files/missing.aa: logs the status, goes on, returns
//   handler      (anything else) log and return
//   slow         log, busy-wait ~1 s without polling, return
//
// Every mode logs `NOPEN <name> start file=<openedFile or -> returned=<0|1>`
// first; an accepted open logs `NOPEN <name> open 0`, then `NOPEN <name>
// exit` once shouldExit() is true. Built by tests/e2e/native/Makefile into
// tests/e2e/fixtures/native_open_probe/main.elf (committed, so the E2E job
// needs no ARM toolchain).
#include "app_abi.h"
#include "os.h"

static bool is(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static void open_and_wait(const PicoCalcAPI *api, const char *name, const char *path) {
    int st = api->sys->openFile(path, 0);
    api->sys->log("NOPEN %s open %d", name, st);
    if (st != 0)
        return;
    for (;;) {
        api->sys->poll();
        if (api->sys->shouldExit()) {
            api->sys->log("NOPEN %s exit", name);
            return;
        }
    }
}

void picodeck_main(const PicoCalcAPI *api, const char *app_dir,
                   const char *app_id, const char *app_name) {
    (void)app_dir; (void)app_id;
    const char *f = api->version >= 12 ? api->sys->openedFile() : 0;
    int ret = api->version >= 12 && api->sys->wasReturned() ? 1 : 0;
    api->sys->log("NOPEN %s start file=%s returned=%d", app_name, f ? f : "-", ret);
    if (ret)
        return;
    if (is(app_name, "opener_aa"))
        open_and_wait(api, app_name, "/files/x.aa");
    else if (is(app_name, "opener_lua"))
        open_and_wait(api, app_name, "/files/s.lua");
    else if (is(app_name, "opener_bad"))
        open_and_wait(api, app_name, "/files/missing.aa");
    else if (is(app_name, "opener_ret")) {
        int st = api->sys->openFile("/files/x.aa", 0);
        api->sys->log("NOPEN %s open %d", app_name, st);
    } else if (is(app_name, "pollhandler")) {
        for (int i = 0; i < 20; i++) {
            api->sys->poll();
            if (api->sys->shouldExit()) {
                api->sys->log("NOPEN %s exit-seen", app_name);
                return;
            }
        }
        api->sys->log("NOPEN %s end", app_name);
    } else if (is(app_name, "slow")) {
        uint32_t t0 = api->sys->getTimeMs();
        while (api->sys->getTimeMs() - t0 < 1000) {}
    }
}
