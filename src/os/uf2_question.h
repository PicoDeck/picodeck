#pragma once

#include <stdbool.h>

#include "guest_slot.h"

#define UF2_QUESTION_MAX 640

typedef struct {
    const char *name;      // the program's
    bool exfat;            // the card
    bool saves;            // it keeps files in its flash slot
    guest_loss_t loss;     // whose saved files copying it would erase
    const char *old_path;  // GUEST_LOSS_OTHER: that program's file
} uf2_ask_t;

// What the user is asked before a UF2 program is copied and run.  Names are cut
// and their control characters blanked, so that every warning fits in
// ui_confirm's box (DLG_MAX_LINES): proven in test_uf2_question.c.
void uf2_question(char out[UF2_QUESTION_MAX], const uf2_ask_t *ask);
