// Host unit tests for the flash status checks (src/drivers/flash_protect.h):
// when an OTA must not be written, and when a guest may run.
#include "check.h"
#include "flash_protect.h"

static bool on(uint32_t jedec, uint8_t sr1, uint8_t sr2) {
  flash_chip_status_t st = {jedec, sr1, sr2, 0x60};
  return flash_status_protected(&st);
}

static bool guest_safe(uint32_t jedec, uint8_t sr1, uint8_t sr2) {
  flash_chip_status_t st = {jedec, sr1, sr2, 0x60};
  // The launcher asks about SR2 alone, before SR1 is written: it must refuse
  // whatever SR2 the guest's start will.
  CHECK(!flash_status_guest_safe(&st) || flash_status_can_protect(&st));
  return flash_status_guest_safe(&st);
}

static void test_guest_safe(void) {
  const uint32_t w25q128 = 0xEF4018;
  // boot2_w25q080 in a guest rewrites the status registers, SR1 to 0, unless
  // SR2 is exactly 02h.
  for (int sr2 = 0; sr2 < 0x100; sr2++) {
    flash_chip_status_t st = {w25q128, 0, (uint8_t)sr2, 0x60};
    CHECK(guest_safe(w25q128, 0x34, (uint8_t)sr2) == (sr2 == 0x02));
    CHECK(flash_status_can_protect(&st) == (sr2 == 0x02));
  }
  for (int sr1 = 0; sr1 < 0x100; sr1++)
    CHECK(guest_safe(w25q128, (uint8_t)sr1, 0x02) == (sr1 == 0x34));
  CHECK(!guest_safe(0xC84018, 0x34, 0x02));
  CHECK(!guest_safe(0, 0x34, 0x02));
}

int main(void) {
  test_guest_safe();
  const uint32_t w25q128 = 0xEF4018;
  CHECK(!on(w25q128, 0x00, 0x02));  // as PicoDeck leaves it: only QE
  CHECK(!on(w25q128, 0x83, 0x82));  // SRP0, WEL, BUSY, SUS: no area bits
  CHECK(on(w25q128, 0x34, 0x02));   // 0-4 MB, as for a guest
  for (int bit = 2; bit <= 6; bit++) CHECK(on(w25q128, 1u << bit, 0x02));
  CHECK(on(w25q128, 0x00, 0x42));   // CMP alone: the whole chip
  // Another chip, or none that answered, can never stop an update.
  CHECK(!on(0xC84018, 0xFF, 0xFF));
  CHECK(!on(0xFFFFFF, 0xFF, 0xFF));
  CHECK(!on(0, 0xFF, 0xFF));
  return check_report("test_flash_status");
}
