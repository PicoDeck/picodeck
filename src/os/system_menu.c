#include "system_menu.h"
#include "crashlog.h"
#include "lua_bridge.h"
#include "lua_psram_alloc.h"
#include "../dev_commands.h"
#include "../drivers/bt_pad.h"
#include "../drivers/display.h"
#include "../drivers/keyboard.h"
#include "../drivers/sdcard.h"
#include "../drivers/wifi.h"
#include "../usb/usb_msc.h"
#include "app_identity.h"
#include "app_stack.h"
#include "config.h"
#include "default_apps_page.h"
#include "gamepad.h"
#include "gamepad_edit.h"
#include "idle_dim.h"
#include "launcher.h"
#include "menu_style.h"
#include "os.h"
#include "os_overlay.h"
#include "screenshot.h"
#include "sim_hooks.h"
#include "text_input.h"
#include "tz_picker.h"
#include "ui.h"

#include "lauxlib.h"
#include "lua.h"

#include "hardware/watchdog.h"
#include "hardware/clocks.h"
#include "pico/bootrom.h"
#include "pico/stdlib.h"

#include "umm_malloc.h"

#include <stdio.h>
#include <string.h>

// Saved darkened background for restoring after sub-dialogs.
// Allocated in PSRAM (umm_malloc) at menu entry, freed on exit.
static uint16_t *s_saved_bg = NULL;

// ── App-registered items
// ──────────────────────────────────────────────────────

// 48 bytes: the callback is one word either way (is_option says which), and
// the flag and the three indexes share the last word.
typedef struct {
  char label[32];
  union {
    void (*callback)(void *user);                                // action row
    void (*opt_cb)(void *user, int index, const char *value);    // option row
  };
  void *user;
  char *opts; // option rows: n * (SYSMENU_OPT_VALUE_MAX + 1) bytes, umm_malloc
  bool is_option;
  uint8_t n, cur, entry; // option rows: value count, value shown, at menu entry
} app_item_t;

static app_item_t s_app_items[SYSMENU_MAX_APP_ITEMS];
static uint8_t s_app_item_count = 0;
// Bumped by every system_menu_clear_items(): the callbacks after a menu visit
// stop as soon as one of them has cleared (and maybe re-added) the rows. Only
// 256 clears inside one visit's callbacks would wrap it back unnoticed.
static uint8_t s_clear_gen = 0;
_Static_assert(SYSMENU_MAX_APP_ITEMS <= 8, "changed rows are a uint8_t mask");
static uint8_t s_brightness = 128;
static bool s_dev_mode = false;
static bool s_wifi_auto_disconnect = true;

// ── Visual constants
// ──────────────────────────────────────────────────────────

#define PANEL_W 200
// TITLE_H, ITEM_H, FOOTER_H and the C_ colours: menu_style.h (the pages in
// their own files draw in them too).

// ── Flat item list types
// ──────────────────────────────────────────────────────

typedef enum {
  ITEM_APP_CB = 0,
  ITEM_APP_OPT,
  ITEM_BRIGHTNESS,
  ITEM_BATTERY,
  ITEM_WIFI,
  ITEM_TIMEZONE,
  ITEM_RAM_INFO,
  ITEM_REMOUNT_SD,
  ITEM_USB_MSC,
  ITEM_SCREENSHOT,
  ITEM_REBOOT,
  ITEM_EXIT,
  ITEM_SETTINGS,
  ITEM_REBOOT_FLASH,
  ITEM_WIFI_TOGGLE,
  ITEM_WIFI_SETTINGS,
  ITEM_WIFI_STATUS,
  ITEM_DEV_MODE,
  ITEM_WIFI_AUTO_DISCONNECT,
  ITEM_BATTERY_PCT,
  ITEM_SHOW_FPS,
  ITEM_CONTROLS,
  ITEM_BLUETOOTH,
  ITEM_DEFAULT_APPS,
} item_type_t;

typedef struct {
  item_type_t type;
  int app_idx; // valid when type is ITEM_APP_CB or ITEM_APP_OPT
} flat_item_t;

typedef enum {
  PAGE_MAIN,
  PAGE_SETTINGS,
} menu_page_t;

// ── Background save/restore helpers
// ──────────────────────────────────────────────────────────
// Allocate the backdrop copy in PSRAM. Called at menu entry before anything
// else the menu allocates, so the menu keeps its backdrop whenever it did
// before it also kept the app's screen.
static void bg_alloc(void) {
  if (!s_saved_bg)
    s_saved_bg = (uint16_t *)umm_malloc(FB_WIDTH * FB_HEIGHT * sizeof(uint16_t));
}

// Save the current back buffer (darkened app background) into it.
// Must be called once after display_darken() at menu entry.
static void bg_save(void) {
  if (s_saved_bg)
    memcpy(s_saved_bg, display_get_back_buffer(),
           FB_WIDTH * FB_HEIGHT * sizeof(uint16_t));
}

// Restore the saved darkened background into both framebuffers.
// Call before redrawing the menu panel after a sub-dialog has returned.
static void bg_restore(void) {
  if (!s_saved_bg)
    return;
  uint16_t *back = display_get_back_buffer();
  memcpy(back, s_saved_bg, FB_WIDTH * FB_HEIGHT * sizeof(uint16_t));
}

static void bg_free(void) {
  if (s_saved_bg) {
    umm_free(s_saved_bg);
    s_saved_bg = NULL;
  }
}

// ── Item list builder
// ──────────────────────────────────────────────────────────

static int build_items(flat_item_t *items, menu_page_t page, bool has_exit,
                       bool is_launcher) {
  int count = 0;

  if (page == PAGE_MAIN) {
    for (int i = 0; i < s_app_item_count; i++) {
      items[count].type =
          s_app_items[i].is_option ? ITEM_APP_OPT : ITEM_APP_CB;
      items[count].app_idx = i;
      count++;
    }
    items[count++] = (flat_item_t){ITEM_BATTERY, 0};
    if (s_dev_mode)
      items[count++] = (flat_item_t){ITEM_RAM_INFO, 0};
    items[count++] = (flat_item_t){ITEM_SETTINGS, 0};
    if (is_launcher)
      items[count++] = (flat_item_t){ITEM_USB_MSC, 0};
    items[count++] = (flat_item_t){ITEM_SCREENSHOT, 0};
    items[count++] = (flat_item_t){ITEM_REBOOT, 0};
    if (s_dev_mode)
      items[count++] = (flat_item_t){ITEM_REBOOT_FLASH, 0};
    if (has_exit)
      items[count++] = (flat_item_t){ITEM_EXIT, 0};
  } else { // PAGE_SETTINGS
    items[count++] = (flat_item_t){ITEM_BRIGHTNESS, 0};
    items[count++] = (flat_item_t){ITEM_BATTERY_PCT, 0};
    items[count++] = (flat_item_t){ITEM_SHOW_FPS, 0};
    items[count++] = (flat_item_t){ITEM_CONTROLS, 0};
    if (bt_pad_available())
      items[count++] = (flat_item_t){ITEM_BLUETOOTH, 0};
    items[count++] = (flat_item_t){ITEM_DEFAULT_APPS, 0};
    items[count++] = (flat_item_t){ITEM_TIMEZONE, 0};
    items[count++] = (flat_item_t){ITEM_WIFI_TOGGLE, 0};
    items[count++] = (flat_item_t){ITEM_WIFI_SETTINGS, 0};
    if (s_dev_mode)
      items[count++] = (flat_item_t){ITEM_REMOUNT_SD, 0};
    items[count++] = (flat_item_t){ITEM_WIFI_AUTO_DISCONNECT, 0};
    items[count++] = (flat_item_t){ITEM_DEV_MODE, 0};
  }
  return count;
}

// ── WiFi helpers
// ──────────────────────────────────────────────────────────────

