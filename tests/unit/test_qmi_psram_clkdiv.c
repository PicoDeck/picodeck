// Host unit tests for src/drivers/qmi_psram.h's qmi_psram_clkdiv(): the pure
// M1 SCK-divider computation apply_timing() uses. Every system clock
// app_manifest_clock_valid() accepts (src/os/app_manifest.c) must land the
// PSRAM SCK at or below QMI_PSRAM_MAX_SCK_HZ — 250 MHz is the case that
// broke: with the old 84 MHz cap it lands on div=3 (83.33 MHz SCK), the only
// operating point above 75 MHz, which corrupts the Lua heap because the
// boot-calibrated RXDELAY only passes the self-test up to 75 MHz SCK on this
// board (see specs/2026-09-28-qmi250-experiment-report.md). The fix caps at
// 75 MHz so every clock keeps a divider already proven to work.
#include "check.h"
#include "qmi_psram.h"

// app_manifest_clock_valid() accepts 0 (meaning "use the boot default") and
// these six real clocks (kHz). 0 is not a sys_hz an app ever runs at, so it
// is not exercised here.
static const uint32_t k_app_clocks_khz[] = {125000, 150000, 200000, 250000,
                                            266000, 300000};

// The fixed target the fix must hit: 75 MHz, the fastest SCK proven with the
// boot-calibrated RXDELAY (see the file header). Checked against this literal
// rather than QMI_PSRAM_MAX_SCK_HZ itself, which would be tautological (any
// cap value makes qmi_psram_clkdiv's own ceiling division satisfy it).
#define PROVEN_SAFE_SCK_HZ 75000000u

static void test_every_supported_clock_keeps_sck_at_or_below_75mhz(void) {
  for (size_t i = 0; i < sizeof(k_app_clocks_khz) / sizeof(k_app_clocks_khz[0]);
       i++) {
    uint32_t sys_hz = k_app_clocks_khz[i] * 1000u;
    uint32_t divider = qmi_psram_clkdiv(sys_hz);
    uint32_t sck_hz = sys_hz / divider;
    CHECK(divider >= 1);
    if (sck_hz > PROVEN_SAFE_SCK_HZ)
      printf("FAIL %s:%d: %lu kHz sysclk -> div=%lu -> %lu Hz SCK exceeds "
             "the %lu Hz proven-safe target\n",
             __FILE__, __LINE__, (unsigned long)k_app_clocks_khz[i],
             (unsigned long)divider, (unsigned long)sck_hz,
             (unsigned long)PROVEN_SAFE_SCK_HZ);
    CHECK(sck_hz <= PROVEN_SAFE_SCK_HZ);
  }
}

// The existing operating points below the historical 84 MHz cap must keep
// their dividers exactly: this fix changes ONLY the 250 MHz case.
static void test_existing_operating_points_keep_their_dividers(void) {
  CHECK_EQ_U32(qmi_psram_clkdiv(125000000u), 2);
  CHECK_EQ_U32(qmi_psram_clkdiv(150000000u), 2);
  CHECK_EQ_U32(qmi_psram_clkdiv(200000000u), 3);
  CHECK_EQ_U32(qmi_psram_clkdiv(300000000u), 4);
}

// The whole point of the fix: 250 MHz must land on div=4 (62.5 MHz SCK), not
// div=3 (83.33 MHz SCK, which fails the boot-calibrated RXDELAY on hardware).
static void test_250mhz_gets_a_higher_divider_than_before(void) {
  CHECK_EQ_U32(qmi_psram_clkdiv(250000000u), 4);
  CHECK_EQ_U32(250000000u / qmi_psram_clkdiv(250000000u), 62500000u);
}

static void test_tiny_sys_hz_gives_the_minimum_divider(void) {
  CHECK_EQ_U32(qmi_psram_clkdiv(1u), 1);
  CHECK_EQ_U32(qmi_psram_clkdiv(0u), 1);
}

// ── qmi_psram_timing(): the pre-scale helper (Task 4b) ─────────────────────
//
// launcher_apply_clock's step 3b must pre-scale M1 timing so PSRAM stays
// within spec at BOTH the current and the target clk_sys for the whole
// transition (see qmi_psram.h's qmi_psram_timing() doc comment). These tests
// re-derive the expected fields with the same math apply_timing() used
// before this fix (fs_per_cycle = SEC_TO_FS / hz, then divide), rather than
// hard-coding numbers, so a future change to the formula itself would still
// be caught here.

static uint32_t old_way_max_select(uint32_t hz) {
  uint64_t fs_per_cycle = QMI_PSRAM_SEC_TO_FS / hz;
  return (uint32_t)(QMI_PSRAM_MAX_SELECT_FS64 / fs_per_cycle);
}

