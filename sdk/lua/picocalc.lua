---@meta
-- PicoDeck Lua API stubs for LuaLS (lua-language-server).
-- This file is never executed — it exists solely to provide IDE autocomplete,
-- hover documentation, and type checking for PicoDeck app development.
--
-- Copy this file into your project and point `.luarc.json` at it:
--   "workspace.library": ["libs/picocalc.lua"]
-- sdk/README.md has the whole setup.
--
-- Hand-written from src/os/lua_bridge_*.c and docs/; nothing generates it.
-- tools/check_lua_stub.py (run by `pytest tests/unit`) checks it against that C,
-- both ways: every name the bridge registers has an entry here and every entry
-- here has a name behind it, with the same parameter count, optional parameters
-- and return count. It cannot check types or wording.
-- Note: the stdlib is base, table, string, math, coroutine and utf8. io, os,
-- package and debug are nil on the device, and dofile and loadfile too; require
-- is PicoDeck's own (docs: Standard Lua Libraries).

-- =============================================================================
-- App globals (injected by launcher before app starts)
-- =============================================================================

---Absolute path to the app's directory on the SD card, e.g. `"/apps/hello"`.
---@type string
APP_DIR = ""

---Human-readable display name from `app.json`.
---@type string
APP_NAME = ""

---Reverse-domain app identifier from `app.json`, e.g. `"com.example.hello"`.
---@type string
APP_ID = ""

---Requirements granted to this app (booleans): `root_filesystem`, `http`,
---`audio`. A convenience copy: the OS enforces the C-side identity, so
---rewriting it grants nothing. `"sysconfig"` and `"system-update"` have no
---field here; test `picocalc.sysconfig ~= nil` / `picocalc.sys.applyUpdate ~= nil`
---(each is registered only for an app that declares the requirement).
---@type { root_filesystem: boolean, http: boolean, audio: boolean }
APP_REQUIREMENTS = {}

---The canonical absolute path of the file the app was opened with
---(`picocalc.sys.open`, or the dev `launch-file`), or nil when it was launched
---plainly. The app may read the file and its folder, and write the file only
---when the app that opened it could write it (else it is read-only).
---@type string|nil
APP_FILE = nil

---True when the app was started again after an app it opened a file in ended
---(`picocalc.sys.open`): restore your place. False otherwise.
---@type boolean
APP_RETURNED = false

---Load a Lua module that ships with your app, once, and return its first result
---(`true` if it returns nothing). PicoDeck's own: sandboxed and text-only, with
---no `package` table. `"src.physics"` is searched as `APP_DIR .. "/src/physics.lua"`,
---then `/system/lib/src/physics.lua`; a module that is not found, or that requires
---itself through a cycle, raises.
---@param name string Dotted name: parts of 1-64 characters of `A-Za-z0-9_-`, at most 128 bytes
---@return any module
function require(name) end

-- =============================================================================
-- picocalc  (top-level namespace)
-- =============================================================================

---@class picocalc
picocalc = {}

-- =============================================================================
-- picocalc.display
-- =============================================================================

---@class picocalc.display
---@field BLACK   integer RGB565 black  (0x0000)
---@field WHITE   integer RGB565 white  (0xFFFF)
---@field RED     integer RGB565 red
---@field GREEN   integer RGB565 green
---@field BLUE    integer RGB565 blue
---@field YELLOW  integer RGB565 yellow
---@field CYAN    integer RGB565 cyan
---@field GRAY    integer RGB565 gray
---@field FONT_6X8            integer Built-in 6×8 bitmap font
---@field FONT_8X12           integer Built-in 8×12 bitmap font
---@field FONT_SCIENTIFICA    integer Scientifica: monospace 6×12, includes box-drawing glyphs 0x80-0x9F
---@field FONT_SCIENTIFICA_BOLD integer Scientifica Bold: monospace 6×12, includes box-drawing glyphs 0x80-0x9F
picocalc.display = {}

---Clear the display to a solid colour (default: BLACK).
---@param color? integer RGB565 fill colour
function picocalc.display.clear(color) end

---Set a single pixel.
---@param x integer
---@param y integer
---@param color integer RGB565 colour
function picocalc.display.setPixel(x, y, color) end

---Read a pixel of the frame being drawn (the back buffer), as the RGB565
---value it was drawn with (the panel byte swap is undone). After `flush()`
---the back buffer holds the frame before last. Raises off-screen.
---@param x integer 0-319
---@param y integer 0-319
---@return integer color RGB565 colour
function picocalc.display.getPixel(x, y) end

---A handle on the frame being drawn (the back buffer), for bulk pixel access.
---
---Lua cannot dereference a raw pointer, so this is the capability rather than
---the address the C `display->getBackBuffer()` returns: read and write the
---back buffer as host-order RGB565 with no intermediate image. For a single
---pixel use `display.setPixel()` / `display.getPixel()`, which this does not
---mirror.
---
---The handle refers to the back buffer by role, not by address, so it stays
---correct across `flush()` (which swaps the buffers under it). It is the same
---stateless object every call returns.
---@return PicoDeckFramebuffer
function picocalc.display.getBackBuffer() end

---Fill a solid rectangle.
---@param x integer
---@param y integer
---@param w integer
---@param h integer
---@param color integer RGB565 colour
function picocalc.display.fillRect(x, y, w, h, color) end

---Draw a rectangle outline.
---@param x integer
---@param y integer
---@param w integer
---@param h integer
---@param color integer RGB565 colour
function picocalc.display.drawRect(x, y, w, h, color) end

---Draw a line between two points.
---@param x0 integer
---@param y0 integer
---@param x1 integer
---@param y1 integer
---@param color integer RGB565 colour
function picocalc.display.drawLine(x0, y0, x1, y1, color) end

---Draw a circle outline.
---@param cx integer Centre x
---@param cy integer Centre y
---@param r integer Radius
---@param color integer RGB565 colour
function picocalc.display.drawCircle(cx, cy, r, color) end

---Fill a solid circle.
---@param cx integer Centre x
---@param cy integer Centre y
---@param r integer Radius
---@param color integer RGB565 colour
function picocalc.display.fillCircle(cx, cy, r, color) end

---Fill a vertical line (fast; useful for raycasting and column effects).
---@param x integer
---@param y0 integer Start y
---@param y1 integer End y
---@param color integer RGB565
function picocalc.display.fillVLine(x, y0, y1, color) end

---Fill a horizontal line (fast).
---@param y integer
---@param x0 integer Start x
---@param x1 integer End x
---@param color integer RGB565
function picocalc.display.fillHLine(y, x0, x1, color) end

---Fill a solid triangle.
---@param x0 integer
---@param y0 integer
---@param x1 integer
---@param y1 integer
---@param x2 integer
---@param y2 integer
---@param color integer RGB565
function picocalc.display.fillTriangle(x0, y0, x1, y1, x2, y2, color) end

---Draw a textured vertical column (raycasting wall slice) from an image.
---tex_x selects the texture column; tex_y0/tex_y1 select the source row range.
---@param x integer Destination column
---@param y0 integer Destination start y
---@param y1 integer Destination end y
---@param tex PicoDeckImage Texture image
---@param tex_x integer Texture column
---@param tex_y0 integer Texture start row
---@param tex_y1 integer Texture end row
function picocalc.display.drawTexturedColumn(x, y0, y1, tex, tex_x, tex_y0, tex_y1) end

---Fill a vertical line with a two-colour gradient (sky/floor shading).
---@param x integer
---@param y0 integer Start y
---@param y1 integer End y
---@param color_top integer RGB565 at y0
---@param color_bottom integer RGB565 at y1
function picocalc.display.fillVLineGradient(x, y0, y1, color_top, color_bottom) end

---Apply a full-framebuffer post-processing effect.
---Effects and arguments:
---  "invert"
---  "darken"   (factor? 0=black, 255=no change, default 128)
---  "brighten" (factor? 0=no change, 255=white, default 128)
---  "tint"     (r, g, b, strength? default 128)
---  "fade"     (r, g, b, factor? default 128) — tint toward target colour
---  "grayscale"
---  "blend"    (image: PicoDeckImage, alpha? 0-255, default 128)
---  "palette"  (lut: integer[] 1-256 RGB565 entries — a lookup, not nearest colour: each
---             pixel becomes entry (r3 << 5 | g3 << 2 | b2) + 1, and a shorter table
---             uses its last entry for every higher index)
---  "dither"   (levels? default 4)
---  "scanline" (intensity? 0=none, 255=black lines, default 128)
---  "posterize"(levels? 2-32 per channel, default 4)
---@param name string Effect name (see above)
---@param ... any Effect arguments
function picocalc.display.applyEffect(name, ...) end

---Restrict all drawing primitives to a rectangle (split-screen, panels,
---partial redraw). `clear()` and post-effects are NOT clipped.
---@param x integer
---@param y integer
---@param w integer
---@param h integer
function picocalc.display.setClipRect(x, y, w, h) end

---Return the current clip rectangle.
---@return integer x
---@return integer y
---@return integer w
---@return integer h
function picocalc.display.getClipRect() end

---Restore the clip rectangle to the full screen.
function picocalc.display.clearClipRect() end

---Render a Mode 7-style perspective ground plane from an image (SNES F-Zero /
---Mario Kart floor). The camera sits at (cam_x, cam_y) in texture space,
---`cam_z` units above the plane, facing `angle` radians (0 = toward +Y).
---Rows below `horizon_y` are filled. Power-of-two texture dimensions wrap
---seamlessly; other sizes clamp at edges. Respects the clip rect.
---@param tex PicoDeckImage Ground texture
---@param cam_x number Camera x in texture space
---@param cam_y number Camera y in texture space
---@param cam_z number Camera height above the plane
---@param angle? number Facing in radians (default 0)
---@param horizon_y? integer Horizon scanline (default 120)
---@param scale? number FOV/zoom tuning, larger = further view (default 1.0)
function picocalc.display.drawPlane(tex, cam_x, cam_y, cam_z, angle, horizon_y, scale) end

---Configure the hardware scroll area (ST7365P VSCRDEF). Frame memory is 480
---lines (visible panel = 0..319); the three values must sum to 480. The
---standard ring configuration is setScrollArea(0, 320, 160).
---@param top integer Fixed rows at the top of frame memory
---@param height integer Height of the scrolling region in lines
---@param bottom integer Fixed rows at the bottom of frame memory
function picocalc.display.setScrollArea(top, height, bottom) end

---Set the hardware vertical scroll offset within the scroll region. Instant
---register remap; waits out any in-flight flush DMA. 0 restores identity.
---@param offset integer Frame-memory row shown at the top of the scroll area
function picocalc.display.setScrollOffset(offset) end

---Last offset written with setScrollOffset plus a write counter. The OS
---resets the offset to 0 on screen takeovers (system menu, app switch);
---poll both values each frame to detect that and repaint.
---@return integer offset Last written scroll offset
---@return integer writeCount Total register writes since boot
function picocalc.display.getScrollOffset() end

---Draw a text string. Background defaults to BLACK if omitted; pass `false`
---for a transparent background (glyph pixels only).
---Returns the pixel width of the rendered text.
---@param x integer
---@param y integer
---@param text string
---@param fg integer RGB565 foreground colour
---@param bg? integer|false RGB565 background colour, or `false` for transparent
---@return integer width Pixel width of the drawn text
function picocalc.display.drawText(x, y, text, fg, bg) end

---Flush the framebuffer to the LCD (non-blocking DMA). Call once per frame.
function picocalc.display.flush() end

---Present only rows y0..y1 (inclusive) of the current draw buffer to the LCD
---WITHOUT swapping buffers (non-blocking DMA). Rows clamp to 0-319. Drawing
---continues into the same buffer — ideal for repeated band updates (HUD,
---status line) while the rest of the screen keeps its last contents.
---@param y0 integer First row (inclusive)
---@param y1 integer Last row (inclusive)
function picocalc.display.flushRows(y0, y1) end

---Like `flush()` but transfers only rows y0..y1 (inclusive): swaps buffers,
---then re-syncs the flushed band into the new back buffer so both buffers
---match. Rows clamp to 0-319. Use in a normal double-buffered loop when only
---a horizontal band changed.
---@param y0 integer First row (inclusive)
---@param y1 integer Last row (inclusive)
function picocalc.display.flushRegion(y0, y1) end

---Returns the display width in pixels (320).
---@return integer
function picocalc.display.getWidth() end

---Returns the display height in pixels (320).
---@return integer
function picocalc.display.getHeight() end

---Set the LCD backlight brightness. The level holds until the app exits or the
---user changes the Brightness setting; the system menu shows at the user's level.
---@param brightness integer 0 (off) – 255 (maximum)
function picocalc.display.setBrightness(brightness) end

---Return the pixel width of a string in the current font, without drawing it.
---@param text string
---@return integer width
function picocalc.display.textWidth(text) end

---Select the active font for subsequent drawText/textWidth calls.
---@param font_id integer One of the FONT_* constants, or an id returned by loadFont. An id that is not currently loaded is ignored.
function picocalc.display.setFont(font_id) end

---Return the currently active font ID.
---@return integer
function picocalc.display.getFont() end

---Return the maximum glyph advance of the current font in pixels. For a
---proportional font this is the widest glyph, not every glyph's width; use
---textWidth to measure a specific string.
---@return integer
function picocalc.display.getFontWidth() end

---Return the glyph height of the current font in pixels.
---@return integer
function picocalc.display.getFontHeight() end

---Load a `.pfn` bitmap font from an absolute SD path (sandbox-checked, like
---image loading). Returns an id (4-11, at most 8 loaded at once) for use
---with setFont, or `nil, err` on sandbox denial, an unreadable or malformed
---file, or a full registry (display.loadFont and graphics.font.new share the
---8 loaded-font slots). Never raises.
---Every font an app loads is freed automatically when it exits, or earlier
---via unloadFont.
---@param path string Absolute path to a `.pfn` file
---@return integer? id Font id (4-11), or nil on failure
---@return string? err Why the load failed
function picocalc.display.loadFont(path) end

---Free a font previously returned by loadFont. If it is the active font,
---the active font falls back to FONT_6X8 first. No-op for built-in ids
---(0-3) or an id that is not currently loaded.
---@param id integer Font id returned by loadFont
function picocalc.display.unloadFont(id) end

---Convert 8-bit R/G/B components to a packed RGB565 colour integer.
---@param r integer 0–255
---@param g integer 0–255
---@param b integer 0–255
---@return integer color RGB565
function picocalc.display.rgb(r, g, b) end

-- =============================================================================
-- picocalc.input
-- =============================================================================

---@class picocalc.input
---@field BTN_UP        integer D-pad up
---@field BTN_DOWN      integer D-pad down
---@field BTN_LEFT      integer D-pad left
---@field BTN_RIGHT     integer D-pad right
---@field BTN_ENTER     integer Enter / OK
---@field BTN_ESC       integer Escape / back
---@field BTN_MENU      integer The menu key (Shift+F5, reported as F10): the OS's, never set in any mask
---@field BTN_F1        integer Function key 1
---@field BTN_F2        integer Function key 2
---@field BTN_F3        integer Function key 3
---@field BTN_F4        integer Function key 4
---@field BTN_F5        integer Function key 5
---@field BTN_F6        integer Function key 6 (Shift+F1)
---@field BTN_F7        integer Function key 7 (Shift+F2)
---@field BTN_F8        integer Function key 8 (Shift+F3)
---@field BTN_F9        integer Function key 9 (Shift+F4)
---@field BTN_BACKSPACE integer Backspace
---@field BTN_TAB       integer Tab
---@field BTN_DEL       integer Delete key
---@field BTN_SHIFT     integer Shift modifier
---@field BTN_CTRL      integer Ctrl modifier
---@field BTN_ALT       integer Alt modifier
---@field BTN_FN        integer Sym (Fn) modifier
picocalc.input = {}

---Poll the keyboard and trigger the system menu if Menu is pressed.
---Call once per frame before reading button state.
---A key or gamepad button down when the system menu opens or closes reads as
---not held, with no edges, events or chars, until it is released.
function picocalc.input.update() end

---Return a bitmask of all currently held buttons (BTN_* constants).
---@return integer bitmask
function picocalc.input.getButtons() end

---Return a bitmask of buttons pressed *this frame* (edge-detect, not held).
---@return integer bitmask
function picocalc.input.getButtonsPressed() end

---Return a bitmask of buttons released *this frame*.
---@return integer bitmask
function picocalc.input.getButtonsReleased() end

---Return the character typed this frame, or `nil` if none. One char per
---`update()`: when several keys arrive in one poll, the rest are returned by
---the following frames in order (up to 4 are kept). Holding a key repeats it.
---Enter returns `"\n"`, Backspace `"\b"`, Ctrl+letter a control code; Tab,
---Delete, arrows and function keys none. The value stays until the next
---`update()`: never loop on it (`while c do c = getChar() end` does not end).
---@return string|nil
function picocalc.input.getChar() end

---Return the code of the last key to go down or repeat during the last
---`update()`, or 0 if none. It stays until the next `update()`.
---@return integer
function picocalc.input.getRawKey() end

---Clear all latched input state (held buttons, pending edges, queued
---`pollEvent` events, `isKeyDown` state). Useful on scene transitions so
---stale presses don't leak into the new scene.
function picocalc.input.clearState() end

---Configure key auto-repeat for menus and lists. Also times
---`picocalc.gamepad.getButtonsRepeated()` and the D-pad in `getNavPressed()`.
---@param delay_ms integer Initial hold time before repeat starts (0 = disable repeat)
---@param rate_ms? integer Interval between repeats once started (default 80, min 1)
function picocalc.input.setRepeat(delay_ms, rate_ms) end

---Like `getButtonsPressed()`, but held buttons also produce synthetic repeat
---edges according to `setRepeat()` (by default after 200 ms, then every 80 ms).
---Use this for menu navigation. Call it at most once per frame: a second call
---takes the next repeat early.
---@return integer bitmask
function picocalc.input.getButtonsRepeated() end

---@class picocalc.input.Event
---@field type "down"|"up"|"char"
---@field key integer Keycode: ASCII for printable keys, else the STM32 code (as `getRawKey()`; e.g. Up=0xB5, Esc=0xB1, Ctrl=0xA5)
---@field char? string `"char"` events only: the character (as `getChar()` would return it)
---@field mods integer BTN_SHIFT/BTN_CTRL/BTN_ALT/BTN_FN held at the event
---@field button? integer The BTN_* constant for keys that have one
---@field repeat? boolean true on a `down`/`char` a held key repeats with, absent on a press (read it as `ev["repeat"]`: `repeat` is a Lua keyword)

---Pop the oldest keyboard event, or `nil` when none is queued. Events are
---filled by `update()` in the order keys were pressed and released, so taps
---shorter than a frame and several chars in one frame are all reported. A
---key press gives `down` (+ `char` if it types one), its release `up`.
---Independent of `getChar()`/`getButtons*()`: reading one does not consume
---the other. 16 events are kept (the oldest is dropped); a new app starts
---with an empty queue.
---```lua
---input.update()
---for ev in input.pollEvent do
---  if ev.type == "char" then text = text .. ev.char end
---end
---```
---@return picocalc.input.Event|nil
function picocalc.input.pollEvent() end

---True while a key is held. `k` is a one-character string (`"w"`; letters
---ignore case) or an integer keycode as `pollEvent` reports it. Updated by
---`update()`. A key pressed before Shift or Alt and released under it stays set
---until its next press and release, as its `BTN_*` bit does: see API Input.
---`clearState()` clears a key that sticks. Raises on a longer string or a code
---outside 0-255.
---@param k string|integer
---@return boolean
function picocalc.input.isKeyDown(k) end

-- =============================================================================
-- picocalc.gamepad
-- =============================================================================

---A logical gamepad whose buttons are aliases for keys: a bound key still
---reports as itself through `picocalc.input`. Players rebind it: the global
---map is `/system/gamepad.json`, a per-game override `/data/<APP_ID>/gamepad.json`,
---both read when the app starts. Updated by `picocalc.input.update()`. Absent on firmware before API version 9: check
---`if picocalc.gamepad then`. `getAxis` and the AXIS_* constants need API version 10: check `if picocalc.gamepad.getAxis then`.
---@class picocalc.gamepad
---@field PAD_UP     integer Up (default: Up arrow)
---@field PAD_DOWN   integer Down (default: Down arrow)
---@field PAD_LEFT   integer Left (default: Left arrow)
---@field PAD_RIGHT  integer Right (default: Right arrow)
---@field PAD_A      integer A (default: F4)
---@field PAD_B      integer B (default: F5)
---@field PAD_X      integer X (default: Delete)
---@field PAD_Y      integer Y (default: Backspace)
---@field PAD_L      integer L (default: F2)
---@field PAD_R      integer R (default: F3)
---@field PAD_START  integer Start (default: F1)
---@field PAD_SELECT integer Select (default: Tab)
---@field AXIS_LX    integer Left stick, left to right
---@field AXIS_LY    integer Left stick, up to down
---@field AXIS_RX    integer Right stick, left to right
---@field AXIS_RY    integer Right stick, up to down
---@field AXIS_LT    integer Left trigger
---@field AXIS_RT    integer Right trigger
picocalc.gamepad = {}

---Bitmask of held gamepad buttons (PAD_* constants).
---@return integer bitmask
function picocalc.gamepad.getButtons() end

---Bitmask of gamepad buttons pressed *this frame*. A tap shorter than a frame
---still gives one press edge (and a release edge the next frame).
---@return integer bitmask
function picocalc.gamepad.getButtonsPressed() end

---Bitmask of gamepad buttons released *this frame*.
---@return integer bitmask
function picocalc.gamepad.getButtonsReleased() end

---Like `getButtonsPressed()`, plus a repeat edge for each button held past
---`picocalc.input.setRepeat()`'s delay (200 ms by default), then one every
---rate (80 ms). Every call in one frame returns the same mask.
---@return integer bitmask
function picocalc.gamepad.getButtonsRepeated() end