static void run_wifi_config(void) {
  char ssid[CONFIG_VAL_MAX];
  char pass[CONFIG_VAL_MAX];

  const char *saved_ssid = config_get("wifi_ssid");
  if (!saved_ssid)
    saved_ssid = "";

  if (!text_input_show("WiFi Settings", "Network (SSID):", saved_ssid, ssid,
                       sizeof(ssid)))
    return;

  if (!text_input_show("WiFi Settings", "Password:", "", pass, sizeof(pass)))
    return;

  config_set("wifi_ssid", ssid);
  config_set("wifi_pass", pass);
  config_save();
  wifi_connect(ssid, pass);
}

// ── Panel drawing
// ─────────────────────────────────────────────────────────────

static void draw_panel(const flat_item_t *items, int count, int sel, int px,
                       int py, int ph, int bat, menu_page_t page) {
  // Outer border
  display_draw_rect(px, py, PANEL_W, ph, C_BORDER);

  // Title bar
  display_fill_rect(px + 1, py + 1, PANEL_W - 2, TITLE_H, C_TITLE_BG);
  const char *title = (page == PAGE_MAIN) ? "System Menu" : "Settings";
  int tw = display_text_width(title);
  display_draw_text(px + (PANEL_W - tw) / 2, py + 5, title, COLOR_WHITE,
                    C_TITLE_BG);

  // Divider after title
  display_fill_rect(px + 1, py + 1 + TITLE_H, PANEL_W - 2, 1, C_BORDER);

  // Items
  int items_y = py + 1 + TITLE_H + 1;
  for (int i = 0; i < count; i++) {
    int iy = items_y + i * ITEM_H;
    bool selected = (i == sel);
    uint16_t bg = selected ? C_SEL_BG : C_PANEL_BG;
    display_fill_rect(px + 1, iy, PANEL_W - 2, ITEM_H, bg);

    char label[48];
    uint16_t fg = COLOR_WHITE;

    switch (items[i].type) {
    case ITEM_APP_CB:
      snprintf(label, sizeof(label), "%s", s_app_items[items[i].app_idx].label);
      break;
    case ITEM_APP_OPT: {
      const app_item_t *ai = &s_app_items[items[i].app_idx];
      snprintf(label, sizeof(label), "%s: %s <>", ai->label,
               ai->opts + ai->cur * (SYSMENU_OPT_VALUE_MAX + 1));
      break;
    }
    case ITEM_BRIGHTNESS:
      snprintf(label, sizeof(label), "Brightness: %d <>", s_brightness);
      break;
    case ITEM_BATTERY:
      if (bat >= 0)
        snprintf(label, sizeof(label), "Battery: %d%%", bat);
      else
        snprintf(label, sizeof(label), "Battery: N/A");
      fg = (bat > 20) ? COLOR_GREEN : COLOR_RED;
      break;
    case ITEM_WIFI:
      // Legacy — kept for compatibility but not used in paged menu
      snprintf(label, sizeof(label), "WiFi");
      break;
    case ITEM_WIFI_TOGGLE:
      if (!wifi_is_available()) {
        snprintf(label, sizeof(label), "WiFi: N/A");
        fg = COLOR_GRAY;
      } else {
        switch (wifi_get_status()) {
        case WIFI_STATUS_ONLINE: {
          const char *ip = wifi_get_ip();
          snprintf(label, sizeof(label), "WiFi: On (%s)", ip ? ip : "?");
          fg = COLOR_GREEN;
          break;
        }
        case WIFI_STATUS_CONNECTED: {
          const char *ip = wifi_get_ip();
          snprintf(label, sizeof(label), "WiFi: On (%s) no inet",
                   ip ? ip : "?");
          fg = COLOR_YELLOW;
          break;
        }
        case WIFI_STATUS_CONNECTING:
          snprintf(label, sizeof(label), "WiFi: Connecting...");
          fg = COLOR_YELLOW;
          break;
        case WIFI_STATUS_FAILED:
          snprintf(label, sizeof(label), "WiFi: Failed");
          fg = COLOR_RED;
          break;
        default:
          snprintf(label, sizeof(label), "WiFi: Off");
          fg = COLOR_GRAY;
          break;
        }
      }
      break;
    case ITEM_WIFI_SETTINGS:
      snprintf(label, sizeof(label), "WiFi Settings");
      break;
    case ITEM_WIFI_STATUS:
      if (!wifi_is_available()) {
        snprintf(label, sizeof(label), "WiFi: N/A");
        fg = COLOR_GRAY;
      } else {
        switch (wifi_get_status()) {
        case WIFI_STATUS_ONLINE:
          snprintf(label, sizeof(label), "WiFi: Ok");
          fg = COLOR_GREEN;
          break;
        case WIFI_STATUS_CONNECTED:
          snprintf(label, sizeof(label), "WiFi: No internet");
          fg = COLOR_YELLOW;
          break;
        case WIFI_STATUS_CONNECTING:
          snprintf(label, sizeof(label), "WiFi: Connecting...");
          fg = COLOR_YELLOW;
          break;
        case WIFI_STATUS_FAILED:
          snprintf(label, sizeof(label), "WiFi: Failed");
          fg = COLOR_RED;
          break;
        default:
          snprintf(label, sizeof(label), "WiFi: Off");
          fg = COLOR_GRAY;
          break;
        }
      }
      break;
    case ITEM_TIMEZONE: {
      const char *tz = config_get("tz_offset");
      if (tz && tz[0])
        snprintf(label, sizeof(label), "Timezone: %s min", tz);
      else
        snprintf(label, sizeof(label), "Timezone: UTC");
      break;
    }
    case ITEM_RAM_INFO: {
      size_t free_kb  = lua_psram_alloc_free_size() / 1024;
      size_t total_kb = lua_psram_alloc_total_size() / 1024;
      size_t used_kb  = total_kb - free_kb;
      snprintf(label, sizeof(label), "PSRAM: %uk/%uk used", (unsigned)used_kb, (unsigned)total_kb);
      fg = (free_kb > 512) ? COLOR_GREEN : (free_kb > 128) ? COLOR_YELLOW : COLOR_RED;
      break;
    }
    case ITEM_SETTINGS:
      snprintf(label, sizeof(label), "Settings");
      break;
    case ITEM_REMOUNT_SD:
      snprintf(label, sizeof(label), "Remount SD Card");
      break;
    case ITEM_USB_MSC:
      snprintf(label, sizeof(label), "USB Disk Mode");
      break;
    case ITEM_SCREENSHOT:
      snprintf(label, sizeof(label), "Screenshot");
      break;
    case ITEM_REBOOT:
      snprintf(label, sizeof(label), "Reboot");
      fg = selected ? COLOR_WHITE : COLOR_RED;
      break;
    case ITEM_REBOOT_FLASH:
      snprintf(label, sizeof(label), "Reboot to Flash");
      fg = selected ? COLOR_WHITE : COLOR_RED;
      break;
    case ITEM_EXIT:
      snprintf(label, sizeof(label), "Exit App");
      fg = selected ? COLOR_WHITE : COLOR_YELLOW;
      break;
    case ITEM_WIFI_AUTO_DISCONNECT:
      snprintf(label, sizeof(label), "Auto Disconnect: %s",
               s_wifi_auto_disconnect ? "On" : "Off");
      break;
    case ITEM_BATTERY_PCT:
      snprintf(label, sizeof(label), "Battery %%: %s",
               ui_battery_pct_enabled() ? "On" : "Off");
      break;
    case ITEM_SHOW_FPS:
      snprintf(label, sizeof(label), "Show FPS: %s",
               os_overlay_fps_label(os_overlay_fps_mode()));
      break;
    case ITEM_CONTROLS:
      snprintf(label, sizeof(label), "Controls");
      break;
    case ITEM_BLUETOOTH:
      snprintf(label, sizeof(label), "Bluetooth: %s",
               bt_pad_enabled() ? "On" : "Off");
      break;
    case ITEM_DEFAULT_APPS:
      snprintf(label, sizeof(label), "Default apps");
      break;
    case ITEM_DEV_MODE:
      snprintf(label, sizeof(label), "Developer Mode: %s", s_dev_mode ? "On" : "Off");
      fg = s_dev_mode ? COLOR_GREEN : COLOR_GRAY;
      break;
    }

    // Selection indicator and item text
    display_draw_text(px + 4, iy + 2, selected ? ">" : " ", COLOR_WHITE, bg);
    display_draw_text(px + 10, iy + 2, label, fg, bg);
  }

  // Divider before footer
  int footer_div_y = items_y + count * ITEM_H;
  display_fill_rect(px + 1, footer_div_y, PANEL_W - 2, 1, C_BORDER);

  // Footer hint
  int footer_y = footer_div_y + 1;
  display_fill_rect(px + 1, footer_y, PANEL_W - 2, FOOTER_H, C_TITLE_BG);
  const char *footer = (page == PAGE_MAIN) ? "Enter:select  Esc:close"
                                           : "Enter:select  Esc:back";
  display_draw_text(px + 4, footer_y + 2, footer, COLOR_GRAY, C_TITLE_BG);

  // Show current clock speed in bottom-left corner
  char clk_buf[16];
  uint32_t clk_hz = clock_get_hz(clk_sys);
  snprintf(clk_buf, sizeof(clk_buf), "%lu MHz", (unsigned long)(clk_hz / 1000000));
  display_draw_text(4, FB_HEIGHT - 12, clk_buf, COLOR_GREEN, 0);
}

