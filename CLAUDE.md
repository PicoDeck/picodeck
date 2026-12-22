# CLAUDE.md

## Project Overview

PicoDeck is a bare-metal embedded OS for the [ClockworkPi PicoCalc v2.0](https://www.clockworkpi.com/) handheld device. It runs on a Pimoroni Pico Plus 2 W (RP2350, 8MB QMI PSRAM + 8MB PIO PSRAM, WiFi). A resident C firmware lives in flash; apps are Lua scripts or native ELF binaries on an SD card; all hardware is exposed via a `picocalc.*` Lua API and a C `PicoCalcAPI` struct.

**Where detail lives.** Subsystem notes are in nested `CLAUDE.md` files (loaded when you read files in that directory). Read the one for an area before changing it:
- `src/drivers/CLAUDE.md` — display, WiFi/HTTP/TCP, TLS and randomness, audio, video, PIO PSRAM, keyboard
- `src/os/CLAUDE.md` — app runners and exit teardown, Lua bridge internals (object types, number rules, count hook, sticky exit), sandbox, file handles, config stores, save slots, OTA policy, crash records, Lua heap
- `simulator/CLAUDE.md` — simulator divergences, the test control channel, `--test-mode` and virtual time, allocators, sanitizer and firmware-net builds. Read it before writing an E2E test or trusting a simulator result.
- `docs/` — the app-facing API reference (Markdown in this repo), published at https://picodeck.net/docs/ from each release's `picodeck-docs.zip`. Change it in the same commit as the behaviour it documents; where it disagrees with the nested files, the nested files are right and the doc is a bug. `docs/_sidebar.json` is the site's sidebar.
- The app store is `PicoDeck/store` (https://store.picodeck.net); the website is `PicoDeck/website` (https://picodeck.net), rebuilt from the latest release by a Pages deploy hook. The browser demo (picodeck.net/try) is [PicoDeck/web-sim](https://github.com/PicoDeck/web-sim), built from this repo's simulator (`simulator/CLAUDE.md`, "Web build seam") and released on its own, following PicoDeck's releases.

This file keeps only what applies across the tree. Record subsystem behaviour in the nested file (or header comment) nearest the code.

## Build Commands

### Prerequisites

A clone needs its submodules: `git clone --recurse-submodules`, or `git submodule update --init --recursive` afterwards (`make` names the fix when `third_party/` is empty). Lua and FatFS's upstream files are not tracked: `make setup` fetches them (`download-lua` → `scripts/ci/fetch-lua.sh`, `download-fatfs` → `scripts/ci/fetch-fatfs.sh`), and `make build`, `make test-unit` and `make fuzz` do too. Both scripts keep the archive in `~/.cache/picodeck` (the workflows cache it) and check its SHA-256; when www.lua.org fails, `fetch-lua.sh` takes the same tarball from Debian's, then Fedora's, source archive.

**Fedora/Linux:**
```bash
sudo dnf install cmake curl unzip arm-none-eabi-gcc-cs arm-none-eabi-gcc-cs-c++ arm-none-eabi-newlib
```

**Debian/Ubuntu:** `sudo apt install cmake curl unzip gcc-arm-none-eabi libnewlib-arm-none-eabi libstdc++-arm-none-eabi-newlib`

**macOS:** `brew install cmake curl && brew install --cask gcc-arm-embedded` (CI builds only the simulator on macOS).

**Pico SDK (required for the firmware on all platforms; 2.2.0 is what release builds pin):**
```bash
git clone --branch 2.2.0 https://github.com/raspberrypi/pico-sdk.git ~/pico-sdk
git -C ~/pico-sdk submodule update --init
export PICO_SDK_PATH=~/pico-sdk
```

### Build
```bash
make setup
mkdir build && cd build
cmake .. -DPICO_BOARD=pimoroni_pico_plus2_w_rp2350
make -j4
```

Other board values: `pico2` (no PSRAM/WiFi), `pico_w`, `pico`. Note: the board name in `CMakeLists.txt` defaults to `pimoroni_pico_plus2_w_rp2350` (full SDK name — not `pimoroni_pico_plus2_w`).

Output: `build/picodeck.uf2` — drag-and-drop to Pico in BOOTSEL mode.

### Debug
USB serial (virtual, so any baud rate; the tools say 115200), and the same output on UART0 (GP0/GP1) at 921600. Lua `sys.log` lines appear as `[APP] message`; a native `sys->log` line has no prefix on the device. Lua errors display on-screen, as `/apps/<dir>/main.lua:3: message` with no stack trace (dismiss with **Esc**), and go to `/system/error.log`; the simulator also logs a traceback on the `err` source.

**Serial transfers.** `screenshot` (binary), `screenshot64`, `getb64`, `putb64`, `get` and `put` share the port with the log, so each reports its FNV-1a (`screenshot`'s trailer: `src/os/serial_frame.h`). The host's readers (`tools/scrn_frame.py`, `tools/picodeck_mcp.py`; no host tool uses `get` or `put`) check it, read a damaged transfer to its end, retry, and raise rather than return one that failed (`_retry_transfer`). While one runs, the console gate (`src/console_gate.h`) drops, and counts, every other log write at the stdio drivers, from Core 1 and from Core 0's interrupts; the count prints as `[DEV] Console: N bytes of log output dropped during a transfer` when it ends, and HardFault and `panic()` open the gate first. So a line missing from the serial log may be a line the gate dropped. `lognoise <ms>` makes the noise that stresses this (`tests/e2e/test_screenshot_integrity.py`).

Stage multi-file apps (hardware or simulator) with the `push_app` MCP tool (`tools/picodeck_mcp.py`): it ships the directory as one ZIP and extracts it on-device with the `unzip <zip> <dest>` dev command (`rm <path>` cleans up), far faster than per-file transfers. Dev commands run on an app stack, so `unzip` is safe at the launcher.

**Hidden apps.** `/apps` holds at most 64 listed apps (`MAX_APPS`), and the launcher caches `app.json` from its last scan (boot, an app's exit, USB Disk Mode), so a card full of test apps stops listing new ones. Two dot-name roots under `/apps` are skipped by the launcher scan (never listed, never counted) but still started by the dev `launch` (so `launch_app`, the E2E harness): `/apps/.test/<name>` (the harness's; wiped freely: it runs `rm /apps/.test` at the start and end of a hardware session) and `/apps/.dev/<name>` (your own hidden dev apps; the harness never touches it). The firmware rewrites `/apps/store` and `/system/lib` at boot, and deletes the retired System Update, `/apps/updater` (`src/os/card_files.c`), so a modified store goes in `/apps/.dev`, a modified library in the app's own folder. `push_app(..., hidden="test"|"dev")` stages there; `launch` falls back to them, `.test` first, matching the directory name, then the `app.json` id, after every listed app, with no reboot or rescan (`src/os/CLAUDE.md`). `list all` (MCP `list_apps(include_hidden=True)`) also lists them, tagged `[.test]` / `[.dev]`; `launch .test/<name>` / `launch .dev/<name>` search only that root (what the harness uses; MCP `launch_app(hidden=)`), so a listed app cannot shadow a staged one; `mv <src> <dst>` moves a directory on the card (e.g. `mv /apps/old_probe /apps/.dev/old_probe`; never overwrites; refuses `/system`, the top-level directories, a move into itself and the running app's directory, by FatFS directory identity, and refuses when it cannot verify: `src/os/CLAUDE.md`).

**Profiling.** `prof start [period_us] [max_samples]` / `prof stop` / `prof dump` / `prof free` (dev command, `src/os/pc_prof.c`, firmware only) samples the running app's PC and LR from its PSP stack every period (default 200 µs, into one umm block); `python3 tools/pc_prof.py [--launch <app>] [-s secs]` drives it and attributes the samples to functions of `build/picodeck.elf` (the build on the device). Pair it with `xipstat` (`src/drivers/CLAUDE.md`): most Core 0 time on the device is XIP cache misses, so a function's share is mostly the code and PSRAM lines it touches, and a change of code layout alone can move a short call ±40%. Compare whole workloads, not single calls. Lua apps' hot code (Lua's runtime, the bridge glue with chargrid, the shader VM) is pinned at fixed cache sets in `.hot_text` (`src/hot_text.ld`), so changes elsewhere no longer move it: before that, ascii-scene's fire ran at 34, 43 or 25 fps on builds differing only in unrelated code. `tools/check_hot_text.py` fails the build if that layout breaks (a hot function you add or rename belongs in its list), and `tests/e2e/test_lua_perf_hw.py` guards its speed on the device; when profiling a new hot path, consider adding its objects to `hot_text.ld`. Lua's data shares that cache and isn't pinned: where it lands moved a loop of C calls from 33 to 77 ms with no code changed, so one app's one launch says little (the test takes each workload's best over several placements). `tools/perf_rig` (its README) estimates gfx3d without the device: the real code on an emulated M33 with a model of the XIP cache, over Nova Rail's real scene. Trust its instruction counts and its comparisons of two versions, not its absolute times.

Dev commands while an app runs (`src/dev_commands.c`, `lua_bridge.c`, native `sys_poll`): plain `reboot` and `reboot-flash` are honoured at once and kill the app without teardown (a native app that never calls `sys->poll()` latches them until the launcher); `reboot-ota` is dropped (`reboot-ota ignored`), so `make flash-ota` (`tools/ota_flash.py`) exits the app first; `usb` waits for the launcher; `unzip` runs, except over the running app's own directory (`src/os/CLAUDE.md`), and `push_app` stops with `an app is running` if one is before its upload or by the end of it. `exit` with no app running replies `Error: exit: no app running` and still closes a modal open at the launcher (system menu, text input).

### Tests
- **E2E (simulator)**: `SDL_VIDEODRIVER=dummy pytest tests/e2e -n auto` (see `tests/e2e/README.md`; config and markers in the repo-level `pytest.ini`). Runs against `build_sim/picodeck_simulator`; `PICODECK_SIM_BINARY` (or `--simulator-path`) selects another build: `make simulator-asan` (`build_sim_asan/`, enables `asan_only` tests), `make simulator-tsan`, `make simulator-net` / `-net-asan` / `-net-tsan` (`build_sim_net/`…, the firmware network stack; enables `firmware_net` tests). Virtual time and `--real-umm` are described in `simulator/CLAUDE.md`. Lua fixture apps report through `tests/e2e/lib/picotest.lua` (staged as `/system/lib/picotest.lua`).
- **E2E (hardware)**: `--target hw:/dev/serial/by-id/<PicoDeck device>` runs the `hardware`/`both` tests on a real PicoCalc through `tests/e2e/hw_target.py` (they skip, allow-listed, on the simulator).
- **Unit**: `make test-unit` (host C tests: `tests/unit/CMakeLists.txt` → `build_unit/`, ctest, ASan+UBSan; covers the pure modules `elf_plan`, `uf2_plan` (guest UF2 validation; `tools/uf2_check.py <folder>` runs it over real files), `uf2_patch` (the flash-save patch for guests, its result run on a small Thumb interpreter; `tools/uf2_patch_check.py <files>` runs real guests' patched functions in Unicorn), `uf2_stub` (the start stub a patched guest gets; `tools/uf2_stub_check.py <files>` runs it in Unicorn), `guest_slot`, `guest_image` (what is written: patched and stubbed if it saves) and `guest_write` (a guest install over a fake flash, with power cuts), `guest_token` (the watchdog scratch messages of a guest start), `uf2_question` (fits the dialog whatever the names), `fs_path`, `app_manifest`, `config`/`appconfig` over an in-memory SD fake, `wav`, `qoa`, `audio_ring`, `zip_name`, `text_wrap`, `chargrid` (and its renderer), `color256` (through the chargrid and the terminal parser), `noise`, `charshader` (compiler, VM, maths), `lua_numfmt` vs glibc, Mongoose's built-in TCP with a scripted peer (`test_mg_tcp_resend`, and TLS in `test_mg_tls_resend`), fonts, the keyboard decode, `pad_source`, `hid_pad` (Bluetooth pads' HID reports), the patched alarm pool's cancellation pass (`test_pico_time_pass`, cut from the SDK's `time.c` under `PICO_SDK_PATH`, else from a 2.2.0 fixture), and `lua_hook_arm` against the real Lua core, which `make test-unit` fetches with `download-lua`), `python3 -m pytest tests/unit`, `make test-lua`.
- **Fuzz**: `make fuzz` runs the libFuzzer targets in `tests/fuzz/` (clang; `FUZZ_TARGETS=`, `FUZZ_SECONDS=`). CI runs them nightly (`.github/workflows/fuzz.yml`) and the unit job on every push (`unit.yml`). There is no linter.

## Architecture

### Boot Sequence (`src/main.c`)
```
main()
  guest_boot_check()            // lifts a guest's flash protection; starts a guest if asked to
  set_sys_clock_khz(200000)     // 200 MHz overclock
  stdio_init_all()
  qmi_psram_init()              // QMI PSRAM to quad mode (before Core 1 runs from flash)
  lua_psram_alloc_clear_start() // zero the 6 MB heap by DMA through the uncached alias...
  display_init()                // PIO0 SPI, double-buffered SRAM (...under its panel-reset waits)
  lua_psram_alloc_clear_wait()  // the clear saturates the QMI: done before Core 1 runs from flash
  splash_start()                // Core 1 plays the boot animation (src/os/splash.c)
  USB serial wait               // ≤ 3 s for a host to open the port; stops at 1 s uptime if none configured the device
  Wire g_api struct (function pointers)
  pio_psram_init()              // Mainboard 8MB PIO PSRAM (non-fatal if absent)
  sound_init() → audio_init()
  lua_psram_alloc_init()        // umm_malloc heap on QMI PSRAM (headers only: already zeroed)
  sdcard_init()
  config_load()                 // /system/config.json
  card_files_sync()             // the store and /system/lib from the image; removes retired apps (src/os/CLAUDE.md)
  boot_crypto_init()            // on the OS stack: Core 0 CTR_DRBG seed + CA bundle parse
  wifi_init() → http_init() → tcp_init()
  bt_pad_init()                 // Bluetooth pads, only if the user turned them on
  launcher_prepare()            // the app scan, while the animation plays
  kbd_init()                    // waits for the STM32 (2.6 s after power-on); the SD retry screen calls it sooner
  splash_finish()               // wait for the animation's final frame; reset Core 1
  multicore_launch_core1()      // Core 1: wifi_poll, http, mp3, fileplayer
  system_menu_init()
  launcher_run()                // Never returns
```
Everything from `splash_start()` to `splash_finish()` runs while Core 1 plays the 2.8 s animation, so a boot step there costs nothing until Core 0's work outlasts it (~3.1 s to the launcher on a warm reboot with WiFi and Bluetooth on); none of it may flood the QMI (Dual-Core Model, below).

### Dual-Core Model
- **Core 0**: runs the launcher, Lua VM and native apps. Owns the display, keyboard and SD card.
- **Core 1**: runs the network stack (Mongoose/CYW43) and audio decode (MP3, fileplayer, MOD) on a 1 ms tick. Core 0 talks to it through an IPC ring (`wifi_req_push()`). **Core 0 must never call `mg_*` functions directly.** Core 1 only try-locks shared player/SD state and skips the tick when busy.
- **During boot** Core 1 first plays the boot splash (`src/os/splash.c`) and owns the display; Core 0 must not draw while `splash_running()` (`ui_draw_splash` hands it the status; error screens call `splash_stop()` first; `display_flush` counts and logs a flush from the wrong core), and must not flood the QMI (large PSRAM writes, flash writes) while the animation moves, as Core 1 renders from flash and starves. `splash_finish()` resets Core 1 before `core1_entry` launches.

### Central API (`src/os/os.h`)
`PicoCalcAPI g_api` is a function pointer table wired in `main.c`. Sub-tables, native name → Lua name:
- `display`, `input`, `fs`, `sys`, `wifi`, `audio`, `tcp`, `ui` → `picocalc.<same>`. Lua input also has `pollEvent()` (ordered `{type="down"|"up"|"char", key, char, mods, button, repeat}` events, nil when empty) and `isKeyDown(k)`; Lua TCP sockets are `picocalc.tcp.new(host, port, tls)` objects.
- `http` → `picocalc.network.http` (OO connections); `soundplayer` → `picocalc.sound`; `graphics` → `picocalc.graphics.image`; `video` → `picocalc.video`; `modplayer` → `picocalc.modplayer`; `zip` → `picocalc.zip`; `crypto` → `picocalc.crypto` (SHA-256/SHA-1/HMAC/AES-CTR/ECDH).
- `appconfig` → `picocalc.config` **and** `picocalc.appconfig` (same store, two names).
- `gfx3d` (API 11) → `picocalc.gfx3d`, one renderer (`src/os/gfx3d.c`): both have textured meshes, the sky image and rows, the mirror and sprite fog; Lua also has flat-shaded meshes, the light, sky bands, background scenery and the viewport, the native table whole-image sprites drawn in bulk (`imageAdd`, `drawSprites`, indexed when they have at most 256 colours).
- `gamepad` → `picocalc.gamepad`: `PAD_*` buttons aliased to keys (primary + alternate slot; the keys still report through `input`), resolved in the shared keyboard decode (`src/drivers/CLAUDE.md`), ORed with the pad sources (`src/drivers/pad_source.h`: the `pad` dev command, the simulator's game controller, a Bluetooth pad: `src/drivers/bt_pad.c`, Settings → Bluetooth), and `AXIS_*` sticks and triggers from those sources (`getAxis`, with the D-pad as the left stick's fallback); key names and the bindings files (`/system/gamepad.json`, per app `/data/<id>/gamepad.json`, loaded at every launch) in `src/os/gamepad_map.c` (`src/os/CLAUDE.md`).
- `picocalc.sysconfig` is Lua-only and needs the `"sysconfig"` requirement; there is no `g_api.config`.
- `g_api.version`: 1 = Phase 1, 2 = Phase 2, 3 = `fs->browse`, 4 = clip rect + mode-7 plane, 5 = zip read-in-place handles, 6 = fonts (setFont/getFont/getFontWidth/getFontHeight/textWidth/loadFont/unloadFont/drawTextTransparent), 7 = video time seek/position, progress OSD, `hasEnded`, 8 = TLS verification: `http->setInsecure`, `tcp->connectEx` (`PCTCP_TLS`/`PCTCP_TLS_INSECURE`), 9 = `gamepad` (the first table after `version`: native apps check `version >= 9` before reading it), 10 = `gamepad->getAxis` (`AXIS_*`; at the end of that table: check `version >= 10`), 11 = `gfx3d` (after `gamepad`: textured meshes, sprites, sky image, mirror; `src/os/gfx3d_api.c` over `gfx3d.c`) and, at the end of `sys`, `getFirmwareId`, `getClockKhz`, `resetIdleTimer`, 12 = `sys->openFile`/`openedFile`/`wasReturned` (after `resetIdleTimer`; `PCOPEN_*`; a native caller counts as root-filesystem in `file_open_request`).

> ⚠️ **Config naming**: in Lua, `picocalc.config` (alias `picocalc.appconfig`) is the **per-app** store (`/data/<APP_ID>/config.json`); `picocalc.sysconfig` is the **system-wide** store (`/system/config.json`).

### App Lifecycle (`src/os/launcher.c`)
1. Scans `/apps/` for dirs containing `main.lua`, `main.elf` or `main.uf2` (native wins, then Lua; a UF2 is third-party firmware run outside PicoDeck, also listed from `/pico2-apps/*.uf2`: `src/os/CLAUDE.md`, UF2 guests; dot-named dirs are skipped, the hidden roots `/apps/.test` and `/apps/.dev` among them), reads each `app.json`, shows a scrollable menu with a battery % header.
2. Installs the app's identity (`src/os/app_identity.c`: id, dirs, requirements). Every enforcement check reads it, never the `APP_*` Lua globals.
3. Runs the app through the `AppRunner` vtable (`src/os/app_runner.h`) on its own `PSPLIM`-guarded PSP stack (`app_stack_run()`; IRQs and the launcher stay on the MSP): **Lua** (`lua_runner.c`, 64 KB VM stack) or **native** (`native_loader.c`, ELF32 PIE relocated to PSRAM, validated by the pure `elf_plan.c`).
4. Tears down whatever the app left open: files, handles, players, connections, fonts, menu items, zip handles (full lists in `src/os/CLAUDE.md`).

### Lua Bridge (`src/os/lua_bridge*.c`)
- One file per `picocalc.*` module, coordinated by `lua_bridge.c`. Functions are `static int l_<module>_<fn>(lua_State *L)` wrappers in `luaL_Reg` tables passed to `register_subtable()`; integer constants (button codes, colour names) are pushed with `lua_pushinteger` / `lua_setfield`.
- Every userdata type registers with `lb_register_type()` (methods in a separate `__index` table, locked metatable), and each `__gc` leaves its object dead so a resurrected object is rejected. Check userdata with `lb_checkudata`/`lb_testudata` (`luaL_checkudata`/`luaL_testudata` minus the per-call registry lookup), never `lua_touserdata`.
- Lua 5.4.7 with a restricted stdlib: `base`, `table`, `string`, `math`, `coroutine`, `utf8`. Blocked: `io`, `os`, `package`, `debug`; `dofile`/`loadfile` removed. `load` is text-only (bytecode rejected), as are app `main.lua` and `sys.loadlib`. Apps load their own modules with the sandboxed global `require` (`lua_bridge_require.c`).
- Numbers: `lua_Integer` is 32-bit and `lua_Number` is `float` (integers exact only to 2^24). Bridge quantity arguments (coordinates, sizes, durations, volumes) round floats to nearest; identifiers (handles, enums, colours, masks, byte counts, ports) require exact integers. Compile-time config lives in `cmake/picodeck_lua.cmake`.

### Drivers: rules that apply everywhere
- **Framebuffer pixels are byte-swapped RGB565** (panel order): every primitive swaps on write, every reader swaps back, and native apps writing via `getBackBuffer()` write swapped pixels.
- Every display primitive clips to the clip rect **once**, before any pixel loop. The simulator has its own display implementation (`simulator/stubs/driver_stubs.c`): a primitive change lands in both.
- Every HTTPS / `tls://` connection verifies the server certificate and waits for SNTP to set the clock; `setInsecure(true)` (Lua) or `PCTCP_TLS_INSECURE` (native) opts one connection out, for self-signed servers: development servers, or ones whose certificate the app pins with `tcp:peerFingerprint()`.
- Volumes are 0-100 everywhere; larger values clamp.
- The default alarm pool: SDK 2.2.0 (which release builds pin) loses a slot whenever its two earliest alarms are both cancelled before its interrupt handler runs, and a full pool breaks `stdio_usb`, the keyboard bus, the CYW43 driver and every other user (issue #58). The build compiles a fixed copy of pico_time's `time.c` (`cmake/picodeck_pico_time.cmake`: the configure fails on an SDK before 2.3.1 it cannot patch; `tests/unit/test_pico_time_pass.c` runs the patched pass; the `alarmpool` dev command counts lost slots; drop it once the SDK is past 2.3.0). A driver that needs a timeout per step still arms its own hardware alarm rather than cancelling and re-adding pool alarms (`kbd_i2c.c`). TIMER0's alarms: 0 the keyboard engine, 2 Core 1's tick (no pool: a RAM handler in `main.c`), 3 the default pool, so only alarm 1 is left (`hardware_alarm_claim_unused(true)` panics once it is taken); TIMER1's four alarms are unused.

### System Menu (`src/os/system_menu.c`)
- Triggered by the system menu key (Shift+F5, reported as F10); detected via `kbd_consume_menu_press()` in the Lua count hook.
- Overlays the current framebuffer (darkened with `display_darken()`) and gives the app both framebuffers back when it closes; app item callbacks run after that (`src/os/CLAUDE.md`).
- Whatever key or pad button is down when it opens or closes stays hidden from `input` and `gamepad` until released (`kbd_hide_held`, `src/drivers/CLAUDE.md`).
- Apps and OS register items with `system_menu_add_item()` / `picocalc.sys.addMenuItem()`.
- Option rows (`system_menu_add_option()` / `picocalc.sys.addMenuOption()`) share the 4 slots; Left/Right/Enter step the value and the callback of each changed row runs after the menu closes (`src/os/CLAUDE.md`).

### Memory Map
- **SRAM heap**: ~5.5 KB (5616 B: `__end__`=0x2007ea10 to `__HeapLimit`=0x20080000, of which the SDK reserves 2 KB; the 400 KB double framebuffer is BSS), so effectively none: scratch buffers go through `umm_malloc`. The textured gfx3d took 1,840 B of it (develop b3881b9, built: 9124 B, `__end__`=0x2007dc5c): the four textured spans in RAM and their state 1,504 B, three `sys` entries 12 B, Core 1's music gate 304 B (`src/drivers/CLAUDE.md`), `gfx3d_end`'s fog tables' state and the lent stack's peak and size 16 B, the Lua bridge's texture count 4 B.
- **QMI PSRAM (8 MB)**: Lua heap via `umm_malloc` at 0x11200000 (cached alias), 6 MB minus the 128 KB Core 1 pool; ELF app data/BSS. Below it, BTstack's static state is linked at 0x11100000 (`src/drivers/btstack/bt_psram.ld`, NOLOAD, zeroed at Bluetooth's first start); the rest of the low 2 MB is unused (the boot self-test touches 0x3E0-0x4E0). Every umm allocation costs at least one 200-byte block (small Lua objects share slabs; see `src/os/CLAUDE.md`).
- **PIO PSRAM (8 MB)**: the OS owns everything below `0x48000` (MP3 PCM ring); apps get `0x48000`+, range-checked for Lua and native. Accessed via `pio_psram_read`/`pio_psram_write` and `g_api.psram`.
- **Main stack (MSP)**: 4 KB in SCRATCH (`__StackBottom`=0x20081000, `__StackTop`=0x20082000), `MSPLIM`-guarded. Boot, the launcher (menus, USB MSC) and every IRQ run here; dev commands and screenshot save move to a short-lived 32 KB PSRAM stack. Measured peak ~2.2-2.5 KB; the `stack` dev command prints it and the running app's stack peak. Drawing the splash still frame (USB mode, the update screen) takes ~1.2 KB of it (~1.35 KB on the deepest path, `launcher_run` included).
- **Lua VM stack**: 64 KB `umm_malloc` per launch, on the PSP, in a 72 KB block so that its top sits at a fixed XIP cache set (`lua_runner.c`). PSRAM because no SRAM region that size exists; costs ~10-50% on C-call-heavy Lua code (pure Lua loops unchanged).
- **Native app stack**: 16 KB SRAM `malloc` if available (in practice never), else 64 KB `umm_malloc`; on the PSP.

## Coding Conventions

- Functions: `snake_case`
- Types: `_t` suffix (e.g., `picocalc_display_t`)
- Static module vars: `s_` prefix (e.g., `s_framebuffers`)
- Globals: `g_` prefix (e.g., `g_api`)
- Macros: `UPPER_CASE`
- `umm_malloc` pairs with `umm_free`, `malloc` with `free`; the two heaps never mix. PSRAM allocations go through `umm_malloc` (Lua heap) or the PIO PSRAM APIs (audio buffers).
- Pins are defined only in `src/hardware.h`.
- BTN_* constants live in `os.h` (not keyboard.h)

## Extending the OS

### Adding a new hardware driver
1. Create `src/drivers/<name>.h` and `.c`
2. Add pin defines to `hardware.h`
3. Add a `picocalc_<name>_t` struct to `os.h`
4. Wire function pointers in `main.c`
5. Add sources and link libraries in `CMakeLists.txt`

### Changing the native API (`PicoCalcAPI`)
The struct exists three times: `src/os/os.h`, `sdk/native/os.h` and the simulator's trampoline tables (`simulator/unicorn_trampolines.c`). Never insert a field before `version` (it would move); add new fields after it, in the same order in both headers and the trampolines, bump `g_api.version` in `src/main.c`, the trampolines' version write and `PICODECK_API_VERSION` in `sdk/native/os.h` together, then run `python3 tools/check_native_abi.py --cc arm-none-eabi-gcc` (CI's `native-sdk` job) and extend and rebuild the E2E probe (`tests/e2e/native/api_probe.c`, `make -C tests/e2e/native`); `tests/e2e/test_native.py` checks the running layout.

### Exposing a new Lua API
1. Create `src/os/lua_bridge_<module>.c`
2. Write `static int l_<module>_<fn>(lua_State *L)` functions
3. Add to a `luaL_Reg` table
4. Call `register_subtable(L, "name", table)` in `lua_bridge_register()` (in `lua_bridge.c`)
5. Add the new `.c` file to `CMakeLists.txt`

## App Model

Apps are directories at `/apps/<name>/` on a FAT32 SD card containing:
- `app.json` — `{"id":"com.example.app", "name":"...", "description":"...", "version":"...", "author":"...", "requirements":[...]}`
- `main.lua` — Lua app (loop until `return` to exit to launcher)
- `main.elf` — native app (ELF32 PIE; native takes priority if both present)
- `main.uf2` — a third-party PicoCalc firmware, run outside PicoDeck (used only when there is neither of the above; `docs/UF2-Guests.md`)

The `id` becomes `/data/<id>`: 1-79 characters of `[A-Za-z0-9._-]`, folded to lower case; the launcher refuses an invalid one (rules in `src/os/CLAUDE.md`). Optional `"min_psram_kb": N` makes the launcher refuse to start the app (on-screen reason + error.log entry) unless the PSRAM heap has a single free block of at least N KB — the largest block is the test, not total free bytes.

Pre-set Lua globals: `APP_DIR` (e.g. `"/apps/hello"`), `APP_NAME`, `APP_ID`, `APP_REQUIREMENTS` (booleans, e.g. `APP_REQUIREMENTS.root_filesystem`). They are convenience copies: the sandbox and the per-app stores read the C-side identity, so an app that rewrites them gains nothing.

Native apps receive `PicoCalcAPI *api` as their entry point argument. Call `api->sys->poll()` each frame and check `api->sys->shouldExit()` to handle the system menu exit. Anything the app does not free (files, images, players, terminals, crypto contexts, `qmiAlloc` blocks, HTTP/TCP connections, loaded fonts, menu items, zip handles, gfx3d contexts and meshes) is freed when `picodeck_main` returns. Freeing a handle twice is ignored only until its address is reused by a newer handle of the same kind (then the second free releases the newer one), so free each handle once.

### App Requirements
`requirements` in `app.json`:
- `"filesystem"` (default): read `/apps/<dir>` and `/system/lib/`, read + write `/data/<app_id>`; relative paths and `..` are refused. The sandbox (`src/os/fs_path.c`) guards `picocalc.fs` and every loader that takes a path.
- `"root-filesystem"`: full SD card read/write.
- `"http"`: the launcher joins the saved WiFi at launch and keeps it up, through the boot time sync's auto-disconnect and a `system_clock_khz` change. Nothing enforces it: without it WiFi may just be off. Raw TCP needs it too.
- `"audio"`: declared only (`APP_REQUIREMENTS.audio`, shown in the store); sound works without it.
- `"clipboard"`: reserved.
- `"sysconfig"`: registers `picocalc.sysconfig` (`wifi_pass` is write-only).
- `"system-update"`: `sys.applyUpdate`, for the App Store only (System Update, `net.picodeck.updater`, is retired). Updates are flashed only when signed: dev builds embed the TEST key in `tests/keys/` (`make flash-ota` signs with it); release builds need the `UPDATE_SIGNING_KEY` secret. The full OTA policy is in `src/os/CLAUDE.md`.

### Crash records
- `/system/error.log`: app-level failures (Lua errors and panics, native loader errors, launch refusals), each with a `Heap:` line.
- `/system/crashlog.txt`: HardFault dumps and `UNCLEAN EXIT` entries, written at the next boot.
- `/system/running.txt`: dirty-exit marker; if it survives a boot, the named app never returned to the launcher.
- Boot-loop protection: after `BOOT_MAX_RETRIES` (3) failed boots the boot watchdog stays off and a fault at the limit halts with "Boot failed N times - halted"; power-cycling with the batteries out clears it (a USB replug keeps the scratch registers).

## Lua API Notes

- API reference: `docs/API-*.md` (published at https://picodeck.net/docs/).
- System libraries live in `/system/lib/`, written there by the firmware at boot (`src/os/card_files.c`: edits on the card are overwritten), and load via `picocalc.sys.loadlib(name)`: `download.lua` provides `download.toFile(url, dest, opts)` (blocking HTTP(S)-to-SD streaming download). `picocalc.crypto.sha256File(path)` returns a file's SHA-256 as lowercase hex.
- Names that differ from other APIs: HTTP connections have no `conn:query`; the TCP socket's error getter is `tcp:error()` (native keeps `g_api.tcp->getError`); `picocalc.video` players have no `destroy()` (the collector frees them). There is no `graphics.cache` table; sprite `setImageDrawMode`, `setIgnoresDrawOffset`, stencils, sprite clip rects, `addDirtyRect` and `markDirty` are accepted but not applied.

## Simulator

`make simulator` builds `build_sim/picodeck_simulator` (SDL2 + Unicorn Engine for native ELF apps). What it does not model, in brief (full list in `simulator/CLAUDE.md`):
- `picocalc.crypto` is absent; `picocalc.video` is stubbed; the SNTP clock gate and the TRNG are firmware-only, and TLS verification is libcurl's.
- The display is a separate simulator implementation (`stubs/driver_stubs.c`): keep it in step with the firmware, and confirm colour and timing on hardware. Audio runs the firmware mixer; `sim_audio.c` is only its output.
- Networking is libcurl and always online, so a missing `"http"` requirement does not show, unless you build `make simulator-net` (the firmware stack on Mongoose, no TLS).
- `umm_*` is a counting allocator: largest-block and fragmentation figures need `--real-umm`.

## Not Yet Implemented

- `picocalc.display.drawBitmap` / raw bitmap blitting (use `picocalc.graphics.image` instead for image loading)
- Native-app HTTP callbacks (`http_fire_c_pending` is a no-op; native apps must poll `http->isComplete()`)