---What a menu or list acts on: D-pad presses with auto-repeat, the other
---buttons' presses, plus `PAD_A` for an Enter press and `PAD_B` for an Esc
---press (unless the player bound that key to a button). Every call in one
---frame returns the same mask.
---@return integer bitmask
function picocalc.gamepad.getNavPressed() end

---Name of the key bound to a button, for on-screen hints ("F4", "Del", "W"),
---or `nil` when that slot is unbound.
---@param btn integer One PAD_* constant
---@param slot? integer 0 = primary (default), 1 = alternate
---@return string|nil
function picocalc.gamepad.getLabel(btn, slot) end

---One analog axis as of the last `picocalc.input.update()`: a stick reads -1.0 to
---1.0, right and down positive; a trigger 0.0 to 1.0. The dead zone is applied.
---With no stick in use AXIS_LX and AXIS_LY read the D-pad (-1, 0 or +1: bound keys
---or a controller's D-pad), so a game can read only these and still work on the
---keyboard; the right stick and the triggers then read 0. API version 10.
---@param axis integer One AXIS_* constant
---@return number value
function picocalc.gamepad.getAxis(axis) end

-- =============================================================================
-- picocalc.sys
-- =============================================================================

---@class picocalc.sys
picocalc.sys = {}

---Return milliseconds elapsed since boot.
---@return integer
function picocalc.sys.getTimeMs() end

---Microseconds since boot, wrapping modulo 2^32 (negative after ~35.8 min).
---Subtract two readings as integers; exact for gaps under ~35 minutes.
---@return integer
function picocalc.sys.getTimeUs() end

---Return battery charge (0–100), or -1 only before the first reading (a few
---seconds after boot). On USB power it keeps the last level read.
---Result is cached for ~5 seconds to avoid slow I²C reads.
---@return integer
function picocalc.sys.getBattery() end

---Log a message to the USB serial port (115200 baud). Prefix: `[APP]`.
---@param message string
function picocalc.sys.log(message) end

---Sleep for `ms` milliseconds. HTTP/TCP callbacks are processed while sleeping.
---@param ms integer
function picocalc.sys.sleep(ms) end

---Exit the app and return to the launcher, from any call depth. Never returns,
---and cannot be caught: `pcall` catches the raise, and the next instruction raises
---it again. No code of yours runs at exit except `__gc` handlers: a `__close`
---handler does not finish.
function picocalc.sys.exit() end

---Open a file in the app that opens its type, perhaps asking with "Open
---with…" (`opts.ask = true` always asks, with "Always use" unticked). When an
---app is chosen it does not return: this app ends as at `exit()` (save your
---place first), the chosen app runs with `APP_FILE`, then this app is started
---again with `APP_RETURNED = true`. Otherwise it returns `false` and a reason:
---"bad path", "permission denied" (the file must be one this app could read),
---"not found", "not a file", "no app opens .<ext> files", "no app opens files
---without an extension", "cancelled" or "out of memory".
---@param path string
---@param opts? { ask: boolean }
---@return boolean ok
---@return string reason
function picocalc.sys.open(path, opts) end

---Reboot the device via the watchdog timer. Never returns. In the simulator the
---app ends and the launcher takes over.
function picocalc.sys.reboot() end

---Return `true` if USB power is connected (GP24 VBUS sense). Not reliable on
---Pico W-family boards, including the PicoCalc's Pimoroni Pico Plus 2 W: GP24
---belongs to the wireless chip there, so this currently reads `false` even on
---USB power. A fix (reading VBUS through the CYW43) is pending.
---@return boolean
function picocalc.sys.isUSBPowered() end

---Return a table with charging/percentage info, as the keyboard controller
---reports it. `percent` is -1 before the first reading, as `getBattery()`.
---@return { charging: boolean, percent: integer }
function picocalc.sys.getPowerStatus() end

---Return current time, optionally NTP-synced.
---@return { synced: boolean, hour: integer, min: integer, sec: integer, epoch: integer }
function picocalc.sys.getClock() end

---Return a snapshot of heap usage (bytes). `psram_largest_block` is the biggest
---single free block (what one large allocation can get; compare with
---`min_psram_kb`), `psram_fragmentation` a 0-100 figure. The `small_pool_*`
---fields describe the Lua small-object pools (objects of up to 128 B live in
---4 KB slabs carved from the PSRAM heap): slab count, slab bytes, live objects
---and their bytes. `pio_psram_*` describe the mainboard PIO PSRAM.
---@return { psram_free: integer, psram_used: integer, psram_total: integer, psram_largest_block: integer, psram_fragmentation: integer, small_pool_slabs: integer, small_pool_bytes: integer, small_pool_objects: integer, small_pool_object_bytes: integer, sram_free: integer, sram_used: integer, pio_psram_available: boolean, pio_psram_size: integer, xip_cache_hit_rate: integer }
function picocalc.sys.getMemInfo() end

---Return the OS firmware version string.
---@return string
function picocalc.sys.getVersion() end

---Apply an OTA firmware update from a raw `.bin` image. Needs
---`/system/update.sha256` (exactly 64 hex digits, the SHA-256 of the image)
---and `/system/update.sig` (DER ECDSA P-256 signature of the image by the
---PicoDeck update key the firmware was built with); refuses the image otherwise.
---Then asks the user to confirm; reboots on success. **Only present** for OS apps (id
---`net.picodeck.updater`/`net.picodeck.store`, or under `/system/`) that declare the
---`"system-update"` requirement; nil otherwise.
---@param path string Absolute SD card path to the `.bin` file
---@return boolean ok false with an error ("cancelled" if declined)
---@return string? error
function picocalc.sys.applyUpdate(path) end

---Register a custom item in the system-menu overlay (max 4 per app, counting
---`addMenuOption` rows too).
---The callback runs after the menu has closed and given the app its screen back
---(both framebuffers, when memory for the copy is available); what it draws
---shows at the app's next flush, and it may call `sys.exit()`.
---@param label string Menu item text
---@param callback fun() Called when the item is selected
function picocalc.sys.addMenuItem(label, callback) end

---Register a value row in the system-menu overlay, shown as `Label: value <>`
---(shares the 4 slots with `addMenuItem`). Left/Right step the value (stopping
---at the ends), Enter steps forward and wraps; the menu stays open. After the
---menu closes, the callback of each row whose value changed runs, in row
---order, before a chosen item's callback (also when the user picks Exit App).
---A bad argument raises an error. `nil` on firmware older than this function.
---@param label string Row text, at most 12 bytes
---@param options string[] 1 to 16 values, each at most 14 bytes (copied: changing the table later changes nothing)
---@param current string The value shown first; one of `options`
---@param callback fun(value: string, index: integer) The new value and its 1-based index
function picocalc.sys.addMenuOption(label, options, current, callback) end

---Remove all app-registered menu rows, items and option rows alike. Called
---automatically on app exit. Called from a menu callback, it also cancels the
---callbacks still pending from that menu visit.
function picocalc.sys.clearMenuItems() end

---Deliberately trigger a HardFault for crash-handler testing. **Never call in production.**
function picocalc.sys.triggerFault() end

---Reset the idle screen-dim timer (call on user activity to keep the screen on).
---An app starts with the timer fresh and the screen lit.
function picocalc.sys.resetIdleTimer() end

---Pause Core 1 background work (network polling, audio updates). Waits up to
---500 ms for Core 1 to stop.
---@return boolean paused `true` if Core 1 is paused now
function picocalc.sys.pauseBackground() end

---Resume Core 1 background work after `pauseBackground()`.
function picocalc.sys.resumeBackground() end

---Load and run `/system/lib/<name>.lua` and return its result, every call (unlike
---`require`, which caches). `nil, error` if the file cannot be opened or is empty;
---a syntax or runtime error in it raises.
---@param name string Library name, no extension and no `/`
---@return any result `nil` if the file cannot be opened or is empty
---@return string? error
function picocalc.sys.loadlib(name) end

---Read bytes from PIO PSRAM (second 8MB chip, if present) into a string.
---Apps may use addresses from 0x48000 (288 KB) to the end of the chip; the
---range below is the OS's (MP3 ring, video) and raises an error, as does
---anything negative or past the chip.
---@param addr integer Byte address in PIO PSRAM (>= 0x48000)
---@param len integer Bytes to read
---@return string? data nil if PIO PSRAM unavailable
function picocalc.sys.pioPsramRead(addr, len) end

---Write a string to PIO PSRAM. Returns bytes written (0 if unavailable).
---Same address rules as `pioPsramRead` (errors below 0x48000).
---@param addr integer Byte address in PIO PSRAM (>= 0x48000)
---@param data string
---@return integer bytes_written
function picocalc.sys.pioPsramWrite(addr, data) end

---Return the PIO PSRAM size in bytes (0 if not present).
---@return integer
function picocalc.sys.pioPsramSize() end

---Allocate a buffer from the QMI PSRAM (umm_malloc) heap.
---Returns a bounds-checked buffer handle, or nil on OOM. The block is freed
---by `qmiPsramFree` or when the handle is garbage-collected.
---@param size integer Bytes to allocate (> 0)
---@return userdata? handle
function picocalc.sys.qmiPsramAlloc(size) end

---Free a buffer from `qmiPsramAlloc` (idempotent; later access raises).
---@param handle userdata
function picocalc.sys.qmiPsramFree(handle) end

---Write a string into a QMI PSRAM buffer at `offset`. Returns bytes written.
---Raises if offset+#data is past the buffer or the buffer was freed.
---@param ptr userdata Handle from qmiPsramAlloc
---@param offset integer Byte offset into the allocation
---@param data string
---@return integer bytes_written
function picocalc.sys.qmiPsramWrite(ptr, offset, data) end

---Read bytes from a QMI PSRAM buffer into a string (raises when out of range).
---@param ptr userdata Handle from qmiPsramAlloc
---@param offset integer Byte offset into the allocation
---@param len integer Bytes to read
---@return string? data
function picocalc.sys.qmiPsramRead(ptr, offset, len) end

-- =============================================================================
-- picocalc.fs
-- =============================================================================

---@class picocalc.fs
picocalc.fs = {}

---An open file.  Full userdata owned by Lua: a dropped handle is closed by
---the garbage collector, `local f <close> = picocalc.fs.open(...)` closes at
---scope exit, and files still open when the app exits are closed by the OS.
---Using a closed handle raises "attempt to use a closed file"; `close` is
---idempotent.  Methods mirror the `picocalc.fs` functions (`h:read(n)` ==
---`picocalc.fs.read(h, n)`).  At most 16 files can be open at once (FatFS).
---@class PicoDeckFile : userdata
local PicoDeckFile = {}

---Read up to `len` bytes (clamped to what is left in the file).
---@param len integer Must be >= 0
---@return string? data `nil` at end of file or on error
function PicoDeckFile:read(len) end

---Write data. Returns bytes written (-1 on error, including a handle not open
---for writing). A full card is a smaller count, not an error.
---@param data string
---@return integer bytes_written
function PicoDeckFile:write(data) end

---Close the file (no-op if already closed).
function PicoDeckFile:close() end

---Seek to a byte offset, relative to `whence`: `"set"` (default, from the
---start), `"cur"` (from the current position) or `"end"` (from the end, so
---`seek(0, "end")` then `tell()` gives the file length). `"set"` needs an
---offset >= 0; `"cur"` and `"end"` accept negative offsets. A target before
---the start raises and leaves the position unchanged.
---@param offset integer
---@param whence? "set"|"cur"|"end"
---@return boolean ok
function PicoDeckFile:seek(offset, whence) end

---Current byte offset.
---@return integer offset
function PicoDeckFile:tell() end

---The total size of this open file in bytes, without moving the read
---position. `seek(0, "end")` then `tell()` gives the same number but leaves the
---handle at end of file.
---@return integer? bytes `nil` if the size could not be read
---@return string? error
function PicoDeckFile:fsize() end

---Function form of `file:fsize()`: the size of an open file in bytes, without
---moving the read position.
---@param file PicoDeckFile
---@return integer? bytes `nil` if the size could not be read
---@return string? error
function picocalc.fs.fsize(file) end

---Open a file on the SD card.
---Only the letters r, w and a of the mode count, not C's meanings: `"r"` and
---`"r+"` read (the file must exist), `"w"` and `"w+"` write (emptying or
---creating), `"a"` and `"a+"` write from the end (creating), `"rw"` does both
---(creating, keeping the contents).
---@param path string Absolute SD card path
---@param mode? string `"r"` (default), `"w"`, `"a"`, `"rw"`
---@return PicoDeckFile? handle
---@return string? error `"permission denied"`, `"cannot open file"` or `"too many open files"`
function picocalc.fs.open(path, mode) end

---Read up to `len` bytes from an open file (clamped to what is left in it).
---Raises on a closed handle or a negative `len`.
---@param file PicoDeckFile
---@param len integer
---@return string? data `nil` on EOF or error
function picocalc.fs.read(file, len) end

---Write data to an open file. Returns bytes written (-1 on error, including a
---handle not open for writing). A full card is a smaller count, not an error.
---Raises on a closed handle.
---@param file PicoDeckFile
---@param data string
---@return integer bytes_written
function picocalc.fs.write(file, data) end

---Close an open file handle. Idempotent; `nil` is ignored.
---@param file? PicoDeckFile
function picocalc.fs.close(file) end

---Seek within an open file, relative to `whence`: `"set"` (default, from the
---start), `"cur"` (from the current position) or `"end"` (from the end).
---`"set"` needs an offset >= 0; `"cur"` and `"end"` accept negative offsets.
---A target before the start raises and leaves the position unchanged.
---@param file PicoDeckFile
---@param offset integer
---@param whence? "set"|"cur"|"end"
---@return boolean ok
function picocalc.fs.seek(file, offset, whence) end

---Return the current byte offset within an open file.
---@param file PicoDeckFile
---@return integer offset
function picocalc.fs.tell(file) end

---Return `true` if a path exists on the SD card.
---@param path string
---@return boolean
function picocalc.fs.exists(path) end

---Read an entire file into a string.
---Returns `nil` when the path is denied, missing or unreadable. A file too
---big for free memory raises a memory error ("not enough memory") instead of
---returning `nil`; use `pcall` when the size is not known to fit.
---@param path string
---@return string? contents `nil` on error
function picocalc.fs.readFile(path) end

---Return the size of a file in bytes, or -1 if the file does not exist.
---@param path string
---@return integer
function picocalc.fs.size(path) end

---Return `true` if the path exists and is a directory (the volume root `/`
---counts, for an app with the root-filesystem requirement). `false` for a file, for
---a missing path, and for a path the sandbox refuses (the same "not usable"
---answer `fs.exists` gives).
---@param path string
---@return boolean
function picocalc.fs.isDir(path) end

---@class PicoDeckDirEntry
---@field name string File or directory name (not full path)
---@field is_dir boolean `true` for directories
---@field size integer File size in bytes (0 for directories)
---@field year? integer
---@field month? integer
---@field day? integer
---@field hour? integer
---@field min? integer
---@field sec? integer

---List directory contents. An empty table when the directory cannot be read,
---plus `"permission denied"` when the sandbox refused it.
---@param path string
---@return PicoDeckDirEntry[]
---@return string? error
function picocalc.fs.listDir(path) end

---Create one directory; its parent must exist. `true` if created or already a
---directory, `false` on an error (a missing parent, a file of that name).
---@param path string
---@return boolean ok
function picocalc.fs.mkdir(path) end

---Return the writable per-app data path for `name`, i.e. `/data/<APP_ID>/name`.
---@param name string Relative filename
---@return string path
function picocalc.fs.appPath(name) end

---Show a fullscreen file-browser UI and return the selected path, or `nil` if
---cancelled. Esc goes up and cancels at the top: `/data/<APP_ID>` for a start
---inside it, otherwise the start directory itself. `/data/<APP_ID>` is also where
---it opens by default and instead of a directory the sandbox refuses.
---@param start_path? string Initial directory
---@return string? selected_path
function picocalc.fs.browse(start_path) end

---Delete a file or empty directory. The volume root is refused.
---@param path string
---@return boolean ok
---@return string? error
function picocalc.fs.delete(path) end

---Delete a directory and everything in it, or a single file. The volume root is
---refused, for every app.
---@param path string
---@return boolean ok
---@return string? error
function picocalc.fs.deleteRecursive(path) end

---Rename/move a file or directory. Refuses an existing `dst` (it does not
---replace it, unlike POSIX): delete the old file first.
---@param src string
---@param dst string
---@return boolean ok
---@return string? error
function picocalc.fs.rename(src, dst) end

---Copy a file, replacing `dst`. Optional progress callback receives
---`(done: integer, total: integer)` after each 4 KB; an exit requested from it
---stops the copy. On a failure `dst` is removed.
---@param src string
---@param dst string
---@param progress_fn? fun(done: integer, total: integer)
---@return boolean ok
---@return string? error
function picocalc.fs.copy(src, dst, progress_fn) end

---@class PicoDeckStatResult
---@field size integer
---@field is_dir boolean
---@field year? integer
---@field month? integer
---@field day? integer
---@field hour? integer
---@field min? integer
---@field sec? integer

---Return metadata for a path.
---@param path string
---@return PicoDeckStatResult? info `nil` if path does not exist
---@return string? error
function picocalc.fs.stat(path) end

---Return free and total SD card space in kilobytes.
---@return { free: integer, total: integer }? info
---@return string? error
function picocalc.fs.diskInfo() end

---Return directory entries whose names match a glob pattern (`*` and `?`), case-insensitive.
---@param path string Directory to search
---@param pattern string Glob pattern, e.g. `"*.lua"`
---@return PicoDeckDirEntry[]
---@return string? error `"permission denied"` when the sandbox refused it (the list is then empty)
function picocalc.fs.glob(path, pattern) end

---Check that the SD card answers, remounting it if it does not. Worth calling
---before a run of writes after long network activity.
---@return boolean ready `true` if the SD card is ready
function picocalc.fs.ensureReady() end

---Drop the SD bus to 1 MHz, or restore its normal speed. WiFi radio noise can
---corrupt writes at full speed, so write large amounts under slow mode while the
---network is transferring. It affects every file, is much slower (about 100 KB/s)
---and ends when your app exits.
---@param enabled boolean `true` to enable slow mode, `false` to disable
function picocalc.fs.setSlowMode(enabled) end

-- =============================================================================
-- picocalc.config / picocalc.appconfig  (per-app, /data/<APP_ID>/config.json)
-- Two names for the SAME per-app store. System-wide config is picocalc.sysconfig.
-- =============================================================================

---@class picocalc.config
picocalc.config = {}

---Read a per-app config value, returning `fallback` (as a string) if the key is absent.
---@param key string
---@param fallback? string|number
---@return string? value
function picocalc.config.get(key, fallback) end

---Write a per-app config value (in memory only — call `save()` to persist).
---`nil` or `""` deletes the key. Numbers read back as strings. At most 32 keys,
---keys up to 31 bytes, values up to 255: over a limit nothing is stored and an
---existing key keeps its old value.
---@param key string
---@param value? string|number
---@return boolean ok
---@return string? why `"config full"`, `"key too long"`, `"value too long"`, `"empty key"`, `"value contains a NUL byte"`, `"out of memory"`
function picocalc.config.set(key, value) end

---Persist the per-app config to `/data/<APP_ID>/config.json`. What the file holds
---beyond the limits, or that is not a string, is written back as it was.
---@return boolean ok
function picocalc.config.save() end

---Reload the per-app config from `/data/<APP_ID>/config.json`, dropping unsaved
---changes. Not needed before the first `get`: the store loads itself. `false` on
---a first run, when there is no file yet.
---@return boolean ok
function picocalc.config.load() end

---Clear all in-memory per-app entries (does not delete the file).
function picocalc.config.clear() end

---Delete the per-app config file and clear all keys from memory. `true` whether
---or not there was a file.
---@return boolean ok
function picocalc.config.reset() end

---The same per-app store as `picocalc.config`, under the name the C API uses.
picocalc.appconfig = picocalc.config

-- =============================================================================
-- picocalc.sysconfig  (system-wide, /system/config.json)
-- =============================================================================

---**Only present** when the app's `app.json` declares the `"sysconfig"`
---requirement (nil otherwise).
---@class picocalc.sysconfig
picocalc.sysconfig = {}

---Read a system config value. Well-known keys: `"wifi_ssid"`,
---`"brightness"`, `"dim_timeout_s"`. `"wifi_pass"` is write-only: `get`
---always returns nil for it.
---@param key string
---@return string? value `nil` if key does not exist
function picocalc.sysconfig.get(key) end

---Write a system config value in memory (`save()` keeps it). A number reads back
---as a string. A value of `nil` or `""`, or none at all, deletes the key.
---@param key string
---@param value? string|number
function picocalc.sysconfig.set(key, value) end

---Persist system config to `/system/config.json`.
---@return boolean ok
function picocalc.sysconfig.save() end

---Reload system config from `/system/config.json`.
---@return boolean ok
function picocalc.sysconfig.load() end

-- =============================================================================
-- picocalc.audio  (simple tone generation)
-- =============================================================================

---@class picocalc.audio
picocalc.audio = {}

---Play a square wave at the given frequency, replacing any tone playing. If
---`duration_ms` is 0 or omitted the tone plays indefinitely until `stopTone()`
---is called.
---@param freq integer Frequency in Hz (e.g. 440 for A4), held to 20-20000
---@param duration_ms? integer Duration in milliseconds; 0 = indefinite
function picocalc.audio.playTone(freq, duration_ms) end

---Stop the currently playing tone immediately.
function picocalc.audio.stopTone() end

---Set the master volume. It scales everything the mixer plays: tones,
---samples, the PCM stream (FilePlayer, MOD player) and MP3. A tone falls
---faster than the rest (12% at volume 50, 0.3% at 10). It resets to 100 when
---the app exits.
---@param volume integer 0 (mute) – 100 (maximum)
function picocalc.audio.setVolume(volume) end

---Start (or restart) the PCM stream at `sample_rate` and empty its buffer. Other
---sounds keep playing. The FilePlayer and the MOD player use this stream while
---they play: stop whichever is playing first. It plays from the first samples you
---push; until then it is silent, and that silence does not count as an underrun.
---@param sample_rate integer Sample rate in Hz (e.g. 44100)
function picocalc.audio.startStream(sample_rate) end

---Stop the PCM stream and empty its buffer. Tones and samples keep playing.
function picocalc.audio.stopStream() end

---Push interleaved stereo samples (left, right, left, right...) to the stream.
---Pushes while no stream is started are dropped, and so are frames that do not fit
---the buffer: check `ringFree()` first. The stream keeps the top 8 bits of each value.
---@param samples integer[] 16-bit values, clamped. At most 512 (256 frames) per call; an odd last value is ignored
function picocalc.audio.pushSamples(samples) end

---Return the room left in the stream's buffer, in stereo frames: 4096 when empty,
---0 while no stream is started. One frame is two values in `pushSamples`.
---@return integer frames
function picocalc.audio.ringFree() end

-- =============================================================================
-- picocalc.sound  (sample / fileplayer / MP3 player)
-- =============================================================================

---@class picocalc.sound
picocalc.sound = {}

---@class PicoDeckSample : userdata
---Holds raw PCM audio data loaded from a WAV file.
local PicoDeckSample = {}

---@class PicoDeckSamplePlayer : userdata
local PicoDeckSamplePlayer = {}

---@class PicoDeckFilePlayer : userdata
local PicoDeckFilePlayer = {}

---@class PicoDeckMp3Player : userdata
local PicoDeckMp3Player = {}

-- ── picocalc.sound top-level constructors ────────────────────────────────────

---Return the audio clock in milliseconds since the last `resetTime()` (or the
---app's start). It advances only while the audio output runs: from the app's
---first sound on, through silence too. Wraps after about 27 hours.
---@return integer ms
function picocalc.sound.getCurrentTime() end

---Reset the audio clock to zero.
function picocalc.sound.resetTime() end

---Return how many SamplePlayers are playing. A FilePlayer, MP3Player, MOD
---player, tone or stream does not count.
---@return integer
function picocalc.sound.playingSources() end

---Create a Sample, optionally loading a WAV file immediately. WAVs must be
---8- or 16-bit PCM, 1-2 channels (float, 24/32-bit, ADPCM are refused); only
---the first 64 KB of sample data is kept.
---@param path_or_duration? string|number WAV file path, or a length in seconds for a silent sample (a placeholder: no API writes into a Sample)
---@param opts? {sampleRate?: integer, bits?: integer, channels?: integer} Format of a silent sample (with a length only)
---@return PicoDeckSample? sample
---@return string? error
function picocalc.sound.sample(path_or_duration, opts) end

---Create a SamplePlayer, optionally pre-loading a sample.
---The player keeps its sample alive: dropping your own reference to the sample
---is safe while the player plays it. A path loads a Sample that belongs to the
---player (`getSample()` returns it); it is freed with the player, or once a
---`setSample` replaces it. Samples have no fixed limit; a sampleplayer holds one
---of the 8 voices until the garbage collector frees it, and stops when it does.
---For a sound effect you can drop, use `sample:play()`.
---@param sample_or_path? PicoDeckSample|string
---@return PicoDeckSamplePlayer? player `nil` with every voice taken
---@return string? error
function picocalc.sound.sampleplayer(sample_or_path) end

---Create a FilePlayer for streaming WAV and QOA files from the SD card. At most
---2 exist at once; one plays at a time.
---@param buffer_size? integer Accepted and ignored
---@return PicoDeckFilePlayer? player
---@return string? error
function picocalc.sound.fileplayer(buffer_size) end

---Create an MP3Player for streaming MP3 files from the SD card. There is a single
---MP3 decoder, so this returns the one live handle while it exists.
---@return PicoDeckMp3Player? player
---@return string? error
function picocalc.sound.mp3player() end

-- ── PicoDeckSample methods ──────────────────────────────────────────────────────

---Load a WAV file into this sample.
---@param path string
---@return boolean? ok `true`, or `nil` with the error
---@return string? error
function PicoDeckSample:load(path) end

---Write the sample data to a WAV file on the SD card.
---@param filename string Path to write
---@return boolean ok `false` with the error
---@return string? error
function PicoDeckSample:save(filename) end

---Return the number of PCM sample frames.
---@return integer
function PicoDeckSample:getLength() end

---Return the sample rate in Hz (e.g. 44100).
---@return integer
function PicoDeckSample:getSampleRate() end

---Return format metadata.
---@return { bits: integer, channels: integer, sampleRate: integer }
function PicoDeckSample:getFormat() end

---Return the sample itself: a no-op, kept for API compatibility, since samples
---are always stored decompressed.
---@return PicoDeckSample
function PicoDeckSample:decompress() end

---Return a new Sample containing frames `start_frame` up to, not including,
---`end_frame`.
---@param start_frame integer
---@param end_frame integer
---@return PicoDeckSample? sample `nil` if the slice is empty or memory runs out
---@return string? error
function PicoDeckSample:getSubsample(start_frame, end_frame) end

---Play this sample on a temporary player, which you may drop: it plays to the
---end whatever the collector does, keeps the sample alive, and gives its voice
---back when it ends. Kept, it still works and `play()` takes a voice again. To
---stop a looping one (`repeat_count` 0), keep it.
---@param repeat_count? integer Plays, 0 = loop until stopped (default 1)
---@param rate? number Playback rate multiplier (default 1.0)
---@return PicoDeckSamplePlayer? player `nil` with no voice free (8 at once) or no data
---@return string? error
function PicoDeckSample:play(repeat_count, rate) end

---As `play`, once, with a volume. `when` is accepted but ignored (no scheduler
---on this hardware — playback starts now).
---@param when number Reserved; ignored (but required)
---@param vol? integer Volume 0–100 (default 100; larger values clamp to 100)
---@param rightvol? integer Ignored: a player has one volume, for both channels
---@param rate? number Playback rate multiplier (default 1.0)
---@return PicoDeckSamplePlayer? player `nil` with no voice free (8 at once) or no data
---@return string? error
function PicoDeckSample:playAt(when, vol, rightvol, rate) end

-- ── PicoDeckSamplePlayer methods ────────────────────────────────────────────────

---Attach a sample to this player. The player keeps it alive and lets go of
---the previous one.
---@param sample PicoDeckSample
---@return boolean ok
function PicoDeckSamplePlayer:setSample(sample) end

---Return the currently attached sample (the same Sample object), or `nil`.
---@return PicoDeckSample?
function PicoDeckSamplePlayer:getSample() end

---Start playback. `repeat_count` = number of plays (0 = loop until stopped).
---@param repeat_count? integer
---@return boolean? ok `true` if started; `nil` with nothing to play, or for a finished player from `sample:play()` with no voice free
---@return string? error
function PicoDeckSamplePlayer:play(repeat_count) end

---Stop playback.
function PicoDeckSamplePlayer:stop() end

---Return `true` while playing.
---@return boolean
function PicoDeckSamplePlayer:isPlaying() end

---Pause or resume playback. A player from `sample:play()` gives its voice back
---while paused; resuming with none free returns `nil, errstr` and it stays paused.
---@param paused boolean
---@return nil
---@return string? error
function PicoDeckSamplePlayer:setPaused(paused) end

---Return the sample length in frames.
---@return integer
function PicoDeckSamplePlayer:getLength() end

---Seek to a position in seconds.
---@param seconds number
function PicoDeckSamplePlayer:setOffset(seconds) end

---Return the current playback position in seconds.
---@return number
function PicoDeckSamplePlayer:getOffset() end

---Set playback volume.
---@param vol integer 0–100 (larger values clamp to 100)
function PicoDeckSamplePlayer:setVolume(vol) end

---Return the current volume.
---@return integer
function PicoDeckSamplePlayer:getVolume() end

---Restrict playback to frames `start_frame` up to, not including, `end_frame`.
---@param start_frame integer Ignored at or past `end_frame`
---@param end_frame integer 0 = the end of the sample
function PicoDeckSamplePlayer:setPlayRange(start_frame, end_frame) end

---Set playback rate multiplier (1.0 = normal speed).
---@param rate number
function PicoDeckSamplePlayer:setRate(rate) end

---Return the current playback rate.
---@return number
function PicoDeckSamplePlayer:getRate() end

---Register a callback called when playback finishes; `nil` clears it.
---@param fn fun()|nil
function PicoDeckSamplePlayer:setFinishCallback(fn) end

---Register a callback called each time the player loops; `nil` clears it.
---@param fn fun()|nil
function PicoDeckSamplePlayer:setLoopCallback(fn) end

-- ── PicoDeckFilePlayer methods ──────────────────────────────────────────────────

---Open a WAV (16-bit PCM, 1-2 channels) or QOA file for streaming. A file
---that cannot be played (missing, MP3, 8-bit WAV, a refused QOA, ...) gives
---`nil` and the reason; the sandbox refusal is `nil, "access denied"`.
---Clears any loop range set for the previous file.
---@param path string
---@return boolean? ok `true` when the file will play
---@return string? error
function PicoDeckFilePlayer:load(path) end

---Start streaming playback.
---@param repeat_count? integer 0 = infinite
---@return boolean? ok `true` if started, `nil` with no file loaded
---@return string? error
function PicoDeckFilePlayer:play(repeat_count) end

---Stop playback.
function PicoDeckFilePlayer:stop() end

---Pause playback.
function PicoDeckFilePlayer:pause() end

---Resume after pause.
function PicoDeckFilePlayer:resume() end

---Return `true` while playing.
---@return boolean
function PicoDeckFilePlayer:isPlaying() end

---Return the file's length in sample frames (divide by getSampleRate() for
---seconds). getOffset/setOffset work in whole seconds.
---@return integer
function PicoDeckFilePlayer:getLength() end

---Return the file's sample rate in Hz (0 before a successful load).
---@return integer
function PicoDeckFilePlayer:getSampleRate() end

---Return current playback position in seconds.
---@return number
function PicoDeckFilePlayer:getOffset() end

---Seek to a position in seconds.
---@param seconds number
function PicoDeckFilePlayer:setOffset(seconds) end

---Set the volume. `right` is accepted but ignored: both channels play at
---`left`.
---@param left integer 0–100 (larger values clamp to 100)
---@param right? integer 0–100
function PicoDeckFilePlayer:setVolume(left, right) end

---Return the current left and right channel volumes.
---@return integer left
---@return integer right
function PicoDeckFilePlayer:getVolume() end

---Set the loop region (in seconds). Omit both args to loop the whole file.
---@param start_sec? number
---@param end_sec? number
function PicoDeckFilePlayer:setLoopRange(start_sec, end_sec) end

---Return `true` if a buffer underrun occurred since the last call.
---@return boolean
function PicoDeckFilePlayer:didUnderrun() end

---Register a callback called when playback finishes; `nil` clears it.
---@param fn fun()|nil
function PicoDeckFilePlayer:setFinishCallback(fn) end

---Register a callback called each time the file loops; `nil` clears it.
---@param fn fun()|nil
function PicoDeckFilePlayer:setLoopCallback(fn) end

---If `true`, stop automatically on buffer underrun rather than filling with silence.
---@param flag boolean
function PicoDeckFilePlayer:setStopOnUnderrun(flag) end

---Set the playback rate, clamped to 0.1-4.0. Uses nearest-neighbour resampling.
---@param rate number Multiplier (1.0 = normal, 2.0 = double speed, 0.5 = half speed)
function PicoDeckFilePlayer:setRate(rate) end

---Return the current playback rate.
---@return number rate
function PicoDeckFilePlayer:getRate() end

-- ── PicoDeckMp3Player methods ───────────────────────────────────────────────────

---Open an MP3 file for streaming.
---@param path string
---@return boolean? ok `true`, or `nil` if the file cannot be opened or is not an MP3
---@return string? error
function PicoDeckMp3Player:load(path) end

---Start playback from the beginning of the file (also after it finished).
---A `play()` while playing fades out first (~1.5 ms, no click).
---@param repeat_count? integer 0 = loop until stopped; any other count plays once
---@return boolean? ok `true` if started, `nil` with no file loaded
---@return string? error
function PicoDeckMp3Player:play(repeat_count) end

---Stop playback (fades out over ~1.5 ms).
function PicoDeckMp3Player:stop() end

---Pause playback (fades out over ~1.5 ms).
function PicoDeckMp3Player:pause() end

---Resume after pause (fades back in).
function PicoDeckMp3Player:resume() end

---`true` until the last decoded audio has played.
---@return boolean
function PicoDeckMp3Player:isPlaying() end

---Return the frames played since `play()` (divide by `getSampleRate()` for
---seconds; it keeps counting across loops). `0` once stopped or finished.
---@return integer
function PicoDeckMp3Player:getPosition() end

---Return `0`: an MP3's length is not known without decoding all of it.
---@return integer
function PicoDeckMp3Player:getLength() end

---Return the sample rate of the MP3 stream in Hz.
---@return integer
function PicoDeckMp3Player:getSampleRate() end

---Set playback volume.
---@param vol integer 0–100 (larger values clamp to 100)
function PicoDeckMp3Player:setVolume(vol) end

---Return the current volume.
---@return integer
function PicoDeckMp3Player:getVolume() end

---Enable or disable looping.
---@param loop boolean
function PicoDeckMp3Player:setLoop(loop) end

-- =============================================================================
-- picocalc.wifi  (low-level WiFi control)
-- =============================================================================

---@class picocalc.wifi
---@field STATUS_DISCONNECTED integer
---@field STATUS_CONNECTING    integer
---@field STATUS_CONNECTED     integer IP assigned, internet NOT verified
---@field STATUS_FAILED        integer
---@field STATUS_ONLINE        integer Internet connectivity confirmed
picocalc.wifi = {}

---Return `true` if WiFi hardware is present on this device.
---@return boolean
function picocalc.wifi.isAvailable() end

---Initiate a connection to an SSID.
---@param ssid string
---@param password? string
function picocalc.wifi.connect(ssid, password) end

---Disconnect from the current network.
function picocalc.wifi.disconnect() end

---Return the current connection status (STATUS_* constant).
---@return integer
function picocalc.wifi.getStatus() end

---Return the current IP address string, or `nil` if not connected.
---@return string?
function picocalc.wifi.getIP() end

---Return the connected SSID, or `nil` if not connected.
---@return string?
function picocalc.wifi.getSSID() end

---Check if the device has working internet connectivity (beyond just WiFi connection).
---@return boolean online `true` if internet is reachable
function picocalc.wifi.hasInternet() end

---Whether a network is saved in the system settings (a fresh device has none).
---@return boolean configured
function picocalc.wifi.isConfigured() end

---Open the OS's WiFi dialog over the app (network name, then password). On
---confirm it saves both and starts joining, returning before the join ends.
---Redraw the screen afterwards. No requirement; the app never sees the input.
---@return boolean saved `true` if a network was saved, `false` if cancelled
function picocalc.wifi.setup() end

-- =============================================================================
-- picocalc.network  (HTTP client)
-- =============================================================================

---@class picocalc.network
---@field kStatusNotConnected integer WiFi not connected (0)
---@field kStatusConnected     integer WiFi connected (1)
---@field kStatusNotAvailable  integer WiFi hardware absent (2)
picocalc.network = {}

---Return the current network status (kStatus* constant).
---@return integer
function picocalc.network.getStatus() end

---Enable or disable WiFi. `callback` is fired synchronously with `nil`
---(reserved for a future async result — do not rely on it receiving a status).
---@param flag boolean
---@param callback? fun(err: string|nil)
function picocalc.network.setEnabled(flag, callback) end

---Return `true` if the WiFi hardware has been disconnected/disabled
---(e.g. by video playback boosting the clock).
---@return boolean
function picocalc.network.isHwDisconnected() end

---@class picocalc.network.http
picocalc.network.http = {}

---@class PicoDeckHttpConn : userdata
local PicoDeckHttpConn = {}

---Create a new HTTP(S) connection object. Does not connect until a request is made.
---@param server string Hostname or IP (no scheme prefix)
---@param port? integer Default: 80 for HTTP, 443 for HTTPS
---@param use_ssl? boolean `true` for HTTPS
---@return PicoDeckHttpConn? conn
---@return string? error
function picocalc.network.http.new(server, port, use_ssl) end

---HTTPS verifies the server certificate against the OS root bundle and the
---host name, and fails with an error starting "clock not set" until SNTP has
---set the clock after WiFi connects (retry a few seconds later). A
---certificate that does not verify fails with "TLS: <reason>".
---`setInsecure(true)` (before get/post) turns both off for THIS connection —
---only for self-signed development servers.
---@param flag boolean default false
function PicoDeckHttpConn:setInsecure(flag) end

---Enable or disable HTTP keep-alive for this connection.
---@param flag boolean
function PicoDeckHttpConn:setKeepAlive(flag) end

---Request a byte range on the next request only (for resumable downloads). A
---server may still answer 200 with the whole body: check for 206.
---@param from integer Start byte offset (inclusive)
---@param to integer End byte offset (inclusive), or -1 for the rest of the file
function PicoDeckHttpConn:setByteRange(from, to) end

---Set the connection timeout in seconds (default: 10). Fractions allowed; 0
---turns it off.
---@param seconds number
function PicoDeckHttpConn:setConnectTimeout(seconds) end

---Set how long a request may receive nothing, in seconds (default: 30), from the
---moment it is sent. Fractions allowed; 0 turns it off.
---@param seconds number
function PicoDeckHttpConn:setReadTimeout(seconds) end

---Set the internal read buffer size in bytes (default 4096, max 2097152 / 2 MiB).
---`false` for 0, a negative size, over the maximum or too little memory; the old
---buffer stays.
---@param bytes integer
---@return boolean ok
function PicoDeckHttpConn:setReadBufferSize(bytes) end

---Send an HTTP GET request.
---@param path string URL path, e.g. `"/api/data"`
---@param headers? string|string[]|table<string, string> Extra request headers: a raw `"Key: Value"` string, an array of them, or a `{key = value}` table; 4095 bytes in all, or `false, "request headers too long ..."` and nothing is sent
---@return boolean ok
---@return string? error
function PicoDeckHttpConn:get(path, headers) end

---Send an HTTP POST request. With two arguments the second is the body.
---@param path string
---@param headers? string|string[]|table<string, string> Extra headers, as for `get`
---@param body? string Request body (binary safe)
---@return boolean ok
---@return string? error
function PicoDeckHttpConn:post(path, headers, body) end

-- There is no `query` method (older docs called it an alias for `post`; it
-- was never registered). Use `post`.

---Close the connection.
function PicoDeckHttpConn:close() end

---Return the last error string, or `nil` if no error.
---@return string?
function PicoDeckHttpConn:getError() end

---Return download progress. `total` is -1 if Content-Length is unknown.
---@return integer bytes_received
---@return integer total
function PicoDeckHttpConn:getProgress() end

---Return the number of bytes available to read.
---@return integer
function PicoDeckHttpConn:getBytesAvailable() end

---Read up to `length` bytes from the response body (max 131072 per call).
---`nil` means nothing is available yet, not the end of the body: a loop that stops
---on it stops early. `setRequestCompleteCallback` reports the end.
---@param length? integer Max bytes to read
---@return string?
function PicoDeckHttpConn:read(length) end

---Return the HTTP response status code (e.g. 200), or `nil` if not yet received.
---@return integer?
function PicoDeckHttpConn:getResponseStatus() end

---Return all response headers as a key→value table, or `nil` if not yet received.
---@return { [string]: string }?
function PicoDeckHttpConn:getResponseHeaders() end

---Register a callback fired each time new response data arrives; `nil` clears it.
---@param fn? fun()
function PicoDeckHttpConn:setRequestCallback(fn) end

---Register a callback fired once response headers have been parsed; `nil` clears it.
---@param fn? fun()
function PicoDeckHttpConn:setHeadersReadCallback(fn) end

---Register a callback fired when the full response body has been received; `nil` clears it.
---@param fn? fun()
function PicoDeckHttpConn:setRequestCompleteCallback(fn) end

---Register a callback fired when the request fails (not after a successful response). Called with no arguments; read getError() inside it, since the connection is released afterwards. `nil` clears it.
---@param fn? fun()
function PicoDeckHttpConn:setConnectionClosedCallback(fn) end

-- =============================================================================
-- picocalc.tcp  (raw TCP/TLS client)
-- =============================================================================

---@class picocalc.tcp
---@field CB_CONNECT integer `getEvents()` bit: connected (1)
---@field CB_READ    integer `getEvents()` bit: data arrived (2)
---@field CB_WRITE   integer Reserved: never set (4)
---@field CB_CLOSED  integer `getEvents()` bit: the peer closed (8)
---@field CB_FAILED  integer `getEvents()` bit: the connection failed (16)
picocalc.tcp = {}

---@class PicoDeckTcpConn : userdata
local PicoDeckTcpConn = {}

---Create a TCP (or TLS) connection object (nothing is sent until `connect`).
---Returns `nil, err` when the 4-socket pool is full.  With `use_ssl` the server
---certificate is verified (OS root bundle + host name) and the socket counts
---as connected only after the TLS handshake; a TLS connect before SNTP has set
---the clock fails with "clock not set".
---@param host string Hostname or IP
---@param port? integer Default: 80
---@param use_ssl? boolean `true` for TLS
---@return PicoDeckTcpConn? conn
---@return string? err
function picocalc.tcp.new(host, port, use_ssl) end

---Start connecting (non-blocking). Returns `true`, or `false, err` (WiFi not
---available, already connecting/connected). Completion: `isConnected()`,
---`waitConnected()`, the connect callback or `CB_CONNECT` in `getEvents()`.
---@return boolean ok
---@return string? err
function PicoDeckTcpConn:connect() end

---Before `connect()`: TLS without certificate verification or the clock
---check, for self-signed servers: development servers, or servers whose
---certificate the app pins itself with `peerFingerprint()`. Default false.
---@param flag boolean
function PicoDeckTcpConn:setInsecure(flag) end

---The SHA-256 of the TLS server's certificate as 64 lowercase hex digits, for
---apps that pin certificates themselves (trust on first use). Still there
---after the server closes or the connection fails, until the next `connect()`;
---nil for a plain socket, before the handshake completes, after `close()`, or
---when the server sent no certificate.
---@return string?
function PicoDeckTcpConn:peerFingerprint() end

---Queue data for sending. Returns the bytes queued (all of them), or -1 if
---nothing was queued. -1 is usually transient: at most 8 writes can wait, and
---more than 16 KB waiting to go out holds writes back, so retry while
---`isConnected()`.
---@param data string
---@return integer
function PicoDeckTcpConn:write(data) end

---Read up to `max_len` bytes (default 4096). Returns `nil` if no data is available.
---@param max_len? integer
---@return string?
function PicoDeckTcpConn:read(max_len) end

---Close the connection. The object is unusable afterwards (I/O raises).
function PicoDeckTcpConn:close() end

---Return the number of bytes available to read.
---@return integer
function PicoDeckTcpConn:available() end

---Return the last error string, or `nil`. (The method is `error`, not
---`getError` as older docs said.)
---@return string?
function PicoDeckTcpConn:error() end

---Return `true` if the connection is currently established.
---@return boolean
function PicoDeckTcpConn:isConnected() end

---Connect timeout for the next `connect()` (default 15 s, covers the TLS
---handshake). Fractions allowed; 0 turns it off.
---@param seconds number
function PicoDeckTcpConn:setConnectTimeout(seconds) end

---Read timeout; off by default, 0 disables it. Fractions allowed. Applies to the
---connection.
---@param seconds number
function PicoDeckTcpConn:setReadTimeout(seconds) end

---Register a callback fired when the connection is established; `nil` clears it.
---A failed connect fires the close callback instead.
---@param fn? fun(conn: PicoDeckTcpConn)
function PicoDeckTcpConn:setConnectCallback(fn) end

---Register a callback fired when data arrives; `nil` clears it.
---@param fn? fun(conn: PicoDeckTcpConn)
function PicoDeckTcpConn:setReadCallback(fn) end

---Register a callback fired when the peer closes the connection or it fails,
---not after your own `close()`; `nil` clears it.
---@param fn? fun(conn: PicoDeckTcpConn)
function PicoDeckTcpConn:setCloseCallback(fn) end

---Return and clear the pending events that have no callback registered, as a
---bitmask of `picocalc.tcp.CB_CONNECT` (1), `CB_READ` (2), `CB_CLOSED` (8),
---`CB_FAILED` (16). `CB_WRITE` (4) is reserved and never set. Callbacks receive
---the socket and never nest; buffered data stays readable after the peer closes.
---@return integer
function PicoDeckTcpConn:getEvents() end

---Block until connected, with an optional timeout (default 10 s). Returns `true`
---if connected. Callbacks, the system menu and exit work during the wait.
---@param timeout_seconds? number
---@return boolean
function PicoDeckTcpConn:waitConnected(timeout_seconds) end

---Block until data is available, with an optional timeout (default 10 s). Returns
---`true` if data arrived. Callbacks, the system menu and exit work during the wait.
---@param timeout_seconds? number
---@return boolean
function PicoDeckTcpConn:waitData(timeout_seconds) end

-- =============================================================================
-- picocalc.ui  (modal dialogs and HUD widgets)
-- =============================================================================

---@class picocalc.ui
picocalc.ui = {}

---Draw a status bar at the top of the screen with a title and battery/WiFi/clock indicators.
---@param title string
---@return integer rows the header covers (21); content starts at this y
function picocalc.ui.drawHeader(title) end

---Draw a status bar at the bottom of the screen.
---@param left? string Left-aligned text
---@param right? string Right-aligned text
---@return integer height rows the footer covers (18), from y = 302
function picocalc.ui.drawFooter(left, right) end

---Draw a tab bar. Returns the new active tab index and the tab-bar height.
---@param y integer Top y coordinate
---@param tabs string[] Tab label strings
---@param active_index integer Currently active tab (1-based)
---@param prev_key? integer Button constant to switch to previous tab
---@param next_key? integer Button constant to switch to next tab
---@return integer active_index
---@return integer height
function picocalc.ui.drawTabs(y, tabs, active_index, prev_key, next_key) end

---Show a blocking modal text-input dialog. Returns the entered string, or `nil` if cancelled.
---@param prompt? string
---@param default? string
---@return string?
function picocalc.ui.textInput(prompt, default) end

---Show a blocking yes/no confirmation dialog. Returns `true` if the user confirms.
---@param message string Wraps at 43 characters; the box grows, up to 20 lines
---@return boolean
function picocalc.ui.confirm(message) end

---Draw a spinning progress indicator.
---@param cx integer Centre x
---@param cy integer Centre y
---@param r? integer Radius
---@param frame? integer Animation frame index (default 0: pass a counter to animate)
function picocalc.ui.drawSpinner(cx, cy, r, frame) end

---Draw a splash screen with the PicoDeck logo, and present it.
---@param status? string
---@param subtext? string
function picocalc.ui.splash(status, subtext) end

---Draw a panel/card with an optional title bar.
---@param x integer
---@param y integer
---@param w integer
---@param h integer
---@param title? string
---@return integer content_y where the panel's content starts
function picocalc.ui.drawPanel(x, y, w, h, title) end

---Draw a single-line text field (rendering only: it handles no input).
---@param x integer
---@param y integer
---@param w integer Shows `(w - 8) / 6` characters
---@param text string
---@param cursor_pos integer 0-based
---@param scroll_offset integer Characters to skip from the start of `text`
---@param focused? boolean
---@param show_cursor? boolean
---@return integer height 13
function picocalc.ui.drawTextField(x, y, w, text, cursor_pos, scroll_offset, focused, show_cursor) end

---Draw a multi-line text area (rendering only: it handles no input).
---@param x integer
---@param y integer
---@param w integer Rows show `(w - 8) / 6` characters
---@param h integer
---@param text string
---@param segments integer[] 0-based row-start offsets, as `wrapText` returns them
---@param scroll_y integer Rows to skip
---@param cursor_row integer 0-based, from the first segment
---@param cursor_col integer 0-based
---@param focused? boolean
---@param show_cursor? boolean
---@return integer rows how many rows the box shows
function picocalc.ui.drawTextArea(x, y, w, h, text, segments, scroll_y, cursor_row, cursor_col, focused, show_cursor) end

---Draw a selectable list row.
---@param x integer
---@param y integer
---@param w integer Shows `(w - 8) / 6` characters
---@param text string
---@param selected? boolean
---@param focused? boolean
---@return integer height 13
function picocalc.ui.drawListItem(x, y, w, text, selected, focused) end

---Draw a progress bar.
---@param x integer
---@param y integer
---@param w integer
---@param h integer
---@param progress number 0.0 to 1.0
---@param fill_color? integer RGB565 (default green)
function picocalc.ui.drawProgress(x, y, w, h, progress, fill_color) end

---Draw a checkbox.
---@param x integer
---@param y integer
---@param checked? boolean
---@param focused? boolean
---@return integer height 10
function picocalc.ui.drawCheckbox(x, y, checked, focused) end

---Draw a radio button.
---@param x integer
---@param y integer
---@param selected? boolean
---@param focused? boolean
---@return integer height 11
function picocalc.ui.drawRadio(x, y, selected, focused) end

---Draw a horizontal divider line.
---@param x integer
---@param y integer
---@param w integer
---@param color? integer RGB565
---@return integer height 1
function picocalc.ui.drawDivider(x, y, w, color) end

---Draw a toast bar at a y of your choice, now. For a toast the OS shows and times, use `toast`.
---@param y integer
---@param text string
---@param bg_color? integer RGB565 (default dark grey, also for 0)
---@return integer height 14
function picocalc.ui.drawToast(y, text, bg_color) end

---Push a system toast: the OS draws it over your frames for about 3 s. Up to 63
---bytes of text. Three can wait behind the one showing; a fourth drops the oldest.
---@param text string
---@param style? integer `TOAST_INFO` (default), `TOAST_SUCCESS`, `TOAST_WARNING` or `TOAST_ERROR`
function picocalc.ui.toast(text, style) end

picocalc.ui.TOAST_INFO = 0
picocalc.ui.TOAST_SUCCESS = 1
picocalc.ui.TOAST_WARNING = 2
picocalc.ui.TOAST_ERROR = 3

---Draw a button.
---@param x integer
---@param y integer
---@param w integer
---@param label string
---@param focused? boolean
---@param pressed? boolean
---@return integer height 15
function picocalc.ui.drawButton(x, y, w, label, focused, pressed) end

---Word-wrap text for `drawTextArea`. `\n` always starts a new row.
---@param text string
---@param max_cols integer Columns per row; zero or less makes the whole text one row
---@return integer[] segments 0-based byte offsets where the rows start
---@return integer rows
function picocalc.ui.wrapText(text, max_cols) end

-- =============================================================================
-- picocalc.perf  (performance profiling)
-- =============================================================================

---@class picocalc.perf
picocalc.perf = {}

---Mark the start of a frame for FPS measurement.
function picocalc.perf.beginFrame() end

---Mark the end of a frame. Call after `display.flush()`.
function picocalc.perf.endFrame() end

---Return the rolling-average FPS.
---@return integer
function picocalc.perf.getFPS() end

---Return the last frame time in milliseconds.
---@return integer
function picocalc.perf.getFrameTime() end

---Draw a colour-coded FPS counter at (x, y). Draws nothing while the OS
---counter (Settings -> Show FPS) is on: that one replaces it.
---@param x? integer Default: right-aligned 8px from the right edge
---@param y? integer Default: 24, just below the standard header
function picocalc.perf.drawFPS(x, y) end

---Set a target FPS cap (0 = uncapped).
---@param fps integer
function picocalc.perf.setTargetFPS(fps) end

-- =============================================================================
-- picocalc.graphics  (images, sprites, spritesheets, animations, fonts)
-- =============================================================================

---@class picocalc.graphics
picocalc.graphics = {}

---Set the text colour of `graphics.drawText`, `drawTextAligned`, `drawTextInRect`
---and `imageWithText`. `graphics.clear()` uses the background colour instead
---(`setBackgroundColor`).
---@param color integer RGB565
function picocalc.graphics.setColor(color) end

---Set the background (erase) colour. `false` makes the background of
---graphics.drawText, drawTextAligned and drawTextInRect transparent.
---@param color integer|false RGB565, or false
function picocalc.graphics.setBackgroundColor(color) end

---Set a global transparent colour for image blitting (`nil` to disable).
---@param color? integer RGB565; nil, 0 or nothing disables the key
function picocalc.graphics.setTransparentColor(color) end

---Return the current global transparent colour, or `nil`.
---@return integer?
function picocalc.graphics.getTransparentColor() end

---Clear the display using the current background colour.
---@param color? integer RGB565 override
function picocalc.graphics.clear(color) end

---Draw a grid of `cols`×`rows` cells in one call (replaces many drawRect calls).
---@param x integer
---@param y integer
---@param cell_w integer Cell width
---@param cell_h integer Cell height
---@param cols integer
---@param rows integer
---@param color integer RGB565
function picocalc.graphics.drawGrid(x, y, cell_w, cell_h, cols, rows, color) end

---Fill a rect and outline it in one call (dialogue boxes, panels).
---@param x integer
---@param y integer
---@param w integer
---@param h integer
---@param fill integer RGB565 fill colour
---@param border integer RGB565 outline colour
function picocalc.graphics.fillBorderedRect(x, y, w, h, fill, border) end

---Draw a 2D block-grid playfield (Tetris/Puzzle-style): grid lines plus a filled
---block for every cell with a colour. `nil` = empty, and what is on screen shows
---through. `0` is a colour like any other: it draws a black block.
---@param playfield (integer?)[][] 2D array [row][col] of RGB565 colours, 1-based
---@param ox integer Origin x
---@param oy integer Origin y
---@param block_size integer Pixels per cell
---@param cols integer
---@param rows integer
---@param grid_color integer RGB565 grid line colour
function picocalc.graphics.drawPlayfield(playfield, ox, oy, block_size, cols, rows, grid_color) end

---Update, draw, and compact a particle system in one C call.
---`particles` is a flat sequence of 6 numbers per particle:
---`{ x, y, vx, vy, life_ms, color, ... }`. Each live particle moves by
---`vx*dt, vy*dt`, loses `dt*1000` ms of life, and is drawn as one pixel.
---Dead particles are removed in place.
---@param particles number[] Flat particle array (modified in place)
---@param dt number Delta time in seconds
---@return integer live_count Particles still alive
function picocalc.graphics.updateDrawParticles(particles, dt) end

---Accepted but not applied: stores a global stencil pattern no drawing call reads.
---@param pattern integer[]|nil 8 bytes, one per row of the 8x8 pattern; `nil` clears it
function picocalc.graphics.setStencilPattern(pattern) end

---Rotate, project and draw a 3D wireframe model in one C call. Model coordinates are
---pixels: at `z = 0` a vertex lands `x, y` pixels from `scx, scy`, and a vertex at
---depth `z` is scaled by `fov / (fov + z)`. This call does not clip against the camera.
---@param verts number[] Flat `{x1, y1, z1, x2, y2, z2, ...}`; only the first 64 vertices are used
---@param edges integer[] Flat `{a1, b1, a2, b2, ...}`: 1-based vertex index pairs
---@param aX number Rotation around X in radians, applied in X, Y, Z order
---@param aY number Rotation around Y
---@param aZ number Rotation around Z
---@param scx integer Screen-space centre x (the projection origin)
---@param scy integer Screen-space centre y
---@param fov number Distance from the camera to the plane `z = 0` (larger means less perspective); keep it above the model's depth
---@param edgeColor integer RGB565 edge colour
---@param vertColor? integer RGB565 vertex dot colour; absent or 0 draws no dots
---@param vertSize? integer Vertex dot size in pixels (default 3)
function picocalc.graphics.draw3DWireframe(verts, edges, aX, aY, aZ, scx, scy, fov, edgeColor, vertColor, vertSize) end

---Draw text using the default font. Returns pixel width.
---@param text string
---@param x integer
---@param y integer
---@param font? PicoDeckFont
---@return integer width
function picocalc.graphics.drawText(text, x, y, font) end

---Draw text with horizontal alignment. alignment: 0=left, 1=centre, 2=right.
---@param text string
---@param x integer
---@param y integer
---@param alignment integer 0|1|2
---@param font? PicoDeckFont
function picocalc.graphics.drawTextAligned(text, x, y, alignment, font) end

---Word-wrap text within a bounding rect (dialogue boxes).
---@param text string
---@param rx integer Rect x
---@param ry integer Rect y
---@param rw integer Rect width
---@param rh integer Rect height
---@param alignment? integer 0=left (default), 1=centre, 2=right
---@param font? PicoDeckFont
function picocalc.graphics.drawTextInRect(text, rx, ry, rw, rh, alignment, font) end

---Measure a string in `font` (default: the active font).
---@param text string
---@param font? PicoDeckFont
---@return integer width
---@return integer height
function picocalc.graphics.getTextSize(text, font) end

---Word-wrap a string to `max_width` and measure the result.
---@param text string
---@param max_width integer
---@param font? PicoDeckFont
---@return integer width
---@return integer height
function picocalc.graphics.getTextSizeForMaxWidth(text, max_width, font) end

---Render text into a new image (word-wrapped to max_w × max_h).
---@param text string
---@param max_w integer
---@param max_h integer
---@param bg? integer RGB565 background (default: the graphics background colour)
---@param font? PicoDeckFont
---@return PicoDeckImage? img
---@return string? error
function picocalc.graphics.imageWithText(text, max_w, max_h, bg, font) end

-- ── Image ────────────────────────────────────────────────────────────────────

---@class picocalc.graphics.image
picocalc.graphics.image = {}

---@class PicoDeckImage : userdata
local PicoDeckImage = {}

---Load an image from the SD card (BMP, JPEG, PNG, GIF). Raises on failure
---(access denied, missing or undecodable file); it never returns nil.
---@param path string
---@return PicoDeckImage img
function picocalc.graphics.image.load(path) end

---Load a sub-region of an image from the SD card.
---@param path string
---@param x integer Source x offset
---@param y integer Source y offset
---@param w integer Region width
---@param h integer Region height
---@return PicoDeckImage img Raises on failure. Its pixel coordinates start at (0, 0)
---@return integer w Width actually produced (the region is clamped to the image)
---@return integer h Height actually produced
function picocalc.graphics.image.loadRegion(path, x, y, w, h) end

---Load and scale an image from the SD card.
---@param path string
---@param w integer Target width
---@param h integer Target height
---@return PicoDeckImage img Raises on failure
function picocalc.graphics.image.loadScaled(path, w, h) end

---Load an image from a Lua string (in-memory buffer). Format is auto-detected
---from magic bytes (BMP, JPEG, PNG, GIF).
---@param data string|userdata Raw encoded image bytes, or a qmibuf
---@param length? integer How many bytes of it to decode (default: all)
---@return PicoDeckImage img Raises on an unsupported or corrupt buffer
function picocalc.graphics.image.loadFromBuffer(data, length) end

---Create a blank (black) image of the given dimensions.
---@param width integer
---@param height integer
---@return PicoDeckImage
function picocalc.graphics.image.new(width, height) end

---Return metadata for an image file without decoding pixels (header only).
---@param path string
---@return { width: integer, height: integer, format: string } info Raises on an unreadable file
function picocalc.graphics.image.getInfo(path) end

---Return a list of supported image format strings (e.g. `{"BMP", "JPEG", ...}`).
---@return string[]
function picocalc.graphics.image.getSupportedFormats() end

---Start an asynchronous decode of an image on Core 1. Poll with `pollPreload`.
---Only one preload can be in flight at a time.
---@param path string
---@return boolean started
function picocalc.graphics.image.preload(path) end

---Poll an in-flight preload. Returns `image, ready` — `image` is non-nil when
---the decode finished (check `ready` to distinguish "still working" from done).
---@return PicoDeckImage? image
---@return boolean ready
function picocalc.graphics.image.pollPreload() end

---Cancel an in-flight preload.
function picocalc.graphics.image.cancelPreload() end

-- PicoDeckImage methods

---Return the dimensions of this image.
---@return integer width
---@return integer height
function PicoDeckImage:getSize() end

---Return a deep copy of this image.
---@return PicoDeckImage
function PicoDeckImage:copy() end

---Draw the image at (x, y). The third argument is a table with `flipX` and `flipY`,
---or a boolean: `true` flips horizontally. Optional `rect` clips the source region.
---@param x integer
---@param y integer
---@param options? { flipX?: boolean, flipY?: boolean }
---@param rect? PicoDeckRect
---@overload fun(self: PicoDeckImage, x: integer, y: integer, flipX: boolean, rect?: PicoDeckRect)
function PicoDeckImage:draw(x, y, options, rect) end

---Draw the image with an anchor point. `ax`, `ay` in [0,1] — (0,0) = top-left, (0.5,0.5) = centre.
---@param x integer
---@param y integer
---@param ax number
---@param ay number
function PicoDeckImage:drawAnchored(x, y, ax, ay) end

---Tile-fill a rectangle of size `rect_w` × `rect_h` starting at (x, y).
---@param x integer
---@param y integer
---@param rect_w integer
---@param rect_h integer
function PicoDeckImage:drawTiled(x, y, rect_w, rect_h) end

---Draw the image at (x, y), multiplied by `scale` (bilinear) and optionally rotated.
---@param x integer
---@param y integer
---@param scale number Multiplier (a float; 2.0 = double size). Must be finite and > 0, and the larger image edge times `scale` at most 4096 px, or it raises
---@param angle? number Rotation in radians (default 0)
function PicoDeckImage:drawScaled(x, y, scale, angle) end

---Draw the image at (x, y), enlarged by a whole-number `scale` (nearest-neighbour, fast).
---@param x integer
---@param y integer
---@param scale integer Positive integer multiplier (a non-positive value raises an error)
function PicoDeckImage:drawScaledNN(x, y, scale) end

---Stretch the image (or srcRect of it) to exactly w x h, nearest-neighbour.
---`srcRect` is named (`{x=0, y=0, w=48, h=48}`) or positional
---(`{0, 0, 48, 48}`); a named field wins, and a missing one defaults.
---@param x integer
---@param y integer
---@param w integer
---@param h integer
---@param srcRect? {x?: integer, y?: integer, w?: integer, h?: integer}|integer[]
function PicoDeckImage:drawStretched(x, y, w, h, srcRect) end

---Set a transparent colour for this image (overrides global setting).
---@param color integer|nil RGB565, or `nil` to clear
function PicoDeckImage:setTransparentColor(color) end

---Return this image's transparent colour, or `nil`.
---@return integer?
function PicoDeckImage:getTransparentColor() end

---Return metadata for this image.
---@return { width: integer, height: integer, transparentColor?: integer, storage: string }
function PicoDeckImage:getMetadata() end

---Return the RGB565 colour of pixel (x, y) (the same value `setPixel` and
---`display.fillRect` take: images are not byte-swapped). Raises outside the image.
---@param x integer 0 to width - 1
---@param y integer 0 to height - 1
---@return integer color
function PicoDeckImage:getPixel(x, y) end

---Set pixel (x, y) to an RGB565 colour. Raises outside the image.
---@param x integer 0 to width - 1
---@param y integer 0 to height - 1
---@param color integer RGB565 colour
function PicoDeckImage:setPixel(x, y, color) end

---Return the pixels of a rectangle (default: the whole image) as w*h*2 bytes,
---row-major little-endian RGB565: `string.unpack("<I2", s, 1 + 2*(y*w + x))`.
---Give all four of x, y, w, h or none; the rectangle must lie inside the image.
---@param x? integer
---@param y? integer
---@param w? integer
---@param h? integer
---@return string pixels
function PicoDeckImage:getPixels(x, y, w, h) end

---Write a rectangle (default: the whole image) from exactly w*h*2 bytes of
---row-major little-endian RGB565 (`string.pack("<I2", color)` per pixel), the
---format `getPixels` returns. The rectangle must lie inside the image. A
---sprite's `setSourceRect` is a copy: call it again after writing.
---@param data string
---@param x? integer
---@param y? integer
---@param w? integer
---@param h? integer
function PicoDeckImage:setPixels(data, x, y, w, h) end

-- ── Sprite ────────────────────────────────────────────────────────────────────

---@class picocalc.graphics.sprite
picocalc.graphics.sprite = {}

---A sprite. These fields read and write like the matching methods; writing any
---other field is silently ignored, and reads `nil` after: keep game state in your
---own table.
---@class PicoDeckSprite : userdata
---@field x integer
---@field y integer
---@field width integer Bounds only: drawing uses the image's own size
---@field height integer Bounds only
---@field z integer The Z-index, as `setZIndex`
---@field visible boolean
---@field scale number Uniform scale
---@field scale_nn integer Integer nearest-neighbour scale, as `setScaleNN`
---@field rotation number In radians
---@field tag integer
---@field image PicoDeckImage? Read-only: writing it does nothing (use `setImage`)
local PicoDeckSprite = {}

---A rectangle table, named or positional: `{x=, y=, w=, h=}` or `{x, y, w, h}`.
---@alias PicoDeckRect {x: integer, y: integer, w: integer, h: integer}|integer[]

---A point table, named or positional: `{x=, y=}` or `{x, y}`.
---@alias PicoDeckPoint {x: integer, y: integer}|integer[]

---A line-segment table, named or positional: `{x1=, y1=, x2=, y2=}` or `{x1, y1, x2, y2}`.
---@alias PicoDeckLine {x1: integer, y1: integer, x2: integer, y2: integer}|integer[]

---Create a new Sprite object, optionally with an image.
---@param image? PicoDeckImage
---@return PicoDeckSprite
function picocalc.graphics.sprite.new(image) end

---Add a sprite to the global sprite list.
---@param sprite PicoDeckSprite
function picocalc.graphics.sprite.addSprite(sprite) end

---Remove a sprite from the global sprite list.
---@param sprite PicoDeckSprite
function picocalc.graphics.sprite.removeSprite(sprite) end

---Draw every visible sprite with updates enabled, lowest z-index first. No
---callback is called and neither a clear nor a flush is done.
function picocalc.graphics.sprite.update() end

---Return all sprites in the global list.
---@return PicoDeckSprite[]
function picocalc.graphics.sprite.getAllSprites() end

---Return the number of sprites in the global list.
---@return integer
function picocalc.graphics.sprite.spriteCount() end

---Remove all sprites from the global list.
function picocalc.graphics.sprite.removeAll() end

---Remove a list of sprites from the global list.
---@param sprites PicoDeckSprite[]
function picocalc.graphics.sprite.removeSprites(sprites) end

---Call `fn(sprite)` for every sprite in the global list.
---@param fn fun(sprite: PicoDeckSprite)
function picocalc.graphics.sprite.performOnAllSprites(fn) end

---Return the sprites whose collision box contains a point.
---@param x integer
---@param y integer
---@return PicoDeckSprite[]
---@overload fun(point: PicoDeckPoint): PicoDeckSprite[]
function picocalc.graphics.sprite.querySpritesAtPoint(x, y) end

---Return the sprites whose collision box overlaps a rectangle.
---@param x integer
---@param y integer
---@param w integer
---@param h integer
---@return PicoDeckSprite[]
---@overload fun(rect: PicoDeckRect): PicoDeckSprite[]
function picocalc.graphics.sprite.querySpritesInRect(x, y, w, h) end

---Return the sprites whose collision box a line segment touches.
---@param x1 integer
---@param y1 integer
---@param x2 integer
---@param y2 integer
---@return PicoDeckSprite[]
---@overload fun(line: PicoDeckLine): PicoDeckSprite[]
function picocalc.graphics.sprite.querySpritesAlongLine(x1, y1, x2, y2) end

---Return where a line segment first crosses each sprite's collision box.
---@param x1 integer
---@param y1 integer
---@param x2 integer
---@param y2 integer
---@return {sprite: PicoDeckSprite, x: integer, y: integer}[]
---@overload fun(line: PicoDeckLine): {sprite: PicoDeckSprite, x: integer, y: integer}[]
function picocalc.graphics.sprite.querySpriteInfoAlongLine(x1, y1, x2, y2) end

---Accepted but not applied: stores one clip rectangle on every sprite whose
---z-index is in the range.
---@param clip_rect PicoDeckRect All four fields required
---@param z_start integer
---@param z_end integer
---@overload fun(x: integer, y: integer, w: integer, h: integer, z_start: integer, z_end: integer)
function picocalc.graphics.sprite.setClipRectsInRange(clip_rect, z_start, z_end) end

---Accepted but not applied: clears the stored rectangle of every sprite whose
---z-index is in the range.
---@param z_start integer
---@param z_end integer
function picocalc.graphics.sprite.clearClipRectsInRange(z_start, z_end) end

---Add an invisible sprite with no image, collisions on and a `w` by `h` collision
---rectangle at `x, y`: for walls and trigger zones. Raises when the manager is full.
---@param x integer
---@param y integer
---@param w integer
---@param h integer
---@return PicoDeckSprite
---@overload fun(rect: PicoDeckRect): PicoDeckSprite
function picocalc.graphics.sprite.addEmptyCollisionSprite(x, y, w, h) end

---One invisible collision sprite per tile whose index is in wallIDs. Walls past
---the manager's 256 sprites are not made.
---@param tilemap PicoDeckTilemap
---@param wallIDs integer[]
---@param xOffset? integer
---@param yOffset? integer
---@return integer count Wall sprites created
---@return integer skipped Wall tiles left out because the manager was full
function picocalc.graphics.sprite.addWallSprites(tilemap, wallIDs, xOffset, yOffset) end

---Create a sprite with text rendered into it, in the current graphics colour. The
---image is capped at 2048 px.
---@param text string
---@param maxWidth integer Maximum image width in pixels
---@param maxHeight integer Maximum image height in pixels
---@param bgColor? integer RGB565 background (default: the graphics background colour)
---@param font? PicoDeckFont
---@return PicoDeckSprite? sprite `nil` if the image could not be made
function picocalc.graphics.sprite.spriteWithText(text, maxWidth, maxHeight, bgColor, font) end

-- PicoDeckSprite methods

---Set the sprite's image.
---@param image? PicoDeckImage `nil` or nothing clears the image
---@param flip? boolean Horizontal flip
---@param scale? number Only applied when given
---@param scale_y? number Stored when given, not applied: sprites draw at one factor
function PicoDeckSprite:setImage(image, flip, scale, scale_y) end

---Return the sprite's image (the image object itself).
---@return PicoDeckImage?
function PicoDeckSprite:getImage() end

---Add this sprite to the global sprite list. Raises when the manager is full.
function PicoDeckSprite:add() end

---The same as add().
function PicoDeckSprite:addSprite() end

---Remove this sprite from the global sprite list.
function PicoDeckSprite:remove() end

---The same as remove().
function PicoDeckSprite:removeSprite() end

---Move the sprite to absolute coordinates. Positions are whole pixels: a float
---rounds to nearest, so keep a fractional position in your own variable.
---@param x integer
---@param y integer
function PicoDeckSprite:moveTo(x, y) end

---Move the sprite by a relative offset, rounded to whole pixels on each call:
---`moveBy(0.4, 0)` never moves it. For a fractional speed, keep your own float
---position and `moveTo` it.
---@param dx integer
---@param dy integer
function PicoDeckSprite:moveBy(dx, dy) end

---Return the sprite's position.
---@return integer x
---@return integer y
function PicoDeckSprite:getPosition() end

---Set the Z-index, which orders `graphics.sprite.update()`: a lower z draws first.
---@param z integer
function PicoDeckSprite:setZIndex(z) end

---Return the sprite's Z-index.
---@return integer
function PicoDeckSprite:getZIndex() end

---Show or hide the sprite.
---@param visible boolean
function PicoDeckSprite:setVisible(visible) end

---Return `true` if the sprite is visible.
---@return boolean
function PicoDeckSprite:isVisible() end

---Store a centre offset in whole pixels (stored only: drawing does not use it).
---@param cx integer Rounded to an integer (0.5 reads back as 1)
---@param cy integer
function PicoDeckSprite:setCenter(cx, cy) end

---Return the sprite's center point.
---@return integer cx
---@return integer cy
function PicoDeckSprite:getCenter() end

---Return the sprite's center point as a table.
---@return integer[] point `{cx, cy}`: one table, not two values
function PicoDeckSprite:getCenterPoint() end

---Set the sprite's dimensions (bounds only: drawing uses the image's own size).
---@param w integer
---@param h integer
function PicoDeckSprite:setSize(w, h) end

