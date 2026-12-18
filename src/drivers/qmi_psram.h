// QMI (CS1) PSRAM initialisation for the Pimoroni Pico Plus 2 W's onboard
// APS6404L.  Switches the chip into quad (QPI) mode with 0xEB fast reads and
// 0x38 quad writes — roughly 6x the bandwidth of the reset-default 1-bit
// serial 0x03 reads the system previously ran on.
//
// Derived from SparkFun's sfe_psram.c (MIT, (c) 2024 SparkFun Electronics),
// itself based on the CircuitPython RP2350 PSRAM bring-up.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// APS6404L-3SQR is rated 109 MHz at 3.3 V, but this cap is NOT about the
// chip's own rating — it is the fastest SCK proven to work with the RXDELAY
// (read-sample delay) the boot self-test calibrates once and every later
// clock change only scales to the same delay in time (qmi_psram_rxdelay(),
// qmi_psram_update_timing()). Measured on
// hardware (specs/2026-09-28-qmi250-experiment-report.md): at 66.7-75 MHz
// SCK, RXDELAY 1-4 all pass the self-test; at 83.3 MHz SCK (what the old 84
// MHz cap gave at 250 MHz sysclk, the only supported clock above 75 MHz),
// the boot-calibrated RXDELAY=1 FAILS the self-test and corrupts the Lua
// heap, while RXDELAY 2-4 pass. Re-validating RXDELAY at each clock change
// was rejected: it would mean trying failing settings while live Lua
// stack/heap data already sit in that same PSRAM (picocalc.video's 300 MHz
// boost retimes QMI while running ON the Lua VM's PSRAM stack — see
// src/os/lua_runner.c) — the exact class of hazard that once bricked a
// device. So this cap must not be "optimised" back up above 75 MHz without
// also solving that live-retiming problem.
//
// The opt-in fast mode below (qmi_psram_fast_*) is that solution for the
// clocks it covers: it never scales a delay and never tries one on live data.
// It sweeps every RXDELAY at boot, at each clock and its 100 MHz divider,
// before anything is in PSRAM, and runs only a delay that passed there.
#define QMI_PSRAM_MAX_SCK_HZ 75000000u

// The fast mode's SCK: the APS6404L's 109 MHz rating at 3.3 V, less margin.
#define QMI_PSRAM_FAST_SCK_HZ 100000000u

// An experiment past that rating: 266 MHz at divider 2, SCK 133 MHz (the
// chip's rating at a lower supply, or another grade: the boot sweep decides
// whether this board's part runs it, and runs it only on a margin of passing
// delays either side, as at 100 MHz).
#define QMI_PSRAM_FAST_266_HZ 266000000u
#define QMI_PSRAM_FAST_266_CLKDIV 2u

// Its divider: ceil(sys_hz / QMI_PSRAM_FAST_SCK_HZ), minimum 1 (200 MHz: 2,
// 300 MHz: 3, each 100 MHz), but 2 at 266 MHz (133 MHz, above). Pure and
// host-testable.
static inline uint32_t qmi_psram_fast_clkdiv(uint32_t sys_hz) {
  if (sys_hz == QMI_PSRAM_FAST_266_HZ)
    return QMI_PSRAM_FAST_266_CLKDIV;
  uint32_t divider =
      (sys_hz + QMI_PSRAM_FAST_SCK_HZ - 1) / QMI_PSRAM_FAST_SCK_HZ;
  return divider < 1 ? 1 : divider;
}

// The fewest consecutive RXDELAY values that must pass for the fast mode to
// use a clock: the one chosen then has a passing value on either side.
#define QMI_PSRAM_FAST_MIN_RUN 3u

// The RXDELAY to run from a sweep's results (bit n set: RXDELAY n passed,
// n = 0..7): the middle of the longest run of passing values (the later one
// of a tie; for an even run, the upper middle, as the failures seen so far
// were all of delays too short). -1 when no run is at least min_run long.
// Pure and host-testable.
static inline int qmi_psram_pick_rxdelay(uint32_t pass_mask, uint32_t min_run) {
  int best_start = -1, best_len = 0;
  for (int i = 0; i < 8;) {
    if (!(pass_mask >> i & 1u)) {
      i++;
      continue;
    }
    int j = i;
    while (j < 8 && (pass_mask >> j & 1u))
      j++;
    if (j - i >= best_len) {
      best_len = j - i;
      best_start = i;
    }
    i = j;
  }
  if (best_start < 0 || (uint32_t)best_len < min_run || min_run == 0)
    return -1;
  return best_start + best_len / 2;
}

