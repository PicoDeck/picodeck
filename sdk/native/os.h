#pragma once

#ifndef __cplusplus
#include <stdatomic.h>
#endif
#include <stdint.h>
#include <stdbool.h>

#include "terminal.h"

#ifdef __cplusplus
extern "C" {
#endif

// =============================================================================
// PicoDeck native API
//
// This is the interface between the OS and native apps. The OS owns all
// hardware; apps borrow it through here: a pointer to PicoCalcAPI is passed to
// picodeck_main() by the native loader.
//
// Lua apps reach the same OS through the `picocalc` global module, which is not
// the same surface: docs/Native-Loading.md lists what only Lua has.
// =============================================================================

// The API version this header describes. A program built against it can still
// run on older firmware, so test api->version at run time before using anything
// newer than that firmware has (see the version comment in PicoCalcAPI below).
#define PICODECK_API_VERSION 14

// --- sys->openFile (API version 12) -----------------------------------------
// flags for openFile, and its error returns (0 is accepted). Same values as
// the firmware's file_open_status_t.
#define PCOPEN_ASK 1u                  // always show "Open with..."
#define PCOPEN_ERR_BAD_PATH -1
#define PCOPEN_ERR_DENIED -2
#define PCOPEN_ERR_NOT_FOUND -3
#define PCOPEN_ERR_NOT_A_FILE -4
#define PCOPEN_ERR_NO_APP -5           // no app opens that type
#define PCOPEN_ERR_CANCELLED -6        // the user pressed Esc in "Open with..."
#define PCOPEN_ERR_APP_FOLDER -7
#define PCOPEN_ERR_ID_CLASH -8
#define PCOPEN_ERR_NO_MEMORY -9
#define PCOPEN_ERR_SCRIPT_NEEDS_ROOT -10

// --- Colours ----------------------------------------------------------------
// Colour arguments are RGB565 in host byte order. PC_RGB565 takes 8-bit
// components (the OS's own RGB565 macro). Only pixels written straight through
// display->getBackBuffer() are byte-swapped.
#define PC_RGB565(r, g, b) \
    ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | (((b) & 0xFF) >> 3)))

#define PC_COLOR_BLACK   PC_RGB565(0, 0, 0)
#define PC_COLOR_WHITE   PC_RGB565(255, 255, 255)
#define PC_COLOR_RED     PC_RGB565(255, 0, 0)
#define PC_COLOR_GREEN   PC_RGB565(0, 255, 0)
#define PC_COLOR_BLUE    PC_RGB565(0, 0, 255)
#define PC_COLOR_YELLOW  PC_RGB565(255, 255, 0)
#define PC_COLOR_CYAN    PC_RGB565(0, 255, 255)
#define PC_COLOR_GRAY    PC_RGB565(128, 128, 128)
#define PC_COLOR_DKGRAY  PC_RGB565(64, 64, 64)

// --- Input ------------------------------------------------------------------

// Button bitmask values (keyboard + d-pad)
#define BTN_UP        (1 << 0)
#define BTN_DOWN      (1 << 1)
#define BTN_LEFT      (1 << 2)
#define BTN_RIGHT     (1 << 3)
#define BTN_ENTER     (1 << 4)    // Enter key
#define BTN_ESC       (1 << 5)    // Escape key
#define BTN_MENU      (1 << 6)    // The system menu key: Shift+F5, reported as F10
#define BTN_F1        (1 << 7)
#define BTN_F2        (1 << 8)
#define BTN_F3        (1 << 9)
#define BTN_F4        (1 << 10)
#define BTN_F5        (1 << 11)
#define BTN_F6        (1 << 12)
#define BTN_F7        (1 << 13)
#define BTN_F8        (1 << 14)
#define BTN_F9        (1 << 15)
#define BTN_BACKSPACE (1 << 16)   // Backspace key
#define BTN_TAB       (1 << 17)   // Tab key
#define BTN_DEL       (1 << 18)   // Delete key (its own key; Shift+Delete is End)
#define BTN_SHIFT     (1 << 19)   // Shift modifier
#define BTN_CTRL      (1 << 20)   // Ctrl modifier
#define BTN_ALT       (1 << 21)   // Alt modifier
#define BTN_FN        (1 << 22)   // Fn/Symbol modifier

// Gamepad button bitmask values (picocalc_gamepad_t, API version 9). Each is
// an alias for keys (primary and alternate slot), which still report as
// themselves through the BTN_* masks. Defaults: arrows, A=F4, B=F5, X=Delete,
// Y=Backspace, L=F2, R=F3, Start=F1, Select=Tab.
#define PAD_UP        (1 << 0)
#define PAD_DOWN      (1 << 1)
#define PAD_LEFT      (1 << 2)
#define PAD_RIGHT     (1 << 3)
#define PAD_A         (1 << 4)
#define PAD_B         (1 << 5)
#define PAD_X         (1 << 6)
#define PAD_Y         (1 << 7)
#define PAD_L         (1 << 8)
#define PAD_R         (1 << 9)
#define PAD_START     (1 << 10)
#define PAD_SELECT    (1 << 11)

// Gamepad axes for picocalc_gamepad_t.getAxis (API version 10). Sticks read
// -1.0 to 1.0, right and down positive; triggers 0.0 to 1.0.
#define AXIS_LX       0
#define AXIS_LY       1
#define AXIS_RX       2
#define AXIS_RY       3
#define AXIS_LT       4
#define AXIS_RT       5

// Built-in font ids for display->setFont (API version 6)
#define PC_FONT_6X8               0
#define PC_FONT_8X12              1
#define PC_FONT_SCIENTIFICA       2
#define PC_FONT_SCIENTIFICA_BOLD  3

// A key down when the system menu opens or closes (the one that closed it
// first of all) reads as not held, with no edges and no chars, until it is
// released, here and in the gamepad below; pressed again it reads normally.
typedef struct {
    // Returns current bitmask of held buttons (BTN_* flags)
    uint32_t (*getButtons)(void);
    // Returns bitmask of buttons pressed THIS frame (edge detect, not held)
    uint32_t (*getButtonsPressed)(void);
    // Returns bitmask of buttons released THIS frame
    uint32_t (*getButtonsReleased)(void);
    // Returns the last ASCII character typed (0 if none this frame)
    // Includes full keyboard; use this for text input. It stays until the
    // next poll, so call it once per frame: a loop until 0 never ends.
    char (*getChar)(void);
} picocalc_input_t;

// --- Gamepad (API version 9) -------------------------------------------------
// A logical gamepad read like the input masks (after sys->poll()). Players
// rebind it; the keys stay readable through picocalc_input_t. Only present
// when api->version >= 9: the pointer sits after `version` in PicoCalcAPI.
// Pad sources (a Bluetooth pad, the simulator's controller) drive it too.

typedef struct {
    uint32_t (*getButtons)(void);          // PAD_* held
    uint32_t (*getButtonsPressed)(void);   // PAD_* pressed this frame
    uint32_t (*getButtonsReleased)(void);  // PAD_* released this frame
    // Name of the key bound to one PAD_* button ("F4", "Del", "W"), for
    // on-screen hints. slot 0 = primary, 1 = alternate. NULL if unbound.
    const char *(*getLabel)(uint32_t pad_button, int slot);
    // --- API version 10 (check api->version before calling it) ---
    // One AXIS_* now, 0.0 for anything else, read like the masks (after
    // sys->poll()). The dead zone is applied. With no stick in use AXIS_LX and
    // AXIS_LY read the D-pad (-1, 0 or +1: the keyboard's aliases or a pad's
    // hat), so a game can read only these and still work on the keyboard.
    float (*getAxis)(int axis);
} picocalc_gamepad_t;

