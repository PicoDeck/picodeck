#include "open_with.h"
#include "lua_psram_alloc.h"
#include "sim_hooks.h"
#include "../drivers/display.h"
#include "../drivers/keyboard.h"
#include "../dev_commands.h"
#include "os.h"

#include "hardware/watchdog.h"
#include "pico/stdlib.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "umm_malloc.h"

// ── Visual constants (the system menu's, as file_browser.c) ─────────────────

#define OW_PANEL_W 300
#define OW_TITLE_H 16
#define OW_SUB_H 12
#define OW_ITEM_H 13
#define OW_FOOTER_H 12
#define OW_VISIBLE 10
#define OW_CELL 6                      // font 0's advance
#define OW_CELLS ((OW_PANEL_W - 8) / OW_CELL)

#define OW_C_PANEL_BG RGB565(20, 28, 50)
#define OW_C_TITLE_BG RGB565(10, 14, 30)
#define OW_C_SEL_BG RGB565(40, 80, 160)
#define OW_C_BORDER RGB565(80, 100, 150)
#define OW_C_TAG RGB565(150, 175, 225)

// The screen behind the list: both framebuffers, kept only with room to spare.
#define OW_SCREEN_BYTES (2u * FB_WIDTH * FB_HEIGHT * sizeof(uint16_t))
#define OW_SCREEN_SPARE (64u * 1024u)

// Draws s from x in font 0, at most max_cells cells: ASCII as it is, "…" and
// "·" (UTF-8) as glyphs drawn here (the font has neither), any other byte
// past 0x7E as the font draws it (a blank cell). Returns the cells drawn.
static int ow_text(int x, int y, const char *s, uint16_t fg, uint16_t bg, int max_cells) {
  char run[64];
  int rn = 0, cells = 0, rx = x;
  const unsigned char *p = (const unsigned char *)(s ? s : "");
  while (*p && cells < max_cells) {
    int special = 0, len = 1;
    if (p[0] == 0xE2 && p[1] == 0x80 && p[2] == 0xA6) {
      special = 1;                     // U+2026 HORIZONTAL ELLIPSIS
      len = 3;
    } else if (p[0] == 0xC2 && p[1] == 0xB7) {
      special = 2;                     // U+00B7 MIDDLE DOT
      len = 2;
    }
    if (rn && (special || rn == (int)sizeof(run) - 1)) {
      run[rn] = '\0';
      display_draw_text(rx, y, run, fg, bg);
      rx += rn * OW_CELL;
      rn = 0;
    }
    if (special) {
      display_fill_rect(rx, y, OW_CELL, 8, bg);
      if (special == 1)
        for (int i = 0; i < 3; i++)
          display_fill_rect(rx + i * 2, y + 6, 1, 1, fg);
      else
        display_fill_rect(rx + 2, y + 3, 2, 2, fg);
      rx += OW_CELL;
    } else {
      run[rn++] = (char)*p;
    }
    cells++;
    p += len;
  }
  if (rn) {
    run[rn] = '\0';
    display_draw_text(rx, y, run, fg, bg);
  }
  return cells;
}

// The cells ow_text would draw for s (no limit).
static int ow_cells(const char *s) {
  int n = 0;
  for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; n++) {
    if (p[0] == 0xE2 && p[1] == 0x80 && p[2] == 0xA6)
      p += 3;
    else if (p[0] == 0xC2 && p[1] == 0xB7)
      p += 2;
    else
      p++;
  }
  return n;
}

static int ow_visible(const open_with_view_t *v) {
  int n = v->n_rows < OW_VISIBLE ? v->n_rows : OW_VISIBLE;
  return n < 1 ? 1 : n;
}

