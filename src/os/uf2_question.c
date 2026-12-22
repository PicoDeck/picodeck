#include "uf2_question.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#define NAME_MAX_SHOWN 60
#define NAME_WITH_OLD  40  // when another program is named as well
#define OLD_MAX_SHOWN  24

// At most cap - 1 characters of name[0..n), without control characters.
static void show(char *out, size_t cap, const char *name, size_t n) {
    size_t i = 0;
    for (; i < n && name[i] && i < cap - 1; i++) {
        unsigned char c = (unsigned char)name[i];
        out[i] = c < 0x20 || c == 0x7f ? ' ' : (char)c;
    }
    out[i] = '\0';
}

// A program is known by its file, or its folder if the file is main.uf2 (but
// not in /pico2-apps, where the file is all there is).
static void show_path(char out[OLD_MAX_SHOWN + 1], const char *path) {
    const char *end = path + strlen(path);
    const char *slash = strrchr(path, '/');
    const char *name = slash ? slash + 1 : path;
    if (slash && !strcasecmp(name, "main.uf2") &&
        strncasecmp(path, "/pico2-apps/", 12) != 0) {
        end = slash;
        for (name = end; name > path && name[-1] != '/';)
            name--;
    } else if (end - name > 4 && !strcasecmp(end - 4, ".uf2")) {
        end -= 4;
    }
    show(out, OLD_MAX_SHOWN + 1, name, (size_t)(end - name));
    if (end - name > OLD_MAX_SHOWN)
        memcpy(out + OLD_MAX_SHOWN - 3, "...", 3);
}

void uf2_question(char out[UF2_QUESTION_MAX], const uf2_ask_t *ask) {
    char name[NAME_MAX_SHOWN + 1], old[OLD_MAX_SHOWN + 1], replaces[100] = "";
    show(name, ask->loss == GUEST_LOSS_OTHER ? NAME_WITH_OLD + 1 : sizeof(name),
         ask->name, strlen(ask->name));
    const char *copy =
        "PicoDeck will copy it into flash memory first. This is only needed "
        "the first time.";
    const char *keeps = "";
    if (ask->loss == GUEST_LOSS_OWN)
        copy = "Its file has changed, so PicoDeck will copy it into flash "
               "memory again. This erases its saved files.";
    else if (ask->saves)
        keeps = " The program keeps its saved files in flash memory, not on "
                "the SD card.";
    if (ask->loss == GUEST_LOSS_OTHER) {
        show_path(old, ask->old_path);
        snprintf(replaces, sizeof(replaces),
                 "This replaces %s, and its saved files will be erased.\n\n",
                 old);
    }
    snprintf(out, UF2_QUESTION_MAX,
             "Run %s?\n\n"
             "%s%s\n\n"
             "%s"
             "It runs outside PicoDeck and can read and change everything on "
             "the SD card.\n\n"
             "To come back: unplug USB, then turn the PicoCalc off and on (or "
             "press reset).%s",
             name, copy, keeps, replaces,
             ask->exfat ? "\n\nThis card is exFAT. Some programs only "
                          "read FAT32 cards." : "");
}