// --- Display ----------------------------------------------------------------

typedef struct {
    void (*clear)(uint16_t color_rgb565);
    void (*setPixel)(int x, int y, uint16_t color);
    void (*fillRect)(int x, int y, int w, int h, uint16_t color);
    void (*drawRect)(int x, int y, int w, int h, uint16_t color);
    void (*drawLine)(int x0, int y0, int x1, int y1, uint16_t color);
    void (*drawCircle)(int cx, int cy, int r, uint16_t color);
    void (*fillCircle)(int cx, int cy, int r, uint16_t color);
    // Draw a null-terminated string. Returns pixel width of drawn text.
    int  (*drawText)(int x, int y, const char *text, uint16_t fg, uint16_t bg);
    // Flush the internal framebuffer to the LCD (call once per frame).
    // All three presents (flush, flushRows, flushRegion) first draw the OS
    // overlays into the rows they send: a system toast and, when the Show
    // FPS setting is on, the OS FPS counter (see perf below).
    void (*flush)(void);
    // Returns display width/height
    int  (*getWidth)(void);
    int  (*getHeight)(void);
    // Set the backlight, 0 (off) to 255. The level holds until the app exits
    // or the user changes the Brightness setting. The system menu shows at the
    // user's level, and idle dimming still applies.
    void (*setBrightness)(uint8_t brightness);
    // Draw an integer-scaled image (nearest-neighbor, no transparency).
    // Input data in host byte order (RGB565). Ideal for emulator blits.
    void (*drawImageNN)(int x, int y, const uint16_t *data,
                        int src_w, int src_h, int scale);
    // Flush only rows y0..y1 (inclusive, full width) from the back buffer.
    // Does NOT swap buffers. Useful for partial screen updates. An OS overlay
    // outside the rows is put on the panel directly, not into the buffer.
    void (*flushRows)(int y0, int y1);
    // Flush rows y0..y1 (inclusive) with buffer swap. Like flush() but only
    // transfers the specified row range. Useful for emulators with letterboxing.
    void (*flushRegion)(int y0, int y1);
    // Get writable pointer to the current back buffer (320x320 RGB565,
    // big-endian / byte-swapped). For direct framebuffer writes, which mix with
    // the draw calls above. flush() swaps the buffers: fetch the pointer again
    // after it, and expect the new back buffer to hold the frame before last, not
    // the frame just presented. flushRegion() swaps too but copies the rows it
    // sent across, so only the other rows are old there.
    uint16_t* (*getBackBuffer)(void);
    // Framebuffer post-processing effects (shaders)
    void (*effectInvert)(void);
    void (*effectDarken)(uint8_t factor);      // 0=black, 255=no change
    void (*effectBrighten)(uint8_t factor);    // 0=no change, 255=white
    void (*effectTint)(uint8_t r, uint8_t g, uint8_t b, uint8_t strength);
    void (*effectGrayscale)(void);
    void (*effectBlend)(const uint16_t *src, int w, int h, uint8_t alpha);
    void (*effectPalette)(const uint16_t *lut, int lut_size);
    void (*effectDither)(uint8_t levels);      // quantization levels
    void (*effectScanline)(uint8_t intensity); // 0=none, 255=black lines
    void (*effectPosterize)(uint8_t levels);   // 2-32 levels per channel
    // Raycasting primitives
    void (*fillVLine)(int x, int y0, int y1, uint16_t color);
    void (*drawTexturedColumn)(int x, int y0, int y1,
                               const uint16_t *tex, int tex_w, int tex_h,
                               int tex_x, int tex_y0, int tex_y1);
    void (*fillVLineGradient)(int x, int y0, int y1,
                              uint16_t color_top, uint16_t color_bottom);
    // --- API version 4 additions ---
    // Clip rect: all pixel-writing primitives respect it except clear(),
    // flush*(), and the whole-buffer effects. Default is full screen.
    void (*setClipRect)(int x, int y, int w, int h);
    void (*getClipRect)(int *x, int *y, int *w, int *h);
    void (*clearClipRect)(void);
    // Extra primitives (previously Lua-only)
    void (*fillHLine)(int y, int x0, int x1, uint16_t color);
    void (*fillTriangle)(int x0, int y0, int x1, int y1,
                         int x2, int y2, uint16_t color);
    // Hardware vertical scroll (ST7365P VSCRDEF/VSCRSADD). The controller has
    // 480 lines of frame memory and the panel shows 320, so top_fixed +
    // scroll_height + bottom_fixed must equal 480. The standard setting is
    // (0, 320, 160): screen row L then shows frame-memory row (offset + L) % 320.
    // The OS resets the offset to 0 whenever it takes the screen (the system
    // menu runs inside sys->poll()), and this API has no getter for it: send the
    // offset every frame, and repaint the ring if poll() took unusually long.
    void (*setScrollArea)(int top_fixed, int scroll_height, int bottom_fixed);
    void (*setScrollOffset)(int offset);
    // Mode 7 perspective ground-plane render. Power-of-two texture dims wrap
    // seamlessly; other sizes clamp. Respects the clip rect.
    void (*drawPlane)(const uint16_t *tex, int tex_w, int tex_h,
                      float cam_x, float cam_y, float cam_z,
                      float angle, int horizon_y, float scale);
    // --- API version 6 additions: fonts ---------------------------------
    // Font ids: PC_FONT_6X8 .. PC_FONT_SCIENTIFICA_BOLD are built in;
    // loadFont returns ids >= 4. Every loaded font is freed when the app
    // exits. setFont ignores ids that are not live.
    void (*setFont)(int font_id);
    int  (*getFont)(void);
    int  (*getFontWidth)(void);            // max advance of the active font
    int  (*getFontHeight)(void);
    int  (*textWidth)(const char *text);   // real width, proportional-aware
    // slot id, or -1 on failure (bad file, or all 8 slots in use; the reason
    // is logged). Lua's display.loadFont returns nil, errstr instead.
    int  (*loadFont)(const char *path);
    void (*unloadFont)(int font_id);
    // Draw text leaving background pixels untouched.
    int  (*drawTextTransparent)(int x, int y, const char *text, uint16_t fg);
} picocalc_display_t;

// --- Filesystem (SD card) ---------------------------------------------------

typedef void* pcfile_t;   // opaque file handle

typedef struct {
    // Open a file. NULL on failure. mode: "r", "w", "a", "rb", "wb" etc.
    // Only the letters r, w and a count: "r+" is read-only, and "w+" and "a+"
    // are write-only. Read and write together needs a mode with both letters,
    // "rw", which creates the file if it is missing and does not truncate it.
    pcfile_t (*open)(const char *path, const char *mode);
    // Bytes read (0 at end of file), -1 on error.
    int      (*read)(pcfile_t f, void *buf, int len);
    // Bytes written, -1 on error.
    int      (*write)(pcfile_t f, const void *buf, int len);
    void     (*close)(pcfile_t f);
    bool     (*exists)(const char *path);
    // File size in bytes, -1 on error.
    int      (*size)(const char *path);
    // Size of an open file in bytes, -1 on error.
    int      (*fsize)(pcfile_t f);
    bool     (*seek)(pcfile_t f, uint32_t offset);
    uint32_t (*tell)(pcfile_t f);
    // List directory. Calls callback for each entry. Returns entry count, -1 on
    // error.
    int      (*listDir)(const char *path,
                        void (*callback)(const char *name, bool is_dir,
                                         uint32_t size, void *user),
                        void *user);
    // Create a directory. Returns true on success or if already exists.
    bool     (*mkdir)(const char *path);
    // Delete a file or empty directory. Returns true on success.
    bool     (*deleteFile)(const char *path);
    // Rename/move a file. Returns true on success.
    bool     (*renameFile)(const char *src, const char *dst);
    // Check if path is a directory. Returns true if it exists and is a directory.
    bool     (*isDir)(const char *path);
    // Modal file-browser overlay (system-menu styling). Blocks until the
    // user picks a file or cancels. start_path: directory shown first.
    // root_path: topmost directory reachable via Esc (NULL = start_path);
    // Esc at root cancels, and the system menu key cancels from any
    // directory. On success returns true with the full file
    // path in out_path. Requires api->version >= 3.
    bool     (*browse)(const char *start_path, const char *root_path,
                       char *out_path, int out_len);
} picocalc_fs_t;

