#include "guest_token.h"

#include "boot_scratch.h"
#include "guest_slot.h"

const char *guest_err_text(guest_err_t err) {
    switch (err) {
    case GUEST_ERR_NONE:
        return "";
    case GUEST_ERR_CHIP:
        return "PicoDeck can't protect itself on this flash chip, so it won't run UF2 programs.";
    case GUEST_ERR_PROTECT:
        return "PicoDeck couldn't write-protect itself, so the program was not started.";
    case GUEST_ERR_RECORD:
        return "The installed copy of this program is incomplete or damaged.";
    case GUEST_ERR_START:
        return "The program did not start: the Pico's boot ROM refused it.";
    case GUEST_ERR_VERIFY:
        return "Installing failed: the flash did not read back what was written.";
    case GUEST_ERR_REFUSED:
        return "Installing stopped: PicoDeck was about to write outside the program's part of flash.";
    case GUEST_ERR_COUNT:
        break;
    }
    return "The program could not be started.";
}

void guest_token_encode_run(uint32_t w[4], int slot) {
    w[0] = 0;
    w[1] = GUEST_RUN_MAGIC;
    w[2] = (uint32_t)slot;
    w[3] = ~(uint32_t)slot;
}

void guest_token_encode_error(uint32_t w[4], guest_err_t err, uint32_t detail) {
    w[0] = (uint32_t)err;
    w[1] = GUEST_ERR_MAGIC;
    w[2] = detail;
    w[3] = ~(detail ^ (uint32_t)err);
}

guest_token_t guest_token_decode(const uint32_t w[4]) {
    guest_token_t t = {.kind = GUEST_TOKEN_NONE};
    // Then [1-3] are not ours, whatever they look like.
    if ((w[0] & CRASH_TAG_MASK) == CRASH_TAG ||
        (w[0] & BOOT_MAGIC_MASK) == BOOT_MAGIC)
        return t;

    if (w[1] == GUEST_RUN_MAGIC && w[2] < GUEST_SLOT_COUNT && w[3] == ~w[2]) {
        t.kind = GUEST_TOKEN_RUN;
        t.slot = (int)w[2];
    } else if (w[1] == GUEST_ERR_MAGIC && w[0] > GUEST_ERR_NONE &&
               w[0] < GUEST_ERR_COUNT && w[3] == ~(w[2] ^ w[0])) {
        t.kind = GUEST_TOKEN_ERROR;
        t.err = (guest_err_t)w[0];
        t.detail = w[2];
    }
    return t;
}
