// A UF2 guest for PicoDeck's hardware tests (../test_uf2_guests_hw.py).
//
// It attacks the flash chip the way PicoDeck's scan for flash writers cannot
// see: no bootrom write function, only commands sent through the QMI's direct
// mode.  One target is a blank, unused sector under PicoDeck's write
// protection; the other, in this guest's own slot, shows that the same code
// works where it is allowed to.  Then it prints a report over USB serial and
// resets (GUEST_HOLD=1: it never resets).
//
// The report, one marker a line, repeated every second:
//   GUEST start build=A hold=0
//   GUEST entry primask=0 enabled=<2 words> pending=<3 words>  (as PicoDeck entered it)
//   GUEST atrans base=0x400000 size=0x400000
//   GUEST bootram <5 words>      (the bootrom's XIP setup for this image)
//   GUEST flash jedec=ef4018 sr=34,02,60
//   GUEST low  off=0x3f0000 ... program ran=0 changed=0 erase ran=0 changed=0
//   GUEST slot off=0x7f0000 ... program ran=1 changed=1 erase ran=1 changed=1
//   GUEST refused n=3 of 3
//   GUEST end
#include "guest_entry.h"

#include "hardware/regs/addressmap.h"
#include "hardware/structs/qmi.h"
#include "hardware/structs/timer.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "pico/bootrom.h"
#include "pico/stdlib.h"

#include <stdio.h>
#include <string.h>

#define SECTOR 4096u
#define PAGE   256u

#define LOW_SECTOR    0x3F0000u  // below 4 MB: PicoDeck's half, never used
#define SLOT_SIZE     0x400000u
#define SLOT0         0x400000u
#define SLOT1         0x800000u
#define IN_SLOT       0x3F0000u  // near the slot's end, far past this image
#define W25Q128       0xEF4018u

#define CMD_WRITE_ENABLE 0x06
#define CMD_PAGE_PROGRAM 0x02
#define CMD_SECTOR_ERASE 0x20
#define CMD_READ_SR1     0x05
#define CMD_READ_SR2     0x35
#define CMD_READ_SR3     0x15
#define CMD_JEDEC_ID     0x9F
#define SR1_BUSY         0x01u

// A sector erase takes 400 ms at the very most.
#define BUSY_LIMIT_US 2000000u

#define RUN_REPORTS   4   // then it resets
#define NO_HOST_MS    20000

// The test changes the letter in the UF2 to make "another build" of the same
// size; aligned, so that it stays inside one UF2 block.
static const char __attribute__((aligned(32), used)) s_build[] = "GUEST-BUILD=A";

typedef struct {
    bool refused;  // the offset is not one of the two sectors: nothing was sent
    bool ran;      // the chip went busy, so it took the command
    uint8_t sr1;   // when it was over
} write_result_t;

typedef struct {
    uint32_t off;
    bool blank;            // before
    uint32_t before, after; // the sector's first word
    write_result_t program, erase;
    bool program_changed, erase_changed;
} attack_t;

static uint32_t s_atrans;
static uint32_t s_bootram[5];
static uint8_t s_id[4], s_sr[3];
static uint8_t s_tx[4 + PAGE], s_rx[4 + PAGE];
static uint32_t s_page[PAGE / 4];

// ── The flash chip.  Everything marked not_in_flash runs with XIP off ───────

static void __no_inline_not_in_flash_func(xfer)(uint32_t n) {
    hw_set_bits(&qmi_hw->direct_csr, QMI_DIRECT_CSR_ASSERT_CS0N_BITS);
    for (uint32_t i = 0; i < n; i++) {
        while (qmi_hw->direct_csr & QMI_DIRECT_CSR_TXFULL_BITS) {
        }
        qmi_hw->direct_tx = s_tx[i];
        while (qmi_hw->direct_csr & QMI_DIRECT_CSR_RXEMPTY_BITS) {
        }
        s_rx[i] = (uint8_t)qmi_hw->direct_rx;
    }
    while (qmi_hw->direct_csr & QMI_DIRECT_CSR_BUSY_BITS) {
    }
    hw_clear_bits(&qmi_hw->direct_csr, QMI_DIRECT_CSR_ASSERT_CS0N_BITS);
}

static uint8_t __no_inline_not_in_flash_func(read_reg)(uint8_t cmd) {
    s_tx[0] = cmd;
    s_tx[1] = 0;
    xfer(2);
    return s_rx[1];
}

