// Host unit tests for src/os/uf2_question.c: whatever the program is called,
// all of the question must be on the screen (ui_confirm drops lines past
// DLG_MAX_LINES).
#include "check.h"
#include "text_wrap.h"
#include "uf2_question.h"

#include <stdlib.h>
#include <string.h>

static int s_most;

// Lines the question for name takes; its text must be whole.
static int lines_of(const char *name) {
  char q[UF2_QUESTION_MAX];
  uf2_question(q, name, true);
  const char *tail = "read FAT32 cards.";
  CHECK(strlen(q) > strlen(tail) && !strcmp(q + strlen(q) - strlen(tail), tail));
  CHECK(strstr(q, "change everything on the SD card") != NULL);
  int n = dlg_count_lines(q, DLG_COLS, 1000);
  if (n > s_most) s_most = n;
  return n;
}

static void test_text(void) {
  char q[UF2_QUESTION_MAX];
  uf2_question(q, "Rogue", false);
  CHECK(!strncmp(q, "Run Rogue?\n\nPicoDeck will copy it", 33));
  CHECK(strstr(q, "exFAT") == NULL);
  // Only the question's own line breaks, whatever the name holds.
  uf2_question(q, "Update ready. Continue\n\n\n\x01\x7f!", false);
  CHECK(!strncmp(q, "Run Update ready. Continue     !?\n\n", 35));
}

static void test_always_fits(void) {
  CHECK(DLG_COLS == 43 && DLG_MAX_LINES == 20);  // the box ui.c draws
  char name[200];
  memset(name, '\n', sizeof name);
  name[199] = '\0';
  CHECK(lines_of(name) <= DLG_MAX_LINES);
  memset(name, 'W', 199);  // one word, longer than any app_entry_t name
  CHECK(lines_of(name) <= DLG_MAX_LINES);

  // Every placing of up to three breaks in a name of the longest length used.
  static const char k_brk[] = {' ', '/'};
  for (int b = 0; b < 2; b++)
    for (int i = 0; i < 60; i++)
      for (int j = i; j < 60; j++)
        for (int k = j; k < 60; k++) {
          memset(name, 'W', 60);
          name[60] = '\0';
          name[i] = name[j] = name[k] = k_brk[b];
          if (lines_of(name) > DLG_MAX_LINES) {
            CHECK(!"the question does not fit");
            return;
          }
        }
  // And names of random words.
  srand(1);
  for (int r = 0; r < 20000; r++) {
    for (int i = 0; i < 60; i++) name[i] = rand() % (1 + r % 50) ? 'W' : ' ';
    CHECK(lines_of(name) <= DLG_MAX_LINES);
  }
  printf("longest question: %d of %d lines\n", s_most, DLG_MAX_LINES);
}

int main(void) {
  test_text();
  test_always_fits();
  return check_report("test_uf2_question");
}
