#pragma once

// Shared word wrap utility for PicoDeck
// Used by terminal_render.c and lua_bridge_ui.c

// Find best break position in text, searching backward from max_cols
// for spaces/punctuation (space, tab, dash, comma, period, semicolons,
// colons, punctuation marks). Force-breaks at max_cols if none found.
//
// text:     pointer to current position in string
// text_len: remaining characters from this position
// max_cols: maximum columns per visual row
//
// Returns: number of chars to consume for this visual row.
//          0 if text_len <= max_cols (no break needed).
int text_wrap_find_break(const char *text, int text_len, int max_cols);

// Calculate wrap segments for a plain string.
// Each segment is the character offset where a new visual row starts.
//
// text:         input string (length given by text_len, not null-terminated)
// text_len:     length of text
// max_cols:     columns per visual row
// segments:     output array — segments[i] = char offset of visual row i
// max_segments: size of segments array
//
// Returns: number of visual rows (always >= 1)
int text_wrap_segments(const char *text, int text_len, int max_cols,
                       int *segments, int max_segments);

// One step of wrapping a whole text, newlines included (picocalc.ui.wrapText):
// the terminal's text_wrap_segments sees one logical line and has no newlines
// to honour. A row ends at a newline, which belongs to it, or where
// text_wrap_find_break says, so a text with no newline wraps exactly as
// text_wrap_segments wraps it.
//
// pos: where the current row starts (0 for the first)
//
// Returns: where the next row starts, or -1 if this row is the last. A text
//          ending in a newline has one more, empty, row (at text_len).
//          max_cols <= 0 makes the whole text one row.
int text_wrap_next_row(const char *text, int text_len, int pos, int max_cols);

// The OS dialogs (ui.c).  Here so that a host test can check that a message
// fits: ui_confirm does not show the lines after DLG_MAX_LINES.
#define DLG_W         280                // box width, px
#define DLG_COLS      ((DLG_W - 20) / 6)
#define DLG_MAX_LINES 20  // 44 + 20 * 12 + 18 = 302: the tallest box on the panel

// One line of a message `cols` wide: *len characters of msg, broken at a
// newline, or at a word boundary when it does not fit. Returns where the next
// line starts.
const char *dlg_next_line(const char *msg, int cols, int *len);

// The lines a message takes, at most max_lines.
int dlg_count_lines(const char *msg, int cols, int max_lines);
