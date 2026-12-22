#include "guest_boot.h"

#include <stdbool.h>
#include <string.h>

#include "../drivers/display.h"
#include "../drivers/flash_protect.h"
#include "../drivers/keyboard.h"
#include "guest_slot.h"
#include "uf2_stub.h"
#include "hardware/regs/addressmap.h"
#include "hardware/structs/nvic.h"
#include "hardware/structs/scb.h"
#include "hardware/structs/systick.h"
#include "hardware/structs/watchdog.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "pico/bootrom.h"
#include "pico/multicore.h"
#include "pico/platform.h"

// What rom_chain_image() asks for (pico/bootrom.h).
#define CHAIN_WORK_AREA 3264u

static uint32_t s_xip_words[2];
static guest_err_t s_err;
static uint32_t s_err_detail;
static bool s_err_taken;

static void set_error(guest_err_t err, uint32_t detail) {
    s_err = err;
    s_err_detail = detail;
}

// rom_chain_image(), entering the image as the boot ROM enters one after a
// reset: interrupts on, but none enabled or pending.  The SDK's own wrapper
// masks them around the call, and so for good in the guest: only start-up code
// from SDK 2.2.0 on unmasks them.  An older guest then has no USB or timers and
// hangs at the first thing that waits for one.  Nothing of PicoDeck's may stay
// enabled: the ROM remaps the flash while it checks the image, so a handler in
// flash would run the guest's bytes.
static int chain_image(uint8_t *work, uint32_t work_size, uint32_t base, uint32_t size) {
    rom_chain_image_fn chain =
        (rom_chain_image_fn)rom_func_lookup_inline(ROM_FUNC_CHAIN_IMAGE);
    uint32_t irq = save_and_disable_interrupts();
    uint32_t systick = systick_hw->csr;
    uint32_t enabled[2] = {nvic_hw->iser[0], nvic_hw->iser[1]};
    systick_hw->csr = 0;
    for (int i = 0; i < 2; i++) {
        nvic_hw->icer[i] = ~0u;
        nvic_hw->icpr[i] = ~0u;
    }
    scb_hw->icsr = M33_ICSR_PENDSVCLR_BITS | M33_ICSR_PENDSTCLR_BITS;
    __dsb();
    __isb();
    bootrom_release_lock(BOOTROM_LOCK_ENABLE);
    enable_interrupts();

    int rc = chain(work, work_size, base, size);

    // It did not start: PicoDeck boots on.
    (void)save_and_disable_interrupts();
    bootrom_acquire_lock_blocking(BOOTROM_LOCK_ENABLE);
    for (int i = 0; i < 2; i++)
        nvic_hw->iser[i] = enabled[i];
    systick_hw->csr = systick;
    restore_interrupts(irq);
    return rc;
}

// Returns only if the guest did not start.
static void start_guest(int slot) {
    if (!flash_protect_supported()) {
        set_error(GUEST_ERR_CHIP, flash_protect_boot_status()->jedec);
        return;
    }
    const guest_record_t *rec =
        (const guest_record_t *)(XIP_BASE + guest_record_offset(slot));
    if (!guest_record_valid(rec)) {
        set_error(GUEST_ERR_RECORD, (uint32_t)slot);
        return;
    }
    if (flash_protect_os(true)) {
        // The framebuffer is idle until display_init(), which expects it black.
        uint8_t *work = (uint8_t *)display_get_back_buffer();
        int rc = chain_image(work, CHAIN_WORK_AREA,
                             XIP_BASE + guest_slot_offset(slot), GUEST_SLOT_SIZE);
        memset(work, 0, CHAIN_WORK_AREA);
        set_error(GUEST_ERR_START, (uint32_t)rc);
    } else {
        set_error(GUEST_ERR_PROTECT, 0);
    }
    flash_protect_os(false);
}

void guest_xip_words(uint32_t *mode, uint32_t *clkdiv) {
    bool ok = uf2_xip_words_ok(s_xip_words[0], s_xip_words[1]);
    *mode = ok ? s_xip_words[0] : 3;
    *clkdiv = ok ? s_xip_words[1] : 3;
}

void guest_boot_check(void) {
    // Words 3 and 4 of boot RAM, before a rom_chain_image() that comes back
    // can have replaced them.
    const volatile uint32_t *bootram = (const volatile uint32_t *)BOOTRAM_BASE;
    s_xip_words[0] = bootram[3];
    s_xip_words[1] = bootram[4];

    uint32_t w[4];
    for (int i = 0; i < 4; i++)
        w[i] = watchdog_hw->scratch[i];
    guest_token_t t = guest_token_decode(w);
    if (t.kind != GUEST_TOKEN_NONE) {
        // One shot: whatever happens next, the reset after it is a plain boot.
        for (int i = 0; i < 4; i++)
            watchdog_hw->scratch[i] = 0;
        watchdog_disable();
    }

    flash_protect_boot();

    if (t.kind == GUEST_TOKEN_RUN)
        start_guest(t.slot);
    else if (t.kind == GUEST_TOKEN_ERROR)
        set_error(t.err, t.detail);
}

static _Noreturn void reboot_with(const uint32_t w[4]) {
    // Before the interrupts go: the bus engine needs them to finish.
    kbd_prepare_reset();
    // Nothing may write the scratch registers after this (watchdog_reboot
    // itself only clears scratch[4]).
    (void)save_and_disable_interrupts();
    for (int i = 0; i < 4; i++)
        watchdog_hw->scratch[i] = w[i];
    watchdog_reboot(0, 0, 0);
    while (true)
        tight_loop_contents();
}

void guest_core1_stop(void) {
    // Masked, so that no interrupt here meets a lock Core 1 took with it.  The
    // reset itself takes none, and its wait for Core 1 needs no interrupt.
    uint32_t irq = save_and_disable_interrupts();
    multicore_reset_core1();
    spin_locks_reset();
    restore_interrupts(irq);
}

void guest_boot_request(int slot) {
    if (slot < 0 || slot >= GUEST_SLOT_COUNT)
        guest_boot_fail(GUEST_ERR_RECORD, (uint32_t)slot);
    uint32_t w[4];
    guest_token_encode_run(w, slot);
    reboot_with(w);
}

void guest_boot_fail(guest_err_t err, uint32_t detail) {
    uint32_t w[4];
    guest_token_encode_error(w, err, detail);
    reboot_with(w);
}

guest_err_t guest_boot_take_error(void) {
    if (s_err_taken)
        return GUEST_ERR_NONE;
    s_err_taken = true;
    return s_err;
}

guest_err_t guest_boot_last_error(uint32_t *detail) {
    *detail = s_err_detail;
    return s_err;
}