// --- System -----------------------------------------------------------------

typedef struct {
    // Milliseconds since boot
    uint32_t (*getTimeMs)(void);
    // Microseconds since boot (64-bit, for high-precision timing)
    uint64_t (*getTimeUs)(void);
    // Trigger a system reboot
    void     (*reboot)(void);
    // Battery level 0-100 (from STM32 via I2C). -1 only before the first
    // reading (a few seconds after boot); on USB power it keeps the last
    // level.
    int      (*getBatteryPercent)(void);
    // True if connected to USB power (reads GP24, the Pico 2's VBUS sense).
    // Not reliable on Pico W-family boards, including the PicoCalc's
    // Pimoroni Pico Plus 2 W: GP24 belongs to the wireless chip there, so
    // this currently reads false even on USB power. A fix (reading VBUS
    // through the CYW43) is pending.
    bool     (*isUSBPowered)(void);
    // Add an item to the system menu overlay (max 4 items per app; a 5th is
    // silently ignored)
    // callback is called when the item is selected in the menu, after the
    // menu has closed and, when memory for the copy was available, given the
    // app its screen (both framebuffers) back; what it draws shows at the
    // app's next flush
    void     (*addMenuItem)(const char *label, void (*callback)(void *user), void *user);
    // Clear all app-registered menu items (called automatically on app exit)
    void     (*clearMenuItems)(void);
    // Log a message to USB serial, printf-style, with a newline added and no
    // prefix on the device (the simulator's log adds "[APP] " and has a smaller
    // formatter: no width or precision, no %f, 7 arguments at most).
    void     (*log)(const char *fmt, ...);
    // Single OS tick for native apps: polls the keyboard, feeds the watchdog,
    // reclaims released HTTP/TCP slots and serves dev commands.  Also checks
    // for the system menu key (Shift+F5, reported as F10) and shows the system menu overlay automatically.
    // It fires no HTTP callbacks (native apps poll http->isComplete()).
    // Call in your main loop. flush() does not count: an app that goes about
    // 60 s without poll() is taken for hung and the watchdog resets the device,
    // so call it during long loads too.
    void     (*poll)(void);
    // Returns true (once) after the user selects "Exit App" from the system
    // menu.  Native apps should check this each frame and return from
    // picodeck_main() when it fires.
    bool     (*shouldExit)(void);
    // Register a callback to be called on Core 1 on its 1 ms tick (less often
    // under WiFi load: size work by what is due, never as a fixed slice per
    // call), alongside audio updates.  Used by native apps (e.g. DOOM) to
    // offload audio mixing from Core 0.  It shares Core 1 with WiFi and audio:
    // return quickly, do not block and do not draw (Core 0 owns the display,
    // keyboard and SD card).  Cleared when the app exits.  Pass NULL to
    // deregister.
    void     (*setAudioCallback)(void (*cb)(void));
    // --- API version 11 ---
    const char *(*getFirmwareId)(void);  // source revision, e.g. "b3881b9" or "b3881b9-dirty"
    uint32_t    (*getClockKhz)(void);    // the system clock now
    void        (*resetIdleTimer)(void); // as picocalc.sys.resetIdleTimer
    // --- API version 12 (check api->version >= 12 first) ---
    // Hand a file to the app that opens it, as picocalc.sys.open: the caller
    // check, "Open with..." and the stored choice are the launcher's. `flags`:
    // PCOPEN_ASK or 0. Returns 0 when accepted: the app must now return from
    // picodeck_main (its next shouldExit() returns true); anything else
    // is a PCOPEN_ERR_* and nothing has changed. A native app counts as having
    // root-filesystem (it has the whole card), so it may also open an app
    // folder or run a .lua script.
    int         (*openFile)(const char *path, uint32_t flags);
    // The file this app was started with (an absolute path), or NULL when it
    // was started without one. Valid until picodeck_main returns; copy it to
    // keep it.
    const char *(*openedFile)(void);
    // True when the app was started again for the app it opened a file in
    // (its own earlier openFile came back), not fresh.
    bool        (*wasReturned)(void);
} picocalc_sys_t;

// --- Audio ------------------------------------------------------------------

typedef struct {
    // Play a square wave tone at freq Hz for duration_ms milliseconds.
    // duration_ms = 0 plays indefinitely until stopTone() is called.
    void (*playTone)(uint32_t freq_hz, uint32_t duration_ms);
    void (*stopTone)(void);
    // Master volume 0-100; it resets to 100 when the app exits
    void (*setVolume)(uint8_t volume);
    // PCM sample streaming. Samples are stereo interleaved int16_t (L,R,L,R).
    // count = number of stereo frames (each frame = 2 int16_t values).
    void (*startStream)(uint32_t sample_rate);
    void (*stopStream)(void);
    void (*pushSamples)(const int16_t *samples, int count);
} picocalc_audio_t;

// --- WiFi -------------------------------------------------------------------
// CYW43 uses hardware SPI1; LCD uses PIO0 — independent buses, no arbitration
// needed. All WiFi calls are cross-core IPC (Core 0 → Core 1).

typedef enum {
    WIFI_STATUS_DISCONNECTED = 0,
    WIFI_STATUS_CONNECTING,
    WIFI_STATUS_CONNECTED,      // IP assigned, internet NOT verified
    WIFI_STATUS_FAILED,
    WIFI_STATUS_ONLINE,         // Internet connectivity confirmed
} wifi_status_t;

typedef struct {
    // Connect to a WiFi network. Non-blocking: check status with getStatus().
    void (*connect)(const char *ssid, const char *password);
    void (*disconnect)(void);
    wifi_status_t (*getStatus)(void);
    // Returns current IP as a string, or NULL if not connected
    const char *  (*getIP)(void);
    // Returns SSID of current connection, or NULL
    const char *  (*getSSID)(void);
    // True if WiFi hardware is present (the Pico Plus 2 W has it)
    bool          (*isAvailable)(void);
} picocalc_wifi_t;

// --- TCP Sockets ------------------------------------------------------------

typedef void* pctcp_t;   // opaque TCP connection handle

typedef enum {
    TCP_CB_CONNECT  = (1 << 0),
    TCP_CB_READ     = (1 << 1),
    TCP_CB_WRITE    = (1 << 2),  // reserved: never set
    TCP_CB_CLOSED   = (1 << 3),
    TCP_CB_FAILED   = (1 << 4),
} tcp_event_t;

// connectEx() flags (API version 8).
#define PCTCP_TLS          (1u << 0)  // TLS; the server certificate is verified
                                      // against the OS root bundle + host name