---Return the sprite's dimensions.
---@return integer w
---@return integer h
function PicoDeckSprite:getSize() end

---Set the sprite's scale. Sprites scale uniformly: both axes draw at `scale`.
---@param scale number
---@param scale_y? number Defaults to `scale`. Stored, not applied: sprites draw at one factor
function PicoDeckSprite:setScale(scale, scale_y) end

---Return the sprite's scale factors.
---@return number scale
---@return number scale_y
function PicoDeckSprite:getScale() end

---Scale by a whole number, nearest-neighbour. Also `sprite.scale_nn = n`.
---@param nn integer Positive
function PicoDeckSprite:setScaleNN(nn) end

---Set a per-sprite transparent colour, overriding the global one.
---@param color? integer RGB565; nil or nothing uses the global key
function PicoDeckSprite:setTransparentColor(color) end

---Set the rotation. The angle is in radians.
---@param radians number
---@param scale? number Also sets the scale
---@param scale_y? number Stored, not applied: sprites draw at one factor, as in `setScale`
function PicoDeckSprite:setRotation(radians, scale, scale_y) end

---Return the sprite's rotation angle in radians.
---@return number
function PicoDeckSprite:getRotation() end

---Create a copy of the sprite.
---@return PicoDeckSprite
function PicoDeckSprite:copy() end

