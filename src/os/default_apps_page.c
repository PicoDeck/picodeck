#include "default_apps_page.h"

#include "app_stack.h"
#include "file_types.h"
#include "launcher.h"
#include "lua_psram_alloc.h"
#include "menu_style.h"
#include "open_with.h"
#include "os.h"
#include "sim_hooks.h"
#include "../dev_commands.h"
#include "../drivers/display.h"
#include "../drivers/keyboard.h"

#include "hardware/watchdog.h"
#include "pico/stdlib.h"
#include "umm_malloc.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define DA_PANEL_W 264
#define DA_VISIBLE 10
#define DA_TAB_X1 90          // the By app cell, from the panel's left edge
#define DA_TAB_W 80
#define DA_COL_KIND 62        // columns of a By type row, from the panel's left edge
#define DA_COL_LABEL 164
// The store (10.5 KB), the page's state (~5 KB), and the file's text while
// it loads or saves (up to FT_STORE_MAX_BYTES): checked first, as Controls
// does, so that a failed allocation inside the load is not read as a bad file.
#define DA_HEAP_MIN (64u * 1024u)

enum { TAB_TYPE, TAB_APP };

typedef struct {
  ft_store_t *store;
  int tab;
  int sel[2], top[2];
  int n_types, n_apps;
  ft_handler_t h[FT_ROWS_MAX];       // the apps that open something (n_apps)
  ft_type_row_t types[FT_TYPES_MAX];
  const char *labels[FT_ROWS_MAX];   // the "Open with..." list
  const char *tags[FT_ROWS_MAX];
  uint8_t map[FT_ROWS_MAX];          // list row -> handler
  char log[320];                     // the rows line
  char msg[160];                     // the other lines
} da_t;

// One line to the serial console and to the simulator's test log (nothing on
// the firmware).  The text is built in the page's state, not on the 4 KB stack.
static void da_emit(const char *line) {
  printf("%s\n", line);
  sim_log_os("%s", line);
}

