#include "flash_protect.h"

#include "hardware/flash.h"
#include "hardware/structs/qmi.h"
#include "hardware/sync.h"
#include "pico/bootrom.h"
#include "pico/platform.h"

#define CMD_WRITE_DISABLE         0x04
#define CMD_READ_SR1              0x05
#define CMD_READ_SR2              0x35
#define CMD_READ_SR3              0x15
#define CMD_WRITE_SR1             0x01
#define CMD_VOLATILE_WRITE_ENABLE 0x50
#define CMD_JEDEC_ID              0x9F

#define SR1_BUSY      0x01u
#define SR1_WEL       0x02u  // write enable latch
#define SR1_PROTECT   0x7Cu  // SEC, TB, BP2-0
#define SR1_LOW_4MB   0x34u  // TB=1, BP=101: the bottom quarter
#define SR2_QE        0x02u  // quad enable: flash runs in quad mode
#define SR2_CMP       0x40u  // inverts what SR1 protects

// A volatile status write takes well under a microsecond and a non-volatile
// one up to 15 ms; a poll is 16 SCK periods, so this is tens of ms at least.
#define BUSY_POLLS 100000

static flash_chip_status_t s_boot, s_last;

// Everything from here to session() runs with XIP off: RAM or bootrom only,
// and no constant tables or initialised arrays, which would sit in flash.

// Sends op, then arg n times; returns the bytes read meanwhile, the last one
// lowest.
static uint32_t __no_inline_not_in_flash_func(command)(uint32_t op, uint32_t arg, int n) {
    uint32_t rx = 0;
    hw_set_bits(&qmi_hw->direct_csr, QMI_DIRECT_CSR_ASSERT_CS0N_BITS);
    for (int i = 0; i <= n; i++) {
        while (qmi_hw->direct_csr & QMI_DIRECT_CSR_TXFULL_BITS) {
        }
        qmi_hw->direct_tx = i ? arg : op;
        while (qmi_hw->direct_csr & QMI_DIRECT_CSR_RXEMPTY_BITS) {
        }
        rx = rx << 8 | (qmi_hw->direct_rx & 0xFFu);
    }
    while (qmi_hw->direct_csr & QMI_DIRECT_CSR_BUSY_BITS) {
    }
    hw_clear_bits(&qmi_hw->direct_csr, QMI_DIRECT_CSR_ASSERT_CS0N_BITS);
    return rx;
}

// One direct-mode session: writes sr1 (>= 0) if the chip is the known one,
// then reads the id and status into *st (which must be in SRAM).
static void __no_inline_not_in_flash_func(session)(int sr1, flash_chip_status_t *st) {
    rom_connect_internal_flash_fn connect =
        (rom_connect_internal_flash_fn)rom_func_lookup_inline(ROM_FUNC_CONNECT_INTERNAL_FLASH);
    rom_flash_exit_xip_fn exit_xip =
        (rom_flash_exit_xip_fn)rom_func_lookup_inline(ROM_FUNC_FLASH_EXIT_XIP);

    uint32_t irq = save_and_disable_interrupts();
    connect();
    exit_xip();
    hw_set_bits(&qmi_hw->direct_csr, QMI_DIRECT_CSR_EN_BITS);

    st->jedec = command(CMD_JEDEC_ID, 0, 3) & 0xFFFFFFu;
    if (sr1 >= 0 && st->jedec == FLASH_PROTECT_JEDEC) {
        // A latch left set (a guest's refused write) would make this write
        // the non-volatile one.
        if (command(CMD_READ_SR1, 0, 1) & SR1_WEL)
            command(CMD_WRITE_DISABLE, 0, 0);
        // The enable holds only for the very next command: no XIP in between.
        command(CMD_VOLATILE_WRITE_ENABLE, 0, 0);
        command(CMD_WRITE_SR1, (uint32_t)sr1, 1);
        for (int i = 0; i < BUSY_POLLS; i++)
            if (!(command(CMD_READ_SR1, 0, 1) & SR1_BUSY))
                break;
    }
    st->sr1 = (uint8_t)command(CMD_READ_SR1, 0, 1);
    st->sr2 = (uint8_t)command(CMD_READ_SR2, 0, 1);
    st->sr3 = (uint8_t)command(CMD_READ_SR3, 0, 1);

    hw_clear_bits(&qmi_hw->direct_csr, QMI_DIRECT_CSR_EN_BITS);
    flash_start_xip();
    restore_interrupts(irq);
}

void flash_protect_boot(void) {
    session(-1, &s_boot);
    s_last = s_boot;
    if (flash_protect_supported() && (s_boot.sr1 & SR1_PROTECT))
        flash_protect_os(false);
}

const flash_chip_status_t *flash_protect_boot_status(void) { return &s_boot; }

const flash_chip_status_t *flash_protect_last_status(void) { return &s_last; }

bool flash_protect_supported(void) { return s_boot.jedec == FLASH_PROTECT_JEDEC; }

static bool write_sr1(int sr1) {
    session(sr1, &s_last);
    return s_last.jedec == FLASH_PROTECT_JEDEC && s_last.sr1 == sr1 &&
           (s_last.sr2 & (SR2_QE | SR2_CMP)) == SR2_QE;
}

bool flash_protect_os(bool on) {
    return on ? write_sr1(SR1_LOW_4MB) : write_sr1(0) || write_sr1(0);
}