// M1 SCK divider for a given sys_hz: ceil(sys_hz / QMI_PSRAM_MAX_SCK_HZ),
// minimum 1. Pure and host-testable (tests/unit/test_qmi_psram_clkdiv.c);
// keep it free of pico/hardware headers.
static inline uint32_t qmi_psram_clkdiv(uint32_t sys_hz) {
  uint32_t divider =
      (sys_hz + QMI_PSRAM_MAX_SCK_HZ - 1) / QMI_PSRAM_MAX_SCK_HZ;
  return divider < 1 ? 1 : divider;
}

// M1 timing constants apply_timing()/qmi_psram_timing() derive CLKDIV,
// MAX_SELECT and MIN_DESELECT from. #defines, not `static const`: the RAM
// function that applies them (apply_timing(), qmi_psram.c) must not touch
// flash-resident data while PSRAM may be mid-retime, and a #define bakes the
// value in as an immediate rather than a load.
#define QMI_PSRAM_SEC_TO_FS          1000000000000000ull
// tCEM: max CS-low 8 us; the MAX_SELECT field is in units of 64 sys clocks:
// 8000 ns * 1e6 fs/ns / 64 = 125e6 fs per unit.
#define QMI_PSRAM_MAX_SELECT_FS64    125000000u  // tCEM 8 us / 64
// tCPH: min CS-high 50 ns (datasheet 18 ns; 50 ns keeps SparkFun's margin).
#define QMI_PSRAM_MIN_DESELECT_FS    50000000u   // tCPH 50 ns

// M1 timing fields that are safe at every clk_sys in [lo_hz, hi_hz], for a
// clock change in progress: the divider from the faster clock (SCK within
// QMI_PSRAM_MAX_SCK_HZ), MAX_SELECT from the slower (CS low at most 8 us,
// in units of 64 sys clocks) and MIN_DESELECT from the faster (at least
// 50 ns). lo_hz == hi_hz gives the steady-state timing.
typedef struct {
  uint32_t clkdiv;
  uint32_t max_select;
  uint32_t min_deselect;
} qmi_psram_timing_t;

// Pure and host-testable (tests/unit/test_qmi_psram_clkdiv.c); keep it free
// of pico/hardware headers. Called from apply_timing() (qmi_psram.c), which
// must stay __no_inline_not_in_flash_func — this has exactly one call site
// in that file, so it inlines into it at -Os (verified with objdump; see the
// header comment on apply_timing).
static inline qmi_psram_timing_t qmi_psram_timing(uint32_t lo_hz,
                                                   uint32_t hi_hz) {
  qmi_psram_timing_t t;
  t.clkdiv = qmi_psram_clkdiv(hi_hz);

  // Keep today's integer steps: fs_per_cycle, then divide.
  uint32_t lo_fs_per_cycle = (uint32_t)(QMI_PSRAM_SEC_TO_FS / lo_hz);
  uint32_t hi_fs_per_cycle = (uint32_t)(QMI_PSRAM_SEC_TO_FS / hi_hz);
  t.max_select = QMI_PSRAM_MAX_SELECT_FS64 / lo_fs_per_cycle;
  t.min_deselect =
      (QMI_PSRAM_MIN_DESELECT_FS + hi_fs_per_cycle - 1) / hi_fs_per_cycle;
  return t;
}

