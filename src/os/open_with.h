#pragma once

// "Open with…": the firmware's modal list of the apps that can open a file
// (spec 8.1), drawn over the asking app in the system menu's colours.
//
// It follows file_browser.c's modal pattern: font 0 and a full-screen clip
// while it is up (the app's both come back), a clean keyboard and a stale
// menu press dropped at entry, the menu key and a dev `exit` cancel, and
// what is down on the way out stays hidden from the app (kbd_hide_held).
// What is down at entry stays hidden too, until released, as in the system
// menu: a held Enter's repeats are fresh presses and would answer the list.
// Once drawn with the keyboard taken it logs `[OPEN] list shown`.
// The screen behind it: both framebuffers are saved into one 400 KB umm
// block when the heap's largest block leaves at least 64 KB beyond it, and
// put back on a cancel (-1); without the block nothing is saved.
//
// Keys: Up/Down move (wrapping), Enter or a pad's A opens, Space (the
// character) ticks "Always use" when it is shown, Esc or a pad's B cancels.
// Up to 10 rows show at once; the list scrolls. Text is drawn in the 6x8
// font, which is ASCII: "…" and "·" (UTF-8) are drawn as glyphs of their own.

#include <stdbool.h>

typedef struct {
    const char *title;               // "Open with…"
    const char *subtitle;            // the file name
    const char *const *labels;       // one per row
    const char *const *tags;         // per row: "default", "new", "from the store", or NULL
    int n_rows;
    int selected;                    // initial row
    bool show_always;
    const char *always_label;        // "Always use this app for .mp3"
    bool always;                     // in: initial tick; out: the final tick
} open_with_view_t;

int open_with_run(open_with_view_t *v);   // the chosen row; -1 for Esc, the menu key or a dev exit

// True when the last open_with_run ended on the menu key (not Esc, not a dev
// exit): a page that opened the list closes the whole menu then, as from its
// own menu key. The key's latch was taken by the list.
bool open_with_menu_key(void);