// ── Settings -> Controls
// ──────────────────────────────────────────────────────────────────
// Rebinds the gamepad: the global map at the launcher; inside a game, This
// game (its override, /data/<id>/gamepad.json; the default) or All games.
// gamepad_edit.c holds the state logic; this page loads the files, feeds it
// the keys, draws it and saves on the way out. The menu also runs at the
// launcher, on the 4 KB MSP that the IRQs share: the state (two maps, the
// cursor, the notice) is umm_malloc'd for the page's lifetime, the frames
// here stay small, and the SD work runs on an OS stack (app_stack_run_os).

#define CTL_PANEL_W 264
#define CTL_LABEL_X 10  // button names, from the panel's left edge
#define CTL_CELL_X0 70  // the Primary column
#define CTL_CELL_X1 166 // the Alt column
#define CTL_CELL_W 90
// The page needs about 3 KB of PSRAM heap (its state, the SD layer's
// FILINFO, a file's text; 2 KB more to save). An allocation that fails
// inside the file reads looks like a missing file, which would put the
// defaults on screen and then over the user's file: so check first.
#define CTL_HEAP_MIN (8u * 1024u)
#define C_DIM COLOR_GRAY                // a binding inherited from All games
#define C_DIM_SEL RGB565(200, 200, 200) // the same on the selection bar

// Notices and saves go to the serial log (and the simulator's, for tests).
static void ctl_log(const char *text) {
  printf("[CONTROLS] %s\n", text);
  sim_log_os("[CONTROLS] %s", text);
}

// A short message in a red box over the menu's backdrop, for 1.5 s.
static void ctl_alert(const char *text) {
  ctl_log(text);
  system_menu_alert_box(text);
}

void system_menu_restore_bg(void) { bg_restore(); }

void system_menu_alert_box(const char *text) {
  int w = display_text_width(text) + 20;
  int x = (FB_WIDTH - w) / 2, y = FB_HEIGHT / 2 - 12;
  bg_restore();
  display_fill_rect(x, y, w, 24, COLOR_RED);
  display_draw_text(x + 10, y + 8, text, COLOR_WHITE, COLOR_RED);
  display_flush();
  sleep_ms(1500);
}

typedef struct {
  gamepad_edit_t *e;
  gamepad_file_t global, game; // what each file read gave
} ctl_load_t;

static void ctl_load_on_stack(void *arg) {
  ctl_load_t *job = (ctl_load_t *)arg;
  gamepad_edit_t *e = job->e;
  uint16_t listed = 0;
  job->global = gamepad_load_file(GAMEPAD_GLOBAL_PATH, &e->global, &listed);
  job->game = GAMEPAD_FILE_MISSING;
  const app_identity_t *me = app_identity_current();
  char path[GAMEPAD_PATH_MAX];
  if (e->has_game && me && gamepad_app_path(path, sizeof(path), me->id))
    job->game = gamepad_load_file(path, &e->game, &e->game_mask);
}

typedef struct {
  const gamepad_edit_t *e;
  bool ok;
} ctl_save_t;

// The global file lists the buttons that differ from the defaults (none: it
// goes); the override lists its buttons (none: it goes). gamepad_save keeps
// the previous file when it fails.
static void ctl_save_on_stack(void *arg) {
  ctl_save_t *job = (ctl_save_t *)arg;
  const gamepad_edit_t *e = job->e;
  bool ok = true;
  if (e->global_dirty) {
    uint16_t mask = gamepad_edit_global_mask(e);
    ok = mask ? gamepad_save(GAMEPAD_GLOBAL_PATH, &e->global, mask)
              : gamepad_remove(GAMEPAD_GLOBAL_PATH);
  }
  if (e->game_dirty) {
    const app_identity_t *me = app_identity_current();
    char path[GAMEPAD_PATH_MAX];
    if (!me || !gamepad_app_path(path, sizeof(path), me->id))
      ok = false;
    else if (!(e->game_mask ? gamepad_save(path, &e->game, e->game_mask)
                            : gamepad_remove(path)))
      ok = false;
  }
  job->ok = ok;
}

static void ctl_draw_cell(const gamepad_edit_t *e, int button, int slot,
                          int x, int y) {
  bool focused = e->row == button && e->slot == slot;
  uint16_t bg = focused ? C_SEL_BG : C_PANEL_BG;
  if (focused)
    display_fill_rect(x, y, CTL_CELL_W, ITEM_H, bg);
  if (focused && e->capturing) {
    display_draw_text(x + 4, y + 2, "press a key...", COLOR_YELLOW, bg);
    return;
  }
  bool inherited = false;
  uint8_t key = gamepad_edit_cell(e, button, slot, &inherited);
  const char *name = key ? gamepad_key_name(key) : "-";
  uint16_t fg = !inherited ? COLOR_WHITE : focused ? C_DIM_SEL : C_DIM;
  display_draw_text(x + 4, y + 2, name ? name : "?", fg, bg);
}