---Restrict image blitting to a sub-rect of the source image.
---@param x integer
---@param y integer
---@param w integer
---@param h integer
function PicoDeckSprite:setSourceRect(x, y, w, h) end

---Remove the source-rect restriction.
function PicoDeckSprite:clearSourceRect() end

---Enable or disable automatic updates by `graphics.sprite.update()`.
---@param enabled boolean
function PicoDeckSprite:setUpdatesEnabled(enabled) end

---Return `true` if updates are enabled.
---@return boolean
function PicoDeckSprite:updatesEnabled() end

---Set a user-defined tag value.
---@param tag integer
function PicoDeckSprite:setTag(tag) end

---Return the sprite's tag.
---@return integer
function PicoDeckSprite:getTag() end

---Accepted and ignored (no-op): sprites draw opaque/keyed only.
---@param mode integer
function PicoDeckSprite:setImageDrawMode(mode) end

---Flip the image horizontally. There is no vertical flip.
---@param flip boolean
function PicoDeckSprite:setImageFlip(flip) end

---Return the horizontal flip state.
---@return boolean flip Horizontal flip
function PicoDeckSprite:getImageFlip() end

---Stored but not applied yet (no-op).
---@param ignore boolean
function PicoDeckSprite:setIgnoresDrawOffset(ignore) end