#define PCTCP_TLS_INSECURE (1u << 1)  // with PCTCP_TLS: skip verification
                                      // (self-signed dev servers only)

typedef struct {
    // Open a TCP connection to host:port. Non-blocking. NULL when all 4 sockets
    // are in use.
    pctcp_t (*connect)(const char *host, uint16_t port, bool use_ssl);
    // Queue data for the connection. Returns len, or <0 if nothing was queued:
    // usually a full queue (more than 16 KB waiting to go out), so try again
    // while the socket is connected. Data written before close is still sent.
    int     (*write)(pctcp_t c, const void *buf, int len);
    // Read data from the connection. Returns bytes read or 0 if none available.
    int     (*read)(pctcp_t c, void *buf, int len);
    // Close the connection and release it; the handle is invalid afterwards
    // (the slot returns to the pool once Core 1 has let go of it).
    void    (*close)(pctcp_t c);
    // Returns number of bytes available for reading.
    int     (*available)(pctcp_t c);
    // Returns the last error string, or NULL.
    const char * (*getError)(pctcp_t c);
    // Returns bitmask of pending events (TCP_CB_*) and clears them, so each
    // event is reported once.
    uint32_t (*getEvents)(pctcp_t c);
    // --- API version 8 ---
    // connect() with PCTCP_* flags. A TLS socket reports TCP_CB_CONNECT only
    // once the handshake (and certificate check) has succeeded; a TLS
    // connect before SNTP has set the clock fails with "clock not set".
    pctcp_t (*connectEx)(const char *host, uint16_t port, uint32_t flags);
} picocalc_tcp_t;

// --- UI Widgets -------------------------------------------------------------

typedef struct {
    // Modal text input with title bar. Returns true on Enter, false on Esc
    // (or the system menu key, which cancels it).
    bool (*textInput)(const char *title, const char *prompt,
                      const char *initial, char *out, int out_len);
    // Simpler text input (no title bar). Returns true on Enter, false on Esc
    // (or the system menu key, which cancels it).
    bool (*textInputSimple)(const char *prompt, const char *default_val,
                            char *out_buf, int out_len);
    // Yes/no confirmation dialog. Returns true on Enter/Y, false on Esc/N.
    // The system menu key is ignored: the dialog stays up.
    bool (*confirm)(const char *message);
} picocalc_ui_t;

// --- PSRAM ------------------------------------------------------------------

typedef struct {
    // True if the mainboard's PIO PSRAM is present and working.
    bool (*pioAvailable)(void);
    // True if its bulk driver is available.
    bool (*pioBulkAvailable)(void);
    // PIO PSRAM transfers. addr is an offset into the 8 MB chip, and only 0x48000
    // and up belongs to apps: a call overlapping the OS's region below it does
    // nothing and logs "[NATIVE] psram->... refused". pioRead and pioWrite use
    // the original driver (27-byte chunks), the bulk pair the bulk driver (8 KB
    // chunks, much faster for large blocks).
    void (*pioRead)(uint32_t addr, uint8_t *dst, uint32_t len);
    void (*pioWrite)(uint32_t addr, const uint8_t *src, uint32_t len);
    void (*pioBulkRead)(uint32_t addr, uint8_t *dst, uint32_t len);
    void (*pioBulkWrite)(uint32_t addr, const uint8_t *src, uint32_t len);
    // Allocate from the QMI PSRAM heap, shared with the app's image and stack:
    // NULL when there is no free block that large (or for size 0). The memory is
    // not zeroed. Each block costs at least 200 bytes, so pool small objects.
    // Blocks still held when the app exits are freed for it.
    void *(*qmiAlloc)(uint32_t size);
    // Free a qmiAlloc block. NULL and pointers it did not return are ignored.
    void (*qmiFree)(void *ptr);
} picocalc_psram_t;

// --- Performance -----------------------------------------------------------

typedef struct {
    void (*beginFrame)(void);
    // One frame of the app's own loop: sleeps until the setTargetFPS deadline,
    // if one is set. While an app calls it, the OS FPS counter (Show FPS) shows
    // endFrame calls per second, not presents.
    void (*endFrame)(void);
    int  (*getFPS)(void);
    // Milliseconds from beginFrame to the last endFrame.
    uint32_t (*getFrameTime)(void);
    // "FPS: n" (getFPS) at (x, y) in the colour code; draws nothing while
    // the Show FPS setting is on: the OS counter replaces the app's own.
    void (*drawFPS)(int x, int y);
    void (*setTargetFPS)(uint32_t fps);
} picocalc_perf_t;

// --- HTTP Client ------------------------------------------------------------
// Mongoose-based HTTP/1.1+HTTPS client. Non-blocking, cross-core safe.
// Connections are acquired from a pool of HTTP_MAX_CONNECTIONS (8).
// All calls are Core 0 → Core 1 IPC — do NOT call mg_* functions directly.

typedef void* pchttp_t;  // opaque HTTP connection handle

typedef struct {
    // Allocate a connection. server = hostname/IP, port = 0 → 80/443 default.
    // use_ssl = true for HTTPS. Returns NULL if pool exhausted.
    pchttp_t (*newConn)(const char *server, uint16_t port, bool use_ssl);
    // Initiate GET request. extra_hdrs may be NULL. Non-blocking. A request the
    // OS cannot start (no WiFi hardware, out of memory) completes at once:
    // isComplete() turns true and getError() says why.
    void  (*get)(pchttp_t c, const char *path, const char *extra_hdrs);
    // Initiate POST request. body/body_len may be 0/NULL. Non-blocking. Fails as
    // get() does.
    void  (*post)(pchttp_t c, const char *path, const char *extra_hdrs,
                  const char *body, uint32_t body_len);
    // Read up to len bytes of response body. Returns bytes read (0 if none).
    int      (*read)(pchttp_t c, uint8_t *buf, uint32_t len);
    // Returns bytes available in the receive buffer.
    uint32_t (*available)(pchttp_t c);
    // Close the connection and return it to the pool.
    void  (*close)(pchttp_t c);
    // HTTP response status code (e.g. 200, 404). 0 if not yet received.
    int   (*getStatus)(pchttp_t c);
    // Last error string, or NULL if no error.
    const char* (*getError)(pchttp_t c);
    // Progress: sets *received and *total (-1 if unknown). Returns total.
    // (Lua conn:getProgress() returns received, total instead.)
    int   (*getProgress)(pchttp_t c, int *received, int *total);
    // Configuration — call before get()/post().
    void  (*setKeepAlive)(pchttp_t c, bool keep_alive);
    void  (*setByteRange)(pchttp_t c, int from, int to);
    void  (*setConnectTimeout)(pchttp_t c, int seconds);
    void  (*setReadTimeout)(pchttp_t c, int seconds);
    bool  (*setReadBufferSize)(pchttp_t c, int bytes);
    // Returns true when the request has completed (success or failure).
    // Use getStatus()/getError() to determine outcome.
    bool  (*isComplete)(pchttp_t c);
    // --- API version 8 ---
    // HTTPS verifies the server certificate (OS root bundle + host name) and
    // refuses to connect until SNTP has set the clock ("clock not set").
    // setInsecure(c, true) before get()/post() skips both — for self-signed
    // development servers only.
    void  (*setInsecure)(pchttp_t c, bool insecure);
} picocalc_http_t;

// --- Sound Player -----------------------------------------------------------
// High-level audio: sample playback, streaming file playback, MP3 decoding.
// Objects allocated via umm_malloc (QMI PSRAM). Free when done.