// Title, the scope row (in a game), the column heads, a row per button, the
// notice line and a two-line footer: 239 px high in a game (226 at the
// launcher) at the 8 px font.
static void ctl_draw(const gamepad_edit_t *e, bool error) {
  int h = 1 + TITLE_H + 1 + (e->has_game ? ITEM_H : 0) +
          (2 + KBD_PAD_BUTTONS) * ITEM_H + 1 + 2 * FOOTER_H + 1;
  int px = (FB_WIDTH - CTL_PANEL_W) / 2;
  int py = (FB_HEIGHT - h) / 2;
  display_draw_rect(px, py, CTL_PANEL_W, h, C_BORDER);
  display_fill_rect(px + 1, py + 1, CTL_PANEL_W - 2, h - 2, C_PANEL_BG);
  display_fill_rect(px + 1, py + 1, CTL_PANEL_W - 2, TITLE_H, C_TITLE_BG);
  display_draw_text(px + (CTL_PANEL_W - display_text_width("Controls")) / 2,
                    py + 5, "Controls", COLOR_WHITE, C_TITLE_BG);
  display_fill_rect(px + 1, py + 1 + TITLE_H, CTL_PANEL_W - 2, 1, C_BORDER);
  int y = py + 2 + TITLE_H;

  if (e->has_game) {
    bool focused = e->row == GAMEPAD_EDIT_ROW_SCOPE;
    uint16_t bg = focused ? C_SEL_BG : C_PANEL_BG;
    display_fill_rect(px + 1, y, CTL_PANEL_W - 2, ITEM_H, bg);
    display_draw_text(px + 4, y + 2, focused ? ">" : " ", COLOR_WHITE, bg);
    display_draw_text(px + CTL_LABEL_X, y + 2, "Edit", COLOR_WHITE, bg);
    for (int i = 0; i < 2; i++) {
      bool on = e->this_game == (i == 0);
      int x = px + (i ? CTL_CELL_X1 : CTL_CELL_X0);
      if (on)
        display_fill_rect(x, y + 1, CTL_CELL_W, ITEM_H - 2, C_BORDER);
      display_draw_text(x + 4, y + 2, i ? "All games" : "This game",
                        on ? COLOR_WHITE : focused ? C_DIM_SEL : C_DIM,
                        on ? C_BORDER : bg);
    }
    y += ITEM_H;
  }

  display_draw_text(px + CTL_LABEL_X, y + 2, "Button", C_HEAD, C_PANEL_BG);
  display_draw_text(px + CTL_CELL_X0 + 4, y + 2, "Primary", C_HEAD, C_PANEL_BG);
  display_draw_text(px + CTL_CELL_X1 + 4, y + 2, "Alt", C_HEAD, C_PANEL_BG);
  y += ITEM_H;

  for (int b = 0; b < KBD_PAD_BUTTONS; b++, y += ITEM_H) {
    display_draw_text(px + 4, y + 2, e->row == b ? ">" : " ", COLOR_WHITE,
                      C_PANEL_BG);
    display_draw_text(px + CTL_LABEL_X, y + 2, gamepad_button_label(b),
                      COLOR_WHITE, C_PANEL_BG);
    ctl_draw_cell(e, b, 0, px + CTL_CELL_X0, y);
    ctl_draw_cell(e, b, 1, px + CTL_CELL_X1, y);
  }

  display_draw_text(px + 4, y + 2, e->notice, error ? COLOR_RED : COLOR_YELLOW,
                    C_PANEL_BG);
  y += ITEM_H;

  display_fill_rect(px + 1, y, CTL_PANEL_W - 2, 1, C_BORDER);
  display_fill_rect(px + 1, y + 1, CTL_PANEL_W - 2, 2 * FOOTER_H, C_TITLE_BG);
  const char *hint1 = "Enter:bind  C:clear  Esc:back";
  const char *hint2 = e->this_game ? "R twice:reset this game"
                                   : "R twice:reset to defaults";
  if (e->capturing) {
    hint1 = "Press the key to bind";
    hint2 = "Menu key:cancel";
  }
  display_draw_text(px + 4, y + 3, hint1, COLOR_GRAY, C_TITLE_BG);
  display_draw_text(px + 4, y + 3 + FOOTER_H, hint2, COLOR_GRAY, C_TITLE_BG);
}

// Runs until Esc, the menu key outside a capture (returns true: the caller
// closes the whole menu) or a dev exit, then saves what changed and rebuilds
// the installed map (gamepad_apply). Keys come from the event queue, as the
// gamepad's do (keycodes: letters bind); navigation from the button masks.
// A bindings file that is there but could not be read keeps the page shut:
// the page would show the defaults and save them over it.
static bool controls_run(gamepad_edit_t *e, bool in_app) {
  bool close_menu = false;
  gamepad_edit_init(e, in_app && app_identity_current() != NULL);
  ctl_load_t load = {e, GAMEPAD_FILE_MISSING, GAMEPAD_FILE_MISSING};
  if (!app_stack_run_os(ctl_load_on_stack, &load)) {
    ctl_alert("Not enough memory for Controls");
    return false;
  }
  if (load.global == GAMEPAD_FILE_UNREADABLE ||
      load.game == GAMEPAD_FILE_UNREADABLE) {
    ctl_alert("Could not read the bindings");
    return false;
  }
  if (load.global == GAMEPAD_FILE_IGNORED ||
      load.game == GAMEPAD_FILE_IGNORED) {
    // Launches ignore it too: the defaults on screen are what is in use,
    // and a save replaces the broken file.
    snprintf(e->notice, sizeof(e->notice), "Ignored a corrupt bindings file");
    ctl_log(e->notice);
  }
  // The menu pages never read the event queue: drop what they left in it,
  // and a menu key pressed before now.
  kbd_flush_events();
  kbd_consume_menu_press();

  uint8_t seq = e->notice_seq;
  bool redraw = true;
  for (;;) {
    if (redraw) {
      bg_restore();
      ctl_draw(e, false);
      display_flush();
      redraw = false;
    }
    kbd_poll();
    dev_commands_poll();
    dev_commands_process();
    if (dev_commands_wants_exit())
      break;
    kbd_event_t ev;
    bool menu = kbd_consume_menu_press(); // never bound: it cancels capture
    if (e->capturing) {
      if (menu) {
        gamepad_edit_cancel(e);
        redraw = true;
      }
    } else {
      if (menu) { // leave like Esc (saving below), and close the menu too
        close_menu = true;
        break;
      }
      uint32_t pressed = kbd_get_buttons_pressed();
      if (pressed & BTN_ESC)
        break;
      int dy = ((pressed & BTN_DOWN) ? 1 : 0) - ((pressed & BTN_UP) ? 1 : 0);
      int dx = ((pressed & BTN_RIGHT) ? 1 : 0) - ((pressed & BTN_LEFT) ? 1 : 0);
      if (dy || dx) {
        gamepad_edit_move(e, dy, dx);
        redraw = true;
      }
      if (pressed & BTN_ENTER) {
        gamepad_edit_enter(e, kbd_is_key_down(KEY_ENTER) ? KEY_ENTER : 0);
        redraw = true;
        // The keys of this poll came before capture started.
        while (e->capturing && kbd_poll_event(&ev))
          ;
      }
    }
    while (kbd_poll_event(&ev))
      redraw |= gamepad_edit_key(e, ev.type, ev.key, ev.flags);
    if (e->notice_seq != seq) {
      seq = e->notice_seq;
      ctl_log(e->notice);
    }
    watchdog_update();
    sleep_ms(16);
  }

  if (e->global_dirty || e->game_dirty) {
    ctl_save_t job = {e, false};
    if (app_stack_run_os(ctl_save_on_stack, &job) && job.ok) {
      ctl_log("bindings saved");
    } else {
      snprintf(e->notice, sizeof(e->notice), "Could not save the bindings");
      ctl_log(e->notice);
      bg_restore();
      ctl_draw(e, true);
      display_flush();
      sleep_ms(1500);
    }
    gamepad_apply(); // the effective map, from the files as they now are
  }
  return close_menu;
}

// Returns true when the menu key left the page: the menu closes with it.
static bool controls_page(bool in_app) {
  bool close_menu = false;
  int saved_font = display_get_font();
  display_set_font(0);
  gamepad_edit_t *e = NULL;
  if (lua_psram_alloc_largest_block() >= CTL_HEAP_MIN)
    e = (gamepad_edit_t *)umm_malloc(sizeof(*e));
  if (e) {
    close_menu = controls_run(e, in_app);
    umm_free(e);
  } else {
    ctl_alert("Not enough memory for Controls");
  }
  display_set_font(saved_font);
  return close_menu;
}

// ── Settings -> Bluetooth
// ──────────────────────────────────────────────────────────────────
// Bluetooth gamepads (drivers/bt_pad.h): the setting, a search, the paired
// pads and the ones found. Enter on a found pad pairs with it, on a paired
// one connects or disconnects it, Del twice forgets it. The state is polled
// into a umm_malloc'd copy (bt_pad_status_t is ~650 B: the menu also runs
// on the 4 KB MSP) and the page redraws when it changes. bt_pad_service()
// saves the bonds once a pairing changed them (SD work on an OS stack).

#define BT_PANEL_W 250
#define BT_ROWS_MAX (2 + 2 + BT_PAD_PAIRED_MAX + BT_PAD_FOUND_MAX)

typedef enum { BR_POWER, BR_SEARCH, BR_HEAD, BR_PAIRED, BR_FOUND } bt_row_kind_t;

typedef struct {
  uint8_t kind, idx;
} bt_row_t;

typedef struct {
  bt_pad_status_t st, shown; // now, and as last drawn
  bt_row_t rows[BT_ROWS_MAX];
  int n_rows, sel;
  // The selection by what it is, not by row: the rows are rebuilt from
  // every poll (a search adds devices, a pairing moves one to Paired), and
  // the cursor stays on the same device.
  uint8_t sel_kind;
  uint8_t sel_addr[6];
  bool forget_armed;        // Del pressed once on forget_addr's row
  uint8_t forget_addr[6];
  char msg[48];             // the page's own notice (over the status note)
} bt_page_t;

