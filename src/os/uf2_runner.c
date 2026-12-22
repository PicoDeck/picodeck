#include "uf2_runner.h"

#include "crashlog.h"
#include "guest_boot.h"
#include "guest_image.h"
#include "guest_install.h"
#include "guest_slot.h"
#include "guest_token.h"
#include "launcher.h"
#include "os.h"
#include "uf2_plan.h"
#include "uf2_question.h"
#include "../drivers/display.h"
#include "../drivers/sdcard.h"
#include "umm_malloc.h"
#include "hardware/watchdog.h"

#ifndef PICODECK_SIMULATOR
#include "ui.h"
#include "../drivers/flash_protect.h"
#endif

#include <stdio.h>
#include <string.h>

#define TITLE "Cannot run UF2 program:"
#define READ_CHUNK (32u * 1024u)

// So a record can hold any path the launcher has ("/" and the NUL included).
_Static_assert(sizeof(((app_entry_t *)0)->path) +
                   sizeof(((app_entry_t *)0)->main_file) <= GUEST_PATH_MAX,
               "guest_record_t.path");

// One allocation: the runner is on the launcher's 4 KB main stack.
typedef struct {
    uf2_plan_t plan;
    char path[GUEST_PATH_MAX];
    guest_record_t recs[GUEST_SLOT_COUNT];
    guest_record_t rec;  // the new one
    int slot;            // where this program is, or would go
    guest_match_t match;  // what that slot's record says of the file
    guest_image_t made;
    char msg[UF2_QUESTION_MAX];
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

// With the file checked, and its image as it would be written in PSRAM.
static bool start(const app_entry_t *app, job_t *job, const sdcard_stat_t *st,
                  const uint8_t *image) {
    const guest_record_t *old = &job->recs[job->slot];
#ifndef PICODECK_SIMULATOR
    if (job->made.there)
        guest_boot_request(job->slot);
#endif
    if (!guest_record_make(&job->rec, job->path, guest_next_seq(job->recs),
                           st->size, guest_mtime(st), job->made.len,
                           job->made.crc, job->made.file_crc,
                           guest_image_flags(&job->made))) {
        refuse(app, "The path of this file is too long.", job->path);
        return false;
    }
#ifdef PICODECK_SIMULATOR
    (void)old;
    refuse(app, "This program is fine, but starting it needs hardware", job->path);
    return false;
#else
    const uf2_ask_t ask = {
        .name = app->name,
        .exfat = sdcard_is_exfat(),
        .saves = job->made.saves,
        .loss = guest_slot_loss(old, job->path),
        .old_path = old->path,
    };
    uf2_question(job->msg, &ask);
    if (!ui_confirm(job->msg))
        return true;
    refuse(app, guest_install(app->name, job->slot, image, &job->rec), job->path);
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
    if (!flash_status_can_protect(flash_protect_last_status())) {
        refuse(app, "The flash chip's settings would let a program lift PicoDeck's "
                    "write protection, so it won't run UF2 programs.", job->path);
        return false;
    }
#endif
    guest_records_read(job->recs);
    job->slot = guest_slot_choose(job->recs, job->path);
    job->match = GUEST_MATCH_NONE;
#ifndef PICODECK_SIMULATOR
    job->match = guest_record_match(&job->recs[job->slot], job->path, st.size,
                                    guest_mtime(&st), sdcard_no_rtc_time());
    if (job->match == GUEST_MATCH_FILE)
        guest_boot_request(job->slot);
#endif
    // A cut-off copy, before spending the time to read it.
    if (st.size == 0 || st.size % UF2_BLOCK_SIZE != 0) {
        refuse(app, uf2_err_text(UF2_ERR_MISSING), job->path);
        return false;
    }

    show_checking(app->name);
    uint32_t blocks = st.size / UF2_BLOCK_SIZE;
    // And a page for the start stub of a program that saves.
    uint32_t cap = blocks < UF2_MAX_PAGES ? (blocks + 1) * UF2_PAGE_SIZE : UF2_SLOT_SIZE;
    for (;;) {
        uint8_t *image = umm_malloc(cap);
        if (!image) {
            refuse_memory(app, job->path);
            return false;
        }
        bool read_ok;
        uf2_err_t err = load(job, st.size, image, cap, &read_ok);
        if (err == UF2_OK && read_ok)
            err = uf2_plan_finish(&job->plan, image);
        watchdog_update();
        if (err == UF2_OK && read_ok) {
            uint32_t mode, clkdiv;
            guest_xip_words(&mode, &clkdiv);
            err = guest_image_prepare(&job->made, image, job->plan.image_len, cap,
                                      job->slot, mode, clkdiv,
                                      &job->recs[job->slot], job->path, job->match);
        }
        watchdog_update();
        // An image with gaps is larger than its file's data.
        if (err == UF2_ERR_NO_MEMORY && cap < UF2_SLOT_SIZE) {
            umm_free(image);
            cap = UF2_SLOT_SIZE;
            continue;
        }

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