static void da_log(da_t *d, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void da_log(da_t *d, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(d->msg, sizeof(d->msg), fmt, ap);
  va_end(ap);
  da_emit(d->msg);
}

static const char *app_name(const ft_handler_t *h) {
  return h->name && h->name[0] ? h->name : h->id;
}

// Does handler h open `ext` (a space-separated list)?
static bool opens_has(const ft_handler_t *h, const char *ext) {
  size_t n = strlen(ext);
  const char *p = h->opens;
  while (p && *p) {
    while (*p == ' ')
      p++;
    const char *e = p;
    while (*e && *e != ' ')
      e++;
    if ((size_t)(e - p) == n && memcmp(p, ext, n) == 0)
      return true;
    p = e;
  }
  return false;
}

// "<name>: ext, ext, ..." cut to `maxw` pixels, in `n` bytes (NUL included).
static void app_text(const ft_handler_t *h, char *out, size_t n, int maxw) {
  if (n == 0)
    return;
  size_t k = (size_t)snprintf(out, n, "%s: ", app_name(h));
  if (k >= n)  // a long name: snprintf returns the length it wanted
    k = n - 1;
  for (const char *p = h->opens; p && *p && k + 2 < n; p++) {
    if (*p == ' ') {
      if (k + 3 < n && out[k - 1] != ' ') {
        out[k++] = ',';
        out[k++] = ' ';
      }
    } else {
      out[k++] = *p;
    }
  }
  while (k > 0 && (out[k - 1] == ' ' || out[k - 1] == ','))
    k--;
  out[k] = '\0';
  if (display_text_width(out) <= maxw)
    return;
  while (k > 3 && display_text_width(out) > maxw) {
    k--;
    out[k] = '\0';
    if (display_text_width(out) + display_text_width("...") <= maxw) {
      // "..." and its NUL need k + 4 <= n; k can be n - 2 here (a long name
      // filled the buffer, and a narrow "..." fits after one wide character).
      if (k + 4 > n) {
        if (n < 4)
          return;  // no room for "...": the cut text, terminated at k
        k = n - 4;
      }
      memcpy(out + k, "...", 4);
      return;
    }
  }
}

// ── State ───────────────────────────────────────────────────────────────────

static void da_rows(da_t *d) {
  d->n_types = ft_type_rows(d->store, d->h, d->n_apps, d->types, FT_TYPES_MAX);
  for (int t = 0; t < 2; t++) {
    int n = t == TAB_TYPE ? d->n_types : d->n_apps;
    if (d->sel[t] >= n)
      d->sel[t] = n > 0 ? n - 1 : 0;
    if (d->top[t] > d->sel[t])
      d->top[t] = d->sel[t];
  }
}

typedef struct { ft_store_t *s; bool ok; } da_job_t;

static void da_load_on_stack(void *arg) {
  da_job_t *j = (da_job_t *)arg;
  j->s = ft_store_load();
}

static void da_save_on_stack(void *arg) {
  da_job_t *j = (da_job_t *)arg;
  j->ok = ft_store_save(j->s);
}

static bool da_save(da_t *d) {
  da_job_t j = {d->store, false};
  if (app_stack_run_os(da_save_on_stack, &j) && j.ok)
    return true;
  da_log(d, "[DEFAULTS] could not save %s", FT_STORE_PATH);
  system_menu_restore_bg();
  system_menu_alert_box("Could not save the default apps");
  return false;
}

// ── Drawing ─────────────────────────────────────────────────────────────────

static void da_log_rows(da_t *d) {
  int n = (int)snprintf(d->log, sizeof(d->log), d->tab == TAB_TYPE ? "[DEFAULTS] rows: " : "[DEFAULTS] apps: ");
  int cnt = d->tab == TAB_TYPE ? d->n_types : d->n_apps;
  for (int i = 0; i < cnt && n > 0 && n < (int)sizeof(d->log); i++) {
    char one[64];
    if (d->tab == TAB_TYPE)
      snprintf(one, sizeof(one), ".%s %s", d->types[i].ext, d->types[i].label);
    else
      app_text(&d->h[i], one, sizeof(one), 1000);
    n += snprintf(d->log + n, sizeof(d->log) - (size_t)n, "%s%s", i ? " | " : "", one);
  }
  da_emit(d->log);
}

static void da_draw_row(const da_t *d, int idx, int px, int y, bool sel) {
  uint16_t bg = sel ? C_SEL_BG : C_PANEL_BG;
  char text[96];
  display_fill_rect(px + 1, y, DA_PANEL_W - 2, ITEM_H, bg);
  display_draw_text(px + 4, y + 2, sel ? ">" : " ", COLOR_WHITE, bg);
  if (d->tab == TAB_APP) {
    app_text(&d->h[idx], text, sizeof(text), DA_PANEL_W - 24);
    display_draw_text(px + 10, y + 2, text, COLOR_WHITE, bg);
    return;
  }
  const ft_type_row_t *r = &d->types[idx];
  snprintf(text, sizeof(text), ".%s", r->ext);
  display_draw_text(px + 10, y + 2, text, COLOR_WHITE, bg);
  snprintf(text, sizeof(text), "%.15s", r->kind ? r->kind : r->ext);
  display_draw_text(px + DA_COL_KIND, y + 2, text, COLOR_GRAY, bg);
  snprintf(text, sizeof(text), "%.15s", r->label);
  display_draw_text(px + DA_COL_LABEL, y + 2, text, r->handler < 0 ? C_HEAD : COLOR_WHITE, bg);
}

static void da_draw(const da_t *d) {
  int h = 1 + TITLE_H + 1 + ITEM_H + DA_VISIBLE * ITEM_H + 1 + 2 * FOOTER_H + 1;
  int px = (FB_WIDTH - DA_PANEL_W) / 2;
  int py = (FB_HEIGHT - h) / 2;
  display_draw_rect(px, py, DA_PANEL_W, h, C_BORDER);
  display_fill_rect(px + 1, py + 1, DA_PANEL_W - 2, h - 2, C_PANEL_BG);
  display_fill_rect(px + 1, py + 1, DA_PANEL_W - 2, TITLE_H, C_TITLE_BG);
  display_draw_text(px + (DA_PANEL_W - display_text_width("Default apps")) / 2, py + 5,
                    "Default apps", COLOR_WHITE, C_TITLE_BG);
  display_fill_rect(px + 1, py + 1 + TITLE_H, DA_PANEL_W - 2, 1, C_BORDER);
  int y = py + 2 + TITLE_H;
  for (int t = 0; t < 2; t++) {
    int x = px + (t ? DA_TAB_X1 : 10);
    bool on = d->tab == t;
    if (on)
      display_fill_rect(x, y + 1, DA_TAB_W, ITEM_H - 2, C_BORDER);
    display_draw_text(x + 4, y + 2, t ? "By app" : "By type", on ? COLOR_WHITE : COLOR_GRAY,
                      on ? C_BORDER : C_PANEL_BG);
  }
  y += ITEM_H;
  int n = d->tab == TAB_TYPE ? d->n_types : d->n_apps;
  int top = d->top[d->tab];
  for (int i = 0; i < DA_VISIBLE; i++, y += ITEM_H) {
    if (top + i < n)
      da_draw_row(d, top + i, px, y, top + i == d->sel[d->tab]);
  }
  if (n == 0)
    display_draw_text(px + 10, y - DA_VISIBLE * ITEM_H + 2, "No app opens files yet",
                      COLOR_GRAY, C_PANEL_BG);
  display_fill_rect(px + 1, y, DA_PANEL_W - 2, 1, C_BORDER);
  display_fill_rect(px + 1, y + 1, DA_PANEL_W - 2, 2 * FOOTER_H, C_TITLE_BG);
  const char *hint1 = d->tab == TAB_TYPE ? "Enter:choose  Del:automatic" : "View only";
  display_draw_text(px + 4, y + 3, hint1, COLOR_GRAY, C_TITLE_BG);
  display_draw_text(px + 4, y + 3 + FOOTER_H, "Left/Right:tab  Esc:back", COLOR_GRAY, C_TITLE_BG);
}

// ── Changes ─────────────────────────────────────────────────────────────────

// Enter on a type: the list of its handlers; the chosen one becomes the
// default and every handler of the type counts as seen. Returns true when the
// menu key was pressed in the list.
static bool da_choose(da_t *d) {
  if (d->sel[TAB_TYPE] >= d->n_types)
    return false;
  const ft_type_row_t *r = &d->types[d->sel[TAB_TYPE]];
  int n = 0, at = 0;
  for (int i = 0; i < d->n_apps; i++) {
    if (!opens_has(&d->h[i], r->ext))
      continue;
    if (i == r->handler)
      at = n;
    d->map[n] = (uint8_t)i;
    d->labels[n] = app_name(&d->h[i]);
    d->tags[n] = i == r->handler ? "default"
                 : !ft_is_first_party(d->h[i].id) ? "from the store" : NULL;
    n++;
  }
  if (n == 0)
    return false;
  char ext[FT_EXT_MAX + 1], title[32];
  memcpy(ext, r->ext, sizeof(ext));  // the rows are rebuilt below
  snprintf(title, sizeof(title), "Default for .%s", ext);
  open_with_view_t v = {
      .title = title,
      .subtitle = "",
      .labels = d->labels,
      .tags = d->tags,
      .n_rows = n,
      .selected = at,
      .show_always = false,
  };
  int row = open_with_run(&v);
  if (v.menu_key)
    return true;
  if (row < 0)
    return false;
  int h = d->map[row];
  ft_apply_choice(d->store, d->h, d->n_apps, ext, h, true);
  if (da_save(d))
    da_log(d, "[DEFAULTS] .%s -> %s", ext, d->h[h].id);
  da_rows(d);
  return false;
}

// Del on a type: its stored default goes (the automatic choice again).
static void da_clear(da_t *d) {
  if (d->sel[TAB_TYPE] >= d->n_types)
    return;
  char ext[FT_EXT_MAX + 1];
  memcpy(ext, d->types[d->sel[TAB_TYPE]].ext, sizeof(ext));
  const char *cur = ft_store_default(d->store, ext);
  if (!cur || !cur[0])
    return;  // nothing stored: nothing to change or save
  if (!ft_store_set_default(d->store, ext, ""))
    return;
  if (da_save(d))
    da_log(d, "[DEFAULTS] .%s -> auto", ext);
  da_rows(d);
}

// ── The page ────────────────────────────────────────────────────────────────

// Runs until Esc, the menu key (true) or a dev exit.
static bool da_loop(da_t *d) {
  bool close_menu = false;
  // The menu pages never read the event queue: drop what they left in it, and
  // a menu key pressed before now.
  kbd_flush_events();
  kbd_consume_menu_press();
  bool redraw = true;
  for (;;) {
    if (redraw) {
      system_menu_restore_bg();
      da_draw(d);
      display_flush();
      da_log_rows(d);
      redraw = false;
    }
    kbd_poll();
    dev_commands_poll();
    dev_commands_process();
    if (dev_commands_wants_exit())
      break;
    if (kbd_consume_menu_press()) {
      close_menu = true;
      break;
    }
    uint32_t pressed = kbd_get_buttons_pressed() | kbd_get_pad_nav_pressed();
    if (pressed & BTN_ESC)
      break;
    int n = d->tab == TAB_TYPE ? d->n_types : d->n_apps;
    int *sel = &d->sel[d->tab], *top = &d->top[d->tab];
    if ((pressed & BTN_DOWN) && n > 0) {
      *sel = (*sel + 1) % n;
      redraw = true;
    }
    if ((pressed & BTN_UP) && n > 0) {
      *sel = (*sel + n - 1) % n;
      redraw = true;
    }
    if (*sel < *top)
      *top = *sel;
    if (*sel >= *top + DA_VISIBLE)
      *top = *sel - DA_VISIBLE + 1;
    if (pressed & (BTN_LEFT | BTN_RIGHT | BTN_TAB)) {
      d->tab = d->tab == TAB_TYPE ? TAB_APP : TAB_TYPE;
      redraw = true;
    }
    if (d->tab == TAB_TYPE) {
      if (pressed & BTN_ENTER) {
        if (da_choose(d)) {
          close_menu = true;
          break;
        }
        if (dev_commands_wants_exit())
          break;
        kbd_flush_events();
        redraw = true;
      }
      if (pressed & BTN_DEL) {
        da_clear(d);
        redraw = true;
      }
    }
    watchdog_update();
    sleep_ms(16);
  }
  return close_menu;
}

bool default_apps_run(void) {
  bool close_menu = false;
  int saved_font = display_get_font();
  display_set_font(0);
  da_t *d = NULL;
  if (lua_psram_alloc_largest_block() >= DA_HEAP_MIN)
    d = (da_t *)umm_malloc(sizeof(*d));
  if (!d) {
    da_emit("[DEFAULTS] Not enough memory for Default apps");
    system_menu_alert_box("Not enough memory for Default apps");
    display_set_font(saved_font);
    return false;
  }
  memset(d, 0, sizeof(*d));
  da_job_t j = {NULL, false};
  if (!app_stack_run_os(da_load_on_stack, &j)) {
    da_log(d, "[DEFAULTS] Not enough memory for Default apps");
    system_menu_alert_box("Not enough memory for Default apps");
  } else if (!j.s) {
    // No memory, or a file that is there but unreadable: the page stays
    // shut, as it would show an empty store and save it over the file.
    da_log(d, "[DEFAULTS] Could not read the default apps");
    system_menu_alert_box("Could not read the default apps");
  } else {
    d->store = j.s;
    d->n_apps = launcher_handlers(d->h, FT_ROWS_MAX);
    da_rows(d);
    close_menu = da_loop(d);
    ft_store_free(d->store);
  }
  umm_free(d);
  display_set_font(saved_font);
  return close_menu;
}