typedef void* pcsound_sample_t; // opaque sound sample handle
typedef void* pcsound_player_t; // opaque sample player handle
typedef void* pcfileplayer_t;   // opaque file player handle
typedef void* pcmp3player_t;    // opaque MP3 player handle

typedef struct {
    // --- Sample (WAV-like in-memory playback) ---
    // Load a sample from a file. Returns NULL on failure.
    pcsound_sample_t (*sampleLoad)(const char *path);
    // Free a loaded sample.
    void  (*sampleFree)(pcsound_sample_t s);   // stops + detaches any player using it

    // --- Sample player ---
    // Create a new player instance. Returns NULL on OOM.
    pcsound_player_t (*playerNew)(void);
    void  (*playerSetSample)(pcsound_player_t p, pcsound_sample_t s);
    void     (*playerPlay)(pcsound_player_t p, uint8_t repeat_count);  // 0 = loop until stopped, n = play n times (as filePlayerPlay; mp3PlayerPlay: 0 loops, else once)
    void     (*playerStop)(pcsound_player_t p);
    bool     (*playerIsPlaying)(pcsound_player_t p);
    uint8_t  (*playerGetVolume)(pcsound_player_t p);
    void     (*playerSetVolume)(pcsound_player_t p, uint8_t vol);   // 0–100
    // true: repeat until stopped, also through later playerPlay calls whatever
    // their count. false: playerPlay counts again, and a sound now repeating for
    // ever ends at the end of this pass.
    void     (*playerSetLoop)(pcsound_player_t p, bool loop);
    void     (*playerFree)(pcsound_player_t p);   // never frees the player's sample

    // --- File player (streaming from SD card) ---
    pcfileplayer_t (*filePlayerNew)(void);
    // Reports no failure: after filePlayerPlay, filePlayerIsPlaying is false if
    // the file did not load.
    void     (*filePlayerLoad)(pcfileplayer_t fp, const char *path);
    void     (*filePlayerPlay)(pcfileplayer_t fp, uint8_t repeat_count);  // 0 = loop until stopped, n = play n times (as playerPlay); setLoopRange loops regardless
    void     (*filePlayerStop)(pcfileplayer_t fp);
    void     (*filePlayerPause)(pcfileplayer_t fp);
    void     (*filePlayerResume)(pcfileplayer_t fp);
    bool     (*filePlayerIsPlaying)(pcfileplayer_t fp);
    void     (*filePlayerSetVolume)(pcfileplayer_t fp, uint8_t vol);  // 0-100 (clamped), both L/R channels
    uint8_t  (*filePlayerGetVolume)(pcfileplayer_t fp);
    uint32_t (*filePlayerGetOffset)(pcfileplayer_t fp);       // seconds
    void     (*filePlayerSetOffset)(pcfileplayer_t fp, uint32_t pos);  // seconds
    bool     (*filePlayerDidUnderrun)(pcfileplayer_t fp);  // this player's stream starved since the last call or play(); cleared by the call
    void     (*filePlayerFree)(pcfileplayer_t fp);

    // --- MP3 player (Core 1 decoding, PIO PSRAM ring buffer) ---
    pcmp3player_t (*mp3PlayerNew)(void);
    // Reports no failure: after mp3PlayerPlay, mp3PlayerIsPlaying is false if the
    // file did not load.
    void     (*mp3PlayerLoad)(pcmp3player_t mp, const char *path);
    void     (*mp3PlayerPlay)(pcmp3player_t mp, uint8_t repeat_count);  // 0 = loop until stopped, any other count plays once (the count is not honoured); as Lua play()
    void     (*mp3PlayerStop)(pcmp3player_t mp);
    void     (*mp3PlayerPause)(pcmp3player_t mp);
    void     (*mp3PlayerResume)(pcmp3player_t mp);
    bool     (*mp3PlayerIsPlaying)(pcmp3player_t mp);
    void     (*mp3PlayerSetVolume)(pcmp3player_t mp, uint8_t vol);  // 0-100 (clamped)
    uint8_t  (*mp3PlayerGetVolume)(pcmp3player_t mp);
    void     (*mp3PlayerSetLoop)(pcmp3player_t mp, bool loop);
    void     (*mp3PlayerFree)(pcmp3player_t mp);
} picocalc_soundplayer_t;

// --- App Config -------------------------------------------------------------
// Per-app key/value config persisted at /data/<APP_ID>/config.json.
// Nothing loads it for a native app: the store is unbound at every app start
// and exit, so call load() with your own id first. At most 32 keys, keys up to
// 31 bytes, values up to 255. Over a limit set() stores nothing (it returns
// nothing either: read the key back with get() if it matters) and the serial
// log says why. The store takes ~9 KB of PSRAM once it holds a key.

typedef struct {
    // Bind and load the running app's own config. Only the running app's id
    // is accepted (case-insensitive); another app's id returns false and
    // leaves the binding unchanged. Not called for you by the launcher.
    // Also false on an app's first run, when there is no file yet: the store is
    // bound all the same, so set() and save() work. Do not treat it as fatal.
    bool        (*load)(const char *app_id);
    // Save in-memory config to /data/<APP_ID>/config.json.
    bool        (*save)(void);
    // Get value for key. Returns fallback (may be NULL) if key not found. The
    // pointer stays good until the key is deleted or the store cleared.
    const char* (*get)(const char *key, const char *fallback);
    // Set value for key; an empty value deletes it. See the limits above.
    void        (*set)(const char *key, const char *value);
    // Clear all in-memory entries (does not delete the file).
    void        (*clear)(void);
    // Delete the config file and clear memory.
    bool        (*reset)(void);
    // Returns the currently loaded app_id, or NULL.
    const char* (*getAppId)(void);
} picocalc_appconfig_t;

// --- Crypto -----------------------------------------------------------------
// mbedTLS wrappers. All digest/HMAC functions are synchronous.
// AES and ECDH use opaque context handles; free them when done.

typedef void* pccrypto_aes_t;   // opaque AES-CTR context
typedef void* pccrypto_ecdh_t;  // opaque ECDH context