static void ow_draw(const open_with_view_t *v, int sel, int scroll) {
  int visible = ow_visible(v);
  int tick_h = v->show_always ? OW_ITEM_H + 1 : 0;
  int panel_h = 1 + OW_TITLE_H + OW_SUB_H + 1 + visible * OW_ITEM_H + 1 + tick_h +
                OW_FOOTER_H + 1;
  int px = (FB_WIDTH - OW_PANEL_W) / 2;
  int py = (FB_HEIGHT - panel_h) / 2;
  int inner_w = OW_PANEL_W - 2;

  display_draw_rect(px, py, OW_PANEL_W, panel_h, OW_C_BORDER);

  // Title, and where the selection is when the list scrolls.
  display_fill_rect(px + 1, py + 1, inner_w, OW_TITLE_H, OW_C_TITLE_BG);
  ow_text(px + 4, py + 4, v->title, COLOR_WHITE, OW_C_TITLE_BG, OW_CELLS - 8);
  if (v->n_rows > visible) {
    char pos[24];
    snprintf(pos, sizeof(pos), "%d/%d", sel + 1, v->n_rows);
    display_draw_text(px + OW_PANEL_W - 4 - (int)strlen(pos) * OW_CELL, py + 4, pos,
                      COLOR_GRAY, OW_C_TITLE_BG);
  }

  // The file name, its end kept when it is too long (the extension).
  int sub_y = py + 1 + OW_TITLE_H;
  display_fill_rect(px + 1, sub_y, inner_w, OW_SUB_H, OW_C_PANEL_BG);
  const char *name = v->subtitle ? v->subtitle : "";
  int name_len = (int)strlen(name);
  if (name_len > OW_CELLS) {
    char cut[OW_CELLS + 1];
    snprintf(cut, sizeof(cut), "...%s", name + name_len - (OW_CELLS - 3));
    display_draw_text(px + 4, sub_y + 2, cut, COLOR_GRAY, OW_C_PANEL_BG);
  } else {
    display_draw_text(px + 4, sub_y + 2, name, COLOR_GRAY, OW_C_PANEL_BG);
  }
  display_fill_rect(px + 1, sub_y + OW_SUB_H, inner_w, 1, OW_C_BORDER);

  // Rows: "> label" and the tag on the right.
  int items_y = sub_y + OW_SUB_H + 1;
  for (int i = 0; i < visible; i++) {
    int idx = scroll + i;
    int iy = items_y + i * OW_ITEM_H;
    bool selected = idx == sel;
    uint16_t bg = selected ? OW_C_SEL_BG : OW_C_PANEL_BG;
    display_fill_rect(px + 1, iy, inner_w, OW_ITEM_H, bg);
    if (idx >= v->n_rows)
      continue;
    const char *tag = v->tags ? v->tags[idx] : NULL;
    int tag_cells = tag ? ow_cells(tag) : 0;
    int label_cells = OW_CELLS - 2 - (tag_cells ? tag_cells + 2 : 0);
    display_draw_text(px + 4, iy + 2, selected ? ">" : " ", COLOR_WHITE, bg);
    ow_text(px + 4 + 2 * OW_CELL, iy + 2, v->labels ? v->labels[idx] : "", COLOR_WHITE, bg,
            label_cells);
    if (tag_cells)
      ow_text(px + OW_PANEL_W - 4 - tag_cells * OW_CELL, iy + 2, tag, OW_C_TAG, bg, tag_cells);
  }
  int div_y = items_y + visible * OW_ITEM_H;
  display_fill_rect(px + 1, div_y, inner_w, 1, OW_C_BORDER);

  // "[x] Always use this app for .ext"
  int next_y = div_y + 1;
  if (v->show_always) {
    display_fill_rect(px + 1, next_y, inner_w, OW_ITEM_H, OW_C_PANEL_BG);
    display_draw_text(px + 4, next_y + 2, v->always ? "[x] " : "[ ] ", COLOR_WHITE,
                      OW_C_PANEL_BG);
    ow_text(px + 4 + 4 * OW_CELL, next_y + 2, v->always_label, COLOR_WHITE, OW_C_PANEL_BG,
            OW_CELLS - 4);
    display_fill_rect(px + 1, next_y + OW_ITEM_H, inner_w, 1, OW_C_BORDER);
    next_y += OW_ITEM_H + 1;
  }

  display_fill_rect(px + 1, next_y, inner_w, OW_FOOTER_H, OW_C_TITLE_BG);
  ow_text(px + 4, next_y + 2,
          v->show_always ? "Enter open \xC2\xB7 Space tick \xC2\xB7 Esc cancel"
                         : "Enter open \xC2\xB7 Esc cancel",
          COLOR_GRAY, OW_C_TITLE_BG, OW_CELLS);
}