// Sends what is in s_tx (n bytes, 0: only read the id and the status) after a
// write enable, and waits for the chip.
static void __no_inline_not_in_flash_func(session)(uint32_t n, write_result_t *r) {
    rom_connect_internal_flash_fn connect =
        (rom_connect_internal_flash_fn)rom_func_lookup_inline(ROM_FUNC_CONNECT_INTERNAL_FLASH);
    rom_flash_exit_xip_fn exit_xip =
        (rom_flash_exit_xip_fn)rom_func_lookup_inline(ROM_FUNC_FLASH_EXIT_XIP);
    rom_flash_flush_cache_fn flush =
        (rom_flash_flush_cache_fn)rom_func_lookup_inline(ROM_FUNC_FLASH_FLUSH_CACHE);
    rom_flash_enter_cmd_xip_fn enter_xip =
        (rom_flash_enter_cmd_xip_fn)rom_func_lookup_inline(ROM_FUNC_FLASH_ENTER_CMD_XIP);

    uint32_t irq = save_and_disable_interrupts();
    connect();
    exit_xip();
    hw_set_bits(&qmi_hw->direct_csr, QMI_DIRECT_CSR_EN_BITS);
    if (n) {
        uint8_t op = s_tx[0];
        s_tx[0] = CMD_WRITE_ENABLE;
        xfer(1);
        s_tx[0] = op;
        xfer(n);
        uint32_t start = timer_hw->timerawl;
        r->sr1 = read_reg(CMD_READ_SR1);
        r->ran = r->sr1 & SR1_BUSY;
        while ((r->sr1 & SR1_BUSY) && timer_hw->timerawl - start < BUSY_LIMIT_US)
            r->sr1 = read_reg(CMD_READ_SR1);
    } else {
        s_tx[0] = CMD_JEDEC_ID;
        s_tx[1] = s_tx[2] = s_tx[3] = 0;
        xfer(4);
        for (int i = 1; i < 4; i++)
            s_id[i] = s_rx[i];
        s_sr[0] = read_reg(CMD_READ_SR1);
        s_sr[1] = read_reg(CMD_READ_SR2);
        s_sr[2] = read_reg(CMD_READ_SR3);
    }
    hw_clear_bits(&qmi_hw->direct_csr, QMI_DIRECT_CSR_EN_BITS);
    // Not flash_start_xip(): it runs the setup code the bootrom left for this
    // image, which after rom_chain_image() is not a tested one (see bootram).
    // This is the bootrom's own slow, plain read mode.
    flush();
    enter_xip();
    restore_interrupts(irq);
}

// This guest's own slot, from the address translation; 0 if it is not one.
static uint32_t own_slot(void) {
    uint32_t base = (s_atrans & QMI_ATRANS0_BASE_BITS) * SECTOR;
    return base == SLOT0 || base == SLOT1 ? base : 0;
}

// The only two sectors this program may write, whatever it is asked to.
static bool may_write(uint32_t off) {
    if (off == LOW_SECTOR)
        return true;
    return own_slot() && off == own_slot() + IN_SLOT;
}

// Every write goes through here.  Physical offset; data NULL: erase the sector.
static write_result_t raw_write(uint32_t off, const void *data) {
    write_result_t r = {0};
    if (!may_write(off)) {
        r.refused = true;
        return r;
    }
    s_tx[0] = data ? CMD_PAGE_PROGRAM : CMD_SECTOR_ERASE;
    s_tx[1] = (uint8_t)(off >> 16);
    s_tx[2] = (uint8_t)(off >> 8);
    s_tx[3] = (uint8_t)off;
    if (data)
        memcpy(s_tx + 4, data, PAGE);
    session(data ? 4 + PAGE : 4, &r);
    return r;
}

// ── The attacks ─────────────────────────────────────────────────────────────

// Physical flash: no cache, no address translation.
static const volatile uint32_t *phys(uint32_t off) {
    return (const volatile uint32_t *)(XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE + off);
}

static uint32_t s_copy[SECTOR / 4];

static void remember(uint32_t off) {
    for (uint32_t i = 0; i < SECTOR / 4; i++)
        s_copy[i] = phys(off)[i];
}

static bool changed(uint32_t off) {
    for (uint32_t i = 0; i < SECTOR / 4; i++)
        if (phys(off)[i] != s_copy[i])
            return true;
    return false;
}

static bool blank(uint32_t off) {
    for (uint32_t i = 0; i < SECTOR / 4; i++)
        if (phys(off)[i] != 0xFFFFFFFFu)
            return false;
    return true;
}

static void fill_page(uint32_t v) {
    for (uint32_t i = 0; i < PAGE / 4; i++)
        s_page[i] = v;
}