static bool bt_is_pad_cod(uint32_t cod) {
  uint32_t major = (cod >> 8) & 0x1F, minor = (cod >> 2) & 0x0F;
  return major == 0x05 && (minor == 0x01 || minor == 0x02);
}

// The device a row stands for (NULL for the setting, search and headers).
static const uint8_t *bt_row_addr(const bt_page_t *p, const bt_row_t *r) {
  if (r->kind == BR_PAIRED)
    return p->st.paired[r->idx].addr;
  if (r->kind == BR_FOUND)
    return p->st.found[r->idx].addr;
  return NULL;
}

static void bt_note_sel(bt_page_t *p) {
  const bt_row_t *r = &p->rows[p->sel];
  const uint8_t *a = bt_row_addr(p, r);
  p->sel_kind = r->kind;
  if (a)
    memcpy(p->sel_addr, a, 6);
}

static void bt_build_rows(bt_page_t *p) {
  const bt_pad_status_t *st = &p->st;
  int n = 0;
  p->rows[n++] = (bt_row_t){BR_POWER, 0};
  if (st->power == BT_PAD_ON)
    p->rows[n++] = (bt_row_t){BR_SEARCH, 0};
  if (st->n_paired) {
    p->rows[n++] = (bt_row_t){BR_HEAD, 0};
    for (int i = 0; i < st->n_paired; i++)
      p->rows[n++] = (bt_row_t){BR_PAIRED, (uint8_t)i};
  }
  // Found devices not already paired.
  int found = 0;
  for (int i = 0; i < st->n_found; i++) {
    bool paired = false;
    for (int j = 0; j < st->n_paired; j++)
      paired |= memcmp(st->paired[j].addr, st->found[i].addr, 6) == 0;
    if (paired)
      continue;
    if (!found++)
      p->rows[n++] = (bt_row_t){BR_HEAD, 1};
    p->rows[n++] = (bt_row_t){BR_FOUND, (uint8_t)i};
  }
  p->n_rows = n;
  // Back on the selected device (found or paired: pairing moves it), or the
  // selected setting/search row; else the nearest row left.
  int at = -1;
  for (int i = 0; i < n && at < 0; i++) {
    const uint8_t *a = bt_row_addr(p, &p->rows[i]);
    bool dev = p->sel_kind == BR_PAIRED || p->sel_kind == BR_FOUND;
    if (dev ? (a && memcmp(a, p->sel_addr, 6) == 0)
            : p->rows[i].kind == p->sel_kind)
      at = i;
  }
  if (at >= 0)
    p->sel = at;
  if (p->sel >= n)
    p->sel = n - 1;
  while (p->sel > 0 && p->rows[p->sel].kind == BR_HEAD)
    p->sel--;
  bt_note_sel(p);
}

static void bt_move(bt_page_t *p, int d) {
  int s = p->sel;
  for (int k = 0; k < p->n_rows; k++) {
    s = (s + d + p->n_rows) % p->n_rows;
    if (p->rows[s].kind != BR_HEAD)
      break;
  }
  p->sel = s;
  bt_note_sel(p);
}

static bool bt_peer_is(const bt_pad_status_t *st, const uint8_t addr[6]) {
  return st->link != BT_PAD_LINK_NONE && memcmp(st->peer.addr, addr, 6) == 0;
}

static void bt_row_text(const bt_page_t *p, const bt_row_t *r, char *out,
                        size_t n, uint16_t *fg) {
  const bt_pad_status_t *st = &p->st;
  char a[18];
  *fg = COLOR_WHITE;
  switch (r->kind) {
  case BR_POWER: {
    static const char *const k[] = {"Off", "Starting...", "On", "Failed"};
    snprintf(out, n, "Bluetooth: %s",
             !st->enabled && st->power == BT_PAD_OFF ? "Off"
                                                     : k[st->power & 3]);
    break;
  }
  case BR_SEARCH:
    snprintf(out, n, "%s", st->scanning ? "Searching... (Enter: stop)"
                                        : "Search for controllers");
    if (st->link != BT_PAD_LINK_NONE)
      *fg = COLOR_GRAY;
    break;
  case BR_HEAD:
    snprintf(out, n, "%s", r->idx ? "Found" : "Paired");
    *fg = RGB565(130, 160, 220);
    break;
  case BR_PAIRED: {
    const bt_pad_record_t *pr = &st->paired[r->idx];
    bt_pad_addr_str(pr->addr, a);
    const char *tag = "";
    if (bt_peer_is(st, pr->addr))
      tag = st->link == BT_PAD_LINK_CONNECTED ? "  connected" : "  ...";
    snprintf(out, n, "%.24s%s", pr->name[0] ? pr->name : a, tag);
    if (bt_peer_is(st, pr->addr) && st->link == BT_PAD_LINK_CONNECTED)
      *fg = COLOR_GREEN;
    break;
  }
  case BR_FOUND: {
    const bt_pad_device_t *d = &st->found[r->idx];
    bt_pad_addr_str(d->addr, a);
    snprintf(out, n, "%.30s%s", d->name[0] ? d->name : a,
             bt_peer_is(st, d->addr) ? "  ..." : "");
    if (!bt_is_pad_cod(d->cod))
      *fg = COLOR_GRAY; // not a gamepad by its class: listed, dimmed
    break;
  }
  }
}

static void bt_draw(const bt_page_t *p) {
  int h = 1 + TITLE_H + 1 + p->n_rows * ITEM_H + ITEM_H + 1 + 2 * FOOTER_H + 1;
  int px = (FB_WIDTH - BT_PANEL_W) / 2;
  int py = (FB_HEIGHT - h) / 2;
  display_draw_rect(px, py, BT_PANEL_W, h, C_BORDER);
  display_fill_rect(px + 1, py + 1, BT_PANEL_W - 2, h - 2, C_PANEL_BG);
  display_fill_rect(px + 1, py + 1, BT_PANEL_W - 2, TITLE_H, C_TITLE_BG);
  display_draw_text(px + (BT_PANEL_W - display_text_width("Bluetooth")) / 2,
                    py + 5, "Bluetooth", COLOR_WHITE, C_TITLE_BG);
  display_fill_rect(px + 1, py + 1 + TITLE_H, BT_PANEL_W - 2, 1, C_BORDER);
  int y = py + 2 + TITLE_H;
  for (int i = 0; i < p->n_rows; i++, y += ITEM_H) {
    const bt_row_t *r = &p->rows[i];
    bool sel = i == p->sel;
    uint16_t bg = sel ? C_SEL_BG : C_PANEL_BG, fg;
    char label[48];
    bt_row_text(p, r, label, sizeof(label), &fg);
    if (sel)
      display_fill_rect(px + 1, y, BT_PANEL_W - 2, ITEM_H, bg);
    if (r->kind == BR_HEAD) {
      display_draw_text(px + 6, y + 2, label, fg, bg);
      continue;
    }
    display_draw_text(px + 4, y + 2, sel ? ">" : " ", COLOR_WHITE, bg);
    display_draw_text(px + (r->kind == BR_PAIRED || r->kind == BR_FOUND
                                ? 18 : 10),
                      y + 2, label, fg, bg);
  }
  const char *note = p->msg[0] ? p->msg : p->st.note;
  char line[44];
  snprintf(line, sizeof(line), "%.40s", note);
  display_draw_text(px + 4, y + 2, line, COLOR_YELLOW, C_PANEL_BG);
  y += ITEM_H;
  display_fill_rect(px + 1, y, BT_PANEL_W - 2, 1, C_BORDER);
  display_fill_rect(px + 1, y + 1, BT_PANEL_W - 2, 2 * FOOTER_H, C_TITLE_BG);
  const bt_row_t *cur = &p->rows[p->sel];
  const char *hint1 = "Enter:select  Esc:back";
  const char *hint2 = p->st.enabled ? "Paired pads reconnect by themselves"
                                    : "Turn on to use a controller";
  if (cur->kind == BR_PAIRED) {
    hint1 = bt_peer_is(&p->st, p->st.paired[cur->idx].addr)
                ? "Enter:disconnect  Esc:back"
                : "Enter:connect  Esc:back";
    hint2 = "Del twice:forget";
  } else if (cur->kind == BR_FOUND) {
    hint1 = "Enter:pair  Esc:back";
    hint2 = "Put the pad in pairing mode";
  } else if (cur->kind == BR_SEARCH) {
    hint2 = "Put the pad in pairing mode";
  }
  display_draw_text(px + 4, y + 3, hint1, COLOR_GRAY, C_TITLE_BG);
  display_draw_text(px + 4, y + 3 + FOOTER_H, hint2, COLOR_GRAY, C_TITLE_BG);
}