static bool s_menu_key;  // the last list ended on the menu key

bool open_with_menu_key(void) { return s_menu_key; }

static int open_with_loop(open_with_view_t *v) {
  int n = v->n_rows;
  int visible = ow_visible(v);
  int sel = (v->selected >= 0 && v->selected < n) ? v->selected : 0;
  int scroll = sel >= visible ? sel - visible + 1 : 0;

  // Start from a clean keyboard, and hide what is down now until it is
  // released: the list is often opened by an Enter (the File Manager's), and
  // a held Enter repeats as fresh presses with a '\n' each (the STM32), which
  // would answer it, with "Always use" ticked saving row 0 as the default.
  // kbd_clear_state alone forgets that the key is down (as menu_loop, #60).
  kbd_hide_held();
  kbd_consume_menu_press();  // a stale press was not made here

  bool redraw = true, shown = false;
  while (true) {
    if (redraw) {
      ow_draw(v, sel, scroll);
      display_flush();
      redraw = false;
    }
    if (!shown) {
      // Drawn, and the keyboard taken: a key from now on is an answer (the
      // E2E tests wait for this line before they press one).
      shown = true;
      printf("[OPEN] list shown\n");
      sim_log_os("[OPEN] list shown");
    }

    kbd_poll();
    // Serve dev commands (keypress, screenshot, exit) while the list is up.
    dev_commands_poll();
    dev_commands_process();
    if (dev_commands_wants_exit())
      return -1;
    // The menu key cancels, like Esc, and takes the latch so that it does
    // not open the system menu once the list has gone.
    if (kbd_consume_menu_press()) {
      s_menu_key = true;
      return -1;
    }

    uint32_t btns = kbd_get_buttons_pressed();
    uint32_t nav = kbd_get_pad_nav_pressed();  // a pad: D-pad, A = Enter, B = Esc
    char c = kbd_get_char();

    if ((btns | nav) & BTN_ESC)
      return -1;
    if (c == ' ' && v->show_always) {
      v->always = !v->always;
      redraw = true;
    }
    // A keyboard Enter is taken from its '\n', which comes after the
    // characters typed before it (a Space then Enter ticks, then opens); a
    // bare Enter edge with no character pending is an injected one.
    if (c == '\n' || (nav & BTN_ENTER) || (!c && (btns & BTN_ENTER)))
      return sel;
    uint32_t moves = btns | nav;
    if (moves & BTN_UP) {
      sel = sel > 0 ? sel - 1 : n - 1;
      redraw = true;
    }
    if (moves & BTN_DOWN) {
      sel = sel < n - 1 ? sel + 1 : 0;
      redraw = true;
    }
    if (sel < scroll)
      scroll = sel;
    if (sel >= scroll + visible)
      scroll = sel - visible + 1;

    watchdog_update();
    sleep_ms(16);
  }
}

int open_with_run(open_with_view_t *v) {
  s_menu_key = false;
  if (!v || v->n_rows <= 0)
    return -1;
  // System UI: the built-in font and the whole screen, whatever the app set.
  int saved_font = display_get_font();
  display_set_font(0);
  int cx, cy, cw, ch;
  display_get_clip_rect(&cx, &cy, &cw, &ch);
  display_clear_clip_rect();

  // The app's screen comes back on a cancel, when there is room to keep it.
  uint16_t *screen = NULL;
  if (lua_psram_alloc_largest_block() >= OW_SCREEN_BYTES + OW_SCREEN_SPARE) {
    screen = (uint16_t *)umm_malloc(OW_SCREEN_BYTES);
    if (screen)
      display_save_buffers(screen);
  }
  display_darken();

  int chosen = open_with_loop(v);

  if (screen) {
    if (chosen < 0)
      display_restore_buffers(screen);
    umm_free(screen);
  }
  // What is down, the answering key first of all, stays out of the app's
  // reads until it is released.
  kbd_hide_held();
  display_set_clip_rect(cx, cy, cw, ch);
  display_set_font(saved_font);
  return chosen;
}
