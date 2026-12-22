#pragma once

// Starting guest firmware from its flash slot, and what is left of it at the
// next boot.  A guest runs from a clean reset: the launcher asks for one with a
// token in the watchdog scratch registers, and the next boot hands over before
// it sets anything up.  Any later reset starts PicoDeck again.

#include <stdint.h>

#include "guest_token.h"

#ifndef PICODECK_SIMULATOR

// The first statement of main().  Lifts the flash protection a guest's reset
// leaves on; then, if a guest was asked for, protects PicoDeck and starts it,
// and returns only if that failed.
void guest_boot_check(void);

// Reboots into the guest in slot, which must have a valid record.
_Noreturn void guest_boot_request(int slot);

// Reboots into PicoDeck, which then shows err.  For the installer, once Core 1
// is off: takes no lock, allocates nothing, leaves the SD card alone.
_Noreturn void guest_boot_fail(guest_err_t err, uint32_t detail);

// This boot's failure, once; then GUEST_ERR_NONE.
guest_err_t guest_boot_take_error(void);

// The same, taken or not, with its detail (guest_token.h).
guest_err_t guest_boot_last_error(uint32_t *detail);

#else  // the simulator runs no guests

static inline guest_err_t guest_boot_take_error(void) { return GUEST_ERR_NONE; }
static inline guest_err_t guest_boot_last_error(uint32_t *detail) {
    *detail = 0;
    return GUEST_ERR_NONE;
}

#endif
