// Installing a guest.  Once Core 1 is stopped, PicoDeck is only good for a
// reboot: a mutex may be held for ever, and umm_malloc, FatFS, stdio and the
// network may be half-updated.  So from guest_core1_stop() on: no allocation,
// no SD card, no printf, and guest_boot_request() or guest_boot_fail() are the
// only ways out.  Check every function added there down to its locks.  The
// image is read from PSRAM between flash operations.  That works because the
// boot ROM knows of no device on CS1 (FLASH_DEVINFO): it then leaves the PSRAM
// in quad mode and the SDK puts its QMI read settings back.  With one declared
// the ROM would send it an XIP exit and the SDK would leave serial read and
// write settings (flash_rp2350_restore_qmi_cs1), so guest_install() refuses.
// Nothing writes PSRAM there, to depend on no more than that.
#include "guest_install.h"

#include "guest_boot.h"
#include "guest_slot.h"
#include "guest_write.h"
#include "ota_update.h"
#include "os.h"
#include "../drivers/audio.h"
#include "../drivers/display.h"
#include "../drivers/keyboard.h"
#include "../drivers/wifi.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "pico/stdlib.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

// main.c's handshake: Core 1 stops at the top of its loop, holding nothing.
extern _Atomic bool g_core1_pause;
extern _Atomic bool g_core1_paused;
#define CORE1_PAUSE_MS 3000  // a TLS handshake can keep it busy that long

void guest_records_read(guest_record_t recs[GUEST_SLOT_COUNT]) {
    for (int i = 0; i < GUEST_SLOT_COUNT; i++)
        memcpy(&recs[i], (const void *)(XIP_BASE + guest_record_offset(i)),
               sizeof(recs[i]));
}

// ── After Core 1 has stopped ────────────────────────────────────────────────

// Core 1 no longer relays it; an erase takes up to 2 s of the 10.
static void op_erase(void *ctx, uint32_t off, uint32_t len) {
    (void)ctx;
    watchdog_update();
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(off, len);
    restore_interrupts(irq);
    watchdog_update();
}

static void op_program(void *ctx, uint32_t off, const uint8_t *data, uint32_t len) {
    (void)ctx;
    uint32_t irq = save_and_disable_interrupts();
    flash_range_program(off, data, len);
    restore_interrupts(irq);
    watchdog_update();
}

static void op_read(void *ctx, uint32_t off, void *dst, uint32_t len) {
    (void)ctx;
    memcpy(dst, (const void *)(XIP_NOCACHE_NOALLOC_BASE + off), len);
}

typedef struct {
    const char *name;
    int pct;  // drawn last
} progress_t;

static void op_progress(void *ctx, uint32_t done, uint32_t total) {
    progress_t *p = ctx;
    watchdog_update();
    int pct = (int)((uint64_t)done * 100 / total);
    if (pct == p->pct)
        return;
    p->pct = pct;
    char text[8];
    snprintf(text, sizeof(text), "%d%%", pct);
    display_clear(COLOR_BLACK);
    display_draw_text(8, 8, "Copying to flash memory", COLOR_CYAN, COLOR_BLACK);
    display_draw_text(8, 36, p->name, COLOR_WHITE, COLOR_BLACK);
    display_draw_text(8, 140, "Do not turn it off.", COLOR_YELLOW, COLOR_BLACK);
    display_fill_rect(40, 170, 240, 16, COLOR_DKGRAY);
    display_fill_rect(40, 170, 240 * pct / 100, 16, COLOR_GREEN);
    display_draw_rect(40, 170, 240, 16, COLOR_WHITE);
    display_draw_text((FB_WIDTH - display_text_width(text)) / 2, 194, text,
                      COLOR_WHITE, COLOR_BLACK);
    display_flush();
}

static _Noreturn void write_and_boot(const char *name, int slot,
                                     const uint8_t *image,
                                     const guest_record_t *rec) {
    progress_t progress = {name, -1};
    const guest_flash_ops_t ops = {op_erase, op_program, op_read, op_progress,
                                   &progress};
    uint32_t detail = 0;
    guest_err_t err = guest_write_install(&ops, slot, image, rec,
                                          ota_staging_sector(), &detail);
    if (err != GUEST_ERR_NONE)
        guest_boot_fail(err, detail);
    guest_boot_request(slot);
}

// ── Before ──────────────────────────────────────────────────────────────────

static bool pause_core1(void) {
    g_core1_pause = true;
    for (int i = 0; i < CORE1_PAUSE_MS && !g_core1_paused; i++) {
        watchdog_update();
        sleep_ms(1);
    }
    // Read once: it may acknowledge just after the last look.
    bool paused = g_core1_paused;
    if (!paused)
        g_core1_pause = false;
    return paused;
}

const char *guest_install(const char *name, int slot, const uint8_t *image,
                          const guest_record_t *rec) {
    // The PSRAM would stop answering at the first flash operation (above).
    if (flash_devinfo_get_cs_size(1) != FLASH_DEVINFO_SIZE_NONE)
        return "This board tells its boot ROM about its PSRAM, so PicoDeck can't run UF2 programs.";
    printf("[GUEST] Installing %s into slot %d (%lu bytes%s)\n", rec->path, slot,
           (unsigned long)rec->image_len,
           rec->flags & GUEST_FLAG_SAVES ? ", saves to flash" : "");

    // Paused first, so that it is not stopped inside a mutex (umm, the SD
    // card, stdio, the players) that something below, or an interrupt, takes.
    if (!pause_core1())
        return "PicoDeck is busy. Turn WiFi off or reboot, then try again.";
    audio_output_stop();
    // Keeps the CYW43 driver's interrupt work (WiFi and Bluetooth) out for good.
    wifi_bus_hold(true);
    kbd_pause_bus();
    display_set_font(0);
    display_wait_for_flush();
    guest_core1_stop();
    write_and_boot(name, slot, image, rec);
}
