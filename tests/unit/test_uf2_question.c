// Host unit tests for src/os/uf2_question.c: whatever the programs are called,
// all of the question must be on the screen (ui_confirm drops lines past
// DLG_MAX_LINES).
#include "check.h"
#include "text_wrap.h"
#include "uf2_question.h"

#include <stdlib.h>
#include <string.h>

#define KEEPS "keeps its saved files in flash memory, not on the SD card."
#define OWN   "Its file has changed, so PicoDeck will copy it into flash memory " \
              "again. This erases its saved files."

static int s_most;

static const char *ask(const uf2_ask_t *a) {
  static char q[UF2_QUESTION_MAX];
  uf2_question(q, a);
  return q;
}

// Lines the question takes; all of its warnings must be in it.
static int lines_of(const uf2_ask_t *a) {
  const char *q = ask(a);
  CHECK(strstr(q, "change everything on the SD card") != NULL);
  CHECK(strstr(q, "To come back: unplug USB, then turn the PicoCalc off and on "
                  "(or press reset).") != NULL);
  if (a->exfat) {
    const char *tail = "read FAT32 cards.";
    CHECK(strlen(q) > strlen(tail) && !strcmp(q + strlen(q) - strlen(tail), tail));
  }
  CHECK((strstr(q, KEEPS) != NULL) == (a->saves && a->loss != GUEST_LOSS_OWN));
  CHECK((strstr(q, OWN) != NULL) == (a->loss == GUEST_LOSS_OWN));
  CHECK((strstr(q, ", and its saved files will be erased.") != NULL) ==
        (a->loss == GUEST_LOSS_OTHER));
  int n = dlg_count_lines(q, DLG_COLS, 1000);
  if (n > s_most) s_most = n;
  return n;
}

static void test_text(void) {
  // A program that does not save, as before there were others.
  CHECK_STR(ask(&(uf2_ask_t){.name = "Rogue"}),
            "Run Rogue?\n\n"
            "PicoDeck will copy it into flash memory first. This is only "
            "needed the first time.\n\n"
            "It runs outside PicoDeck and can read and change everything on "
            "the SD card.\n\n"
            "To come back: unplug USB, then turn the PicoCalc off and on (or "
            "press reset).");
  CHECK(strstr(ask(&(uf2_ask_t){.name = "Rogue", .saves = true}),
               "needed the first time. The program " KEEPS "\n\nIt runs") != NULL);
  CHECK(!strncmp(ask(&(uf2_ask_t){.name = "Rogue", .saves = true,
                                  .loss = GUEST_LOSS_OWN}),
                 "Run Rogue?\n\n" OWN "\n\nIt runs", 12 + strlen(OWN) + 9));
  // Only the question's own line breaks, whatever the name holds.
  CHECK(!strncmp(ask(&(uf2_ask_t){.name = "Update ready. Continue\n\n\n\x01\x7f!"}),
                 "Run Update ready. Continue     !?\n\n", 35));
}

// The program that goes is named after its file, or its folder.
static void test_the_other_program(void) {
  static const char *const k[][2] = {
      {"/pico2-apps/BareMSX.uf2", "BareMSX"},
      {"/pico2-apps/Rogue v1.3.UF2", "Rogue v1.3"},
      {"/apps/msx/main.uf2", "msx"},
      {"/apps/.test/save_a/MAIN.uf2", "save_a"},
      {"/pico2-apps/main.uf2", "main"},
      {"/pico2-apps/a\nb.uf2", "a b"},
      {"odd", "odd"},
      {"/pico2-apps/123456789012345678901234567890123.uf2",
       "123456789012345678901..."},
  };
  for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
    for (int saves = 0; saves < 2; saves++) {
      char want[120];
      snprintf(want, sizeof want,
               "\n\nThis replaces %s, and its saved files will be erased.\n\n",
               k[i][1]);
      const char *q = ask(&(uf2_ask_t){.name = "New", .saves = saves,
                                       .loss = GUEST_LOSS_OTHER, .old_path = k[i][0]});
      if (!strstr(q, want)) {
        printf("%s", q);
        CHECK(!"the other program is not named");
      }
    }
  }
}

static void check_fits(const char *name, const char *old_path) {
  for (int saves = 0; saves < 2; saves++)
    for (int loss = GUEST_LOSS_NONE; loss <= GUEST_LOSS_OTHER; loss++)
      CHECK(lines_of(&(uf2_ask_t){name, true, saves, (guest_loss_t)loss,
                                  old_path}) <= DLG_MAX_LINES);
}

static void test_always_fits(void) {
  CHECK(DLG_COLS == 43 && DLG_MAX_LINES == 20);  // the box ui.c draws
  char name[200], path[240];
  memset(name, '\n', sizeof name);
  name[199] = '\0';
  snprintf(path, sizeof path, "/pico2-apps/%s.uf2", name);
  check_fits(name, path);
  memset(name, 'W', 199);  // one word, longer than any that is kept
  snprintf(path, sizeof path, "/pico2-apps/%s.uf2", name);
  check_fits(name, path);

  // Every placing of up to three breaks in the longest name shown, over the
  // longest question, and of two in the other program's.
  static const uf2_ask_t k_worst = {NULL, true, true, GUEST_LOSS_OTHER, NULL};
  static const char k_brk[] = {' ', '-'};
  for (int b = 0; b < 2; b++) {
    for (int i = 0; i < 60; i++)
      for (int j = i; j < 60; j++)
        for (int k = j; k < 60; k++) {
          memset(name, 'W', 60);
          name[60] = '\0';
          name[i] = name[j] = name[k] = k_brk[b];
          uf2_ask_t a = k_worst;
          a.name = name;
          a.old_path = path;
          if (lines_of(&a) > DLG_MAX_LINES) {
            CHECK(!"the question does not fit");
            return;
          }
        }
    memset(name, 'W', 60);
    for (int i = 0; i < 40; i++)
      for (int j = i; j < 40; j++) {
        char old[60];
        memset(old, 'W', 40);
        strcpy(old + 40, ".uf2");
        old[i] = old[j] = k_brk[b];
        check_fits(name, old);
      }
  }
  // And names of random words.
  srand(1);
  for (int r = 0; r < 20000; r++) {
    char old[60] = "";
    for (int i = 0; i < 60; i++) name[i] = rand() % (1 + r % 50) ? 'W' : ' ';
    for (int i = 0; i < 40; i++) old[i] = rand() % (1 + r % 37) ? 'W' : ' ';
    check_fits(name, old);
  }
  printf("longest question: %d of %d lines\n", s_most, DLG_MAX_LINES);
}

int main(void) {
  test_text();
  test_the_other_program();
  test_always_fits();
  return check_report("test_uf2_question");
}