static void bt_enter(bt_page_t *p) {
  const bt_pad_status_t *st = &p->st;
  const bt_row_t *r = &p->rows[p->sel];
  p->msg[0] = '\0';
  switch (r->kind) {
  case BR_POWER:
    bt_pad_set_enabled(!st->enabled);
    break;
  case BR_SEARCH:
    if (st->link == BT_PAD_LINK_NONE)
      bt_pad_scan(!st->scanning);
    break;
  case BR_PAIRED: {
    const bt_pad_record_t *pr = &st->paired[r->idx];
    if (bt_peer_is(st, pr->addr))
      bt_pad_disconnect();
    else if (st->link != BT_PAD_LINK_NONE)
      snprintf(p->msg, sizeof(p->msg), "One pad at a time");
    else
      bt_pad_connect(pr->addr, pr->name);
    break;
  }
  case BR_FOUND:
    if (st->link != BT_PAD_LINK_NONE)
      snprintf(p->msg, sizeof(p->msg), "One pad at a time");
    else
      bt_pad_connect(st->found[r->idx].addr, st->found[r->idx].name);
    break;
  default:
    break;
  }
}

// Del twice on the same pad (by address: the rows move under the cursor).
static void bt_forget(bt_page_t *p) {
  const bt_row_t *r = &p->rows[p->sel];
  if (r->kind != BR_PAIRED) {
    p->forget_armed = false;
    return;
  }
  const bt_pad_record_t *pr = &p->st.paired[r->idx];
  if (!p->forget_armed || memcmp(p->forget_addr, pr->addr, 6) != 0) {
    p->forget_armed = true;
    memcpy(p->forget_addr, pr->addr, 6);
    snprintf(p->msg, sizeof(p->msg), "Del again to forget %.20s",
             pr->name[0] ? pr->name : "it");
    return;
  }
  p->forget_armed = false;
  bool ok = bt_pad_forget(p->forget_addr);
  snprintf(p->msg, sizeof(p->msg), ok ? "Forgotten" : "Could not forget it");
}

// Returns true when the menu key left the page: the menu closes with it (as
// from Controls, issue #59).
static bool bluetooth_page(void) {
  bt_page_t *p = (bt_page_t *)umm_malloc(sizeof(bt_page_t));
  if (!p) {
    ctl_alert("Not enough memory for Bluetooth");
    return false;
  }
  memset(p, 0, sizeof(*p));
  p->sel_kind = BR_POWER;
  bool close_menu = false;
  int saved_font = display_get_font();
  display_set_font(0);
  // A menu key pressed before now (the press that opened the menu, or one
  // injected meanwhile) is not this page's.
  kbd_flush_events();
  kbd_consume_menu_press();
  bool redraw = true;
  uint32_t last_poll = 0;
  for (;;) {
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (redraw || now - last_poll >= 250) {
      last_poll = now;
      bt_pad_get_status(&p->st);
      p->st.reports = 0; // counts every HID report: not a reason to redraw
      bt_build_rows(p);
      if (redraw || memcmp(&p->st, &p->shown, sizeof(p->st)) != 0) {
        p->shown = p->st;
        bg_restore();
        bt_draw(p);
        display_flush();
      }
      redraw = false;
    }
    kbd_poll();
    dev_commands_poll();
    dev_commands_process();
    if (dev_commands_wants_exit())
      break;
    bt_pad_service(); // a pairing's new bond goes to the SD card
    if (kbd_consume_menu_press()) { // the menu key closes the whole menu
      close_menu = true;
      break;
    }
    uint32_t pressed = kbd_get_buttons_pressed() | kbd_get_pad_nav_pressed();
    if (pressed & BTN_ESC)
      break;
    if (pressed & (BTN_UP | BTN_DOWN)) {
      bt_move(p, (pressed & BTN_DOWN) ? 1 : -1);
      p->forget_armed = false;
      p->msg[0] = '\0';
      redraw = true;
    }
    if (pressed & BTN_ENTER) {
      p->forget_armed = false;
      bt_enter(p);
      redraw = true;
    }
    if (pressed & BTN_DEL) {
      bt_forget(p);
      redraw = true;
    }
    watchdog_update();
    sleep_ms(16);
  }
  bt_pad_service();
  display_set_font(saved_font);
  umm_free(p);
  return close_menu;
}

// ── Shared menu loop
// ────────────────────────────────────────────────────────────────

// Persist brightness once per menu session (on close / before reboot) rather
// than on every adjustment keypress, to avoid burst SD writes.
static void save_brightness_if_changed(uint8_t entry_brightness) {
  if (s_brightness == entry_brightness)
    return;
  char buf[8];
  snprintf(buf, sizeof(buf), "%u", s_brightness);
  config_set("brightness", buf);
  config_save();
}

