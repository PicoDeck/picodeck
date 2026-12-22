#pragma once

// The one-shot messages a reboot carries for guest firmware, in watchdog
// scratch[0-3] (the map is in boot_scratch.h): "run this slot" and "installing
// failed".  Pure: no Pico SDK, host-tested.

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    GUEST_ERR_NONE = 0,
    GUEST_ERR_CHIP,    // not a flash chip we can protect; detail: its JEDEC id
    GUEST_ERR_PROTECT, // the protection did not read back
    GUEST_ERR_RECORD,  // no valid record in the slot; detail: the slot
    GUEST_ERR_START,   // rom_chain_image() returned; detail: its code
    GUEST_ERR_VERIFY,  // the installer read back something else
    GUEST_ERR_REFUSED, // the installer was about to write elsewhere; detail: where
    GUEST_ERR_COUNT
} guest_err_t;

// One sentence for the screen.
const char *guest_err_text(guest_err_t err);

typedef enum {
    GUEST_TOKEN_NONE,
    GUEST_TOKEN_RUN,
    GUEST_TOKEN_ERROR,
} guest_token_kind_t;

typedef struct {
    guest_token_kind_t kind;
    int slot;         // GUEST_TOKEN_RUN
    guest_err_t err;  // GUEST_TOKEN_ERROR
    uint32_t detail;  // GUEST_TOKEN_ERROR
} guest_token_t;

void guest_token_encode_run(uint32_t w[4], int slot);
void guest_token_encode_error(uint32_t w[4], guest_err_t err, uint32_t detail);

guest_token_t guest_token_decode(const uint32_t w[4]);
