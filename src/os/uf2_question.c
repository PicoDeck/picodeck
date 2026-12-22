#include "uf2_question.h"

#include <stdio.h>

void uf2_question(char out[UF2_QUESTION_MAX], const char *name, bool exfat) {
    char shown[61];
    size_t n = 0;
    for (; name[n] && n < sizeof(shown) - 1; n++) {
        unsigned char c = (unsigned char)name[n];
        shown[n] = c < 0x20 || c == 0x7f ? ' ' : (char)c;
    }
    shown[n] = '\0';
    snprintf(out, UF2_QUESTION_MAX,
             "Run %s?\n\n"
             "PicoDeck will copy it into flash memory first. This is only "
             "needed the first time.\n\n"
             "It runs outside PicoDeck and can read and change everything on "
             "the SD card.\n\n"
             "To come back: unplug USB, then turn the PicoCalc off and on (or "
             "press reset).%s",
             shown,
             exfat ? "\n\nThis card is exFAT. Some programs only "
                     "read FAT32 cards." : "");
}