typedef struct {
    // --- Hash / MAC ---
    void (*sha256)(const uint8_t *data, uint32_t len, uint8_t out[32]);
    void (*sha1)(const uint8_t *data, uint32_t len, uint8_t out[20]);
    void (*hmacSha256)(const uint8_t *key, uint32_t klen,
                       const uint8_t *data, uint32_t dlen, uint8_t out[32]);
    void (*hmacSha1)(const uint8_t *key, uint32_t klen,
                     const uint8_t *data, uint32_t dlen, uint8_t out[20]);
    // Fill buf with cryptographically random bytes.  False (buf zeroed) when
    // there is no seeded, working DRBG: never use the bytes then.  (Returned
    // since 2026-09; the slot and calling convention are unchanged, so older
    // apps that ignore the result still link and run.)
    bool (*randomBytes)(uint8_t *buf, uint32_t len);
    // SSH session-key derivation (RFC 4253 §7.2). letter = 'A'–'F'.
    // K = shared secret mpint, H = exchange hash, session_id = initial H.
    void (*deriveKey)(char letter,
                      const uint8_t *K, uint32_t k_len,
                      const uint8_t *H, uint32_t h_len,
                      const uint8_t *session_id, uint32_t sid_len,
                      uint8_t *out, uint32_t out_len);
    // --- AES-CTR ---
    // Create AES-CTR context. klen = 16/24/32. nonce = 16 bytes. NULL for any
    // other key size or out of memory.
    pccrypto_aes_t (*aesNew)(const uint8_t *key, uint32_t klen,
                              const uint8_t *nonce);
    // Encrypt/decrypt in place (or in→out). Returns 0 on success.
    int  (*aesUpdate)(pccrypto_aes_t ctx,
                      const uint8_t *in, uint8_t *out, uint32_t len);
    void (*aesFree)(pccrypto_aes_t ctx);
    // --- ECDH ---
    // Create an X25519 or P-256 keypair.
    pccrypto_ecdh_t (*ecdhX25519)(void);
    pccrypto_ecdh_t (*ecdhP256)(void);
    // Write public key bytes into out. *out_len is out's size on entry and the
    // key's length on return, which is 32 bytes for X25519 and 65 for P-256 (a
    // key longer than out is cut short; 0 means it failed).
    void (*ecdhGetPublicKey)(pccrypto_ecdh_t ctx, uint8_t *out, uint32_t *out_len);
    // Compute shared secret from remote public key. *out_len as above (the secret
    // is 32 bytes). Returns 0 on success, -1 for a bad context or remote key
    // over 127 bytes, or an mbedTLS error code (negative).
    int  (*ecdhComputeShared)(pccrypto_ecdh_t ctx,
                              const uint8_t *remote, uint32_t rlen,
                              uint8_t *out, uint32_t *out_len);
    void (*ecdhFree)(pccrypto_ecdh_t ctx);
    // --- Signature verification ---
    // pubkey is an SSH wire-format blob, hash a 32-byte SHA-256. rsaVerify takes
    // the raw signature bytes, exactly as long as the modulus; ecdsaP256Verify
    // an SSH-format signature (mpint r + mpint s).
    bool (*rsaVerify)(const uint8_t *pubkey, uint32_t pklen,
                      const uint8_t *sig, uint32_t slen,
                      const uint8_t *hash, uint32_t hlen);
    bool (*ecdsaP256Verify)(const uint8_t *pubkey, uint32_t pklen,
                             const uint8_t *sig, uint32_t slen,
                             const uint8_t *hash, uint32_t hlen);
} picocalc_crypto_t;

// --- Graphics / Image -------------------------------------------------------
// Image loading and drawing. Images stored in PSRAM via umm_malloc.

typedef void* pcimage_t;  // opaque image handle

typedef struct {
    // Load image from path (BMP/JPEG/PNG/GIF). Returns NULL on failure.
    pcimage_t (*load)(const char *path);
    // Allocate blank zeroed image. Returns NULL on OOM.
    pcimage_t (*newBlank)(int width, int height);
    // Free image (pixels + struct). Safe to call with NULL.
    void      (*free)(pcimage_t img);
    // Image dimensions.
    int       (*width)(pcimage_t img);
    int       (*height)(pcimage_t img);
    // Raw pixel data pointer (PSRAM): w*h row-major RGB565 in host byte
    // order, the same values colour arguments take. Not byte-swapped like
    // display->getBackBuffer(): drawing the image does the swap.
    uint16_t* (*pixels)(pcimage_t img);
    // Per-image transparent color for color-key blending (0 = disabled).
    void      (*setTransparentColor)(pcimage_t img, uint16_t color);
    // Draw operations.
    void      (*draw)(pcimage_t img, int x, int y);
    void      (*drawRegion)(pcimage_t img, int sx, int sy, int sw, int sh, int dx, int dy);
    // dst_w/dst_h are a destination SIZE; Lua's img:drawScaled takes a scale
    // multiplier instead.
    void      (*drawScaled)(pcimage_t img, int x, int y, int dst_w, int dst_h);
} picocalc_graphics_t;

// --- Video ------------------------------------------------------------------
// MJPEG video playback. video_player_t* is used as the opaque handle.

typedef void* pcvideo_t;  // opaque video player handle

typedef struct {
    pcvideo_t (*newPlayer)(void);              // NULL on failure
    void      (*free)(pcvideo_t vp);
    bool      (*load)(pcvideo_t vp, const char *path);  // false on failure
    void      (*play)(pcvideo_t vp);
    void      (*pause)(pcvideo_t vp);
    void      (*resume)(pcvideo_t vp);
    void      (*stop)(pcvideo_t vp);
    // Call often from the main loop: it decodes the frame that is due by the
    // wall clock, dropping frames when behind, and returns true if it drew one.
    bool      (*update)(pcvideo_t vp);
    void      (*seek)(pcvideo_t vp, uint32_t frame);
    float     (*getFPS)(pcvideo_t vp);
    void      (*getSize)(pcvideo_t vp, uint32_t *w, uint32_t *h);
    bool      (*isPlaying)(pcvideo_t vp);
    bool      (*isPaused)(pcvideo_t vp);
    void      (*setLoop)(pcvideo_t vp, bool loop);
    // true: update() presents each frame itself. false: the app flushes.
    void      (*setAutoFlush)(pcvideo_t vp, bool af);
    bool      (*hasAudio)(pcvideo_t vp);
    void      (*setVolume)(pcvideo_t vp, uint8_t vol);   // 0-100
    uint8_t   (*getVolume)(pcvideo_t vp);
    void      (*setMuted)(pcvideo_t vp, bool muted);
    bool      (*getMuted)(pcvideo_t vp);
    uint32_t  (*getDroppedFrames)(pcvideo_t vp);         // since resetStats
    void      (*resetStats)(pcvideo_t vp);

    // --- API version 7 additions -------------------------------------------
    // Time-based position/seek (ms).  Seeks clamp to the file and never wrap;
    // a seek while paused presents the target frame; a seek after the end
    // restarts playback.  With loop off the player holds the last frame and
    // hasEnded() turns true (isPlaying() false); play() or resume() replays.
    uint32_t  (*getFrameCount)(pcvideo_t vp);
    uint32_t  (*getDurationMs)(pcvideo_t vp);
    uint32_t  (*getPositionMs)(pcvideo_t vp);
    void      (*seekMs)(pcvideo_t vp, uint32_t ms);
    void      (*seekRelativeMs)(pcvideo_t vp, int32_t delta_ms);
    bool      (*hasEnded)(pcvideo_t vp);
    // Built-in progress OSD (bar + elapsed/total) drawn over the bottom of
    // the video.  On by default; shown on play/pause/seek, hides after the
    // timeout (default 3000 ms) while playing, stays while paused/ended.
    void      (*setOSD)(pcvideo_t vp, bool enabled);
    void      (*showOSD)(pcvideo_t vp);
    void      (*setOSDTimeout)(pcvideo_t vp, uint32_t ms);
} picocalc_video_t;

// --- MOD Music Player -------------------------------------------------------
// Tracker music playback via pocketmod. Single static instance.

typedef void* pcmodplayer_t;  // opaque MOD player handle

typedef struct {
    pcmodplayer_t (*create)(void);
    void     (*destroy)(pcmodplayer_t mp);
    bool     (*load)(pcmodplayer_t mp, const char *path);
    void     (*play)(pcmodplayer_t mp, bool loop);
    void     (*stop)(pcmodplayer_t mp);
    void     (*pause)(pcmodplayer_t mp);
    void     (*resume)(pcmodplayer_t mp);
    bool     (*isPlaying)(pcmodplayer_t mp);
    void     (*setVolume)(pcmodplayer_t mp, uint8_t vol);  // 0-100
    uint8_t  (*getVolume)(pcmodplayer_t mp);
    void     (*setLoop)(pcmodplayer_t mp, bool loop);
} picocalc_modplayer_t;

// --- ZIP Archive Extraction ------------------------------------------------

// Opaque read-in-place archive handle (API version 5).
typedef void *pczip_t;