static uint32_t old_way_min_deselect(uint32_t hz) {
  uint64_t fs_per_cycle = QMI_PSRAM_SEC_TO_FS / hz;
  return (uint32_t)((QMI_PSRAM_MIN_DESELECT_FS + fs_per_cycle - 1) /
                    fs_per_cycle);
}

// Steady state (lo == hi) must match today's apply_timing() math exactly for
// every clock an app can request.
static void test_steady_state_matches_the_original_math(void) {
  for (size_t i = 0; i < sizeof(k_app_clocks_khz) / sizeof(k_app_clocks_khz[0]);
       i++) {
    uint32_t hz = k_app_clocks_khz[i] * 1000u;
    qmi_psram_timing_t t = qmi_psram_timing(hz, hz);
    CHECK_EQ_U32(t.clkdiv, qmi_psram_clkdiv(hz));
    CHECK_EQ_U32(t.max_select, old_way_max_select(hz));
    CHECK_EQ_U32(t.min_deselect, old_way_min_deselect(hz));
  }
}

// The transition that broke on hardware: 200 -> 300 MHz. The divider must
// come from the faster clock (300 MHz/4 = 75 MHz, still within cap; 200
// MHz/4 = 50 MHz, comfortably under), max_select from the slower clock (its
// steady-state value) and min_deselect from the faster clock (its
// steady-state value).
static void test_200_to_300_transition_takes_the_safe_field_from_each_end(void) {
  qmi_psram_timing_t t = qmi_psram_timing(200000000u, 300000000u);
  CHECK_EQ_U32(t.clkdiv, 4);
  CHECK(300000000u / t.clkdiv <= QMI_PSRAM_MAX_SCK_HZ);
  CHECK(200000000u / t.clkdiv <= QMI_PSRAM_MAX_SCK_HZ);
  CHECK_EQ_U32(t.max_select, old_way_max_select(200000000u));
  CHECK_EQ_U32(t.min_deselect, old_way_min_deselect(300000000u));
}

// Every pair of supported clocks (lo <= hi, including lo == hi): the timing
// qmi_psram_timing() returns must be safe -- SCK within cap, CS-low at most
// 8 us, CS-high at least 50 ns -- at BOTH ends of the transition, not just
// the one each field was derived from.
static void test_every_clock_pair_is_safe_at_both_ends(void) {
  size_t n = sizeof(k_app_clocks_khz) / sizeof(k_app_clocks_khz[0]);
  for (size_t i = 0; i < n; i++) {
    for (size_t j = i; j < n; j++) {
      uint32_t lo = k_app_clocks_khz[i] * 1000u;
      uint32_t hi = k_app_clocks_khz[j] * 1000u;
      qmi_psram_timing_t t = qmi_psram_timing(lo, hi);

      uint32_t ends[2] = {lo, hi};
      for (int e = 0; e < 2; e++) {
        uint32_t f = ends[e];
        uint64_t fs_per_cycle = QMI_PSRAM_SEC_TO_FS / f;
        CHECK(f / t.clkdiv <= QMI_PSRAM_MAX_SCK_HZ);
        // 8 us of CS-low, in fs (MAX_SELECT is in units of 64 sys clocks).
        CHECK((uint64_t)t.max_select * 64 * fs_per_cycle <= 8000000000ull);
        // 50 ns of CS-high, in fs.
        CHECK((uint64_t)t.min_deselect * fs_per_cycle >= 50000000ull);
      }
    }
  }
}

// ── qmi_psram_rxdelay(): the boot RXDELAY kept as long in time ─────────────
// RXDELAY counts half clk_sys cycles. At 300 MHz the boot's rxdelay=1 (from
// 200 MHz) was too short: TIC-80 read bad XIP cache lines every few minutes
// and hardfaulted on instruction fetches; rxdelay=2 ran clean.

static void test_rxdelay_rises_with_the_clock_from_a_200mhz_boot(void) {
  CHECK_EQ_U32(qmi_psram_rxdelay(1, 200000000u, 300000000u), 2);
  CHECK_EQ_U32(qmi_psram_rxdelay(1, 200000000u, 250000000u), 2);
  CHECK_EQ_U32(qmi_psram_rxdelay(1, 200000000u, 200000000u), 1);
  CHECK_EQ_U32(qmi_psram_rxdelay(2, 200000000u, 300000000u), 3);
}

static void test_rxdelay_never_drops_below_the_boot_value(void) {
  CHECK_EQ_U32(qmi_psram_rxdelay(1, 200000000u, 150000000u), 1);
  CHECK_EQ_U32(qmi_psram_rxdelay(1, 200000000u, 125000000u), 1);
  CHECK_EQ_U32(qmi_psram_rxdelay(3, 200000000u, 125000000u), 3);
}