---Accepted but not applied: stores a rectangle getBounds returns.
---@param x integer
---@param y integer
---@param w integer
---@param h integer
---@overload fun(self: PicoDeckSprite, rect: PicoDeckRect)
function PicoDeckSprite:setBounds(x, y, w, h) end

---Return the rectangle `setBounds` stored.
---@return integer x
---@return integer y
---@return integer w
---@return integer h
function PicoDeckSprite:getBounds() end

---Return the rectangle `setBounds` stored, as a table.
---@return { x: integer, y: integer, w: integer, h: integer }
function PicoDeckSprite:getBoundsRect() end

---Accepted but not applied: stores a flag isOpaque returns.
---@param opaque boolean
function PicoDeckSprite:setOpaque(opaque) end

---Return the sprite's opaque flag.
---@return boolean
function PicoDeckSprite:isOpaque() end

---Accepted but not applied: the callback is ignored and never called.
---@param fn function
function PicoDeckSprite:setBackgroundDrawingCallback(fn) end

---Draw this sprite immediately (outside the normal update cycle).
---@param x? integer Defaults to the sprite's x
---@param y? integer Defaults to the sprite's y
function PicoDeckSprite:draw(x, y) end

---Draw this sprite if it is visible and has updates enabled. No callback is called.
function PicoDeckSprite:update() end

---Enable collision detection for `moveWithCollisions` and the `overlappingSprites` calls. Off by default, except for wall and empty collision sprites.
---@param enabled boolean
function PicoDeckSprite:setCollisionsEnabled(enabled) end

---Return `true` if collisions are enabled.
---@return boolean
function PicoDeckSprite:collisionsEnabled() end

---Set the collision rectangle, relative to the sprite's position. In a table, a
---missing `w` or `h` takes the sprite's size.
---@param x integer
---@param y integer
---@param w integer
---@param h integer
---@overload fun(self: PicoDeckSprite, rect: PicoDeckRect)
function PicoDeckSprite:setCollideRect(x, y, w, h) end

---Return the collision rectangle as set: `0, 0, 0, 0` until one is, while the sprite collides at its drawn box.
---@return integer x
---@return integer y
---@return integer w
---@return integer h
function PicoDeckSprite:getCollideRect() end

---Return the absolute collision box: the collide rect, or the drawn box if there
---is none, at the sprite's position.
---@return integer x
---@return integer y
---@return integer w
---@return integer h
function PicoDeckSprite:getCollideBounds() end

---Reset the collision rectangle to the full sprite size.
function PicoDeckSprite:clearCollideRect() end

---Return the sprites in the manager whose collision box overlaps this one's.
---Collisions must be enabled on both sprites; group masks do not filter it.
---@return PicoDeckSprite[]
function PicoDeckSprite:overlappingSprites() end

---Return all pairs of sprites in the manager that overlap, under the same
---conditions as `overlappingSprites`. The sprite it is called on plays no part.
---@return PicoDeckSprite[][] pairs Array of `{sprite1, sprite2}`
function PicoDeckSprite:allOverlappingSprites() end

---Accepted but not applied: drops the sprite's stencil image and stencil pattern.
function PicoDeckSprite:clearStencil() end

---Accepted but not applied: stores an ordered-dither stencil pattern of the given density.
---@param level number 0 (nothing drawn) to 1 (everything drawn); other values clamp
function PicoDeckSprite:setStencilPattern(level) end

---Return `true` if this sprite's image collides with `other` based on alpha masks.
---@param other PicoDeckSprite
---@return boolean
function PicoDeckSprite:alphaCollision(other) end

---Move toward (goalX, goalY), X then Y, stopping at the first sprite in the way
---on each axis, so a fast sprite cannot pass through a wall.
---Returns the actual position reached plus a list of collisions; each
---collision is `{sprite, other, type = 1, normal = {x, y}, touch = {x, y}}`.
---@param goalX integer
---@param goalY integer
---@return integer actualX
---@return integer actualY
---@return table[] collisions
---@overload fun(self: PicoDeckSprite, goal: PicoDeckPoint): integer, integer, table[]
function PicoDeckSprite:moveWithCollisions(goalX, goalY) end

---Always `"slide"`: moveWithCollisions does not call it and it cannot be overridden.
---@return string
function PicoDeckSprite:collisionResponse() end

---Accepted but not applied: keeps a stencil image for the sprite.
---@param image PicoDeckImage
function PicoDeckSprite:setStencilImage(image) end

---Set the groups this sprite belongs to. `moveWithCollisions` passes through a
---sprite when the mover's collides-with mask and the other's group mask are both
---non-zero and share no bit; a mask of 0 (the default) collides with everything.
---@param groups integer Bitmask of groups
function PicoDeckSprite:setGroups(groups) end

---Set which groups this sprite collides with in `moveWithCollisions` (see `setGroups`).
---@param groups integer Bitmask
function PicoDeckSprite:setCollidesWithGroups(groups) end

---The same as `setGroups`.
---@param mask integer
function PicoDeckSprite:setGroupMask(mask) end

---Return the group mask.
---@return integer mask
function PicoDeckSprite:getGroupMask() end

---The same as `setCollidesWithGroups`.
---@param mask integer
function PicoDeckSprite:setCollidesWithGroupsMask(mask) end

---Return the collides-with mask.
---@return integer mask
function PicoDeckSprite:getCollidesWithGroupsMask() end

---Reset the group mask to 0.
function PicoDeckSprite:resetGroupMask() end

---Reset the collides-with mask to 0.
function PicoDeckSprite:resetCollidesWithGroupsMask() end

---Check if a point lies in the sprite's collision box. Collisions need not be enabled.
---@param x integer
---@param y integer
---@return boolean hit
---@overload fun(self: PicoDeckSprite, point: PicoDeckPoint): boolean
function PicoDeckSprite:checkCollisions(x, y) end

---Accepted but not applied: stores a clipping rectangle. For a clip that works, use
---`display.setClipRect` around the draw.
---@param x integer
---@param y integer
---@param w integer
---@param h integer
---@overload fun(self: PicoDeckSprite, rect: PicoDeckRect)
function PicoDeckSprite:setClipRect(x, y, w, h) end

---Accepted but not applied: clears the stored rectangle.
function PicoDeckSprite:clearClipRect() end

---Accepted but not applied: stores a flag `getAlwaysRedraw` returns.
---`graphics.sprite.update()` redraws every sprite anyway.
---@param flag boolean
function PicoDeckSprite:setAlwaysRedraw(flag) end

---Return the flag `setAlwaysRedraw` stored.
---@return boolean
function PicoDeckSprite:getAlwaysRedraw() end

---Accepted but not applied: `graphics.sprite.update()` redraws every sprite anyway.
function PicoDeckSprite:markDirty() end

---Accepted but not applied: there is no partial redraw.
---@param x integer
---@param y integer
---@param width integer
---@param height integer
function PicoDeckSprite:addDirtyRect(x, y, width, height) end

---Accepted but not applied: stores a flag nothing reads. A changed image shows at the next draw.
---@param flag boolean
function PicoDeckSprite:setRedrawsOnImageChange(flag) end

---Assign a tilemap: the sprite renders it instead of an image, its position being
---where the map's top-left corner draws (the opposite sign to `tilemap:draw(scrollX, scrollY)`).
---@param tilemap PicoDeckTilemap|nil `nil` clears it
function PicoDeckSprite:setTilemap(tilemap) end

-- ── Tilemap ─────────────────────────────────────────────────────────────────

---@class picocalc.graphics.tilemap
picocalc.graphics.tilemap = {}

---@class PicoDeckTilemap : userdata
local PicoDeckTilemap = {}

---Create a tilemap from a tileset image cut into `tile_w`×`tile_h` tiles.
---Tile indices are 1-based, row-major across the tileset; 0 = empty tile.
---@param image PicoDeckImage Tileset image
---@param tile_w integer Tile width in pixels
---@param tile_h integer Tile height in pixels
---@return PicoDeckTilemap
function picocalc.graphics.tilemap.new(image, tile_w, tile_h) end

---Allocate the tile grid (in tiles). All cells start as 0 (empty).
---@param w integer Map width in tiles
---@param h integer Map height in tiles
function PicoDeckTilemap:setSize(w, h) end

---Set the tile index at a map position (1-based into the tileset; 0 = empty).
---@param x integer Tile column
---@param y integer Tile row
---@param tile integer Tile index
function PicoDeckTilemap:setTileAtPosition(x, y, tile) end

---Return the tile index at a map position (0 = empty or out of bounds).
---@param x integer Tile column
---@param y integer Tile row
---@return integer tile
function PicoDeckTilemap:getTileAtPosition(x, y) end

---Return the map size in tiles.
---@return integer w
---@return integer h
function PicoDeckTilemap:getSize() end

---Return the tile size in pixels.
---@return integer tile_w
---@return integer tile_h
function PicoDeckTilemap:getTileSize() end

---Return the map size in pixels.
---@return integer width
---@return integer height
function PicoDeckTilemap:getPixelSize() end

---Draw the visible portion of the map at the given pixel scroll offset.
---@param scroll_x? integer
---@param scroll_y? integer
function PicoDeckTilemap:draw(scroll_x, scroll_y) end

-- ── Spritesheet ───────────────────────────────────────────────────────────────

---@class picocalc.graphics.spritesheet
picocalc.graphics.spritesheet = {}

---@class PicoDeckSpritesheet : userdata
local PicoDeckSpritesheet = {}

---Create a spritesheet, optionally with its source image; add frames with `addFrame`.
---@param image? PicoDeckImage
---@return PicoDeckSpritesheet
function picocalc.graphics.spritesheet.new(image) end

---Create a spritesheet from a uniform grid of equal-sized frames.
---@param image PicoDeckImage Source image
---@param cols integer Frames per row
---@param rows integer Rows
---@param frame_w integer Frame width in pixels
---@param frame_h integer Frame height in pixels
---@return PicoDeckSpritesheet
function picocalc.graphics.spritesheet.newGrid(image, cols, rows, frame_w, frame_h) end

---Add a frame (a rectangle of the source image) to the spritesheet.
---@param x integer
---@param y integer
---@param w integer
---@param h integer
---@return integer index Zero-based index of the new frame
function PicoDeckSpritesheet:addFrame(x, y, w, h) end