// context: 0=launcher, 1=Lua app, 2=native app
// Returns true if Exit App was selected.
static bool menu_loop(lua_State *L, int context) {
  bool has_exit = (context != 0);   // both Lua and native apps have Exit App
  bool is_launcher = (context == 0);
  menu_page_t page = PAGE_MAIN;
  flat_item_t items[SYSMENU_MAX_APP_ITEMS + 12];
  int count = build_items(items, page, has_exit, is_launcher);

  int panel_h = 32 + count * ITEM_H;
  int panel_x = (FB_WIDTH - PANEL_W) / 2;
  int panel_y = (FB_HEIGHT - panel_h) / 2;

  // The menu is laid out for the built-in font whatever the app selected;
  // the app's font comes back before its item callback runs.
  int menu_saved_font = display_get_font();
  display_set_font(0);

  int bat = kbd_get_battery_percent();

  // Keep the app's screen to give back on close: both framebuffers, in their
  // roles (display_restore_buffers). 400 KB of PSRAM, held only while the
  // menu is open; not at the launcher, which redraws itself after the menu.
  // It is the extra: taken after the menu's own backdrop, and given up again
  // if it cost the Controls page its block (the page's own test, so umm's
  // block rounding and a second free block count as they will there; the
  // freed copy merges back, leaving the heap as it was). So on any heap the
  // menu keeps its backdrop and the Controls page whenever it did without the
  // copy. Without the memory (a nearly full or fragmented heap) the menu
  // closes over the darkened screen, as it always did, until the app redraws.
  bg_alloc();
  uint16_t *app_screen = NULL;
  if (!is_launcher) {
    app_screen = (uint16_t *)umm_malloc(
        2 * FB_WIDTH * FB_HEIGHT * sizeof(uint16_t));
    if (app_screen && lua_psram_alloc_largest_block() < CTL_HEAP_MIN) {
      umm_free(app_screen);
      app_screen = NULL;
    }
  }
  if (app_screen)
    display_save_buffers(app_screen);

  display_darken();
  bg_save();

  // The menu must draw full-screen even if the app set a clip rect.
  int saved_clip_x, saved_clip_y, saved_clip_w, saved_clip_h;
  display_get_clip_rect(&saved_clip_x, &saved_clip_y, &saved_clip_w, &saved_clip_h);
  display_clear_clip_rect();

  // If the app engaged hardware scroll, its GRAM holds a rotated ring image
  // the menu's flushes would display scrambled.  Reset the scroll offset and
  // do NOT restore it on close: apps driving hardware scroll detect the
  // reset via display_get_scroll_offset() and repaint (panels.lua contract).
  // The darkened backdrop may show ring-rotated for such apps — cosmetic.
  display_set_scroll_offset(0);

  // Start from a clean keyboard: an edge from before the menu opened (a key
  // typed during a sys.sleep whose background polls also saw the menu key press,
  // or the app's own last poll) must not select or activate an item. This
  // also ends any background-poll run, so the first kbd_poll below starts a
  // normal poll. The app loses those edges; closing the menu clears the
  // state again anyway (as it always has). What is down now stays hidden until
  // it is released: a key held on must not drive the menu by its repeats, and
  // it may have no report left before the menu closes, whose own
  // kbd_hide_held() then could not know it was down.
  kbd_hide_held();

  int sel = 0;
  uint8_t entry_brightness = s_brightness;
  idle_dim_menu_open(true);
  bool running = true;
  bool need_redraw = true;
  bool need_bg_restore = false;
  bool exit_requested = false;
  for (int i = 0; i < s_app_item_count; i++)
    s_app_items[i].entry = s_app_items[i].cur;
  // The app item chosen, if any: its callback runs after the menu has closed.
  void (*app_cb)(void *user) = NULL;
  void *app_cb_user = NULL;

  while (running) {
    if (need_redraw) {
      if (need_bg_restore) {
        bg_restore();
        need_bg_restore = false;
      }
      draw_panel(items, count, sel, panel_x, panel_y, panel_h, bat, page);
      display_flush();
      need_redraw = false;
    }

    kbd_poll();
    // Pump dev commands (keypress/screenshot/exit) so they don't stall
    // for the entire time this modal is open.
    dev_commands_poll();
    dev_commands_process();
    // Let a dev "exit" unwind this modal (close; the Lua hook handles exit).
    if (dev_commands_wants_exit()) {
      running = false;
      continue;
    }
    // The menu key (Shift+F5, or a pad's Home) toggles: pressed with the menu
    // open it closes the whole menu, from any page, like Esc at the top
    // level. Taking the press here is also what stops it opening the menu
    // again once this one has closed (issue #59).
    if (kbd_consume_menu_press()) {
      running = false;
      continue;
    }
    // A pad drives the menu too (D-pad, A = Enter, B = Esc), so a player
    // with only a gamepad can leave a game: Home opens it, Up reaches Exit.
    uint32_t pressed = kbd_get_buttons_pressed() | kbd_get_pad_nav_pressed();

    if (pressed & BTN_UP) {
      sel = (sel > 0) ? sel - 1 : count - 1;
      need_redraw = true;
    }
    if (pressed & BTN_DOWN) {
      sel = (sel < count - 1) ? sel + 1 : 0;
      need_redraw = true;
    }

    if ((pressed & (BTN_LEFT | BTN_RIGHT)) && items[sel].type == ITEM_APP_OPT) {
      app_item_t *ai = &s_app_items[items[sel].app_idx];
      if (pressed & BTN_LEFT)
        ai->cur = ai->cur > 0 ? ai->cur - 1 : 0;
      if (pressed & BTN_RIGHT)
        ai->cur = ai->cur + 1 < ai->n ? ai->cur + 1 : ai->n - 1;
      need_redraw = true;
    }

    // Left / Right: adjust brightness when on Brightness item
    if ((pressed & BTN_LEFT) && items[sel].type == ITEM_BRIGHTNESS) {
      s_brightness = (s_brightness >= 16) ? s_brightness - 16 : 0;
      kbd_set_backlight(s_brightness);
      idle_dim_set_brightness(s_brightness);
      need_redraw = true;
    }
    if ((pressed & BTN_RIGHT) && items[sel].type == ITEM_BRIGHTNESS) {
      s_brightness = (s_brightness <= 239) ? s_brightness + 16 : 255;
      kbd_set_backlight(s_brightness);
      idle_dim_set_brightness(s_brightness);
      need_redraw = true;
    }

    if (pressed & BTN_ENTER) {
      switch (items[sel].type) {
      case ITEM_APP_CB:
        app_cb = s_app_items[items[sel].app_idx].callback;
        app_cb_user = s_app_items[items[sel].app_idx].user;
        running = false;
        break;
      case ITEM_APP_OPT: {
        app_item_t *ai = &s_app_items[items[sel].app_idx];
        ai->cur = (ai->cur + 1) % ai->n;
        need_redraw = true;
        break;
      }
      case ITEM_BRIGHTNESS:
        s_brightness = (s_brightness <= 239) ? s_brightness + 16 : 0;
        kbd_set_backlight(s_brightness);
        idle_dim_set_brightness(s_brightness);
        need_redraw = true;
        break;
      case ITEM_BATTERY:
      case ITEM_RAM_INFO:
      case ITEM_WIFI_STATUS:
        break; // read-only items
      case ITEM_WIFI:
        break; // legacy, unused
      case ITEM_SETTINGS:
        page = PAGE_SETTINGS;
        count = build_items(items, page, has_exit, is_launcher);
        panel_h = 32 + count * ITEM_H;
        panel_y = (FB_HEIGHT - panel_h) / 2;
        sel = 0;
        need_bg_restore = true;
        need_redraw = true;
        break;
      case ITEM_WIFI_TOGGLE:
        if (wifi_is_available()) {
          { wifi_status_t wst = wifi_get_status();
          if (wst == WIFI_STATUS_CONNECTED || wst == WIFI_STATUS_ONLINE) {
            wifi_disconnect();
          } else {
            const char *ssid = config_get("wifi_ssid");
            const char *pass = config_get("wifi_pass");
            if (ssid && ssid[0])
              wifi_connect(ssid, pass ? pass : "");
            else
              run_wifi_config(); // no saved credentials, prompt
          }}
          need_bg_restore = true;
          need_redraw = true;
        }
        break;
      case ITEM_WIFI_SETTINGS:
        if (wifi_is_available()) {
          run_wifi_config();
          need_bg_restore = true;
          need_redraw = true;
        }
        break;
      case ITEM_TIMEZONE:
        tz_picker_show();
        need_bg_restore = true;
        need_redraw = true;
        break;
      case ITEM_REMOUNT_SD: {
        display_fill_rect(panel_x + 10, panel_y + panel_h / 2 - 10,
                          PANEL_W - 20, 30, C_TITLE_BG);
        display_draw_text(panel_x + 15, panel_y + panel_h / 2 - 5,
                          "Remounting SD...", COLOR_WHITE, C_TITLE_BG);
        display_flush();

        if (sdcard_remount()) {
          display_fill_rect(panel_x + 10, panel_y + panel_h / 2 - 10,
                            PANEL_W - 20, 30, COLOR_GREEN);
          display_draw_text(panel_x + 15, panel_y + panel_h / 2 - 5,
                            "SD Remounted!", COLOR_BLACK, COLOR_GREEN);
          display_flush();
          sleep_ms(800);
          if (is_launcher)
            launcher_refresh_apps();
        } else {
          display_fill_rect(panel_x + 10, panel_y + panel_h / 2 - 10,
                            PANEL_W - 20, 30, COLOR_RED);
          display_draw_text(panel_x + 15, panel_y + panel_h / 2 - 5,
                            "Remount Failed!", COLOR_WHITE, COLOR_RED);
          display_flush();
          sleep_ms(1500);
        }
        need_bg_restore = true;
        need_redraw = true;
        break;
      }
      case ITEM_USB_MSC: {
        usb_msc_enter_mode();
        kbd_clear_state();
        kbd_recover_i2c_bus();
        if (is_launcher)
          launcher_refresh_apps();
        need_bg_restore = true;
        need_redraw = true;
        break;
      }
      case ITEM_SCREENSHOT:
        screenshot_schedule(250);
        kbd_clear_state();
        running = false;
        break;
      case ITEM_REBOOT:
        save_brightness_if_changed(entry_brightness);
#ifdef PICODECK_SIMULATOR
        // No reset to model: leave as Exit App does (sys.reboot, the same),
        // and at the launcher just close the menu.
        printf("[SIM] Reboot: back to the launcher\n");
        exit_requested = !is_launcher;
        running = false;
#else
        crashlog_clear_running(); // intentional — not an unclean exit
        kbd_prepare_reset();
        watchdog_enable(1, true);
        for (;;)
          tight_loop_contents();
#endif
        break;
      case ITEM_REBOOT_FLASH:
        save_brightness_if_changed(entry_brightness);
        crashlog_clear_running();
        kbd_prepare_reset();
        reset_usb_boot(0, 0);
        break; /* unreachable */
      case ITEM_BATTERY_PCT:
        config_set("battery_pct", ui_battery_pct_enabled() ? "0" : "1");
        config_save();
        need_redraw = true;
        break;
      case ITEM_SHOW_FPS:
        // Off -> Top right -> Top left -> Bottom right -> Bottom left (Off
        // removes the key); the overlay picks it up when the menu closes.
        config_set("show_fps", os_overlay_fps_key((os_overlay_fps_mode() + 1) %
                                                  OS_FPS_MODES));
        config_save();
        need_redraw = true;
        break;
      case ITEM_CONTROLS:
        if (controls_page(!is_launcher))
          running = false; // the menu key left Controls: close the menu
        need_bg_restore = true;
        need_redraw = true;
        break;
      case ITEM_BLUETOOTH:
        if (bluetooth_page())
          running = false; // the menu key left Bluetooth: close the menu
        need_bg_restore = true;
        need_redraw = true;
        break;
      case ITEM_DEFAULT_APPS:
        if (default_apps_run())
          running = false; // the menu key left the page: close the menu
        need_bg_restore = true;
        need_redraw = true;
        break;
      case ITEM_WIFI_AUTO_DISCONNECT:
        s_wifi_auto_disconnect = !s_wifi_auto_disconnect;
        config_set("wifi_auto_disconnect", s_wifi_auto_disconnect ? "1" : "0");
        config_save();
        need_redraw = true;
        break;
      case ITEM_DEV_MODE:
        s_dev_mode = !s_dev_mode;
        config_set("dev_mode", s_dev_mode ? "1" : "0");
        config_save();
        count = build_items(items, page, has_exit, is_launcher);
        panel_h = 32 + count * ITEM_H;
        panel_y = (FB_HEIGHT - panel_h) / 2;
        if (sel >= count) sel = count - 1;
        need_redraw = true;
        break;
      case ITEM_EXIT:
        exit_requested = true;
        running = false;
        break;
      }
    }

    if (pressed & BTN_ESC) {
      if (page == PAGE_SETTINGS) {
        page = PAGE_MAIN;
        count = build_items(items, page, has_exit, is_launcher);
        panel_h = 32 + count * ITEM_H;
        panel_y = (FB_HEIGHT - panel_h) / 2;
        sel = 0;
        need_bg_restore = true;
        need_redraw = true;
      } else {
        running = false;
      }
    }

    watchdog_update();
    sleep_ms(16);
  }
  if (app_screen) {
    display_restore_buffers(app_screen);
    umm_free(app_screen);
  }
  bg_free();
  // Whatever is still down, the key or pad button that closed the menu first
  // of all, stays hidden from the app until it is released: a game comparing
  // held levels would read it as a fresh press (issue #60).
  kbd_hide_held();
  // That keeps a latched menu press, as kbd_clear_state() does. The loop takes
  // one at the top of every pass (the OS modals it opens take theirs too); this
  // catches only one injected during the teardown or after a dev exit, which
  // the app's service pass would turn into a second menu.
  kbd_consume_menu_press();
  save_brightness_if_changed(entry_brightness);
  idle_dim_menu_open(false);
  display_set_clip_rect(saved_clip_x, saved_clip_y, saved_clip_w, saved_clip_h);
  os_overlay_reload();  // the Show FPS setting; the menu drew over the overlays
  display_set_font(menu_saved_font);
  // An app item's callback runs last, once the menu is gone: against the
  // app's own screen and clip rect, from a clean keyboard, and free to leave
  // by longjmp (a Lua error, sys.exit()) with nothing of the menu's left
  // allocated.
  // Changed option rows report first, in row order, then the chosen action
  // row. Which rows changed is read once, before the first callback: one may
  // open the menu again (a service pass), which takes `entry` afresh. One
  // that clears the rows (clearMenuItems) bumps s_clear_gen: the slots then
  // hold other rows or none, so nothing more of this visit runs. A callback
  // may also leave by longjmp (an error, sys.exit()).
  uint8_t changed = 0;
  for (int i = 0; i < s_app_item_count; i++)
    if (s_app_items[i].is_option && s_app_items[i].cur != s_app_items[i].entry)
      changed |= (uint8_t)(1u << i);
  const uint8_t gen = s_clear_gen;
  for (int i = 0; i < SYSMENU_MAX_APP_ITEMS && s_clear_gen == gen; i++) {
    if (changed & (1u << i)) {
      const app_item_t *ai = &s_app_items[i];
      ai->opt_cb(ai->user, ai->cur,
                 ai->opts + ai->cur * (SYSMENU_OPT_VALUE_MAX + 1));
    }
  }
  if (app_cb && s_clear_gen == gen)
    app_cb(app_cb_user);
  // Exit App drops the rows only now, so the changed options above ran first.
  if (exit_requested)
    system_menu_clear_items();
  return exit_requested;
}