static void test_rxdelay_keeps_at_least_the_boot_delay_in_time(void) {
  // rxdelay * (1/2 cycle) at sys_hz >= boot_rxdelay * (1/2 cycle) at boot.
  for (uint32_t boot = 1; boot <= 4; boot++)
    for (size_t i = 0; i < sizeof(k_app_clocks_khz) / sizeof(k_app_clocks_khz[0]);
         i++) {
      uint32_t hz = k_app_clocks_khz[i] * 1000u;
      uint32_t r = qmi_psram_rxdelay(boot, 200000000u, hz);
      CHECK((uint64_t)r * 200000000u >= (uint64_t)boot * hz);
      CHECK(r <= 7);
    }
}

static void test_rxdelay_caps_at_the_field_width_and_needs_a_boot_clock(void) {
  CHECK_EQ_U32(qmi_psram_rxdelay(4, 100000000u, 400000000u), 7);
  CHECK_EQ_U32(qmi_psram_rxdelay(2, 0u, 300000000u), 2);
}

// The opt-in fast mode: 100 MHz at the clocks it calibrates, and never above
// the chip's 109 MHz rating at any clock an app can ask for.
static void test_fast_divider_gives_100mhz_at_200_and_300(void) {
  CHECK_EQ_U32(qmi_psram_fast_clkdiv(200000000u), 2);
  CHECK_EQ_U32(qmi_psram_fast_clkdiv(300000000u), 3);
  for (size_t i = 0; i < sizeof(k_app_clocks_khz) / sizeof(k_app_clocks_khz[0]); i++) {
    const uint32_t hz = k_app_clocks_khz[i] * 1000u;
    if (hz != QMI_PSRAM_FAST_266_HZ)  // the 133 MHz experiment, below
      CHECK(hz / qmi_psram_fast_clkdiv(hz) <= 109000000u);
  }
  CHECK_EQ_U32(qmi_psram_fast_clkdiv(266000000u), 2);  // 133 MHz
  CHECK_EQ_U32(qmi_psram_fast_clkdiv(250000000u), 3);  // 83 MHz: unchanged
  CHECK_EQ_U32(qmi_psram_fast_clkdiv(1000u), 1);
}

// The delay run: the middle of the longest run of passes, or none.
static void test_pick_rxdelay_takes_the_middle_of_the_longest_run(void) {
  CHECK_EQ_INT(qmi_psram_pick_rxdelay(0x00u, 3), -1);       // nothing passed
  CHECK_EQ_INT(qmi_psram_pick_rxdelay(0x06u, 3), -1);       // 1-2: too short
  CHECK_EQ_INT(qmi_psram_pick_rxdelay(0x0Eu, 3), 2);        // 1-3: 2
  CHECK_EQ_INT(qmi_psram_pick_rxdelay(0x1Eu, 3), 3);        // 1-4: upper middle
  CHECK_EQ_INT(qmi_psram_pick_rxdelay(0xFFu, 3), 4);        // all
  CHECK_EQ_INT(qmi_psram_pick_rxdelay(0xE7u, 3), 6);        // 0-2 and 5-7: the later
  CHECK_EQ_INT(qmi_psram_pick_rxdelay(0x3Bu, 3), 4);        // 0-1, 3-5: 3-5
  CHECK_EQ_INT(qmi_psram_pick_rxdelay(0x15u, 1), 4);        // single passes, later
  CHECK_EQ_INT(qmi_psram_pick_rxdelay(0xFFu, 0), -1);       // no minimum is no answer
  CHECK_EQ_INT(qmi_psram_pick_rxdelay(0x1FFu, 3), 4);       // bits past 7 ignored
  // Whatever it picks passed, with a passing value on either side.
  for (uint32_t m = 0; m < 256; m++) {
    const int r = qmi_psram_pick_rxdelay(m, QMI_PSRAM_FAST_MIN_RUN);
    if (r < 0) continue;
    CHECK(r >= 1 && r <= 6);
    CHECK((m >> (r - 1) & 7u) == 7u);
  }
}

int main(void) {
  test_fast_divider_gives_100mhz_at_200_and_300();
  test_pick_rxdelay_takes_the_middle_of_the_longest_run();
  test_every_supported_clock_keeps_sck_at_or_below_75mhz();
  test_existing_operating_points_keep_their_dividers();
  test_250mhz_gets_a_higher_divider_than_before();
  test_tiny_sys_hz_gives_the_minimum_divider();
  test_steady_state_matches_the_original_math();
  test_200_to_300_transition_takes_the_safe_field_from_each_end();
  test_every_clock_pair_is_safe_at_both_ends();
  test_rxdelay_rises_with_the_clock_from_a_200mhz_boot();
  test_rxdelay_never_drops_below_the_boot_value();
  test_rxdelay_keeps_at_least_the_boot_delay_in_time();
  test_rxdelay_caps_at_the_field_width_and_needs_a_boot_clock();
  return check_report("test_qmi_psram_clkdiv");
}
