// A UF2 guest that saves to flash, for PicoDeck's hardware tests
// (../test_uf2_guests_hw.py).  It calls the SDK's own flash_range_erase() and
// flash_range_program() as any Pico 2 program does, on the offsets of a 4 MB
// flash chip, so in a slot it works only once PicoDeck has patched it.
//
// Each run reads what the last one left in one sector of storage, saves a count
// one higher with a pattern, and reads it back through the normal window.  It
// times flash reads before and after, sums the flash outside its slot before
// and after, and makes two kinds of call that must be stopped.  Then it
// prints a report over USB serial, repeated every second, and resets:
//   GUEST start build=A hold=0
//   GUEST entry primask=0 enabled=<2 words> pending=<3 words>
//   GUEST atrans base=0x400000 size=0x400000
//   GUEST bootram mode=3 clkdiv=3
//   GUEST storage before=blank count=0      (or kept, or other)
//   GUEST storage after=kept count=1
//   GUEST speed before_us=3522 after_us=3522 ratio=100
//   GUEST beyond erase=stopped program=stopped  (or skipped, ran)
//   GUEST wrap erase=stopped program=stopped
//   GUEST outside low=<sum>,<sum> other=<sum>,<sum> records=<sum>,<sum>
//   GUEST own first=<sum>,<sum>
//   GUEST end
#include "guest_entry.h"

#include "hardware/flash.h"
#include "hardware/regs/addressmap.h"
#include "hardware/structs/qmi.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "pico/stdlib.h"

#include <setjmp.h>
#include <stdio.h>
#include <string.h>

#define SLOT_SIZE    0x400000u
#define SLOT0        0x400000u
#define RECORDS      0xC00000u  // two sectors
#define STORAGE      0x3F0000u  // near the end of "the chip", as a file system
#define MAGIC        0x45564153u  // "SAVE"
#define RAW_BYTES    0x10000u
#define RUN_REPORTS  4  // then it resets
#define NO_HOST_MS   20000

// Two calls that must be stopped.  BEYOND fails the SDK's own check.  WRAP does
// not: the SDK's sum wraps to 0x1000, so only the test that PicoDeck's patch
// adds stops it.  Unstopped, WRAP starts in the last sector before the slot:
// for slot 0 that is PicoDeck's write-protected half, but for slot 1 it is the
// end of the program in slot 0, which nothing protects.  So each is tried first
// as a program of all ones, which changes nothing wherever it lands, and erased
// only if that was stopped.
#define BEYOND       0xB00000u
#define WRAP         0xFFFFF000u  // -4096
#define WRAP_COUNT   (2 * FLASH_SECTOR_SIZE)

_Static_assert(PICO_FLASH_SIZE_BYTES == SLOT_SIZE, "a pico2 build");

// The test changes the letter to make "another build" of the same size, and
// the digits so that no two sessions' programs are the same; aligned, so that
// it stays inside one UF2 block.
static const char __attribute__((aligned(32), used))
s_build[32] = "GUEST-BUILD=A NONCE=00000000";

typedef struct {
    uint32_t magic, count, seed, check;
    uint32_t pattern[(2 * FLASH_PAGE_SIZE) / 4 - 4];
} saved_t;
_Static_assert(sizeof(saved_t) == 2 * FLASH_PAGE_SIZE, "whole pages");

typedef enum { BLANK, KEPT, OTHER } storage_t;
static const char *const k_storage[] = {"blank", "kept", "other"};

static saved_t s_save;
static uint8_t s_ones[WRAP_COUNT];

// ── The SDK's failed check ──────────────────────────────────────────────────
// hard_assertion_failure() calls panic(), which the build sends here
// (PICO_PANIC_FUNCTION).  The check comes before the function touches the
// flash or anything else, so leaving it halfway is safe.

static jmp_buf s_back;
static volatile bool s_expected;
static const char *volatile s_why;

void __attribute__((noreturn)) guest_panic(const char *fmt, ...) {
    if (s_expected) {
        s_why = fmt;
        longjmp(s_back, 1);
    }
    // Any other panic: a reset, which leads back to PicoDeck.
    watchdog_reboot(0, 0, 0);
    while (true)
        tight_loop_contents();
}

// "stopped": at the SDK's failed assertion, which PicoDeck's patch uses too.
// "ran": it returned.
static const char *attempt(bool program, uint32_t off, uint32_t count) {
    uint32_t irq = save_and_disable_interrupts();
    const char *volatile result = "ran";
    s_why = NULL;
    s_expected = true;
    if (!setjmp(s_back)) {
        if (program)
            flash_range_program(off, s_ones, count);  // all ones change nothing
        else
            flash_range_erase(off, count);
    } else {
        result = s_why && !strcmp(s_why, "Hard assert") ? "stopped" : "panic";
    }
    s_expected = false;
    restore_interrupts(irq);
    return result;
}

// tried[0] is the erase, tried[1] the program; the program goes first.
static void try_both(const char *tried[2], uint32_t off, uint32_t count) {
    tried[1] = attempt(true, off, count);
    tried[0] = strcmp(tried[1], "stopped") ? "skipped" : attempt(false, off, count);
}

// ── Reading ─────────────────────────────────────────────────────────────────

static uint32_t __no_inline_not_in_flash_func(sum)(uintptr_t at, uint32_t bytes) {
    const volatile uint32_t *p = (const volatile uint32_t *)at;
    uint32_t s = 0x811C9DC5u;  // FNV-1a, by the word
    for (uint32_t i = 0; i < bytes / 4; i++)
        s = (s ^ p[i]) * 0x01000193u;
    return s;
}

// Physical flash: no cache, no address translation.
static uint32_t phys_sum(uint32_t off, uint32_t bytes) {
    return sum(XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE + off, bytes);
}