typedef struct {
    char     name[256];   // entry name, NUL-terminated
    uint32_t size;        // uncompressed bytes
    uint32_t comp_size;   // compressed bytes
    bool     is_dir;
} pczip_stat_t;

// zip->read: the entry does not fit in buf_cap (see picocalc_zip_t::read).
#define PCZIP_ERR_TOO_SMALL (-2)

typedef struct {
    bool (*extract)(const char *zip_path, const char *dest_dir);
    // Returns number of entries in archive (files and directories), -1 on error.
    int  (*list)(const char *zip_path);
    // --- API version 5 additions: read-in-place archive handles ------------
    // Open an archive for random access without extracting it. At most 4
    // archives may be open at once; handles are force-closed when the app
    // exits. Returns NULL on error.
    pczip_t (*open)(const char *zip_path);
    void    (*close)(pczip_t z);
    int     (*numEntries)(pczip_t z);                 // files + dirs, -1 on error
    int     (*locate)(pczip_t z, const char *name);   // entry index, -1 if absent
    bool    (*statIndex)(pczip_t z, int idx, pczip_stat_t *out);
    // Decompress entry idx into a caller-supplied buffer. Returns the bytes
    // written, or a negative code: PCZIP_ERR_TOO_SMALL (-2) when the entry
    // is larger than buf_cap (nothing is written; allocate pczip_stat_t.size
    // bytes, from statIndex, and retry), -1 for any other error. Test the
    // result with `< 0`, never `== -1`. Older firmware returns -1 for both.
    int     (*read)(pczip_t z, int idx, void *buf, uint32_t buf_cap);
    // Stream entry idx to dest_path on the SD card (constant memory).
    bool    (*extractEntry)(pczip_t z, int idx, const char *dest_path);
} picocalc_zip_t;

// --- 3D (API version 11) ------------------------------------------------------
// The renderer behind picocalc.gfx3d, with textures: low-poly meshes and billboard
// sprites, no depth buffer. Read api->gfx3d only when api->version >= 11: the pointer
// sits after `version` in PicoCalcAPI, so older firmware does not have the field.
// Call it from your main loop, never from the audio callback (that is Core 1).
//
// A scene is begin, then drawMesh and drawSprites, then end. Each draw call transforms,
// culls, fogs and near-clips at once and files its triangles by depth; end paints them
// far to near over what is in the back buffer, inside the clip rect, and display->flush
// shows it as usual. Raw pixels written through getBackBuffer before begin or after end
// stay. Colours are host-order RGB565, not the back buffer's byte-swapped order.
//
// Space is right-handed with y up. The camera looks along -z with x to its right;
// depth is -z in its view. Angles are radians, and a rotation is Ry(yaw) * Rx(pitch) *
// Rz(roll): positive yaw turns left, pitch looks up, roll banks left. A 3x3 matrix is
// row-major. A triangle faces where its vertices run counter-clockwise.
//
// A textured pixel is the texel times the interpolated vertex colour: a channel at its
// maximum in both (31, or 63 for green) means x1.5, saturating, so a vertex colour of
// 0xAD55 leaves the texel about as it is. Bake your lighting into the vertex colours.
//
// create(capacity): a context for `capacity` triangles + sprites per scene, 1..32767,
//   with 0 meaning 4096, the size of the screen, a 60 degree fovY, near 0.5, far 1000,
//   the camera at the origin. NULL when out of range or out of memory. A context takes
//   about 6 KB + 28 B per record of PSRAM, and its first textured draw 6.7 KB + 24 B
//   per record more. Textures and images belong to their context, and destroy frees them.
//   An app normally has one. A second works, but the two share one block of fast SRAM
//   for a scene's records (whichever began a scene last has it, until an MP3 session
//   takes it for the rest of the run), so alternating copies up to 24 KB at each begin.
// setProjection(fov_y, znear, zfar): false, changing nothing, unless fov_y is in
//   0.01..3 and 0 < znear < zfar.
// setCamera, lookAt: where the view is. lookAt is false, changing nothing, when target
//   is at eye or the view is parallel to up.
// project: where a world point lands, screen x and y and its depth; false, writing
//   nothing, when it is nearer than the near plane. No output pointer may be NULL.
// setFog: vertex colours mix towards `color` from depth fnear to ffar. Off unless on
//   and ffar > fnear. Set it before drawing: each draw call works its fog out then.
// texAdd(lg_w, lg_h, nmips, pixels): a 2^lg_w x 2^lg_h texture (lg 0..10), then
//   nmips - 1 levels each half the last (nmips 1..min(lg_w, lg_h) + 1), tightly
//   packed and copied. Its slot counting from 0, or -1 (bad arguments, 64 textures
//   already, out of memory).
// texScroll(slot, du, dv): added to the uv of every triangle using the texture when it
//   is rasterised, in texture repeats. An offset, not a step: it replaces the last one,
//   so to move water pass a total that grows with the frame number.
// imageAdd(w, h, key, pixels): a w x h (1..1024) sprite image with colour key `key`
//   (0: none), copied. Its slot counting from 0, or -1 (bad arguments, 256 images (64 before API version 14), out
//   of memory). An image of at most 256 colours grows, inside the end() that first draws
//   it, to about w*h*3 + 2*colours + 8 B (from w*h*2), with old + new + 512 B held for a
//   moment and the old block's hole left; that frame pays the indexing. Without the memory
//   it stays as it was, for good. Count it in min_psram_kb.
// setSkyImage(tex_slot, horizon_row): a texture as the background instead of a clear,
//   copied a texel per pixel with no colour multiplied, until it is cleared (tex_slot
//   < 0). horizon_row (0..height) is its first row below the horizon. It scrolls with
//   yaw and pitch, and ignores roll. False, changing nothing, for another slot or row.
// setSkyRows(y0, y1): the rows the sky or the clear may touch, inclusive; y1 < y0 is
//   none. Triangles and sprites still use the clip rect.
// setSpriteFog: sprites take the scene's fog too, a level per sprite. Off by default.
// setMirror(on, plane_y): world y becomes 2 * plane_y - y for what is drawn while on.
//   A reflecting frame is two scenes. Clip rect and sky rows set to the water's rows,
//   mirror on, draw what stands above it, end; then full clip, sky rows above the water,
//   mirror off, draw everything with the water flagged PC3D_TM_BLEND, end.
// meshNew(desc): a textured mesh, copying the whole description: nverts 1..4096, ntris
//   1..8192, xyz 3 * nverts, uv 2 * nverts in texture repeats, color nverts (one per
//   vertex), idx 3 * ntris, tex ntris (each triangle's texture slot), flags ntris of
//   PC3D_TM_* or NULL for none. 22 B a vertex and 8 a triangle of PSRAM. NULL on a bad
//   description (an index out of range, a coordinate that is not finite) or out of memory.
//   A mesh belongs to no context, and its slots are read in the context that draws it:
//   a slot it does not have draws nothing and counts as culled.
// meshFree: a mesh MUST outlive the scene it is drawn in: until end has returned, the
//   scene reads the mesh's uv. Freeing it sooner and calling end reads freed memory.
// begin(clear, color): starts a scene, dropping the last one, and clears the stats.
//   Without a sky or clear, end paints over what is there.
// drawMesh(m, rot, pos, scale, bias): world = rot * (scale * p) + pos, rot NULL being
//   the identity. scale should be > 0: a negative one inverts the mesh through pos and
//   leaves its triangles facing inward, so single-sided ones cull where its outside faces
//   the camera (a closed mesh shows the inside of its far half), and 0 draws nothing.
//   bias is added to the depth it sorts by, in world units: positive is behind. Past the
//   scene's capacity triangles count in stats.overflow.
// drawSprites(s, n, bias): sprites facing the camera, each a whole image from imageAdd
//   centred on (x, y, z), `size` its world height. Returns how many were filed. A slot
//   that is no image or a size that is not positive is skipped uncounted; a position
//   off the view, not finite included, counts as culled.
// end: the fill, then the scene.
// drawMeshAt(m, rot, pos, scale, depth) (API version 13): drawMesh with the whole call
//   painted at one depth, `depth` in world units in front of the eye, whatever its
//   triangles' own: they sort far to near among themselves and take that depth's place in
//   the painter's order, after what is already there. Drawing a level a cell or a room a
//   call, far to near, each at its distance, paints it in the order given, where sorting
//   each triangle by its centre can put a large far floor over a small near step. Sprites
//   and drawMesh calls still sort by their own depths around it.
// endAsync and wait (API version 15): end in two halves, for work of the app's own to run
//   while the second core draws. endAsync starts the scene's second part there and returns;
//   wait draws the first part here and returns once both are done. Between them, call
//   nothing of gfx3d's (any call, on any context, first waits, so a mistake costs time,
//   never pixels) and draw nothing over the clip rect's rows: they are being written. The
//   back buffer and clip rect are the ones at endAsync. Where the scene is not split (a
//   small clip, the second core busy or paused, the firmware's scratch SRAM taken by a
//   video), endAsync draws it all and wait returns at once. The split leans toward the
//   second core by as much as the app makes the first one late.
// getStats: what the scene came to, from begin up to now. tris_in triangles submitted,
//   culled dropped (frustum, back face, off screen, sprites too), clipped cut by the
//   near plane, drawn rasterised, sprites rasterised, overflow past the capacity, pixels
//   written by textured triangles plus the area each sprite covers.
//
// Every entry but destroy and meshFree needs the live handles it asks for: a NULL or
// freed one is not caught. Whatever you still hold when picodeck_main returns is freed,
// in any order, a scene left open included. Destroying a context leaves your meshes
// alive, and destroying a mesh's only context is safe.
typedef void *pc3d_t;
typedef void *pc3dmesh_t;
#define PC3D_TM_BLEND 1u
#define PC3D_TM_DOUBLE_SIDED 2u
#define PC3D_TM_NO_FOG 4u
typedef struct { int nverts, ntris; const float *xyz; const float *uv;
                 const uint16_t *color; const uint16_t *idx;
                 const uint8_t *tex; const uint8_t *flags; } pc3d_mesh_desc_t;