---Return the number of frames.
---@return integer
function PicoDeckSpritesheet:getFrameCount() end

---Return the bounds of frame `i` (zero-based); nothing when `i` is out of range.
---@param i integer
---@return integer[]? bounds `{x, y, w, h}` in the source image
function PicoDeckSpritesheet:getFrame(i) end

---Return the combined source image.
---@return PicoDeckImage?
function PicoDeckSpritesheet:getImage() end

---Draw frame `i` at (x, y).
---@param i integer Zero-based frame index
---@param x integer
---@param y integer
---@param flip? boolean Horizontal flip
function PicoDeckSpritesheet:drawFrame(i, x, y, flip) end

-- ── AnimationLoop ─────────────────────────────────────────────────────────────

---@class picocalc.graphics.animation
picocalc.graphics.animation = {}

---@class picocalc.graphics.animation.loop
picocalc.graphics.animation.loop = {}

---@class PicoDeckAnimationLoop : userdata
local PicoDeckAnimationLoop = {}

---Create an animation loop over a list of images (whole images, not a spritesheet).
---@param interval_ms? integer Milliseconds per frame (default 100)
---@param frames? PicoDeckImage[] The frame images, in order
---@param looping? boolean Repeat forever (default true)
---@return PicoDeckAnimationLoop
function picocalc.graphics.animation.loop.new(interval_ms, frames, looping) end

---Draw the current frame at (x, y).
---@param x integer
---@param y integer
---@param flip? boolean Horizontal flip
function PicoDeckAnimationLoop:draw(x, y, flip) end

---Advance the animation timer.
function PicoDeckAnimationLoop:update() end

---Return the current frame image.
---@return PicoDeckImage?
function PicoDeckAnimationLoop:image() end

---Return `true` if the loop has at least one frame.
---@return boolean
function PicoDeckAnimationLoop:isValid() end

---Return the current zero-based frame index.
---@return integer
function PicoDeckAnimationLoop:getFrameIndex() end

---Replace the frames and restart at frame 0.
---@param frames? PicoDeckImage[] A list of images; anything else clears the loop
function PicoDeckAnimationLoop:setImageTable(frames) end

---Set the milliseconds per frame.
---@param ms integer
function PicoDeckAnimationLoop:setInterval(ms) end

---Enable or disable looping.
---@param loop boolean
function PicoDeckAnimationLoop:setLooping(loop) end

---Reset to frame 0.
function PicoDeckAnimationLoop:reset() end

-- ── Blinker ───────────────────────────────────────────────────────────────────

---@class picocalc.graphics.animation.blinker
picocalc.graphics.animation.blinker = {}

---@class PicoDeckBlinker : userdata
local PicoDeckBlinker = {}

---Create a blinker (on/off flash timer). Every argument is optional.
---@param on_ms? integer Milliseconds on (default 500)
---@param off_ms? integer Milliseconds off (default 500)
---@param loop? boolean Repeat forever (default true)
---@param cycles? integer With `loop == false`: stop after this many cycles (0 = never)
---@param invert? boolean Start in the off state (currently overridden: `start`/`update` begin "on")
---@return PicoDeckBlinker
function picocalc.graphics.animation.blinker.new(on_ms, off_ms, loop, cycles, invert) end

---Update all blinkers.
function picocalc.graphics.animation.blinker.updateAll() end

---Stop all blinkers.
function picocalc.graphics.animation.blinker.stopAll() end

---Start (or restart) the blinker. Same optional arguments as `blinker.new`;
---any given replace the stored ones.
---@param on_ms? integer Milliseconds on
---@param off_ms? integer Milliseconds off
---@param loop? boolean Repeat forever
---@param cycles? integer With `loop == false`: stop after this many cycles
---@param invert? boolean (currently has no effect: start always begins "on")
function PicoDeckBlinker:start(on_ms, off_ms, loop, cycles, invert) end

---Start looping indefinitely with the stored durations (takes no arguments).
function PicoDeckBlinker:startLoop() end

---Stop the blinker.
function PicoDeckBlinker:stop() end

---Remove from the global blinker list.
function PicoDeckBlinker:remove() end

---Return `true` if the blinker is running.
---@return boolean
function PicoDeckBlinker:isRunning() end

---Advance the blinker timer by the elapsed time. The first call starts a blinker
---that has never been started or stopped.
---@return boolean on Whether it is on; false once stopped or finished, until start()
function PicoDeckBlinker:update() end

-- ── Animator ──────────────────────────────────────────────────────────────────

---@class picocalc.graphics.animation.animator
picocalc.graphics.animation.animator = {}

---@class PicoDeckAnimator : userdata
---@field easingAmplitude number Stored and readable, but no easing curve uses it yet (default 1)
---@field easingPeriod number Stored and readable, but no easing curve uses it yet (default 0)
---@field repeatCount integer Times the animation runs (default 1)
---@field reverses boolean Play back to `from` after reaching `to` (default false)
local PicoDeckAnimator = {}

---Create an Animator that interpolates a value from `from` to `to` over `duration_ms`.
---It starts at once, or after `delay_ms`.
---@param duration_ms integer Duration comes first
---@param from number
---@param to number
---@param easing? string Easing name: "linear" (default), "sineIn", "sineOut", "sineInOut", "quadIn", "quadOut", "quadInOut", "cubicIn", "cubicOut", "cubicInOut" (nil is linear; any other name raises; a function is not accepted)
---@param delay_ms? integer Wait this long before starting
---@return PicoDeckAnimator
function picocalc.graphics.animation.animator.new(duration_ms, from, to, easing, delay_ms) end

---Return the current interpolated value.
---@return number
function PicoDeckAnimator:currentValue() end

---Return the interpolated value at a given elapsed time in milliseconds.
---@param ms integer
---@return number
function PicoDeckAnimator:valueAtTime(ms) end

---Return completion progress in [0, 1].
---@return number
function PicoDeckAnimator:progress() end

---Reset the animation to the start.
---@param duration_ms? integer New duration
function PicoDeckAnimator:reset(duration_ms) end

---Return `true` when the animation has finished.
---@return boolean
function PicoDeckAnimator:ended() end

-- ── Font ──────────────────────────────────────────────────────────────────────

---@class picocalc.graphics.font
picocalc.graphics.font = {}

---@class PicoDeckFont : userdata
local PicoDeckFont = {}

---Create a font, either one of the built-in names or a `.pfn` path.
---A path is sandbox-checked and loaded; the returned object frees its
---loaded slot when garbage-collected. Every font an app loads is also
---freed automatically when the app exits.
---A bare name that is not a built-in raises "no such built-in font"; a
---path-like argument (contains `/` or ends in `.pfn`) raises "access denied",
---"font registry full" or "failed to load font <path>: <reason>".
---@param name_or_path string One of "6x8", "8x12", "scientifica", "scientifica-bold", or a `.pfn` path
---@return PicoDeckFont font Errors (never returns nil) on failure
function picocalc.graphics.font.new(name_or_path) end

---Draw text at (x, y) using this font. bg defaults to BLACK if omitted.
---@param x integer
---@param y integer
---@param text string
---@param fg integer RGB565 foreground colour
---@param bg? integer|false RGB565 background colour; false is transparent
---@return integer width Pixel width of the drawn text
function PicoDeckFont:drawText(x, y, text, fg, bg) end

---Draw text with horizontal alignment.
---@param x integer
---@param y integer
---@param text string
---@param alignment integer 0=left, 1=centre, 2=right
---@param fg integer RGB565
---@param bg? integer|false RGB565; false is transparent
function PicoDeckFont:drawTextAligned(x, y, text, alignment, fg, bg) end

---Word-wrap text within a bounding rect. Wrapping breaks at spaces and uses
---each glyph's real advance, so it works for both monospace and
---proportional fonts.
---@param x integer Rect x
---@param y integer Rect y
---@param w integer Rect width
---@param h integer Rect height
---@param text string
---@param alignment? integer 0=left (default), 1=centre, 2=right
---@param fg? integer RGB565
---@param bg? integer|false RGB565; false is transparent
function PicoDeckFont:drawTextInRect(x, y, w, h, text, alignment, fg, bg) end

---Return the glyph height of this font.
---@return integer
function PicoDeckFont:getHeight() end

---Return the maximum glyph advance of this font in pixels. For a
---proportional font this is the widest glyph, not every glyph's width;
---use getTextWidth to measure a specific string.
---@return integer
function PicoDeckFont:getWidth() end

---Return the pixel width of a string in this font (real per-glyph advances).
---@param text string
---@return integer
function PicoDeckFont:getTextWidth(text) end

---Return the string this font was created with: a built-in name, or the
---`.pfn` path for a loaded font.
---@return string
function PicoDeckFont:getName() end

-- =============================================================================
-- picocalc.gfx3d
-- =============================================================================

---A triangle mesh from `picocalc.gfx3d.newMesh`. It is freed when collected.
---@class PicoDeckMesh : userdata
local PicoDeckMesh = {}

---Return the vertex and triangle counts and the bounding sphere, which culling tests.
---@return integer nverts
---@return integer ntris
---@return number cx
---@return number cy
---@return number cz
---@return number radius
function PicoDeckMesh:getInfo() end

---A textured mesh from `picocalc.gfx3d.newTexturedMesh`. It is freed when collected;
---a scene that draws it keeps it until the next `beginScene()`.
---@class PicoDeckTexturedMesh : userdata
local PicoDeckTexturedMesh = {}

---Return the vertex and triangle counts and the bounding sphere, which culling tests.
---@return integer nverts
---@return integer ntris
---@return number cx
---@return number cy
---@return number cz
---@return number radius
function PicoDeckTexturedMesh:getInfo() end

---A small retained-mode 3D renderer. Coordinates are right-handed with y up, and
---the camera looks along negative z. Angles are radians, colours RGB565.
---@class picocalc.gfx3d
---@field DOUBLE_SIDED integer Draw the triangle's back too, lit as its own side
---@field UNLIT integer Ignore the light: always full colour (flat meshes only)
---@field NO_FOG integer Ignore fog
---@field BLEND integer A textured triangle drawn 50% over what is behind it, such as water (textured meshes only)
picocalc.gfx3d = {}

---Build a mesh.
---@param verts number[] Flat `{x1, y1, z1, x2, y2, z2, ...}`; at most 4096 vertices
---@param tris integer[] Flat 1-based vertex indices, three per triangle, counter-clockwise = front; at most 8192 triangles
---@param colors integer|integer[] One RGB565 colour for every triangle, or one per triangle
---@param flags? integer|integer[] `DOUBLE_SIDED`, `UNLIT` and `NO_FOG` added together, for all triangles or one value per triangle
---@return PicoDeckMesh
function picocalc.gfx3d.newMesh(verts, tris, colors, flags) end

---Add a texture to this app's renderer, copying its texels. A textured pixel is the
---texel times the vertex colour, where a channel at its maximum in both means x1.5.
---@param lgW integer Width 2^lgW texels, 0-10
---@param lgH integer Height 2^lgH texels, 0-10
---@param nmips integer Levels: 1, or more, each half the last (at most min(lgW, lgH) + 1)
---@param pixels string Every level's texels, row by row, two bytes each, little-endian RGB565 (`img:getPixels`' format)
---@return integer slot The texture's slot, from 0; at most 64 textures
function picocalc.gfx3d.addTexture(lgW, lgH, nmips, pixels) end

---Offset a texture by `du`, `dv` repeats when the scene is drawn. It replaces the last
---offset rather than adding to it: to move water, pass a total that grows each frame.
---@param slot integer
---@param du number
---@param dv number
function picocalc.gfx3d.scrollTexture(slot, du, dv) end

---Build a textured mesh, copying the arrays.
---@param desc {xyz: number[], uv: number[], color: integer|integer[], idx: integer[], tex: integer|integer[], flags?: integer|integer[]} `xyz` 3 and `uv` 2 numbers per vertex (uv in texture repeats); `color` one RGB565 per vertex, or one for all; `idx` 1-based, three per triangle, counter-clockwise = front; `tex` a slot per triangle, or one for all; `flags` `BLEND`, `DOUBLE_SIDED` and `NO_FOG` added together, per triangle or one for all. At most 4096 vertices and 8192 triangles
---@return PicoDeckTexturedMesh
function picocalc.gfx3d.newTexturedMesh(desc) end

---Fill the background with a texture instead of sky bands or the clear colour, a texel
---per pixel with no colour multiplied, scrolling with yaw and pitch.
---`setSkyImage(nil)` turns it off.
---@param slot integer
---@param horizonRow integer The texture's first row below the horizon, 0 to its height
---@overload fun(off?: nil)
function picocalc.gfx3d.setSkyImage(slot, horizonRow) end

---Limit the rows the sky or the clear colour fills at `endScene()`, inclusive. Rows
---that hold the viewport are the default.
---@param y0 integer
---@param y1 integer
function picocalc.gfx3d.setSkyRows(y0, y1) end

---Reflect what is drawn from now on in the plane y = `planeY`, until it is turned off.
---@param on boolean
---@param planeY? number Default 0
function picocalc.gfx3d.setMirror(on, planeY) end

---Fog sprites too (off by default): each mixes towards the fog colour by its depth.
---@param on boolean
function picocalc.gfx3d.setSpriteFog(on) end

---Set the screen rectangle the scene is drawn into. It is clipped to the screen, and
---it is an error if nothing is left.
---@param x integer
---@param y integer
---@param w integer
---@param h integer
function picocalc.gfx3d.setViewport(x, y, w, h) end

---Set the vertical field of view and the near and far planes.
---@param fovY number 0.01-3.0 radians
---@param near number Above 0
---@param far number Above `near`
function picocalc.gfx3d.setProjection(fovY, near, far) end

---Place the camera from a position and angles.
---@param x number
---@param y number
---@param z number
---@param yaw number Positive turns left
---@param pitch number Positive looks up
---@param roll number Positive banks left
function picocalc.gfx3d.setCamera(x, y, z, yaw, pitch, roll) end

---Place the camera at `e` looking at `t`. Raises when `e` equals `t`, or when `u` is
---parallel to the view direction.
---@param ex number
---@param ey number
---@param ez number
---@param tx number
---@param ty number
---@param tz number
---@param ux? number Up direction (default 0, 1, 0): tilting it rolls the camera
---@param uy? number
---@param uz? number
function picocalc.gfx3d.lookAt(ex, ey, ez, tx, ty, tz, ux, uy, uz) end

---Set the direction towards the light and the ambient level. Raises on a zero direction.
---@param dx number
---@param dy number
---@param dz number
---@param ambient? number Clamped to 0-1 (default 0.25)
function picocalc.gfx3d.setLight(dx, dy, dz, ambient) end

---Blend each face towards `color`, linearly from depth `near` to depth `far`.
---`setFog(nil)` turns fog off. Raises unless `0 <= near < far`.
---@param near number
---@param far number
---@param color integer RGB565
---@overload fun(off?: nil)
function picocalc.gfx3d.setFog(near, far, color) end

---Fill the viewport before drawing with colour bands parallel to the horizon.
---`setSky(nil)` turns it off. A band covers from its angle up to the next band's.
---@param bands? {[1]: number, [2]: integer}[] 1-8 `{angle, color}` pairs, elevation angles in radians increasing within +-89 degrees
function picocalc.gfx3d.setSky(bands) end

---Start a frame. The viewport is filled at `endScene()`, with the sky if one is set,
---otherwise with `clearColor` if one is given.
---@param clearColor? integer RGB565
function picocalc.gfx3d.beginScene(clearColor) end

---Draw one instance of a mesh at a position and rotation. Raises outside
---`beginScene()`/`endScene()`.
---@param mesh PicoDeckMesh
---@param x number
---@param y number
---@param z number
---@param yaw number
---@param pitch number
---@param roll number
---@param scale? number Default 1; must be positive
---@param bias? number World units added to the depth used for ordering (default 0): positive draws it behind
---@param sortAsOne? boolean Order the whole instance by the depth of its origin, for props that sit on long triangles
function picocalc.gfx3d.draw(mesh, x, y, z, yaw, pitch, roll, scale, bias, sortAsOne) end

