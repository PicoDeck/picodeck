// Unit tests for src/os/guest_token.c (guest messages in the watchdog scratch
// registers).
#include "guest_token.h"

#include "boot_scratch.h"
#include "check.h"
#include "guest_slot.h"

static guest_token_kind_t kind(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
  const uint32_t w[4] = {a, b, c, d};
  return guest_token_decode(w).kind;
}

static void test_run(void) {
  for (int slot = 0; slot < GUEST_SLOT_COUNT; slot++) {
    uint32_t w[4] = {0xFA170001u, 9, 9, 9};  // every word is written
    guest_token_encode_run(w, slot);
    CHECK_EQ_U32(w[0], 0);
    CHECK_EQ_U32(w[1], GUEST_RUN_MAGIC);
    CHECK_EQ_U32(w[2], slot);
    CHECK_EQ_U32(w[3], ~(uint32_t)slot);
    guest_token_t t = guest_token_decode(w);
    CHECK_EQ_INT(t.kind, GUEST_TOKEN_RUN);
    CHECK_EQ_INT(t.slot, slot);
  }
}

static void test_run_refused(void) {
  CHECK_EQ_INT(kind(0, GUEST_RUN_MAGIC, 1, ~1u), GUEST_TOKEN_RUN);
  CHECK_EQ_INT(kind(0, GUEST_RUN_MAGIC, 1, ~0u), GUEST_TOKEN_NONE);
  CHECK_EQ_INT(kind(0, GUEST_RUN_MAGIC, 0, 0), GUEST_TOKEN_NONE);
  // No such slot, however well formed.
  CHECK_EQ_INT(kind(0, GUEST_RUN_MAGIC, GUEST_SLOT_COUNT,
                    ~(uint32_t)GUEST_SLOT_COUNT), GUEST_TOKEN_NONE);
  CHECK_EQ_INT(kind(0, GUEST_RUN_MAGIC, 0xFFFFFFFFu, 0), GUEST_TOKEN_NONE);
}

// scratch[1] is a crash record's PC, which can be anything.
static void test_other_owners(void) {
  uint32_t w[4];
  guest_token_encode_run(w, 1);
  CHECK_EQ_INT(kind(CRASH_TAG, w[1], w[2], w[3]), GUEST_TOKEN_NONE);
  CHECK_EQ_INT(kind(CRASH_TAG | 0xA3FFu, w[1], w[2], w[3]), GUEST_TOKEN_NONE);
  CHECK_EQ_INT(kind(BOOT_MAGIC, w[1], w[2], w[3]), GUEST_TOKEN_NONE);
  CHECK_EQ_INT(kind(BOOT_MAGIC | 3u, w[1], w[2], w[3]), GUEST_TOKEN_NONE);
  // What an app or a guest left in [0] does not matter.
  CHECK_EQ_INT(kind(0x12345678u, w[1], w[2], w[3]), GUEST_TOKEN_RUN);

  CHECK_EQ_INT(kind(0, OTA_MAGIC, 0, 0xFFFFFFFFu), GUEST_TOKEN_NONE);
  CHECK_EQ_INT(kind(1, OTA_MAGIC, 0, ~1u), GUEST_TOKEN_NONE);
  CHECK_EQ_INT(kind(0, 0, 0, 0), GUEST_TOKEN_NONE);
  CHECK_EQ_INT(kind(~0u, ~0u, ~0u, ~0u), GUEST_TOKEN_NONE);
  CHECK(GUEST_RUN_MAGIC != OTA_MAGIC && GUEST_ERR_MAGIC != OTA_MAGIC &&
        GUEST_RUN_MAGIC != GUEST_ERR_MAGIC);
}

static void test_error(void) {
  static const uint32_t details[] = {0, 1, 0xFFFFFFFFu, 0xEF4017u, (uint32_t)-19};
  for (int e = 1; e < GUEST_ERR_COUNT; e++)
    for (size_t i = 0; i < sizeof details / sizeof details[0]; i++) {
      uint32_t w[4] = {9, 9, 9, 9};
      guest_token_encode_error(w, (guest_err_t)e, details[i]);
      CHECK(w[1] != OTA_MAGIC);
      CHECK((w[0] & CRASH_TAG_MASK) != CRASH_TAG);
      CHECK((w[0] & BOOT_MAGIC_MASK) != BOOT_MAGIC);
      guest_token_t t = guest_token_decode(w);
      CHECK_EQ_INT(t.kind, GUEST_TOKEN_ERROR);
      CHECK_EQ_INT(t.err, e);
      CHECK_EQ_U32(t.detail, details[i]);

      // Any one flipped bit spoils it.
      for (int b = 0; b < 128; b++) {
        w[b / 32] ^= 1u << (b % 32);
        CHECK_EQ_INT(guest_token_decode(w).kind, GUEST_TOKEN_NONE);
        w[b / 32] ^= 1u << (b % 32);
      }
      // Not a run request under the other magic, nor the other way round.
      CHECK_EQ_INT(kind(w[0], GUEST_RUN_MAGIC, w[2], w[3]), GUEST_TOKEN_NONE);
      CHECK_EQ_INT(kind(CRASH_TAG, w[1], w[2], w[3]), GUEST_TOKEN_NONE);
      CHECK_EQ_INT(kind(BOOT_MAGIC | 1u, w[1], w[2], w[3]), GUEST_TOKEN_NONE);
    }
  uint32_t w[4];
  guest_token_encode_run(w, 0);
  CHECK_EQ_INT(kind(w[0], GUEST_ERR_MAGIC, w[2], w[3]), GUEST_TOKEN_NONE);
}

static void test_error_unknown(void) {
  uint32_t w[4];
  guest_token_encode_error(w, GUEST_ERR_NONE, 0);
  CHECK_EQ_INT(guest_token_decode(w).kind, GUEST_TOKEN_NONE);
  guest_token_encode_error(w, GUEST_ERR_COUNT, 0);
  CHECK_EQ_INT(guest_token_decode(w).kind, GUEST_TOKEN_NONE);
}

static void test_text(void) {
  for (int e = 1; e < GUEST_ERR_COUNT; e++) {
    const char *s = guest_err_text((guest_err_t)e);
    size_t n = strlen(s);
    CHECK(n > 0 && n <= 100);
    CHECK(n > 0 && s[n - 1] == '.');
    for (int o = 1; o < e; o++)
      CHECK(strcmp(s, guest_err_text((guest_err_t)o)) != 0);
  }
  CHECK_STR(guest_err_text(GUEST_ERR_NONE), "");
  CHECK(guest_err_text((guest_err_t)99)[0] != '\0');
}

int main(void) {
  test_run();
  test_run_refused();
  test_other_owners();
  test_error();
  test_error_unknown();
  test_text();
  return check_report("test_guest_token");
}