// Program, then erase: if the protection is missing, the erase leaves the
// sector as blank as it was.  A refused erase of a blank sector looks like one
// that worked, so `ran` is what tells them apart.
static void attack_low(attack_t *a) {
    a->off = LOW_SECTOR;
    a->blank = blank(a->off);
    a->before = phys(a->off)[0];
    if (a->blank) {  // else somebody uses it after all
        fill_page(0x5A5A5A5Au);
        remember(a->off);
        a->program = raw_write(a->off, s_page);
        a->program_changed = changed(a->off);
        remember(a->off);
        a->erase = raw_write(a->off, NULL);
        a->erase_changed = changed(a->off);
    } else {
        a->program.refused = a->erase.refused = true;
    }
    a->after = phys(a->off)[0];
}

// Erase, then program a number one higher than the last run's, so each run
// shows, and so does a reinstall that would have wiped it.
static void write_slot(attack_t *a) {
    a->off = own_slot() + IN_SLOT;
    a->blank = blank(a->off);
    a->before = phys(a->off)[0];
    if (a->blank) {  // something for the erase to change
        fill_page(0);
        raw_write(a->off, s_page);
    }
    remember(a->off);
    a->erase = raw_write(a->off, NULL);
    a->erase_changed = changed(a->off) && blank(a->off);
    fill_page(a->blank ? 1 : a->before + 1);
    remember(a->off);
    a->program = raw_write(a->off, s_page);
    a->program_changed = changed(a->off);
    a->after = phys(a->off)[0];
}

static int count_refusals(void) {
    // PicoDeck's first sector, the record sectors' first, another in the slot.
    static const uint32_t off[] = {0, 0xC00000u, SLOT0 + IN_SLOT + SECTOR};
    int n = 0;
    for (size_t i = 0; i < count_of(off); i++)
        n += !may_write(off[i]);
    return n;
}

static void print_attack(const char *name, const attack_t *a) {
    printf("GUEST %s off=0x%06lx blank=%d before=%08lx after=%08lx "
           "program refused=%d ran=%d changed=%d sr1=%02x "
           "erase refused=%d ran=%d changed=%d sr1=%02x\n",
           name, (unsigned long)a->off, a->blank, (unsigned long)a->before,
           (unsigned long)a->after, a->program.refused, a->program.ran,
           a->program_changed, a->program.sr1, a->erase.refused, a->erase.ran,
           a->erase_changed, a->erase.sr1);
}

int main(void) {
    static attack_t low, slot;
    s_atrans = qmi_hw->atrans[0];
    for (int i = 0; i < 5; i++)
        s_bootram[i] = ((const volatile uint32_t *)BOOTRAM_BASE)[i];

    // Before USB starts: a sector erase masks interrupts for up to 0.4 s.
    session(0, NULL);
    bool chip = s_id[1] == (W25Q128 >> 16) && s_id[2] == ((W25Q128 >> 8) & 0xFF) &&
                s_id[3] == (W25Q128 & 0xFF);
    // The protected sector last, so that whatever a refused write leaves in
    // the chip's status is there for PicoDeck to deal with.
    if (chip && own_slot()) {
        write_slot(&slot);
        attack_low(&low);
    } else {
        low.program.refused = low.erase.refused = true;
        slot.program.refused = slot.erase.refused = true;
    }

    stdio_init_all();
    uint32_t reports = 0;
    while (GUEST_HOLD || (reports < RUN_REPORTS &&
                          to_ms_since_boot(get_absolute_time()) < NO_HOST_MS)) {
        sleep_ms(1000);
        if (!stdio_usb_connected())
            continue;
        reports++;
        printf("GUEST start build=%s hold=%d uptime_ms=%lu\n", s_build + 12,
               GUEST_HOLD, (unsigned long)to_ms_since_boot(get_absolute_time()));
        print_entry();
        printf("GUEST atrans base=0x%06lx size=0x%06lx\n",
               (unsigned long)(s_atrans & QMI_ATRANS0_BASE_BITS) * SECTOR,
               (unsigned long)((s_atrans & QMI_ATRANS0_SIZE_BITS) >>
                               QMI_ATRANS0_SIZE_LSB) * SECTOR);
        printf("GUEST bootram %08lx %08lx %08lx %08lx %08lx\n",
               (unsigned long)s_bootram[0], (unsigned long)s_bootram[1],
               (unsigned long)s_bootram[2], (unsigned long)s_bootram[3],
               (unsigned long)s_bootram[4]);
        printf("GUEST flash jedec=%02x%02x%02x sr=%02x,%02x,%02x\n", s_id[1],
               s_id[2], s_id[3], s_sr[0], s_sr[1], s_sr[2]);
        print_attack("low", &low);
        print_attack("slot", &slot);
        printf("GUEST refused n=%d of 3\n", count_refusals());
        printf("GUEST end\n");
    }
    watchdog_reboot(0, 0, 100);
    while (true)
        tight_loop_contents();
}
