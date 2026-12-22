#pragma once

// What watchdog scratch[0-3] can hold across a reset.  Pure constants, shared
// by everything that writes or reads them.  One owner at a time:
//
//   scratch[0]               [1]              [2]        [3]
//   CRASH_TAG | flags        stacked PC       LR         CFSR      HardFault record (main.c)
//   BOOT_MAGIC | attempt     -                -          -         while booting (main.c)
//   0                        OTA_MAGIC        -          -         update request (ota_update.c)
//   0                        GUEST_RUN_MAGIC  slot       ~slot     guest request (guest_token.h)
//   guest_err_t              GUEST_ERR_MAGIC  detail     check     guest failure (guest_token.h)
//
// [1] is a PC in a crash record, so a reader of any of the three magics must
// look at [0] first (or rely on main() having zeroed [1] on the crash path).

#define CRASH_TAG       0xFA170000u
#define CRASH_TAG_MASK  0xFFFF0000u

#define BOOT_MAGIC      0xB0070000u
#define BOOT_MAGIC_MASK 0xFFFFFF00u

#define OTA_SCRATCH_IDX 1
#define OTA_MAGIC       0x4F544100u  // "OTA\0"

#define GUEST_RUN_MAGIC 0x55463252u  // "UF2R"
#define GUEST_ERR_MAGIC 0x55463245u  // "UF2E"
