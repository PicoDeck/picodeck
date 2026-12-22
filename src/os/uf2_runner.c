#include "uf2_runner.h"

#include "crashlog.h"
#include "guest_token.h"
#include "launcher.h"
#include "os.h"
#include "uf2_plan.h"
#include "../drivers/display.h"
#include "../drivers/sdcard.h"
#include "umm_malloc.h"
#include "hardware/watchdog.h"

#ifndef PICODECK_SIMULATOR
#include "guest_boot.h"
#include "guest_install.h"
#include "ui.h"
#include "../drivers/flash_protect.h"
#endif

#include <stdio.h>
#include <string.h>

#define TITLE "Cannot run UF2 program:"
#define READ_CHUNK (32u * 1024u)

// One allocation: the runner is on the launcher's 4 KB main stack.
typedef struct {
    uf2_plan_t plan;
    char path[200];
    int maybe_slot;  // may hold this image already (GUEST_MATCH_IMAGE), or -1
    char msg[480];
    uint8_t chunk[READ_CHUNK];
} job_t;

static bool uf2_can_handle(const app_entry_t *app) {
    return app->type == APP_TYPE_UF2;
}

static void refuse(const app_entry_t *app, const char *reason, const char *path) {
    launcher_refuse(app, TITLE, reason, path, "", "");
}

static void refuse_memory(const app_entry_t *app, const char *path) {
    char heap[96];
    crashlog_describe_heap(heap, sizeof(heap));
    launcher_refuse(app, TITLE, uf2_err_text(UF2_ERR_NO_MEMORY), path, heap,
                    "Rebooting frees memory.");
}

static void show_checking(const char *name) {
    display_clear(COLOR_BLACK);
    display_draw_text(8, 8, "Checking...", COLOR_CYAN, COLOR_BLACK);
    display_draw_text(8, 36, name, COLOR_WHITE, COLOR_BLACK);
    display_flush();
}

// Reads the whole file into image, or stops at its first error.  *read_ok is
// false when the card is at fault, not the file.
static uf2_err_t load(job_t *job, uint32_t size, uint8_t *image, uint32_t cap,
                      bool *read_ok) {
    uf2_plan_init(&job->plan);
    *read_ok = false;
    sdfile_t f = sdcard_fopen(job->path, "rb");
    if (!f)
        return UF2_OK;
    uf2_err_t err = UF2_OK;
    uint32_t done = 0;
    while (done < size && err == UF2_OK) {
        int want = size - done < READ_CHUNK ? (int)(size - done) : (int)READ_CHUNK;
        if (sdcard_fread(f, job->chunk, want) != want)
            break;
        for (int at = 0; at < want && err == UF2_OK; at += UF2_BLOCK_SIZE)
            err = uf2_plan_block(&job->plan, job->chunk + at, image, cap);
        done += (uint32_t)want;
        watchdog_update();
    }
    sdcard_fclose(f);
    *read_ok = err != UF2_OK || done == size;
    return err;
}

#ifndef PICODECK_SIMULATOR
static bool confirm(job_t *job, const char *name) {
    snprintf(job->msg, sizeof(job->msg),
             "Run %.60s?\n\n"
             "PicoDeck will copy it into flash memory first. This is only "
             "needed the first time.\n\n"
             "It runs outside PicoDeck and can read and change everything on "
             "the SD card.\n\n"
             "To come back: unplug USB, then turn the PicoCalc off and on (or "
             "press reset).%s",
             name,
             sdcard_is_exfat() ? "\n\nThis card is exFAT. Some programs only "
                                 "read FAT32 cards." : "");
    return ui_confirm(job->msg);
}
#endif

// With the file checked and its image in PSRAM.
static bool start(const app_entry_t *app, job_t *job, const sdcard_stat_t *st,
                  const uint8_t *image) {
#ifdef PICODECK_SIMULATOR
    (void)st;
    (void)image;
    refuse(app, "This program is fine, but starting it needs hardware", job->path);
    return false;
#else
    uint32_t crc = guest_image_crc(image, job->plan.image_len);
    if (job->maybe_slot >= 0 &&
        guest_slot_has_image(job->maybe_slot, job->plan.image_len, crc))
        guest_boot_request(job->maybe_slot);
    if (!confirm(job, app->name))
        return true;
    const char *why = guest_install(app->name, job->path, st->size,
                                    guest_mtime(st), image, job->plan.image_len,
                                    crc);
    refuse(app, why, job->path);
    return false;
#endif
}

static bool run_checked(const app_entry_t *app, job_t *job) {
    sdcard_stat_t st;
    if (!sdcard_stat(job->path, &st) || st.is_dir) {
        refuse(app, "The file could not be read from the SD card.", job->path);
        return false;
    }
#ifndef PICODECK_SIMULATOR
    // Before a long read that could only end in a refusal.
    if (!flash_protect_supported()) {
        refuse(app, guest_err_text(GUEST_ERR_CHIP), job->path);
        return false;
    }
    int slot = -1;
    guest_match_t match = guest_installed(job->path, st.size, guest_mtime(&st), &slot);
    if (match == GUEST_MATCH_FILE)
        guest_boot_request(slot);
    job->maybe_slot = slot;
#endif
    // A cut-off copy, before spending the time to read it.
    if (st.size == 0 || st.size % UF2_BLOCK_SIZE != 0) {
        refuse(app, uf2_err_text(UF2_ERR_MISSING), job->path);
        return false;
    }

    show_checking(app->name);
    uint32_t blocks = st.size / UF2_BLOCK_SIZE;
    uint32_t cap = blocks < UF2_MAX_PAGES ? blocks * UF2_PAGE_SIZE : UF2_SLOT_SIZE;
    for (;;) {
        uint8_t *image = umm_malloc(cap);
        if (!image) {
            refuse_memory(app, job->path);
            return false;
        }
        bool read_ok;
        uf2_err_t err = load(job, st.size, image, cap, &read_ok);
        // An image with gaps is larger than its file's data.
        if (err == UF2_ERR_NO_MEMORY && cap < UF2_SLOT_SIZE) {
            umm_free(image);
            cap = UF2_SLOT_SIZE;
            continue;
        }
        if (err == UF2_OK && read_ok)
            err = uf2_plan_finish(&job->plan, image);
        watchdog_update();
        if (err == UF2_OK && read_ok &&
            uf2_scan_flash_writers(image, job->plan.image_len))
            err = UF2_ERR_SAVES_TO_FLASH;
        watchdog_update();

        bool ok = err == UF2_OK && read_ok && start(app, job, &st, image);
        umm_free(image);
        if (!read_ok)
            refuse(app, "The file could not be read from the SD card.", job->path);
        else if (err != UF2_OK)
            refuse(app, uf2_err_text(err), job->path);
        return ok;
    }
}

static bool uf2_run(const app_entry_t *app) {
    job_t *job = umm_malloc(sizeof(*job));
    if (!job) {
        refuse_memory(app, app->path);
        return false;
    }
    snprintf(job->path, sizeof(job->path), "%s/%s", app->path,
             app->main_file[0] ? app->main_file : "main.uf2");
    bool ok = run_checked(app, job);
    umm_free(job);
    return ok;
}

const AppRunner g_uf2_runner = {
    .name = "uf2",
    .can_handle = uf2_can_handle,
    .run = uf2_run,
};