typedef struct { float x, y, z, size; uint32_t slot; } pc3d_sprite_t;
typedef struct { uint32_t tris_in, culled, clipped, drawn, sprites, overflow, pixels; } pc3d_stats_t;

typedef struct {
    pc3d_t (*create)(int capacity);              // 0: the default, 4096
    void   (*destroy)(pc3d_t g);
    bool   (*setProjection)(pc3d_t g, float fov_y, float znear, float zfar);
    void   (*setCamera)(pc3d_t g, const float pos[3], float yaw, float pitch, float roll);
    bool   (*lookAt)(pc3d_t g, const float eye[3], const float target[3], const float up[3]);
    bool   (*project)(pc3d_t g, const float p[3], float *sx, float *sy, float *depth);
    void   (*setFog)(pc3d_t g, bool on, float fnear, float ffar, uint16_t color);
    int    (*texAdd)(pc3d_t g, int lg_w, int lg_h, int nmips, const uint16_t *pixels);
    void   (*texScroll)(pc3d_t g, int slot, float du, float dv);
    int    (*imageAdd)(pc3d_t g, int w, int h, uint16_t key, const uint16_t *pixels);
    bool   (*setSkyImage)(pc3d_t g, int tex_slot, int horizon_row);
    void   (*setSkyRows)(pc3d_t g, int y0, int y1);
    void   (*setSpriteFog)(pc3d_t g, bool on);
    void   (*setMirror)(pc3d_t g, bool on, float plane_y);
    pc3dmesh_t (*meshNew)(const pc3d_mesh_desc_t *d);
    void   (*meshFree)(pc3dmesh_t m);
    void   (*begin)(pc3d_t g, bool clear, uint16_t color);
    void   (*drawMesh)(pc3d_t g, pc3dmesh_t m, const float rot[9], const float pos[3],
                       float scale, float bias);
    int    (*drawSprites)(pc3d_t g, const pc3d_sprite_t *s, int n, float bias);
    void   (*end)(pc3d_t g);                     // draws into the back buffer, honours the clip rect
    void   (*getStats)(pc3d_t g, pc3d_stats_t *out);
    // --- API version 13 (check api->version >= 13 first) ---
    void   (*drawMeshAt)(pc3d_t g, pc3dmesh_t m, const float rot[9], const float pos[3],
                         float scale, float depth);
    // --- API version 15 ---
    void   (*endAsync)(pc3d_t g);                // end, the second core drawing while the app works
    void   (*wait)(pc3d_t g);                    // ... until this: then the first core's part
} picocalc_gfx3d_t;

// --- The complete OS API struct ---------------------------------------------
// This is what the native loader passes to picodeck_main().

typedef struct PicoCalcAPI {
    const picocalc_input_t   *input;
    const picocalc_display_t *display;
    const picocalc_fs_t      *fs;
    const picocalc_sys_t     *sys;
    const picocalc_audio_t   *audio;
    const picocalc_wifi_t    *wifi;
    const picocalc_tcp_t     *tcp;
    const picocalc_ui_t      *ui;
    const picocalc_psram_t   *psram;
    const picocalc_perf_t    *perf;
    const picocalc_terminal_t *terminal;
    // --- Phase 1 additions (appended for ABI compatibility) ---
    const picocalc_http_t        *http;        // HTTP/HTTPS client
    const picocalc_soundplayer_t *soundplayer; // sample/file/MP3 player
    const picocalc_appconfig_t   *appconfig;   // per-app config store
    const picocalc_crypto_t      *crypto;      // crypto primitives
    // --- Phase 2 additions ---
    const picocalc_graphics_t    *graphics;    // image loading/drawing
    const picocalc_video_t       *video;       // MJPEG video playback
    const picocalc_modplayer_t   *modplayer;   // MOD tracker music
    const picocalc_zip_t         *zip;         // ZIP extraction
    uint32_t                      version;     // 1=Phase1, 2=Phase2, 3=fs->browse,
                                             // 4=clip rect + mode-7 plane + display parity
                                             // 5=zip read-in-place handles
                                             // 6=fonts: display->setFont/getFont/...
                                             // 7=video time seek/position, OSD, hasEnded
                                             // 8=TLS verification: http->setInsecure,
                                             //   tcp->connectEx
                                             // 9=gamepad
                                             // 10=gamepad->getAxis (AXIS_*)
                                             // 11=gfx3d, sys->getFirmwareId/getClockKhz/resetIdleTimer
                                             // 12=sys->openFile/openedFile/wasReturned
                                             // 13=gfx3d->drawMeshAt
                                             // 14=gfx3d: 256 images (imageAdd)
                                             // 15=gfx3d->endAsync/wait
    // --- API version 9: fields after `version` (check it first) ---
    const picocalc_gamepad_t     *gamepad;     // logical gamepad (PAD_*)
    // --- API version 11 ---
    const picocalc_gfx3d_t       *gfx3d;       // textured 3D renderer
} PicoCalcAPI;

#ifdef __cplusplus
}  // extern "C"
#endif
