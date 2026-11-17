#pragma once
// The system menu's look, shared by its pages (system_menu.c and the pages in
// files of their own): row heights and colours (RGB565), and the two helpers
// a page needs from the menu's backdrop.
#include "../drivers/display.h"

#define TITLE_H 16  // title bar height (px)
#define ITEM_H 13   // per-item row height (px): 8px font + 5px padding
#define FOOTER_H 12 // footer hint bar height (px)

#define C_PANEL_BG RGB565(20, 28, 50)
#define C_TITLE_BG RGB565(10, 14, 30)
#define C_SEL_BG RGB565(40, 80, 160)
#define C_BORDER RGB565(80, 100, 150)
#define C_HEAD RGB565(130, 160, 220) // the column heads

// Put the menu's darkened backdrop back into the back buffer (before a page
// redraws its panel), as the menu's own pages do.
void system_menu_restore_bg(void);
// A message in a red box over the backdrop for 1.5 s (no log line).
void system_menu_alert_box(const char *text);
