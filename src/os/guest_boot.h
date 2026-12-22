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

// The flash mode and clock divider the boot ROM started PicoDeck with, for a
// guest's start stub (uf2_stub.h); the ROM's usual 3 and 3 if those it left
// make no sense.
void guest_xip_words(uint32_t *mode, uint32_t *clkdiv);

// Resets Core 1 for good, from Core 0 with no spin lock held, and frees every
// SDK spin lock: they are bytes in SRAM, so one that Core 1 held would stay
// taken and hang Core 0 (its interrupts too: the keyboard's takes the timer's).
// Only a reboot leads back.  Still unsafe afterwards: mutexes, which Core 1 may
// hold for ever, and anything it may have left half-updated: umm_malloc, the
// SD card and FatFS, stdio (printf), WiFi and the network, the players.
void guest_core1_stop(void);

// Reboots into the guest in slot; one that is out of range is reported as
// guest_boot_fail(GUEST_ERR_RECORD) would.  Needs Core 1 running normally or
// stopped by guest_core1_stop(), not reset any other way.
_Noreturn void guest_boot_request(int slot);

// Reboots into PicoDeck, which then shows err.  For the installer, after
// guest_core1_stop(): takes no mutex, allocates nothing and leaves the SD card
// alone, but pausing the keyboard takes the timer's spin lock.
_Noreturn void guest_boot_fail(guest_err_t err, uint32_t detail);

// This boot's failure, once; then GUEST_ERR_NONE.
guest_err_t guest_boot_take_error(void);

// The same, taken or not, with its detail (guest_token.h).
guest_err_t guest_boot_last_error(uint32_t *detail);

#else  // the simulator runs no guests

static inline void guest_xip_words(uint32_t *mode, uint32_t *clkdiv) {
    *mode = *clkdiv = 3;
}

static inline guest_err_t guest_boot_take_error(void) { return GUEST_ERR_NONE; }
static inline guest_err_t guest_boot_last_error(uint32_t *detail) {
    *detail = 0;
    return GUEST_ERR_NONE;
}

#endif
