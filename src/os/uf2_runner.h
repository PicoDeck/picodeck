#pragma once
#include "app_runner.h"

// Guest firmware (UF2) runner: handles APP_TYPE_UF2 entries.  Checks the file,
// asks, installs it into a flash slot and reboots into it (guest_install.h);
// returns only when it did not start.  The simulator does everything up to the
// question, then says that starting one needs hardware.
extern const AppRunner g_uf2_runner;