// RXDELAY (when the QMI samples read data) counts half clk_sys cycles, so
// the value the boot self-test passed at boot_hz is a shorter delay at a
// faster clk_sys: the boot's rxdelay=1 at 200 MHz (2.5 ns) is 1.67 ns at
// 300 MHz. Too short there: TIC-80 (code and data in QMI PSRAM) read bad
// XIP cache lines every few minutes at 300 MHz/75 MHz SCK, and its
// instruction fetches hardfaulted at valid code (UNDEFINSTR), while
// rxdelay=2 ran clean. So keep at least the boot's delay in time:
// ceil(boot_rxdelay * sys_hz / boot_hz), never below the boot value (200 MHz
// and slower keep it) and at most the field's 7. Pure and host-testable
// (tests/unit/test_qmi_psram_clkdiv.c).
static inline uint32_t qmi_psram_rxdelay(uint32_t boot_rxdelay,
                                         uint32_t boot_hz, uint32_t sys_hz) {
  if (boot_hz == 0)
    return boot_rxdelay;
  uint32_t r =
      (uint32_t)(((uint64_t)boot_rxdelay * sys_hz + boot_hz - 1) / boot_hz);
  if (r < boot_rxdelay)
    r = boot_rxdelay;
  return r > 7 ? 7 : r;
}

// Detect and configure the QMI CS1 PSRAM in quad mode.  Runs a write/readback
// self-test through the uncached alias; on failure it steps RXDELAY up, and
// if no setting passes it returns the chip to serial SPI mode and restores
// the reset-default M1 registers (slow but safe).
// Returns the detected PSRAM size in bytes, 0 if no PSRAM responded.
size_t qmi_psram_init(uint32_t cs_pin);

// Recompute M1 timing (CLKDIV / MAX_SELECT / MIN_DESELECT) for the current
// clk_sys.  Call after every set_sys_clock_khz change.  Safe no-op when the
// quad-mode init failed or never ran.
void qmi_psram_update_timing(void);

// Retime M1 for a clock change from one clk_sys to another, before the
// switch: timing safe at both (qmi_psram_timing), and the faster clock's
// RXDELAY (qmi_psram_rxdelay: a longer delay at the slower one).
// Call before set_sys_clock_khz, with the current and target clk_sys (either
// order); safe no-op when the quad-mode init failed or never ran.
void qmi_psram_prescale_timing(uint32_t a_hz, uint32_t b_hz);

// True when the PSRAM is running in quad mode (init + self-test succeeded).
bool qmi_psram_is_quad(void);

// ── Opt-in 100 MHz ─────────────────────────────────────────────────────────
// Calibrates the fast mode at the current clk_sys: every RXDELAY 0-7 at the
// clock's fast divider, each through a longer self-test (8 KB across 1 KB
// pages, five patterns, read uncached and through the cache), with interrupts
// off. Leaves the M1 timing as qmi_psram_update_timing() set it (the fast
// mode is not on yet). Only at boot, with nothing in PSRAM and the second
// core not started: a failing delay reads garbage. Returns whether this
// clock's sweep gave a usable delay. Up to QMI_PSRAM_FAST_CLOCKS clocks.
#define QMI_PSRAM_FAST_CLOCKS 3
bool qmi_psram_fast_calibrate(void);

// Uses (or stops using) the calibrated settings from the next retime on:
// qmi_psram_update_timing() then runs a calibrated clock at its fast divider
// and delay, and every other clock, and every clock change in progress
// (qmi_psram_prescale_timing), as before. Call update_timing to apply it.
void qmi_psram_fast_enable(bool on);
bool qmi_psram_fast_enabled(void);

// A calibration's result, for the `psram` dev command: false past the last.
typedef struct {
  uint32_t sys_hz, clkdiv, pass_mask;
  int rxdelay;  // -1: unusable
} qmi_psram_fast_cal_t;
bool qmi_psram_fast_result(int i, qmi_psram_fast_cal_t *out);

// Arming, across resets: a flag in POWMAN's SCRATCH7, which a reset keeps
// and power-off clears, so switching the device off and on always comes back
// at 75 MHz. Armed, the next boot calibrates and turns the fast mode on; a
// boot that fails, faults or hangs while armed disarms it (main.c). The
// in-progress mark is SCRATCH6's, set around the boot calibration.
void qmi_psram_fast_arm(bool on);
bool qmi_psram_fast_armed(void);
void qmi_psram_fast_mark_trying(bool on);
bool qmi_psram_fast_was_trying(void);

// The M1 timing in force: SCK divider and RXDELAY.
void qmi_psram_current(uint32_t *clkdiv, uint32_t *rxdelay);