---Like `draw`, but oriented by a forward vector (the model's -z points along it) and
---an up vector. Raises when either is zero, or when they are parallel.
---@param mesh PicoDeckMesh
---@param x number
---@param y number
---@param z number
---@param fx number
---@param fy number
---@param fz number
---@param ux number
---@param uy number
---@param uz number
---@param scale? number Default 1; must be positive
---@param bias? number Default 0
---@param sortAsOne? boolean
function picocalc.gfx3d.drawBasis(mesh, x, y, z, fx, fy, fz, ux, uy, uz, scale, bias, sortAsOne) end

---Draw every mesh in `list` as it is, in world coordinates with no transform: one
---call costs far less than a `draw` per mesh. Raises on an element that is not a mesh.
---@param list PicoDeckMesh[]
---@param bias? number Depth bias for every mesh (default 0)
---@param start? integer The first index drawn, 1 to `#list`; the rest wrap round (default 1)
function picocalc.gfx3d.drawList(list, bias, start) end

---Draw distant scenery centred on the camera: it turns with the camera but never moves
---with it, is never fogged or far-clipped, and is drawn before everything else.
---@param mesh PicoDeckMesh
function picocalc.gfx3d.drawBackground(mesh) end

---Draw a camera-facing image centred at `(x, y, z)`, sorted with the triangles. The
---image's transparent colour is honoured, and it stays alive until the next `beginScene()`.
---@param image PicoDeckImage
---@param x number
---@param y number
---@param z number
---@param size number World units tall; must be positive
---@param sx? integer Source rect x (default 0)
---@param sy? integer Source rect y (default 0)
---@param sw? integer Source rect width (default: the rest of the image)
---@param sh? integer Source rect height (default: the rest of the image)
---@param bias? number Default 0
function picocalc.gfx3d.drawSprite(image, x, y, z, size, sx, sy, sw, sh, bias) end

---Draw one instance of a textured mesh, as `draw` does a mesh. The scene keeps the
---mesh until the next `beginScene()`. Raises outside `beginScene()`/`endScene()`.
---@param mesh PicoDeckTexturedMesh
---@param x number
---@param y number
---@param z number
---@param yaw number
---@param pitch number
---@param roll number
---@param scale? number Default 1; must be positive
---@param bias? number World units added to the depth used for ordering (default 0): positive draws it behind
function picocalc.gfx3d.drawTextured(mesh, x, y, z, yaw, pitch, roll, scale, bias) end

---Fill the viewport (sky or clear colour) and draw everything, far to near, into the
---back buffer. Call `display.flush()` afterwards as usual.
function picocalc.gfx3d.endScene() end

---Return a world point's position on screen, or `nil` if it is behind the near plane.
---@param x number
---@param y number
---@param z number
---@return number? sx `nil` alone when behind the near plane
---@return number sy
---@return number depth
function picocalc.gfx3d.project(x, y, z) end

---Return a table describing the last frame.
---@param t? table A table to fill and return instead of a new one, so a per-frame call allocates nothing
---@return {tris_in: integer, culled: integer, clipped: integer, drawn: integer, sprites: integer, overflow: integer, us_geom: integer, us_raster: integer}
function picocalc.gfx3d.getStats(t) end

-- =============================================================================
-- picocalc.video  (MJPEG AVI playback)
-- =============================================================================

---@class picocalc.video
picocalc.video = {}

---@class PicoDeckVideoPlayer : userdata
local PicoDeckVideoPlayer = {}

---Create a new video player. Freed by the garbage collector when unreferenced.
---Not in the simulator, which has no decoder: it returns `nil, errstr` there.
---@return PicoDeckVideoPlayer? player
---@return string? error
function picocalc.video.player() end

---Load an MJPEG AVI file.
---@param path string
---@return boolean ok `false` if the file cannot be used
---@return string? error `"access denied"` outside the sandbox; otherwise none
function PicoDeckVideoPlayer:load(path) end

---Start playback. Raises the clock to 300 MHz and disconnects WiFi until `stop()`
---or the player is collected.
function PicoDeckVideoPlayer:play() end

---Pause playback.
function PicoDeckVideoPlayer:pause() end

---Resume after pause.
function PicoDeckVideoPlayer:resume() end

---Stop playback, put the clock back as it was and reconnect WiFi if it was up.
function PicoDeckVideoPlayer:stop() end

---Decode the next frame if one is due. Call it on every pass of your loop. With
---auto-flush on, do not also call `display.flush()`: that flickers.
---@return boolean decoded `true` only on a pass that decoded a frame; `false` between frames too, so use `isPlaying()` to see whether it still plays
function PicoDeckVideoPlayer:update() end

---Seek to a specific frame index. Clamps to the file and never wraps: seeking
---to/past the last frame ends the video on the next update (hold or loop).
---A seek while paused presents the target frame immediately; a seek after
---the end restarts playback from the target.
---@param frame integer
function PicoDeckVideoPlayer:seek(frame) end

---Seek to an absolute time in milliseconds (same clamping rules as `seek`).
---@param ms integer
function PicoDeckVideoPlayer:seekMs(ms) end

---Seek relative to the current position (negative = backwards). Clamps at both ends.
---@param delta_ms integer
function PicoDeckVideoPlayer:seekRelativeMs(delta_ms) end

---Total number of video frames.
---@return integer
function PicoDeckVideoPlayer:getFrameCount() end

---Total duration in milliseconds.
---@return integer
function PicoDeckVideoPlayer:getDurationMs() end

---Position of the frame currently on screen, in milliseconds.
---@return integer
function PicoDeckVideoPlayer:getPositionMs() end

---`true` once playback reached the last frame with looping off. The last frame
---stays on screen; `play()` or `resume()` replays from the start.
---@return boolean
function PicoDeckVideoPlayer:hasEnded() end

---Enable/disable the built-in progress OSD (bar + elapsed/total time drawn over
---the bottom of the video). On by default. It appears on play/pause/seek, hides
---after the timeout while playing, and stays while paused or ended.
---@param enabled boolean
function PicoDeckVideoPlayer:setOSD(enabled) end

---Show the OSD now and restart its hide timer.
function PicoDeckVideoPlayer:showOSD() end

---Set how long the OSD stays visible while playing (default 3000 ms).
---@param ms integer
function PicoDeckVideoPlayer:setOSDTimeout(ms) end

---`true` while playing.
---@return boolean
function PicoDeckVideoPlayer:isPlaying() end

---`true` while paused.
---@return boolean
function PicoDeckVideoPlayer:isPaused() end

---Return the video frame rate.
---@return number fps
function PicoDeckVideoPlayer:getFPS() end

---Return the video dimensions.
---@return integer width
---@return integer height
function PicoDeckVideoPlayer:getSize() end

---Return metadata and playback state.
---@return { width: integer, height: integer, frames: integer, current_frame: integer, dropped_frames: integer, has_audio: boolean, duration_ms: integer, position_ms: integer, ended: boolean, fps: number }
function PicoDeckVideoPlayer:getInfo() end

---Return `true` if the loaded AVI file contains an MP3 audio track.
---@return boolean
function PicoDeckVideoPlayer:hasAudio() end

---Set the audio volume (0–100). The player keeps it: set it before or after
---`play()`; it holds across loops, seeks, mute and `load()`.
---@param vol integer 0–100
function PicoDeckVideoPlayer:setVolume(vol) end

---Return the current volume.
---@return integer
function PicoDeckVideoPlayer:getVolume() end

---Mute or unmute the audio (the video still plays).
---@param muted boolean
function PicoDeckVideoPlayer:setMuted(muted) end

---Return the current mute state.
---@return boolean
function PicoDeckVideoPlayer:isMuted() end

---Enable/disable looping (default off: the last frame is held and `hasEnded()` turns true).
---@param loop boolean
function PicoDeckVideoPlayer:setLoop(loop) end

---If `true` (default), the player presents each frame itself, at the next
---`update()`. If `false`, call `display.flush()` once per decoded frame: only
---when `update()` returned `true`.
---@param af boolean
function PicoDeckVideoPlayer:setAutoFlush(af) end

---Return the number of frames dropped since last `resetStats()`.
---@return integer
function PicoDeckVideoPlayer:getDroppedFrames() end

---Reset dropped-frame counter.
function PicoDeckVideoPlayer:resetStats() end

-- (Resources are freed by the garbage collector — there is no destroy() method.)

-- =============================================================================
-- picocalc.game  (camera, scene manager, save files)
-- =============================================================================

---@class picocalc.game
picocalc.game = {}

-- ── Camera ────────────────────────────────────────────────────────────────────

---@class picocalc.game.camera
picocalc.game.camera = {}

---@class PicoDeckCamera : userdata
local PicoDeckCamera = {}

---Create a new Camera at (0, 0) with zoom 1.0.
---@return PicoDeckCamera
function picocalc.game.camera.new() end

---Set the camera position: the world point to show at the centre of the screen.
---@param x number
---@param y number
function PicoDeckCamera:setPosition(x, y) end

---Move the camera by a relative offset.
---@param dx number
---@param dy number
function PicoDeckCamera:move(dx, dy) end

---Return the camera position in world coordinates.
---@return number x
---@return number y
function PicoDeckCamera:getPosition() end

---Set the camera zoom factor. It scales what `getOffset` and the conversions
---return: the drawing, and any scaling of it, is yours.
---@param zoom number Clamped to 0.1-10
function PicoDeckCamera:setZoom(zoom) end

---Return the current zoom factor.
---@return number
function PicoDeckCamera:getZoom() end

---Follow a world position: `update(dt)` eases the camera towards it. Call it
---again each frame to track a moving object.
---@param x number
---@param y number
---@param lag? number Smoothing time constant in seconds (default 0.15)
function PicoDeckCamera:setTarget(x, y, lag) end

---Clear the follow target.
function PicoDeckCamera:clearTarget() end

---Constrain the camera. The arguments are two corners, not a size.
---@param min_x number
---@param min_y number
---@param max_x number
---@param max_y number
function PicoDeckCamera:setBounds(min_x, min_y, max_x, max_y) end

---Remove world bounds.
function PicoDeckCamera:clearBounds() end

---Return the world bounds as `min_x, min_y, max_x, max_y`; nothing at all when
---the camera is unbounded.
---@return number? min_x
---@return number min_y
---@return number max_x
---@return number max_y
function PicoDeckCamera:getBounds() end

---Apply a full-screen shake effect. The duration counts down in the `dt`
---passed to `update(dt)`, so it is in seconds when `dt` is.
---@param amplitude number Pixels of shake
---@param duration number
function PicoDeckCamera:shake(amplitude, duration) end

---Apply a horizontal shake.
---@param amplitude number
---@param duration number In `update(dt)` units (seconds)
function PicoDeckCamera:shakeX(amplitude, duration) end

---Apply a vertical shake.
---@param amplitude number
---@param duration number In `update(dt)` units (seconds)
function PicoDeckCamera:shakeY(amplitude, duration) end

---Cancel an active shake.
function PicoDeckCamera:stopShake() end

---Convert world-space coordinates to screen-space.
---@param wx number
---@param wy number
---@return integer sx
---@return integer sy
function PicoDeckCamera:worldToScreen(wx, wy) end

---Convert screen-space coordinates to world-space.
---@param sx number
---@param sy number
---@return number wx
---@return number wy
function PicoDeckCamera:screenToWorld(sx, sy) end

---Update camera position (advances follow target, shake, etc.).
---@param dt number Seconds since the last update
function PicoDeckCamera:update(dt) end

---Return the screen position of world (0, 0), with the camera position, zoom
---and shake folded in: screen = world * zoom + offset (whole pixels).
---@return integer ox
---@return integer oy
function PicoDeckCamera:getOffset() end

-- ── Scene manager ─────────────────────────────────────────────────────────────

---@class picocalc.game.scene
picocalc.game.scene = {}

---A plain table with up to four functions. They are called with no `self`:
---write `function play.update(dt)`, not `function play:update(dt)`. An error in
---one stops the app like any other Lua error. Nothing runs at Exit App, so save
---when data changes rather than in `exit()`.
---@class PicoDeckScene
---@field update? fun(dt: number)
---@field draw? fun()
---@field enter? fun() Runs again when a `pop` reveals the scene
---@field exit? fun() Runs when `switch` or `pop` leaves the scene

---Create a new, empty scene: the same as `{}`.
---@return PicoDeckScene
function picocalc.game.scene.new() end

---Add a scene to the manager (does not make it active). At most 16 scenes, and
---names of up to 63 bytes. An existing name is replaced, on the stack too.
---@param name string
---@param scene PicoDeckScene
function picocalc.game.scene.add(name, scene) end

---Remove a named scene, and take it off the stack with no `exit()`.
---@param name string
function picocalc.game.scene.remove(name) end

---Return `true` if a scene with the given name is registered.
---@param name string
---@return boolean
function picocalc.game.scene.has(name) end

---Switch immediately to a named scene (calls `exit()` on current, `enter()` on next).
---@param name string
function picocalc.game.scene.switch(name) end

---Push a scene on the stack (at most 4 deep) and call its `enter()`. The scene
---below gets no `exit()` and stops running: only the top scene updates and draws.
---@param name string
function picocalc.game.scene.push(name) end

---Pop the top scene (`exit()`) and return to the previous one, whose `enter()`
---runs again. Popping the last scene raises an error.
function picocalc.game.scene.pop() end

---Return the current scene's name, as `switch` takes it.
---@return string?
function picocalc.game.scene.getCurrent() end

---Call `update(dt)` on the current scene.
---@param dt? number Seconds (default 0.016)
function picocalc.game.scene.update(dt) end

---Call `draw()` on the current scene.
function picocalc.game.scene.draw() end

---Create an object pool, up to 8 per app. Each call makes a new one. An error
---in the factory is raised from `acquire` and `prewarm`.
---@param name string A label: it becomes the table's `name` field
---@param factory fun(): any Factory function for new objects
---@return PicoDeckObjectPool pool
function picocalc.game.scene.objectPool(name, factory) end

---Holds up to 64 idle objects.
---@class PicoDeckObjectPool
---@field name string
local PicoDeckObjectPool = {}

---Take the most recently released object, or call the factory for a new one.
---@return any
function PicoDeckObjectPool:acquire() end

---Return an object for reuse. With 64 idle already, it is dropped.
---@param obj any
function PicoDeckObjectPool:release(obj) end

---Add `count` new idle objects (at most 64, and stopping when the pool is full).
---@param count integer
function PicoDeckObjectPool:prewarm(count) end

---Discard every idle object.
function PicoDeckObjectPool:clear() end

---Set a global value accessible to all scenes.
---@param key string
---@param value any
function picocalc.game.scene.setGlobal(key, value) end

---Get a global value.
---@param key string
---@return any
function picocalc.game.scene.getGlobal(key) end

---Clear all global values.
function picocalc.game.scene.clearGlobals() end

-- ── Save files ────────────────────────────────────────────────────────────────

---Per-app save slots, one JSON file each at `/data/<app id>/saves/<key>.json`.
---Keys are 1-128 bytes of `[A-Za-z0-9._-]`, contain no `..` and do not start
---with `.`; any other key is refused. A slot left in the old shared
---`/saves/<key>.json` is copied (never moved) into an app's slot the first
---time that app reads the key with `get`/`exists`.
---@class picocalc.game.save
picocalc.game.save = {}

---Write a table (nested tables, strings, numbers, booleans) to slot `key`.
---@param key string
---@param value table
---@return boolean ok
---@return string? err  "invalid save name" or an I/O error
function picocalc.game.save.set(key, value) end

---Read slot `key`; nil if it is missing, corrupt or `key` is invalid.
---@param key string
---@return table?
function picocalc.game.save.get(key) end

---Return `true` if slot `key` exists.
---@param key string
---@return boolean
function picocalc.game.save.exists(key) end

---Delete slot `key`; returns false if it did not exist or `key` is invalid.
---@param key string
---@return boolean
function picocalc.game.save.delete(key) end

---Return the names of this app's saved slots.
---@return string[]
function picocalc.game.save.list() end

-- =============================================================================
-- picocalc.terminal  (in-app virtual terminal widget)
-- =============================================================================

---@class picocalc.terminal
picocalc.terminal = {}

---@class PicoDeckTerminal : userdata
local PicoDeckTerminal = {}

---Create a terminal widget with `cols` × `rows` characters and `scrollback_lines` of history.
---A terminal of up to 22 rows draws from y = 28; a taller one moves up to fit.
---@param cols? integer 1-53 (default 53)
---@param rows? integer 1-26 (default 26)
---@param scrollback_lines? integer At most 5000; zero or less means the default, 1000
---@return PicoDeckTerminal
function picocalc.terminal.new(cols, rows, scrollback_lines) end

---Write a UTF-8 string (with ANSI escape codes) to the terminal.
---@param text string
function PicoDeckTerminal:write(text) end

---Clear all terminal content.
function PicoDeckTerminal:clear() end

---Move the cursor to (x, y) (0-based, column × row).
---@param x integer
---@param y integer
function PicoDeckTerminal:setCursor(x, y) end

---Return the current cursor position.
---@return integer x
---@return integer y
function PicoDeckTerminal:getCursor() end

---Set foreground and background colours.
---@param fg integer RGB565
---@param bg integer RGB565
function PicoDeckTerminal:setColors(fg, bg) end

---Return the current foreground and background colours.
---@return integer fg
---@return integer bg
function PicoDeckTerminal:getColors() end

---Shift the grid's contents, destructively: positive moves them up, the top rows
---going into the scrollback; negative moves them down, the bottom rows being lost.
---To look back without changing anything, use `setScrollbackOffset`.
---@param lines integer
function PicoDeckTerminal:scroll(lines) end

---Render the full terminal to the display.
function PicoDeckTerminal:render() end

---Render only dirty rows to the display, or everything if a `flush()` has swapped
---the framebuffers since the last render. Partial with `display.flushRows`.
function PicoDeckTerminal:renderDirty() end

---Return the total number of columns in the terminal grid.
---@return integer
function PicoDeckTerminal:getCols() end

---Return the total number of rows in the terminal grid.
---@return integer
function PicoDeckTerminal:getRows() end

---Show or hide the cursor. One setting shared by every terminal.
---@param visible boolean
function PicoDeckTerminal:setCursorVisible(visible) end

---Enable or disable cursor blinking. One setting shared by every terminal.
---@param blink boolean
function PicoDeckTerminal:setCursorBlink(blink) end

---Select the font for this terminal.
---@param name string `"scientifica"` or `"scientifica_bold"`
function PicoDeckTerminal:setFont(name) end

---Return the current font name.
---@return string name
function PicoDeckTerminal:getFont() end

---Mark all cells as dirty (forces a full re-render on next `renderDirty`).
function PicoDeckTerminal:markAllDirty() end

---Return `true` if all cells are dirty.
---@return boolean
function PicoDeckTerminal:isFullDirty() end

---Return the first and last dirty row indices.
---@return integer first
---@return integer last
function PicoDeckTerminal:getDirtyRange() end

---Return the number of lines in the scrollback buffer.
---@return integer
function PicoDeckTerminal:getScrollbackCount() end

---Return scrollback line `line` (1-based) as a plain string: characters only, no
---colours. Raises if `line` is out of range.
---@param line integer
---@return string
function PicoDeckTerminal:getScrollbackLine(line) end

---Return the current scrollback display offset.
---@return integer
function PicoDeckTerminal:getScrollbackOffset() end

---View the text `offset` lines back from the live grid (0 = live).
---@param offset integer
function PicoDeckTerminal:setScrollbackOffset(offset) end

---Block until any key is pressed (system menu, HTTP callbacks etc. stay responsive).
function PicoDeckTerminal:waitForAnyKey() end

---Block until a specific key is pressed. Returns the button mask.
---@param key string Key name: `"enter"`, `"left"`, `"right"`, `"up"`, `"down"`, `"esc"`, `"f1"`–`"f5"`, `"tab"`, `"backspace"`
---@return integer button_mask
function PicoDeckTerminal:waitForKey(key) end

---The buttons that went down at the last `input.update()`, or `nil`. Does not poll.
---@return integer?
function PicoDeckTerminal:readKey() end

---The character of the last `input.update()`, or `nil`. Does not poll.
---@return string?
function PicoDeckTerminal:readChar() end

---Block until an ASCII character is typed. Returns the character.
---@return string
function PicoDeckTerminal:waitForChar() end

---Enable or disable line-number gutter.
---@param enabled boolean
function PicoDeckTerminal:setLineNumbers(enabled) end

---Set the starting line number displayed in the gutter.
---@param start integer
function PicoDeckTerminal:setLineNumberStart(start) end

---Set the width of the line-number gutter in characters.
---@param cols integer
function PicoDeckTerminal:setLineNumberCols(cols) end

---Set line-number gutter colours.
---@param fg integer RGB565
---@param bg integer RGB565
function PicoDeckTerminal:setLineNumberColors(fg, bg) end

---Return the number of content columns (total columns minus gutter width).
---@return integer
function PicoDeckTerminal:getContentCols() end

---Enable or disable the scrollbar.
---@param enabled boolean
function PicoDeckTerminal:setScrollbar(enabled) end

---Set scrollbar colours.
---@param bg integer RGB565 track colour
---@param thumb integer RGB565 thumb colour
function PicoDeckTerminal:setScrollbarColors(bg, thumb) end

---Set scrollbar width in pixels.
---@param width integer
function PicoDeckTerminal:setScrollbarWidth(width) end

---Update scrollbar thumb position.
---@param total_lines integer Total document line count
---@param scroll_position integer Current top-visible line
function PicoDeckTerminal:setScrollInfo(total_lines, scroll_position) end

---Enable or disable visual word-wrap (content is not modified).
---@param enabled boolean
function PicoDeckTerminal:setWordWrap(enabled) end

---Set the column at which visual word-wrap breaks.
---@param column integer
function PicoDeckTerminal:setWordWrapColumn(column) end

---Show or hide the wrap-continuation indicator.
---@param enabled boolean
function PicoDeckTerminal:setWrapIndicator(enabled) end

---Return the current word-wrap state.
---@return boolean enabled
function PicoDeckTerminal:getWordWrap() end

---Return the number of visual (wrapped) rows the current content occupies.
---@return integer rows
function PicoDeckTerminal:getVisualRowCount() end

---Place the terminal between two pixel rows of the screen. Row 0 of the grid draws
---at `y_start`; a row that does not fully fit above `y_end` is not drawn.
---@param y_start integer First pixel row to draw on (below 0 reads as 0)
---@param y_end integer The pixel row below the last one to draw on (above 320 reads as 320). If it is not below `y_start`, the call changes nothing
function PicoDeckTerminal:setRenderBounds(y_start, y_end) end

---Set the character at column `x`, row `y` (0-based). Out-of-bounds coordinates are ignored.
---@param x integer Column
---@param y integer Row
---@param ch string Only its first byte is used
function PicoDeckTerminal:setCell(x, y, ch) end

---Return the character at column `x`, row `y` as a one-character string; `" "` for
---out-of-bounds coordinates or empty cells.
---@param x integer Column
---@param y integer Row
---@return string ch
function PicoDeckTerminal:getCell(x, y) end

---Set the foreground and background colours of a single cell. Marks the row dirty.
---@param x integer Column
---@param y integer Row
---@param fg integer RGB565
---@param bg integer RGB565
function PicoDeckTerminal:setCellColors(x, y, fg, bg) end

---Batch-set foreground and background colours for a range of cells in row `y`.
---Marks the row dirty.
---@param y integer Row
---@param fgTable integer[] RGB565 foreground colours
---@param bgTable integer[] RGB565 background colours
---@param startX? integer First column (default 0)
---@param count? integer Cells to set (default: all columns)
function PicoDeckTerminal:setRowColors(y, fgTable, bgTable, startX, count) end

-- =============================================================================
-- picocalc.crypto  (hashing, symmetric encryption, key exchange)
-- =============================================================================

---@class picocalc.crypto
picocalc.crypto = {}

---@class PicoDeckAesCtr : userdata
local PicoDeckAesCtr = {}

---@class PicoDeckEcdh : userdata
local PicoDeckEcdh = {}

---Compute SHA-256. Returns a 32-byte binary string.
---@param data string
---@return string hash
function picocalc.crypto.sha256(data) end

---Compute SHA-1. Returns a 20-byte binary string.
---@param data string
---@return string hash
function picocalc.crypto.sha1(data) end

---Compute the SHA-256 of a file, streamed from the SD card (never loaded
---whole into memory). Returns a 64-character lowercase hex digest (not a
---binary string, unlike `sha256`), or `nil, error` if the file cannot be read.
---@param path string
---@return string? hex
---@return string? error
function picocalc.crypto.sha256File(path) end

---Compute HMAC-SHA256. Returns a 32-byte binary string.
---@param key string
---@param data string
---@return string mac
function picocalc.crypto.hmacSHA256(key, data) end

---Compute HMAC-SHA1. Returns a 20-byte binary string.
---@param key string
---@param data string
---@return string mac
function picocalc.crypto.hmacSHA1(key, data) end

---Generate `n` cryptographically random bytes (max 4096).
---@param n integer
---@return string bytes
function picocalc.crypto.randomBytes(n) end

---SSH key derivation (RFC 4253 §7.2). Returns `needed_len` derived bytes.
---@param K_mpint string Shared secret as an SSH mpint
---@param H string Exchange hash
---@param session_id string Session ID
---@param letter string Single-character key type (`"A"` – `"F"`)
---@param needed_len integer Number of output bytes required
---@return string derived
function picocalc.crypto.deriveKey(K_mpint, H, session_id, letter, needed_len) end

---Create an AES-CTR context. `key` must be 16 or 32 bytes; `iv` must be 16 bytes.
---@param key string AES key (16 or 32 bytes)
---@param iv string Initial counter/nonce (16 bytes)
---@return PicoDeckAesCtr
function picocalc.crypto.aes_ctr_new(key, iv) end

---Create an X25519 ECDH key-exchange context.
---@return PicoDeckEcdh
function picocalc.crypto.ecdh_x25519_new() end

---Create a P-256 ECDH key-exchange context.
---@return PicoDeckEcdh
function picocalc.crypto.ecdh_p256_new() end

---Verify an RSA PKCS#1 v1.5 signature over a SHA-256 hash. Returns `true` if valid.
---Raises if `hash` is not exactly 32 bytes; malformed or mismatched keys and signatures return `false`.
---@param pubkey string RSA public key in SSH wire format: string("ssh-rsa") + mpint(e) + mpint(n)
---@param sig string Raw PKCS#1 v1.5 signature bytes, exactly the modulus length (not the SSH signature wrapper)
---@param hash string 32-byte SHA-256 hash of the signed data
---@return boolean valid
function picocalc.crypto.rsaVerify(pubkey, sig, hash) end

---Verify an ECDSA P-256 signature over a SHA-256 hash. Returns `true` if valid.
---Raises if `hash` is not exactly 32 bytes; malformed or mismatched keys and signatures return `false`.
---@param pubkey string P-256 public key in SSH wire format: string("ecdsa-sha2-nistp256") + string("nistp256") + string(Q), Q the 65-byte uncompressed point
---@param sig string The inner signature blob mpint(r) + mpint(s), without the outer algorithm-name wrapper
---@param hash string 32-byte SHA-256 hash of the signed data
---@return boolean valid
function picocalc.crypto.ecdsaP256Verify(pubkey, sig, hash) end

-- PicoDeckAesCtr methods

---Encrypt or decrypt `input` (XOR stream cipher — same operation in both directions).
---@param input string
---@return string output
function PicoDeckAesCtr:update(input) end

---Release the AES context. Also called by the GC.
function PicoDeckAesCtr:free() end

-- PicoDeckEcdh methods

---Return the public key bytes for this key-exchange context
---(32 bytes for X25519; 65-byte uncompressed point for P-256).
---@return string pubkey
function PicoDeckEcdh:getPublicKey() end

---Compute the shared secret from the peer's public key.
---Returns `nil, error` on failure.
---@param remote_pubkey string Peer's public key bytes
---@return string? shared_secret
---@return string? error
function PicoDeckEcdh:computeShared(remote_pubkey) end

---Release the ECDH context. Also called by the GC.
function PicoDeckEcdh:free() end

-- =============================================================================
-- picocalc.modplayer  (MOD tracker music)
-- =============================================================================

---@class picocalc.modplayer
picocalc.modplayer = {}

---@class PicoDeckModPlayer : userdata
local PicoDeckModPlayer = {}

---Return the MOD player handle. There is one player: while a handle is
---alive, `create()` returns that same handle (untouched); once every
---reference is dropped it is collected and the next `create()` makes a
---fresh one.
---@return PicoDeckModPlayer? player
---@return string? error
function picocalc.modplayer.create() end

---Load a .mod file (at most 512 KB). XM, S3M and IT are not supported.
---@param path string
---@return boolean ok
---@return string? error `"access denied"` outside the sandbox; otherwise none
function PicoDeckModPlayer:load(path) end

---Start playback.
---@param loop? boolean Loop when the song ends (default false)
function PicoDeckModPlayer:play(loop) end

---Stop playback.
function PicoDeckModPlayer:stop() end

---Pause playback.
function PicoDeckModPlayer:pause() end

---Resume after pause.
function PicoDeckModPlayer:resume() end

---Return `true` while playing.
---@return boolean
function PicoDeckModPlayer:isPlaying() end

---Set volume.
---@param vol integer 0–100
function PicoDeckModPlayer:setVolume(vol) end

---Return the current playback volume.
---@return integer
function PicoDeckModPlayer:getVolume() end

---Enable or disable looping.
---@param loop boolean
function PicoDeckModPlayer:setLoop(loop) end

-- =============================================================================
-- picocalc.zip  (ZIP archive extraction)
-- =============================================================================

---@class picocalc.zip
picocalc.zip = {}

---List a ZIP archive's contents.
---@param zip_path string
---@return { name: string, size: integer, compressed_size: integer }[]? entries
---@return string? error
function picocalc.zip.list(zip_path) end

---Extract a ZIP archive into a directory. Optional progress callback.
---@param zip_path string
---@param dest_dir string
---@param progress_fn? fun(done: integer, total: integer)
---@return boolean ok
---@return string? error
function picocalc.zip.extract(zip_path, dest_dir, progress_fn) end

---@class PicoDeckFramebuffer
---A handle on the frame being drawn. From `picocalc.display.getBackBuffer()`.
local PicoDeckFramebuffer = {}

---Width of the framebuffer in pixels (320).
---@return integer
function PicoDeckFramebuffer:width() end

---Height of the framebuffer in pixels (320).
---@return integer
function PicoDeckFramebuffer:height() end

---Read a rectangle of the back buffer as host-order RGB565, row-major, top row
---first -- the same encoding `PicoDeckImage:getPixels()` uses. The clip rect
---does not apply (matching `display.getPixel()`); the rectangle must lie
---inside the screen or this raises (before anything is allocated).
---@param x integer 0-319
---@param y integer 0-319
---@param w integer pixels
---@param h integer pixels
---@return string pixels `w * h * 2` bytes
function PicoDeckFramebuffer:getPixels(x, y, w, h) end

---Write host-order RGB565 into the back buffer. Clipped to the clip rect
---exactly as `display.setPixel()` is, so a partly hidden rectangle writes only
---its visible part, each pixel landing where it would unclipped. `data` must be
---exactly `w * h * 2` bytes, and the rectangle must lie inside the screen, or
---this raises. Returns `false` when the rectangle is on screen but wholly
---outside the clip rect, meaning nothing was drawn.
---@param data string `w * h * 2` bytes
---@param x integer
---@param y integer
---@param w integer pixels
---@param h integer pixels
---@return boolean drew `false` if nothing was visible
function PicoDeckFramebuffer:setPixels(data, x, y, w, h) end

---@class PicoDeckZipArchive : userdata
local PicoDeckZipArchive = {}

---Open a ZIP archive for random access without extracting it (API v5).
---At most 4 archives may be open at once per app. Archives close via
---`:close()`, the GC, `<close>` scope exit, or automatically at app exit.
---@param path string
---@return PicoDeckZipArchive? archive
---@return string? error
function picocalc.zip.open(path) end

---List the archive's file entries (directory entries are skipped).
---@return { name: string, size: integer, compressed_size: integer }[] entries
function PicoDeckZipArchive:list() end

---Return `true` if an entry with this name exists. Names are compared ignoring case.
---@param name string
---@return boolean
function PicoDeckZipArchive:exists(name) end

---Return an entry's uncompressed size in bytes, or `nil` if it does not exist.
---@param name string
---@return integer? bytes
function PicoDeckZipArchive:size(name) end

---Number of entries in the archive: files plus directory entries. Valid entry
---indexes are `0 .. numEntries() - 1` (0-based, as in the C API; `list()` is a
---1-based array, so loop `for i = 0, ar:numEntries() - 1 do`). Raises
---`archive is closed` on a closed archive.
---@return integer count
function PicoDeckZipArchive:numEntries() end

---The index of an entry (0-based, as in the C API), as `statIndex()` and
---`extractEntry()` address it, or `nil` if no entry has that name (ignoring case).
---@param name string
---@return integer? index
function PicoDeckZipArchive:locate(name) end

---One entry's metadata by index, keyed the way `list()` reports it. `nil` for an
---index outside `0 .. numEntries() - 1` (0-based, as in the C API); raises on a
---closed archive.
---@param index integer 0-based; must be an integer
---@return { name: string, size: integer, compressed_size: integer, is_dir: boolean }? entry
function PicoDeckZipArchive:statIndex(index) end

---Decompress a whole entry into a Lua string. Fails if the entry exceeds
---`max_len` (when given) or the 4 MB in-memory cap.
---@param name string
---@param max_len? integer Reject entries larger than this many bytes
---@return string? data
---@return string? error
function PicoDeckZipArchive:read(name, max_len) end

---Stream one entry to a file on the SD card (constant memory). Parent
---directories are created as needed.
---@param name string
---@param dest_path string
---@return boolean ok
---@return string? error
function PicoDeckZipArchive:extract(name, dest_path) end

---`extract()` addressed by entry index (0-based, `0 .. numEntries() - 1`)
---instead of name. A bad index returns `false, "no such entry"` before the
---destination is opened, so an existing file there is untouched. Raises on a
---closed archive.
---@param index integer 0-based; must be an integer
---@param dest_path string
---@return boolean ok
---@return string? error
function PicoDeckZipArchive:extractEntry(index, dest_path) end

---Extract every file entry into a directory. Optional progress callback.
---@param dest_dir string
---@param progress_fn? fun(done: integer, total: integer)
---@return boolean ok
---@return string? error
function PicoDeckZipArchive:extractAll(dest_dir, progress_fn) end

---Close the archive and release its SD file handle. Double close is a no-op.
---Also called by the GC and on `<close>` scope exit.
function PicoDeckZipArchive:close() end

-- =============================================================================
-- picocalc.json  (JSON encode/decode)
-- =============================================================================

---@class picocalc.json
---@field null userdata Sentinel representing JSON null (compare with json.isNull)
picocalc.json = {}

---Encode a Lua value as a JSON string. Raises on a function, userdata other than
---`json.null`, a thread, NaN, infinity, a cycle or nesting deeper than 32. An empty
---table is `{}`, a table with holes or mixed keys is an object, numeric keys become
---strings and boolean keys are dropped.
---@param value any
---@param opts? {indent?: integer} Spaces per indent level (default 0: compact)
---@return string
function picocalc.json.encode(value, opts) end

---Decode a JSON string into Lua values. JSON null decodes to `json.null`. Bad
---input returns `nil, err`; it does not raise.
---@param text string
---@return any value
---@return string? error
function picocalc.json.decode(text) end

---Return `true` if `v` is the `json.null` sentinel.
---@param v any
---@return boolean
function picocalc.json.isNull(v) end

-- =============================================================================
-- picocalc.repl  (console input bar and scrolling output)
-- =============================================================================

---@class picocalc.repl
picocalc.repl = {}

---Read a line of REPL input (non-blocking; it polls the keyboard itself). Returns
---the line, or nil if no complete line is ready. Esc also reads as nil, and keeps
---the typed text: check `input.getButtonsPressed()` straight after this.
---@return string?
function picocalc.repl.readline() end

---Print to the REPL output. With no arguments it only draws the screen.
---@param ... any
function picocalc.repl.print(...) end

---Clear the REPL screen and forget its output and any typed text.
function picocalc.repl.clear() end

---Enable or disable input echo. Off, the bar shows `*`s and a submitted line is
---returned but not added to the output.
---@param flag boolean
function picocalc.repl.echo(flag) end

-- =============================================================================
-- draw3DWireframeEx  (global software-3D helper, not under picocalc.*)
-- =============================================================================

---Enhanced `picocalc.graphics.draw3DWireframe` with optional filled, lit triangles,
---using the same coordinates and `fov`. It also clips edges where they reach the
---camera. A global function, not under `picocalc.*`.
---@param verts number[] Flat `{x1, y1, z1, x2, y2, z2, ...}`; only the first 64 vertices are used
---@param edges integer[] Flat `{a1, b1, a2, b2, ...}`: 1-based vertex index pairs
---@param angleX number Rotation around X in radians
---@param angleY number Rotation around Y in radians
---@param angleZ number Rotation around Z in radians
---@param scx integer Screen-space centre x
---@param scy integer Screen-space centre y
---@param fov number Distance from the camera to the plane `z = 0` (larger means less perspective)
---@param edgeColor integer RGB565 colour of edges and vertex dots
---@param fillColor? integer RGB565 base colour of the faces, shaded per face; default 0 means no fill, not black
---@param fillMode? integer 0 = wireframe only (default), 1 = fill only, 2 = both
---@param vertSize? integer Vertex dot size in pixels; 0 for none (default 3)
---@param faces? integer[] Flat 1-based vertex-index triples; a face is drawn only when its vertices run counter-clockwise on screen
function draw3DWireframeEx(verts, edges, angleX, angleY, angleZ, scx, scy, fov, edgeColor, fillColor, fillMode, vertSize, faces) end

-- =============================================================================
-- picocalc.chargrid
-- =============================================================================

---A grid of character cells, drawn in one call. Coordinates are 0-based cells:
---writes outside the grid are dropped. Colours are indices into the grid's own
---256-entry palette, glyphs a code 0-255 or a one-character string. Positions and
---sizes are numbers (floats round); colours and codes must be integers.
---@class PicoDeckCharGrid : userdata
local PicoDeckCharGrid = {}

---Return the grid size in cells.
---@return integer cols
---@return integer rows
function PicoDeckCharGrid:getSize() end

---Return the cell size in pixels.
---@return integer cellW
---@return integer cellH
function PicoDeckCharGrid:getCellSize() end

---Rebuild the glyphs 0x20-0xFF from a font, keeping the cell size and any defined
---glyphs. Raises if the font id is not loaded.
---@param fontId integer
function PicoDeckCharGrid:setFont(fontId) end

---Replace a glyph with a bitmap. A defined glyph survives `setFont`.
---@param code integer 1-255
---@param rows integer[] cellH rows, bit cellW-1 = leftmost pixel
function PicoDeckCharGrid:defineGlyph(code, rows) end

---Set palette entries from `first` onward. `first + #colors` may be at most 256.
---@param colors integer[] RGB565
---@param first? integer default 0
function PicoDeckCharGrid:setPalette(colors, first) end

---Set one palette entry; every cell using it changes at the next draw.
---@param index integer 0-255
---@param color integer RGB565
function PicoDeckCharGrid:setColor(index, color) end

---Return one palette entry.
---@param index integer 0-255
---@return integer color RGB565
function PicoDeckCharGrid:getColor(index) end

---Set the ramp `shadeRow` maps levels through, 1-256 entries.
---@param glyphs string|integer[] A UTF-8 string, or a table of codes
---@param dither? boolean A 4x4 ordered dither spreads levels between entries
function PicoDeckCharGrid:setRamp(glyphs, dither) end

---Set the colour ramp `shadeRow` maps tones (or levels) through, 1-256 entries.
---@param indices integer[] Palette indices
---@param dither? boolean A 4x4 ordered dither spreads tones between entries
function PicoDeckCharGrid:setColorRamp(indices, dither) end

---Fill every cell.
---@param glyph? integer|string default 0
---@param fg? integer default 15
---@param bg? integer default 0
function PicoDeckCharGrid:clear(glyph, fg, bg) end

---Set one cell. Nil colours are kept.
---@param x number
---@param y number
---@param glyph integer|string
---@param fg? integer
---@param bg? integer
function PicoDeckCharGrid:set(x, y, glyph, fg, bg) end

---Return one cell; `0, 0, 0` outside the grid.
---@param x number
---@param y number
---@return integer glyph
---@return integer fg
---@return integer bg
function PicoDeckCharGrid:get(x, y) end

---Fill a rectangle. Nil leaves that plane alone (`fill(x, y, w, h, nil, 9)` recolours).
---@param x number
---@param y number
---@param w number
---@param h number
---@param glyph? integer|string
---@param fg? integer
---@param bg? integer
function PicoDeckCharGrid:fill(x, y, w, h, glyph, fg, bg) end

---Write cells along row `y`. Each plane is a string (one byte per cell), a table of
---integers, one integer (fills), or nil (left alone). The sequences must have equal
---lengths; with none, the integers fill to the end of the row.
---@param y number
---@param glyphs? string|integer[]|integer
---@param fgs? string|integer[]|integer
---@param bgs? string|integer[]|integer
---@param x? number First column (default 0)
function PicoDeckCharGrid:setRow(y, glyphs, fgs, bgs, x) end

---Return `n` cells from `x` as three strings. Cells outside the grid are left out.
---@param y number
---@param x? number default 0
---@param n? number default: to the end of the row
---@return string glyphs
---@return string fgs
---@return string bgs
function PicoDeckCharGrid:getRow(y, x, n) end

---Like `setRow` for a rectangle: sequences hold `w * h` entries, row by row.
---@param x number
---@param y number
---@param w number
---@param h number
---@param glyphs? string|integer[]|integer
---@param fgs? string|integer[]|integer
---@param bgs? string|integer[]|integer
function PicoDeckCharGrid:setRect(x, y, w, h, glyphs, fgs, bgs) end

---Shade cells along row `y`: levels pick glyphs through the ramp, tones pick
---foreground colours through the colour ramp, and without tones levels pick the
---colours too. Give levels or tones; raises when a needed ramp is not set.
---@param y number
---@param levels? number[] 0-1; non-numbers and holes count as 0
---@param tones? number[] 0-1; the same length as `levels`
---@param x? number First column (default 0)
function PicoDeckCharGrid:shadeRow(y, levels, tones, x) end

---Write UTF-8 text; `\n` continues at `x` on the next row. Nil colours are kept.
---@param x number
---@param y number
---@param text string
---@param fg? integer
---@param bg? integer
---@return integer x The x after the text
function PicoDeckCharGrid:print(x, y, text, fg, bg) end

---Word-wrap text into rows `w` cells wide. Nil colours are kept.
---@param x number
---@param y number
---@param w number
---@param text string
---@param fg? integer
---@param bg? integer
---@return integer rows The number of rows used
function PicoDeckCharGrid:printWrapped(x, y, w, text, fg, bg) end

---Draw a frame (nothing when `w` or `h` is below 2), leaving the inside untouched.
---@param x number
---@param y number
---@param w number
---@param h number
---@param style? integer `BOX_SINGLE` (default), `BOX_BLOCK` or `BOX_ASCII`
---@param fg? integer
---@param bg? integer
function PicoDeckCharGrid:box(x, y, w, h, style, fg, bg) end

---Write multi-line UTF-8 art. Cells whose character is `transparent` are left alone.
---@param x number
---@param y number
---@param art string
---@param fg? integer
---@param bg? integer
---@param transparent? string|integer default " "
function PicoDeckCharGrid:stamp(x, y, art, fg, bg, transparent) end

---Copy a rectangle of cells (all three planes) from `src`, which may be this grid, to
---`(dx, dy)`. Overlapping copies are safe.
---@param src PicoDeckCharGrid
---@param sx number
---@param sy number
---@param w number
---@param h number
---@param dx number
---@param dy number
---@param transparentGlyph? integer|string Source cells holding it are skipped
function PicoDeckCharGrid:blit(src, sx, sy, w, h, dx, dy, transparentGlyph) end

---Shift the contents and fill the cells that come into view.
---@param dx number
---@param dy number
---@param glyph? integer|string default 0
---@param fg? integer default 15
---@param bg? integer default 0
function PicoDeckCharGrid:scroll(dx, dy, glyph, fg, bg) end

---Draw cells `sx..sx+w-1` by `sy..sy+h-1` with cell `(sx, sy)` at pixel `(px, py)`,
---inside the display clip rect. Cells past the edge are clipped.
---@param px number
---@param py number
---@param sx? number default 0
---@param sy? number default 0
---@param w? number default: the grid's cols
---@param h? number default: the grid's rows
function PicoDeckCharGrid:draw(px, py, sx, sy, w, h) end

---Return whether any write happened since the last `draw`.
---@return boolean
function PicoDeckCharGrid:isDirty() end

---Return the last `draw`'s cells and its time in microseconds.
---@return {cells: integer, us: integer}
function PicoDeckCharGrid:getStats() end

---A compiled per-cell program from `picocalc.chargrid.shader`.
---@class PicoDeckCharShader : userdata
local PicoDeckCharShader = {}

---Set a declared uniform. Raises for an unknown name.
---@param name string a declared uniform
---@param value number Finite
function PicoDeckCharShader:set(name, value) end

---Copy `values[1..n]` into a declared array. Raises for an unknown name.
---@param name string a declared array
---@param values number[] shader index 0 is values[1]
---@param n? integer default #values, at most 1024
function PicoDeckCharShader:setArray(name, values, n) end

---Run over a cell rect (default: the whole grid), clipped to the grid, and mark the
---grid dirty. The layers follow in declaration order, and their count must match.
---@param grid PicoDeckCharGrid
---@param ... number|PicoDeckCharGrid optional x, y, w, h, then the declared layers in order
function PicoDeckCharShader:run(grid, ...) end

---Return the last run's cells and time, and the compiled program's size.
---@return {cells: integer, us: integer, instructions: integer, registers: integer}
function PicoDeckCharShader:getStats() end

---@class picocalc.chargrid
---@field EMPTY integer Nothing: the cell's background only
---@field DOT1 integer Dots of growing size: `·`
---@field DOT2 integer `•`
---@field DOT3 integer `●`
---@field DOT4 integer `⬤`
---@field SHADE1 integer Shades: `░`
---@field SHADE2 integer `▒`
---@field SHADE3 integer `▓`
---@field SHADE4 integer `█`
---@field HALF_TOP integer `▀`
---@field HALF_BOTTOM integer `▄`
---@field HALF_LEFT integer `▌`
---@field HALF_RIGHT integer `▐`
---@field BOX_H integer `─`
---@field BOX_V integer `│`
---@field BOX_TL integer `┌`
---@field BOX_TR integer `┐`
---@field BOX_BL integer `└`
---@field BOX_BR integer `┘`
---@field BOX_LT integer `├`
---@field BOX_RT integer `┤`
---@field BOX_TT integer `┬`
---@field BOX_BT integer `┴`
---@field BOX_X integer `┼`
---@field TRI_UP integer `▲`
---@field TRI_RIGHT integer `▶`
---@field TRI_DOWN integer `▼`
---@field TRI_LEFT integer `◀`
---@field BOX_SINGLE integer `grid:box` style: single lines (the default)
---@field BOX_BLOCK integer `grid:box` style: blocks
---@field BOX_ASCII integer `grid:box` style: ASCII
picocalc.chargrid = {}

---Create a grid. Without a font, `cellW` and `cellH` are required, and leaving them
---out raises.
---@param cols number 1-1024, `cols * rows` at most 65,536
---@param rows number 1-1024
---@param fontId? integer A built-in font id or one from `display.loadFont`; nil for no font
---@param cellW? number 1-16; defaults to the font's size
---@param cellH? number 1-32; defaults to the font's size
---@return PicoDeckCharGrid
function picocalc.chargrid.new(cols, rows, fontId, cellW, cellH) end

---Compile a shader. It never raises for a bad program.
---@param source string
---@return PicoDeckCharShader|nil shader
---@return string? err "line L:C: message"
function picocalc.chargrid.shader(source) end

-- =============================================================================
-- picocalc.noise
-- =============================================================================

---Deterministic 2-D noise: the same inputs give the same results in the simulator and
---on the device. Coordinates must be finite and a seed an integer, or it raises.
---@class picocalc.noise
picocalc.noise = {}

---The lattice hash of the integer point (`floor(x)`, `floor(y)`).
---@param x number floored
---@param y number floored
---@param seed? integer default 0
---@return number h in [0, 1)
function picocalc.noise.hash(x, y, seed) end

---Value noise: the hashes of the four surrounding lattice points, blended with
---smoothstep weights.
---@param x number
---@param y number
---@param seed? integer default 0
---@return number v in [0, 1)
function picocalc.noise.value(x, y, seed) end

---Fractal noise: `octaves` layers of `value` at doubling frequency and halving weight.
---@param x number
---@param y number
---@param octaves integer 1-8
---@param seed? integer default 0
---@return number v in [0, 1)
function picocalc.noise.fbm(x, y, octaves, seed) end
