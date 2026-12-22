#pragma once

// Write protection of PicoDeck's part of flash (0-4 MB) in the flash chip
// itself, on while a guest runs.  Only on the chip this was proven on, a
// Winbond W25Q128: any other gets no status register write at all.
//
// Boot only, before the QMI PSRAM is set up and with Core 1 off: the bootrom's
// XIP exit resets the PSRAM's window, and nothing may fetch from flash during
// the direct-mode session.

#include <stdbool.h>
#include <stdint.h>

#define FLASH_PROTECT_JEDEC 0xEF4018u  // W25Q128

typedef struct {
    uint32_t jedec;  // manufacturer << 16 | type << 8 | capacity
    uint8_t sr1, sr2, sr3;
} flash_chip_status_t;

#define FLASH_SR1_PROTECT 0x7Cu  // SEC, TB, BP2-0
#define FLASH_SR1_LOW_4MB 0x34u  // TB=1, BP=101: the bottom quarter
#define FLASH_SR2_QE      0x02u  // quad enable: flash runs in quad mode
#define FLASH_SR2_CMP     0x40u  // inverts what SR1 protects

// Some of the chip may ignore writes.  Never true of a chip we do not know,
// whose bits may mean something else.
static inline bool flash_status_protected(const flash_chip_status_t *st) {
    return st->jedec == FLASH_PROTECT_JEDEC &&
           ((st->sr1 & FLASH_SR1_PROTECT) || (st->sr2 & FLASH_SR2_CMP));
}

// SR2 is exactly QE, without which no guest may run.  The SDK's boot2_w25q080,
// which some guests run at start-up and after every flash write, compares SR2
// with 02h and on any other value writes both registers: SR1 to 0, which lifts
// the protection.
static inline bool flash_status_can_protect(const flash_chip_status_t *st) {
    return st->jedec == FLASH_PROTECT_JEDEC && st->sr2 == FLASH_SR2_QE;
}

// 0-4 MB is protected, and stays so whatever boot2 the guest has.
static inline bool flash_status_guest_safe(const flash_chip_status_t *st) {
    return flash_status_can_protect(st) && st->sr1 == FLASH_SR1_LOW_4MB;
}

// Reads the chip's id and status, keeps them for flash_protect_boot_status(),
// and lifts any protection: it outlives every reset but a loss of power.  A
// chip that does not answer reads as all zeros: unsupported.
void flash_protect_boot(void);

// As flash_protect_boot() found the chip, before it changed anything.
const flash_chip_status_t *flash_protect_boot_status(void);

// The chip as last read, after any protecting or releasing this boot.  If
// flash_status_protected() still holds, a flash write would silently do nothing.
const flash_chip_status_t *flash_protect_last_status(void);

// The chip is of the kind that flash_protect_os() can protect.
bool flash_protect_supported(void);

// Protects or releases 0-4 MB, until power is lost.  True if the chip now
// reads back exactly so, for protecting as flash_status_guest_safe() has it.  A
// caller told false must release.  A release is tried twice: one that failed would have
// the chip silently ignore the next update's writes.
bool flash_protect_os(bool on);