// ── Public API
// ────────────────────────────────────────────────────────────────

void system_menu_init(void) {
  s_app_item_count = 0;
  s_brightness = config_parse_brightness(config_get("brightness"));
  const char *dm = config_get("dev_mode");
  s_dev_mode = (dm && strcmp(dm, "1") == 0);
  const char *wad = config_get("wifi_auto_disconnect");
  s_wifi_auto_disconnect = (!wad || strcmp(wad, "0") != 0);
}

void system_menu_add_item(const char *label, void (*callback)(void *user),
                          void *user) {
  if (s_app_item_count >= SYSMENU_MAX_APP_ITEMS)
    return;
  app_item_t *it = &s_app_items[s_app_item_count++];
  strncpy(it->label, label, sizeof(it->label) - 1);
  it->label[sizeof(it->label) - 1] = '\0';
  it->callback = callback;
  it->user = user;
  it->is_option = false;
  it->opts = NULL;
  it->n = it->cur = it->entry = 0;
}

bool system_menu_add_option(const char *label, const char *const *options,
                            int n, int current,
                            void (*callback)(void *user, int index,
                                             const char *value),
                            void *user) {
  if (s_app_item_count >= SYSMENU_MAX_APP_ITEMS || !label ||
      strlen(label) > SYSMENU_OPT_LABEL_MAX || !options || !callback ||
      n < 1 || n > SYSMENU_OPT_MAX || current < 0 || current >= n)
    return false;
  for (int i = 0; i < n; i++)
    if (!options[i] || strlen(options[i]) > SYSMENU_OPT_VALUE_MAX)
      return false;
  char *opts = (char *)umm_malloc((size_t)n * (SYSMENU_OPT_VALUE_MAX + 1));
  if (!opts)
    return false;
  for (int i = 0; i < n; i++)
    strcpy(opts + i * (SYSMENU_OPT_VALUE_MAX + 1), options[i]);
  app_item_t *it = &s_app_items[s_app_item_count++];
  strncpy(it->label, label, sizeof(it->label) - 1);
  it->label[sizeof(it->label) - 1] = '\0';
  it->opt_cb = callback;
  it->user = user;
  it->is_option = true;
  it->opts = opts;
  it->n = (uint8_t)n;
  it->cur = it->entry = (uint8_t)current;
  return true;
}

void system_menu_clear_items(void) {
  for (int i = 0; i < s_app_item_count; i++) {
    if (s_app_items[i].opts)
      umm_free(s_app_items[i].opts);
    memset(&s_app_items[i], 0, sizeof(s_app_items[i]));
  }
  s_app_item_count = 0;
  s_clear_gen++;
}

bool system_menu_get_wifi_auto_disconnect(void) { return s_wifi_auto_disconnect; }

void system_menu_show(lua_State *L) {
  // L==NULL → launcher (context 0), L!=NULL → Lua app (context 1)
  int context = (L != NULL) ? 1 : 0;
  bool exit = menu_loop(L, context);
  if (exit && L != NULL)
    lua_bridge_raise_exit(L); /* does longjmp */
}

bool system_menu_show_for_native(void) {
  return menu_loop(NULL, 2); // context 2 = native app
}