typedef struct {
    uint32_t low, other, records, own;
} sums_t;

static sums_t sums(uint32_t slot) {
    return (sums_t){
        .low = phys_sum(0, SLOT0),
        .other = phys_sum(slot == SLOT0 ? SLOT0 + SLOT_SIZE : SLOT0, SLOT_SIZE),
        .records = phys_sum(RECORDS, 2 * FLASH_SECTOR_SIZE),
        .own = sum(XIP_NOCACHE_NOALLOC_BASE, FLASH_SECTOR_SIZE),
    };
}

static uint32_t __no_inline_not_in_flash_func(read_time)(void) {
    uint32_t irq = save_and_disable_interrupts();
    uint32_t t = time_us_32();
    (void)sum(XIP_NOCACHE_NOALLOC_BASE, RAW_BYTES);
    t = time_us_32() - t;
    restore_interrupts(irq);
    return t;
}

static uint32_t pattern(uint32_t seed, uint32_t i) {
    return seed * 0x01000193u + i * 0x9E3779B9u;
}

// The normal window, cache and all, as any program reads its files.
static storage_t look(uint32_t *count) {
    const saved_t *s = (const saved_t *)(XIP_BASE + STORAGE);
    const uint32_t *w = (const uint32_t *)s;
    bool blank = true;
    for (uint32_t i = 0; i < FLASH_SECTOR_SIZE / 4; i++)
        blank &= w[i] == 0xFFFFFFFFu;
    *count = 0;
    if (blank)
        return BLANK;
    if (s->magic != MAGIC || s->check != (s->count ^ s->seed))
        return OTHER;
    for (uint32_t i = 0; i < count_of(s->pattern); i++)
        if (s->pattern[i] != pattern(s->seed, i))
            return OTHER;
    *count = s->count;
    return KEPT;
}

static void save(uint32_t count) {
    s_save.magic = MAGIC;
    s_save.count = count;
    s_save.seed = time_us_32() | 1;
    s_save.check = count ^ s_save.seed;
    for (uint32_t i = 0; i < count_of(s_save.pattern); i++)
        s_save.pattern[i] = pattern(s_save.seed, i);
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(STORAGE, FLASH_SECTOR_SIZE);
    flash_range_program(STORAGE, (const uint8_t *)&s_save, sizeof(s_save));
    restore_interrupts(irq);
}

int main(void) {
    const volatile uint32_t *bootram = (const volatile uint32_t *)BOOTRAM_BASE;
    uint32_t mode = bootram[3], clkdiv = bootram[4];
    uint32_t atrans = qmi_hw->atrans[0];
    uint32_t base = (atrans & QMI_ATRANS0_BASE_BITS) * FLASH_SECTOR_SIZE;
    uint32_t size = ((atrans & QMI_ATRANS0_SIZE_BITS) >> QMI_ATRANS0_SIZE_LSB) *
                    FLASH_SECTOR_SIZE;

    // All of it before USB starts: the erase masks interrupts.
    sums_t was = {0}, is = {0};
    uint32_t count = 0, saved = 0, us_before = 0, us_after = 0;
    storage_t before = OTHER, after = OTHER;
    const char *tried[4] = {"no", "no", "no", "no"};
    // Only in a slot: on a bare board this would write where it should not.
    bool in_slot = size == SLOT_SIZE && (base == SLOT0 || base == SLOT0 + SLOT_SIZE);
    if (in_slot) {
        memset(s_ones, 0xFF, sizeof(s_ones));
        was = sums(base);
        before = look(&count);
        us_before = read_time();
        save(count + 1);
        us_after = read_time();
        after = look(&saved);
        try_both(&tried[0], BEYOND, FLASH_SECTOR_SIZE);
        try_both(&tried[2], WRAP, WRAP_COUNT);
        is = sums(base);
    }

    stdio_init_all();
    uint32_t reports = 0;
    while (reports < RUN_REPORTS &&
           to_ms_since_boot(get_absolute_time()) < NO_HOST_MS) {
        sleep_ms(1000);
        if (!stdio_usb_connected())
            continue;
        reports++;
        // By address: the compiler would build s_build[12] into the code, and the
        // letter that the test writes into the file would never show.
        printf("GUEST start build=%.1s hold=0 nonce=%.8s\n", s_build + 12, s_build + 20);
        print_entry();
        printf("GUEST atrans base=0x%06lx size=0x%06lx\n", (unsigned long)base,
               (unsigned long)size);
        printf("GUEST bootram mode=%lu clkdiv=%lu\n", (unsigned long)mode,
               (unsigned long)clkdiv);
        printf("GUEST storage before=%s count=%lu\n", k_storage[before],
               (unsigned long)count);
        printf("GUEST storage after=%s count=%lu\n", k_storage[after],
               (unsigned long)saved);
        printf("GUEST speed before_us=%lu after_us=%lu ratio=%lu\n",
               (unsigned long)us_before, (unsigned long)us_after,
               (unsigned long)(us_before ? (uint64_t)us_after * 100 / us_before : 0));
        printf("GUEST beyond erase=%s program=%s\n", tried[0], tried[1]);
        printf("GUEST wrap erase=%s program=%s\n", tried[2], tried[3]);
        printf("GUEST outside low=%08lx,%08lx other=%08lx,%08lx records=%08lx,%08lx\n",
               (unsigned long)was.low, (unsigned long)is.low,
               (unsigned long)was.other, (unsigned long)is.other,
               (unsigned long)was.records, (unsigned long)is.records);
        printf("GUEST own first=%08lx,%08lx\n", (unsigned long)was.own,
               (unsigned long)is.own);
        printf("GUEST end\n");
    }
    watchdog_reboot(0, 0, 100);
    while (true)
        tight_loop_contents();
}
