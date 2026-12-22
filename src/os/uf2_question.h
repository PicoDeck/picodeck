#pragma once

#include <stdbool.h>

#define UF2_QUESTION_MAX 480

// What the user is asked before a UF2 program is copied and run.  The name is
// cut and its control characters blanked, so that the warning after it always
// fits in ui_confirm's box (DLG_MAX_LINES): proven in test_uf2_question.c.
void uf2_question(char out[UF2_QUESTION_MAX], const char *name, bool exfat);
