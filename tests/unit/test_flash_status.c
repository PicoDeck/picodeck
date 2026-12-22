// Host unit tests for flash_status_protected() (src/drivers/flash_protect.h):
// when an OTA must not be written.
#include "check.h"
#include "flash_protect.h"

static bool on(uint32_t jedec, uint8_t sr1, uint8_t sr2) {
  flash_chip_status_t st = {jedec, sr1, sr2, 0x60};
  return flash_status_protected(&st);
}

int main(void) {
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
