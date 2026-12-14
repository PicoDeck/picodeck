# RP2350 speed-up research for the software 3D renderer

Research notes behind docs/3D-Performance.md, gathered 2026-12-13 for the textured renderer at
300 MHz (Meander: 10.3 fps, raster 76 ms). Tags: [DS] RP2350 datasheet, [SDK] pico-sdk source,
[MEAS] a third-party measurement, [DERIVED] worked out here, [UNVERIFIED] not confirmed.

Context: Cortex-M33 core 0 at 300 MHz, gcc -O2, softfp + fpv5-sp-d16. 320x320 RGB565 framebuffer in SRAM. Textures, sprites and meshes live in 8 MB QSPI PSRAM, read through the 16 KB XIP cache. Frame is about 97 ms: 76 ms raster, 21 ms geometry.

Primary source: the RP2350 datasheet (local copy pulled 2026-12-13 from https://datasheets.raspberrypi.com/rp2350/rp2350-datasheet.pdf). Section numbers below refer to it.

Tags used throughout:
- [DS] means the datasheet says it.
- [SDK] means it comes from pico-sdk or pico-examples source.
- [MEAS] means a third party measured it.
- [DERIVED] means I calculated it from the above.
- [UNVERIFIED] means I could not confirm it.

---

## 0. First, a sanity check on where the 76 ms goes [DERIVED]

- **Pixel count.** 320x320 is 102,400 px. At overdraw 1.5x to 6x, that is about 150k to 600k px per frame. Call it ~300k at 3x.
- **Cycles available.** 76 ms at 300 MHz is 22.8 M cycles. That is roughly **75 cycles per drawn pixel** at 3x, or about 150 at 1.5x.
- **What an SRAM-resident loop should cost.** The M33 timing rules in §3.7.4.9 put a textured, modulated span loop at about **9 to 15 cycles/px** (see §2 and §3 for the arithmetic). A 50% blend or a flat span should cost 1 to 4 cycles/px.
- **Conclusion.** The raster is not ALU-bound. Something costs 5 to 10 times more than the arithmetic. The prime suspect is **XIP/PSRAM cache misses** on texture and sprite fetches. Per-span or per-triangle setup is the second suspect.
- **One miss costs about 100 cycles** at 300 MHz with PSRAM SCK = 100 MHz (see §5).
- **Measure before optimising** (it is cheap):
  - `xip_ctrl_hw->ctr_acc` / `ctr_hit` give XIP accesses and hits (§4.4.4, CTR_HIT 0x0c, CTR_ACC 0x10; write any value to clear).
  - Time each span type with DWT->CYCCNT.
  - BUSCTRL PERFSEL/PERFCTR (§2.1.7, §12.15.4) can count events such as `xip_main0/1_stall_upstream` and `sramN_access_contested`.

---

## Ranked list of opportunities

Gains are rough. They assume the §0 diagnosis holds, and items interact with each other.

| # | Change | Expected effect | Confidence |
|---|---|---|---|
| 1 | Stop sampling textures and sprites from PSRAM in the inner loops. Keep an SRAM texture cache, fill it by DMA, and use 8-bit palettised textures with pre-shaded palettes. Keep all per-frame code in SRAM so the XIP cache serves PSRAM only. | Potentially the largest: raster could fall several times if misses dominate | High that misses matter; size of win unmeasured |
| 2 | Use core 1. Either split the screen between the cores, or pipeline geometry for frame N+1 on core 1 while core 0 rasterises frame N. | Raster up to ~1.8x if data is in SRAM, but only ~1.1-1.3x while PSRAM-bound (one QMI). The pipeline hides the 21 ms of geometry. | High |
| 3 | Inner-loop rewrite. Use INTERP0 for wrapped UV and address (or SADD16-packed UV), a perspective divide every 16 px with VDIV overlapped, the 2-px/word 0xF7DE blend, and the 0x07E0F81F single-MUL modulate or palette LUTs. | ~1.3-2x on span loops once they are no longer memory-bound | Medium-high (derived from DS timings) |
| 4 | Cut overdraw. Draw opaque geometry front-to-back with span coverage (s-buffer), then translucent and sprites. | Overdraw 1.5-6x down to about 1x for opaque | Medium (algorithmic, bigger change) |
| 5 | Modest overclock: 300 to about 360 MHz at 1.25-1.30 V. | Up to +20% on CPU-bound work. Little gain if PSRAM-bound unless the QMI divider is retuned. | Medium; out of spec |
| 6 | Geometry FPU hygiene. Try `-ffp-contract=off` (VFMA occupies the FPU for 3 cycles), no doubles, LTO or inlining against softfp call overhead. | Geometry 21 ms down by perhaps 10-30% | Medium |
| 7 | SRAM placement and bus priority. Framebuffer in SRAM4-7, code and texture cache in SRAM0-3, stacks and per-core LUTs in scratch X/Y, BUS_PRIORITY. | A few % | Medium |
| 8 | DMA fills for sky and clear, XIP streaming for prefetch. HSTX (only on GPIO12-19) and PIO only if pins allow. | Small (~0.2 ms per clear) | High (that it is small) |

---

## 1. SIO interpolators (INTERP0/INTERP1, two per core) — §3.1.10

### What they are [DS]
- Each core has its own INTERP0 and INTERP1 in the SIO. That gives 4 in total, so a dual-core rasteriser gets 2 per core.
- Each interpolator has two accumulators (ACCUM0/1), three bases (BASE0/1/2) and two lanes.
- Per lane: right-**rotate** by SHIFT (0-31), then mask bits MASK_LSB..MASK_MSB, then optional sign-extend.
- Results:
  - PEEK0 = BASE0 + lane0.
  - PEEK1 = BASE1 + lane1.
  - PEEK2 (FULL) = BASE2 + lane0 + lane1.
- Reading POPx returns the same value and writes the lane results back into the accumulators. With ADD_RAW, the write-back is ACCUM += BASE, unshifted, which is the texture-stepping mode.
- "The processor can write or read any interpolator register in one cycle, and the results are ready on the next cycle."
- On RP2350 the SIO sits on a dedicated AHB port per core (§2.1). An M33 LDR from it follows normal load timing: 1 cycle plus 1 cycle result delay (§3.7.4.9.5).

### Modes [DS]
- **Blend mode** (INTERP0 only, CTRL_LANE0_BLEND):
  - PEEK1 = BASE0 + alpha*(BASE1-BASE0), where alpha is the 8 LSBs of the lane-1 value (0..255/256).
  - PEEK0 returns alpha.
  - PEEK2 = BASE2 + lane0 only.
  - It is a **scalar** lerp. It does not act per field on RGB565, so it is not useful for 565 blends; use the mask trick in §2.
- **Clamp mode** (INTERP1 only, CTRL_LANE0_CLAMP): PEEK0 = clamp(lane0, BASE0, BASE1). Useful for clamping a fog or light index.
- **FORCE_MSB** ORs bits 29:28 into the lane result. It is handy for forming SRAM or XIP pointers.

### RP2350 changes from RP2040 [DS]
- **SHIFT is now a right-rotate**, so left shifts can be synthesised (register description; erratum RP2350-E1). This allows scaled indexed addressing directly, for example ×2 for RGB565 texels when the accumulators hold small integers.
- **Erratum RP2350-E1** (A2/A3/A4, "Fixed by: Documentation"): the OVERF/OVERF0/OVERF1 flags are spuriously set by rotated-in LSBs.
  - PicoDVI's RP2040 affine-sprite loops test OVERF per pixel to clip out-of-range texels (`sprite_ablit*_loop` in `software/libsprite/sprite_armv6m.S`). That technique **does not work on RP2350**.
  - Workaround: precompute span bounds, or test the accumulator MSBs.

### Recipe: affine UV stepping with wrap for a 64x64 RGB565 tile [DS §3.1.10.5 example, adapted]
This is the datasheet's `texture_mapping_setup()` with a 1-bit pixel shift, which is what PicoDVI's `_setup_interp_pix_coordgen()` does. UV are 16.16 fixed point.

```c
// lane0 -> (u_int & 63) << 1      lane1 -> (v_int & 63) << 7   (row stride 128 B)
interp_config c = interp_default_config();
interp_config_set_add_raw(&c, true);          // POP: accum += base (raw step)
interp_config_set_shift(&c, 16 - 1);          // u>>15 -> u_int*2
interp_config_set_mask(&c, 1, 6);
interp_set_config(interp0, 0, &c);
interp_config_set_shift(&c, 16 - 7);          // v>>9  -> v_int*128
interp_config_set_mask(&c, 7, 12);
interp_set_config(interp0, 1, &c);
interp0->base[2] = (uintptr_t)tex_mip;        // per triangle / mip

// per affine sub-span (e.g. every 16 px of a perspective span): 4 stores
interp0->accum[0] = u; interp0->base[0] = du;
interp0->accum[1] = v; interp0->base[1] = dv;
// per pixel:
uint16_t t = *(uint16_t *)interp0->pop[2];    // address of texel, wraps mod 64 both ways
```

- **Mip level change:** rewrite the masks (e.g. 32x32 uses mask 1..5 and 6..10 with shift 16-6) and BASE2. That is 3 register writes.
- **Per-pixel cost** [DERIVED from §3.7.4.9]: `LDR POP2` (1 cycle plus 1 delay) and `LDRH [addr]` (1 plus 1). That replaces about 5-6 ALU ops (2 adds, 2 extracts, 1 combine, plus the base add) and frees 3-4 registers.
- **INTERP1 idea** [DESIGN SUGGESTION, unverified]: in the same loop, INTERP1 can step Gouraud intensity. Use lane0 = (I >> k) masked to the light-level bits, and BASE2 = the shaded-palette table. POP2 then gives the address of the shade row for this pixel. Combined with 8-bit texels, a lit texel costs `ldrb idx,[POP2_0]` plus `ldrh col,[POP2_1, idx, lsl #1]`, with no multiply.

### Pure Thumb-2/DSP equivalent [DERIVED]
- Pack u and v as two 6.10 fixed-point halfwords: v in [31:16], u in [15:0].
- One `SADD16 uv, uv, duv` steps both, and wraps mod 64 for free because there is no carry between lanes.
- Address: `UBFX i, uv, #10, #6` ; `LSRS t, uv, #26` ; `ORR i, i, t, LSL #6` (LSL#6 is a "complex" shift, so it carries 1 cycle of result delay). Then `LDRH texel,[tex,i,LSL #1]`.
- That is about 4 cycles for step plus address, against about 1-2 for the interpolator.
- The precision limit is fine for 16-px affine sub-spans: error per sub-span is at most 16/1024 texel.
- UBFX, BFI and plain shifts have **no** result-use penalty (§3.7.4.9.2).

### Prior art
- **Kaleidoscopico** (Linus Åkesson, RP2350, RISC-V cores at 130 MHz): rotozoomer and landscape use INTERP0 POP_FULL.
  - The inner loop is 9 instructions per 2 pixels into a 4-bpp framebuffer.
  - The author notes the 1-cycle load-use delay.
  - Each core's hot code runs from its own 4 KB scratch bank.
  - https://www.linusakesson.net/scene/kaleidoscopico/index.php
- **PicoDVI libsprite** (RP2040): affine sprites at 8 and 16 bpp, using the interpolator, unrolled ×8, with an OVERF clip test.
- **rp2040-doom** uses interpolators "in tight loops for shift/mask and table lookups" (speed_and_ram.html).

---

## 2. Cortex-M33 DSP/SIMD applied to RGB565

M33 timing facts [DS §3.7.4.9]:
- Most ALU ops take 1 cycle.
- These carry **1 cycle of result delay**: LDR destination, multiply results (MUL/MLA/SMLAD, etc.), SEL, and any operand shift other than LSL #0-3.
- Single-cycle 32x32 MUL, and single-cycle dual 16-bit MAC (Arm M33 datasheet).
- MLA chains that accumulate into the same register run at 1 per cycle.
- Integer divide takes 4 + n/4 cycles, where n is the bit-length difference; 2 cycles if the quotient is 0.
- "Dual issue" is only folding: a NOP or IT after a 16-bit instruction, and B/Bcc/BX LR after a 16-bit, non-folded previous instruction (§3.7.4.9.7, §3.7.4.9.9). So **16-bit encodings in loop tails save a cycle per branch.**

### 50% blend, 2 px per 32-bit word (water) [DERIVED; mask trick per virtualdub.org/blog2/entry_116.html, compuphase.com/graphic/scale3.htm]
```
and  t, a, b
eor  u, a, b
and  u, u, #0xF7DEF7DE     @ constant in a register (not a valid Thumb-2 modified-immediate)
add  r, t, u, lsr #1       @ floor((a+b)/2) per 565 field, 2 pixels
```
- That is 4 ALU ops per 2 px, plus `LDR` (src), `LDR` (dst) and `STR`: about 3.5 cycles per 2 px.
- Align spans to 4 bytes. Handle a leading or trailing odd pixel with the 16-bit form.
- UHADD16/SHADD16 average whole halfwords. They do not work on 5-6-5 fields, so the mask trick beats them.

### Multiply-modulation of a texel by Gouraud colour
- **Greyscale intensity, 1 MUL per pixel** [DERIVED, standard trick]:
  ```
  x = (t | (t << 16)) & 0x07E0F81F   // G in [26:21], R in [15:11], B in [4:0]
  x = ((x * i5) >> 5) & 0x07E0F81F   // i5 = 0..32
  out = (x | (x >> 16)) & 0xFFFF
  ```
  - That is about 6-7 instructions.
  - 2 px per word is not possible with a single MUL.
- **Per-channel RGB (coloured lights):** there is no lane-wise 16x16 multiply that returns two products in M33 DSP. SMUAD and SMLAD *sum* the lanes.
  - Use SMULBB and SMULTT on (R<<16|B) × (r<<16|b), plus a MUL for G.
  - That is about 3 multiplies plus unpacking and repacking, roughly 10-12 cycles.
- **Cheaper overall: pre-shaded palettes, as Doom's COLORMAP does** (and as the sprites already do with fog LUTs).
  - Use 8-bit texel indices plus 16-32 light levels × 256 × RGB565.
  - That is 8-16 KB per palette, in SRAM.
  - Per pixel: one index load plus one LUT load, with no multiply.
  - It halves texture memory (64x64 is 4 KB per level instead of 8 KB) and halves PSRAM traffic.
  - Colour tint per triangle can be folded into the palette choice.
- **Other DSP ops:**
  - USAT/SSAT clamp in 1 cycle.
  - UQADD8 plus SEL suit 8888 additive lighting, but not 565.
  - SMLAD suits bilinear filtering, which you don't use with nearest sampling.

---

## 3. FPU (FPv5-SP) and coprocessors

### FPU timings [DS §3.7.4.9.10]
These are measured by Raspberry Pi on RP2350. The Arm M33 TRM does not publish them.
- **Issue cost.** "Issuing a floating-point instruction occupies the integer core for one cycle. After that, the integer core can proceed with other non-FPU operations without interruption."
- **VADD/VSUB/VMUL.F32:** 1 cycle, plus 1 cycle result delay. Interleaved independent ops reach 1 per cycle.
- **VMLA/VFMA.F32:** occupy the FPU for **3 cycles** plus 1 delay.
  - "When the work can be interleaved, separate VMUL.F32 and VADD.F32 instructions are faster than a single VMLA.F32 instruction."
  - GCC emits VFMA by default (`-ffp-contract=fast` in GNU C mode).
  - So **try `-ffp-contract=off` on the geometry and transform translation units**, and benchmark.
- **VDIV.F32 / VSQRT.F32:** occupy the FPU for **14 cycles** plus 1 delay. Because the integer core keeps running, a perspective divide issued *before* an integer pixel loop is hidden. This is the Quake trick: start the 1/w for the next sub-span, then draw the current 16 px.
- **VMOV moves:**
  - VMOV S<-R: 1 cycle.
  - VMOV R<-S: 1 cycle plus 1 delay.
  - softfp ABI moves every float argument and return through core registers, costing 1-2 cycles per value per call. Inlining or LTO removes this.
- **Cross-check** [MEAS]: Cornell ECE4760 measured float divide in a loop on RP2350 at 150 MHz as about 110 ns per iteration including loop overhead (≈16 cycles). That is consistent with 14.

### Perspective divide granularity [DERIVED]
- Per pixel: 320 px × 15 cycles = about 4,800 cycles per full-width span.
- Per 16 px: 20 divides, essentially free if overlapped with the 16-px integer loop.
- Per 8 px also stays hidden if the 8-px loop is at least 14 cycles, which it will be.
- So: **one 1/w per 8-16 px, overlapped.** Use the interpolator or SADD16 for the affine sub-span.

### DCP, the double coprocessor [DS §3.6.2]
- It accelerates **double** add, sub, mul, div and sqrt, plus some single-precision operations and conversions.
- Each coprocessor instruction takes 1 cycle, but a double op is a canned sequence of several instructions.
- It is irrelevant to a float renderer, except as a reminder:
  - Accidental `double` is "fast-ish" rather than catastrophic, but still much slower than the FPU.
  - Compile with `-Wdouble-promotion` and `-fsingle-precision-constant`, or use `f` literals.

### GPIO coprocessor [DS §3.6.1]
- `mcr p0` writes GPIO OUT/OE in 1 cycle.
- Only useful for bit-banging an LCD DC/CS line. It is not useful for rendering.

---

## 4. Dual core, SRAM banking, bus fabric

### Fabric [DS §2.1, §2.1.1, §4.2]
- AHB5 crossbar with 6 managers: core0 I/D, core1 I/D, DMA R/W.
- Any 6 different downstream ports can be served per cycle.
- SRAM:
  - 10 banks.
  - SRAM0-3 (0x20000000-0x2003FFFF) and SRAM4-7 (0x20040000-0x2007FFFF) are each **word-striped** across 4 banks (address bits 3:2).
  - SRAM8 (0x20080000) and SRAM9 (0x20081000) are 4 KB, unstriped ("scratch X/Y").
- RP2350 has no non-striped mirror. "You can still achieve some explicit bandwidth partitioning by allocating data across two 256 kB blocks."
- Each bank has its own arbiter. Collisions arise only when two managers hit the same bank on the same cycle; ties are round-robin.
- BUS_PRIORITY (BUSCTRL+0x000) has PROC0, PROC1, DMA_R and DMA_W bits. High-priority managers never wait on low-priority ones at zero-wait slaves.
- Raspberry Pi modification UNCROSS_I_D (§3.7.2.1.1): all M33 fetches go through the Code port and all loads/stores through the System port. That removes internal I/D conflicts.

### SDK defaults [SDK]
- **Core 0 stack** is placed at the top of SCRATCH_Y (0x20081000, 4 KB).
- **Core 1 stack** (`multicore_launch_core1`, PICO_CORE1_STACK_SIZE) is placed in SCRATCH_X.
- Sources: `pico_standard_link/script_include/sections_stack.incl`, `rp2350/.../default_locations.ld`, `pico_multicore/multicore.c`.
- `__scratch_x("name")` and `__scratch_y("name")` place functions or data there.
- `__not_in_flash_func()` puts code in `.time_critical` (copied to SRAM).
- `pico_set_binary_type(target copy_to_ram)` runs the whole image from SRAM.

### Recommended layout [DERIVED]
- **Framebuffer (200 KB) in SRAM4-7.** Code, the texture/sprite SRAM cache, bucket lists and vertex buffers go in SRAM0-3. This keeps instruction fetch and texel loads on different banks from framebuffer stores and from the DMA flush reads.
- **Per-core hot tiny data** (fog/palette LUT copies, sub-span state) in that core's scratch bank next to its stack. That gives guaranteed no contention.
- **Measure contention** with PERFSEL events such as `sram4_access_contested` and `xip_main0_stall_upstream`.
- **BUS_PRIORITY:** set PROC0 (and PROC1) high only if DMA is shown to stall the cores.

### How to use core 1
- **(a) Pipeline.** Core 1 does transform, cull and bin for frame N+1 into a second set of buckets while core 0 rasterises frame N.
  - Cost: double-buffered bucket and vertex memory.
  - Frame time becomes max(raster, geometry): about 76 ms with no other change.
- **(b) Screen split.** Both cores walk the same back-to-front bucket list. Each clips spans to its half (top/bottom rows, or interleaved 16-row bands for load balance).
  - Order inside each half is preserved, so painter's correctness holds.
  - Raster ≈ 76/2 plus imbalance, *if SRAM-bound*.
- **(a)+(b) combined:** geometry on core 1 first, then both cores raster.
- **The QMI limit:** both cores share **one** QMI and one 16 KB XIP cache (§4.4). If raster is PSRAM-miss-bound, (b) gains little until item 1 is done.
  - A forum user measured: "Cached read performance is highly dependent on the contention over the XIP bus" (forums.raspberrypi.com t=386630).

---

## 5. XIP cache and PSRAM

### Cache facts [DS §4.4, §4.4.1]
- 16 KB, 2-way set-associative, 1-cycle hit.
- **8-byte lines.** Two 8 KB banks hold even and odd lines.
- **Random eviction.**
- It covers both chip selects, so flash code/rodata and PSRAM data compete for it.
- Address aliases:
  - 0x10/0x11xxxxxx: cached (CS0 / CS1).
  - 0x14/0x15xxxxxx: uncached.
  - 0x18…: maintenance.
  - 0x1C…: uncached and untranslated.
- **Pinning (cache-as-SRAM):** pin by set/way via the maintenance op 0x7. When pinned, cache misses that pick a pinned line are demoted to uncached accesses.
- Cache misses are always 64-bit QSPI transfers.
- Optional transfer chaining for sequential accesses (COOLDOWN).

### QMI timing (Mx_TIMING, §12.14.3, Table 1406)
- CLKDIV 1-256: SCK = clk_sys / CLKDIV, and can be changed on the fly.
- RXDELAY in half-sys-cycles.
- COOLDOWN in ×64 cycles.
- PAGEBREAK: 256, 1024 or 4096.
- MAX_SELECT ×64 cycles (for PSRAM refresh, tCEM).
- MIN_DESELECT in cycles.
- SELECT_SETUP and SELECT_HOLD.
- Pad delays (Table 1401, IOVDD 3.3 V): QSPI in→clk 1.5 ns, clk→out 2.5 ns. These are why RXDELAY must grow with frequency.

### APS6404L-style PSRAM
- Datasheet rating: 133 MHz at 3.0 V ±10%, but **109 MHz at 3.3 V ±10%**. A later v3.6 datasheet lists 144 MHz. Check your exact part and its VDD.
- tCEM is 8 µs.
- SparkFun's driver (`sparkfun-pico/sfe_psram.c`) uses:
  - MAX_SCK 109 MHz
  - CLKDIV = ceil(sys/109 MHz)
  - MAX_SELECT = 8 µs / 64 cycles
  - MIN_DESELECT = 50 ns
  - PAGEBREAK 1024
  - SELECT_HOLD 3
  - COOLDOWN 1
  - RXDELAY 1
  - QPI 0xEB read with 24 dummy bits (6 clocks), 0x38 write
- **At 300 MHz this gives CLKDIV 3, so SCK = 100 MHz.**
- **Divider interplay** [DERIVED]:
  - 266 MHz / 2 = 133 MHz.
  - 300 / 3 = 100 MHz.
  - 360 / 3 = 120 MHz.
  - 400 / 3 = 133 MHz.
  - So a faster core clock can mean slower PSRAM.

### Miss cost [DERIVED]
- At 300 MHz with SCK 100 MHz, a random line fill is: 2 (prefix) + 6 (address) + 6 (dummy) + 16 (8 B data) = 30 SCK = 90 sys cycles.
- Add CS setup, hold, deselect and bus overhead, for **about 100-110 cycles per 8-byte miss**.
- Random fills come to about 23 MB/s. The sequential ceiling is 4 bits × 100 MHz = 50 MB/s.
- **For texturing:**
  - One 8-byte line is 4 RGB565 texels.
  - Spans running along v touch a new line on every pixel.
  - A 64x64 RGB565 texture (8 KB, 10.7 KB with mips) is half to two-thirds of the whole cache.

### Measured numbers [MEAS] (third-party, conditions vary)
- **Forum t=386630, PSRAM at 150 MHz (div 1, sys 150), RXDELAY 2:**
  - Sequential 8 MB reads:
    - u32: cached 42.4 MB/s, uncached 40.2 MB/s.
    - u128: 46.2 MB/s cached.
  - Writes:
    - cached u32: 12.7 MB/s.
    - uncached u32: 28.4 MB/s.
  - Random 1 KB-chunk reads: u32 38.7 cached / 43.2 uncached.
- **Another user in the same thread (sys 150, SCK 150):** sequential read 29 cached / 27 uncached. Random 32-bit read 22.6 cached / 16.7 uncached. Sequential write 16.7 cached / 46 uncached.
- **Takeaway:** **never write PSRAM through the cached alias.**
- **fhoedemakers/codeinpsram** (sys 150, PSRAM 75 MHz):
  - Straight-line code larger than the cache ran 9.4x slower from PSRAM than from SRAM, at 32 MB/s (85% of the 37.5 MB/s theoretical).
  - Flash ran 13.3x slower.
  - Code that fits in the cache runs at SRAM speed.
- **TinyGo PR #6460 (Pico Plus 2):** 8 MB sequential read 383 ms cached (about 21.9 MB/s) / 402 ms uncached (about 20.9 MB/s).

### Recommendations [DERIVED]
- **Keep the XIP cache for PSRAM only.** Run all per-frame code from SRAM (copy_to_ram or `.time_critical`), including geometry, maths and libc helpers you call. Flash instruction fetches otherwise evict texture lines.
- **Software texture cache in SRAM**, for example 64-128 KB:
  - Slot sizes: 8-bit 64x64 plus mips is about 5.4 KB per slot; RGB565 about 10.7 KB.
  - Fill it with DMA from the **uncached** alias (0x15000000 + offset for CS1). That avoids polluting the XIP cache.
  - Or use **XIP streaming** (§4.4.3): STREAM_ADDR/STREAM_CTR plus DREQ_XIP_STREAM into a DMA channel. Streaming has lower QMI priority than cache misses and a 9-cycle cooldown after a miss.
  - [UNVERIFIED] that streaming works on the CS1/PSRAM window; the example uses flash.
- **Prefetch during the previous frame's raster.** Rank by bucket and use LRU.
- **Pinning** a few lines or one way (8 KB) is only worth it for small, very hot PSRAM data. SRAM is usually the better home.
- **Re-tune QMI after any clock change.**

---

## 6. Overclocking

### Spec and API
- Spec [DS]: clk_sys up to 150 MHz; DVDD nominal 1.1 V.
- §6.3.2: "RP2350 might not operate reliably with its digital core supply (DVDD) at a voltage other than 1.1 V."
- The VREG is limited to 1.30 V unless VREG_CTRL.DISABLE_VOLTAGE_LIMIT is set. Settable range is 0.55-3.30 V (VSEL table up to 1.30 V, then 1.35, 1.40, 1.50 … 3.30). The regulator supplies up to 200 mA.
- pico-sdk [SDK `hardware_vreg/vreg.h`]:
  - `vreg_set_voltage(VREG_VOLTAGE_x_xx)`.
  - `VREG_VOLTAGE_MAX = VREG_VOLTAGE_1_30` ("assumes VREG_CTRL_DISABLE_VOLTAGE_LIMIT is not set").
  - `vreg_disable_voltage_limit()` is needed for ≥1.35 V; without it, requests clamp to MAX.
  - `clocks.h` has `SYS_CLK_VREG_VOLTAGE_AUTO_ADJUST`/`_MIN`, but they only auto-apply for RP2040 at 200 MHz.

### Reports [MEAS]
- **Pimoroni (Mike Bell)** "Overclocking the Pico 2", no heatsink, max clock:
  - 1.1 V: 312 MHz
  - 1.3 V: 420 MHz
  - 1.5 V: 512 MHz
  - 1.7 V: 570 MHz (53.7 °C)
  - Seven boards at 1.1 V maxed at 316-336 MHz.
  - Code ran from RAM, so no flash-divider limits applied.
  - Extreme results: 840-873 MHz at about 3.05 V with dry ice. One chip was damaged.
- **Mike Bell's MicroPython gist** (more conservative "set" points):
  - 1.10 V: 276 MHz
  - 1.15 V: 312 MHz
  - 1.20 V: 332 MHz
  - 1.25 V: 360 MHz
  - 1.30 V: 384 MHz
  - 1.35 V: 408 MHz, with QMI M0_TIMING = 0x60007304 (CLKDIV 4, RXDELAY 3, MIN_DESELECT 7, COOLDOWN 1, PAGEBREAK 1024)
  - 1.40 V: 424 MHz
  - 1.60 V: 500 MHz
  - ≥1.8 V: CLKDIV 5, RXDELAY 4-5
- **PicoADK v2 (RP2350 + PSRAM):**
  - ≤225 MHz at 1.15 V
  - ≤275 MHz at 1.20 V
  - ≤300 MHz at 1.25 V, "max recommended with PSRAM", "values err conservatively"
- **rp2040-doom** ran RP2040 at 270 MHz. The RP2350 port reportedly reaches about 50 fps versus 30-35 on RP2040 [secondary source: Tom's Hardware].

### Cautious recommendation
- If you run 300 MHz at the default 1.10 V, you are at the edge of the measured 1.1 V spread (276-336 MHz). **Set at least 1.20 V for 300 MHz.**
- Try **360 MHz at 1.25-1.30 V**. That stays inside VREG_VOLTAGE_MAX, with no unlock bit. Then:
  - Retune QMI: flash CLKDIV so SCK ≤ ~120-130 MHz and RXDELAY 2-3; PSRAM per its rating (360/3 = 120 MHz).
  - Recompute the LCD SPI and PIO dividers.
  - Soak-test each unit: render a fixed scene and CRC the framebuffer for hours, hot and cold.
  - Keep a fallback to 300 MHz.
- Avoid going above 1.30 V (unlock) on a battery handheld. Heat and current rise, and Raspberry Pi gives no lifetime data.
- Expected gain is ≤20% on CPU-bound code. PSRAM-bound code gains only if the divider allows a higher SCK.

---

## 7. Other hardware and toolchain

- **DMA** [DS §12.6]:
  - 16 channels, 1 read plus 1 write of up to 32 bits per cycle.
  - A 200 KB clear with a fixed read address (non-incrementing) takes about 51k cycles, roughly 0.17 ms at 300 MHz, and runs concurrently with the CPU. The CPU with STM takes about 57k cycles.
  - The main value is concurrency, or better, not clearing at all (see §8).
  - Ring wrap (RING_SIZE) can repeat a sky row or gradient.
  - The sniffer (CRC/sum) is useful only for the framebuffer-CRC soak test above.
- **HSTX** [DS §12.11]:
  - Output-only, on **GPIO 12-19 only**, DDR, up to 150 MHz HSTX clock in spec.
  - pico-examples `hstx/spi_lcd` drives an ST7789 SPI LCD from HSTX with CS/DC embedded in the stream.
  - It helps only if the LCD's SCK/MOSI/DC/CS are on GPIO12-19. On a PicoCalc-style board with the LCD on SPI1 (GP10/11…), it is not applicable [UNVERIFIED for your board].
  - The flush is already background DMA, so the gain is limited to shorter flush latency.
- **PIO:** no rendering benefit. Can replace SPI if clk_peri limits SCK. Note: clk_peri is rated to 150 MHz and the PL022 SPI SCK is at most clk_peri/2.
- **Code placement:**
  - Run everything per-frame from SRAM (copy_to_ram is simplest if SRAM allows).
  - Literal-pool loads 8 bytes (mod 16) ahead of the PC can conflict with prefetch in striped SRAM (1 cycle, §3.7.4.9.12). `-mslow-flash-data` / `-mpure-code` are only relevant to flash-resident code.
- **Compiler:**
  - -O2 vs -O3: no M33 auto-vectorisation to gain.
  - Use `__attribute__((optimize("O3","unroll-loops")))` or `#pragma GCC unroll 8` on span loops, and inspect the disassembly.
  - Keep loop tails 16-bit (low registers, `subs`/`bne`) so branches fold (F=1, §3.7.4.9.7).
  - Branch-to-unaligned 32-bit targets costs +1 (U term): align hot loop heads (`.balign 4`).
  - Try `-ffp-contract=off` for geometry (see §3).
  - Use `-flto` or `static inline` to avoid softfp call overhead.
  - Int divide is cheap (2-12 cycles).

---

## 8. Known RP2040/RP2350 software renderers

- **rp2040-doom** (Graham Sanderson, kilograham.github.io/rp2040-doom):
  - Records, z-sorts and clips all columns (walls, floors, ceilings, sprites) into 320 per-x linked lists, so "each pixel exactly once". There is no overdraw and no clear.
  - Groups columns by texture so each column is decoded once per frame.
  - Split across both cores: core 1 builds span lists from visplane-tagged pixels, then both cores drain a patch queue.
  - Hot code, palette and small LUTs are in RAM; level and graphics data stay compressed in flash.
  - Uses interpolators and scratch banks.
  - 320x200, 30-35+ fps at 270 MHz on RP2040. RP2350 is about 50 fps per Tom's Hardware.
- **Pico3D** (Bernhard Strobl, RP2040 PicoSystem, github.com/bernhardstrobl/Pico3D): core 1 is a dedicated rasteriser and core 0 runs game logic and transform, with distance and frustum culling. No published fps or triangle-rate numbers were found [UNVERIFIED; the thesis PDF may have them].
- **PicoDVI libsprite / tiles** (Luke Wren): interpolator-driven affine sprites, unrolled ×8. RP2040 only; the OVERF trick is broken on RP2350.
- **Kaleidoscopico** (Linus Åkesson, RP2350): interpolator rotozoomer, per-core hot code in the scratch banks, DMA ring buffers.
- **Duke Nukem 3D port** (rh1tech/murmduke3d, needs RP2350 + 8 MB PSRAM): the repository URL returned 404 when fetched, so there are no details.
- **No Quake port on RP2350 found.**
- **Techniques worth borrowing:**
  - Quake-style subdivided perspective: 1/z every 8-16 px, with the FDIV overlapped.
  - Doom-style exactly-once coverage: front-to-back with per-scanline span/coverage lists for opaque geometry, then translucent water and sprites back-to-front tested against coverage.
  - Doom COLORMAP-style pre-shaded palettes instead of per-pixel multiply.

---

## Sources
- RP2350 datasheet: https://datasheets.raspberrypi.com/rp2350/rp2350-datasheet.pdf
  - §2.1, §2.1.1, §2.1.7 bus fabric, priority, perf counters
  - §3.1.10 interpolators
  - §3.6 coprocessors
  - §3.7.2 M33 configuration
  - §3.7.4.9 M33 execution timing
  - §4.2 SRAM
  - §4.4 XIP and cache
  - §6.3 VREG
  - §12.6 DMA
  - §12.11 HSTX
  - §12.14 QMI, Table 1406
  - §12.15.4 BUSCTRL
  - Appendix D.9.1 erratum RP2350-E1
- Arm Cortex-M33 Processor Datasheet: 3-stage pipeline, "limited dual-issue of common 16-bit instruction pairs", single-cycle dual 16-bit MAC, 4.02 CoreMark/MHz. https://documentation-service.arm.com/static/627bc262ad18e323faf45445
- pico-sdk:
  - src/rp2_common/hardware_vreg/include/hardware/vreg.h
  - hardware_interp/include/hardware/interp.h
  - hardware_clocks/include/hardware/clocks.h
  - pico_standard_link/script_include/sections_stack.incl
  - rp2350/pico_platform/script_include/default_locations.ld
  - pico_multicore/multicore.c
- pico-examples: interp/hello_interp, flash/xip_stream, hstx/spi_lcd
- PicoDVI libsprite: https://github.com/Wren6991/PicoDVI (software/libsprite/sprite.c, sprite_armv6m.S)
- SparkFun PSRAM driver: https://github.com/sparkfun/sparkfun-pico (sparkfun_pico/sfe_psram.c)
- PSRAM performance thread: https://forums.raspberrypi.com/viewtopic.php?t=386630
- Code in PSRAM benchmark: https://github.com/fhoedemakers/codeinpsram
- TinyGo PSRAM PR: https://github.com/tinygo-org/tinygo/pull/6460
- Pimoroni overclocking: https://learn-new.pimoroni.com/article/overclocking-the-pico-2 (also on DigiKey Maker.io)
- Mike Bell gist: https://gist.github.com/MichaelBell/c413356f4c45bf9aef98cd23ceb83057
- PicoADK overclocking doc: https://raw.githubusercontent.com/DatanoiseTV/PicoADK-Firmware-Template/main/docs/OVERCLOCKING.md
- Cornell ECE4760 RP2350 arithmetic: https://people.ece.cornell.edu/land/courses/ece4760/RP2350/arithmetic/index_arithmetic.html
- rp2040-doom: https://kilograham.github.io/rp2040-doom/ (rendering.html, speed_and_ram.html)
- Kaleidoscopico: https://www.linusakesson.net/scene/kaleidoscopico/index.php
- RGB565 averaging: https://virtualdub.org/blog2/entry_116.html, https://compuphase.com/graphic/scale3.htm
- Doom on RP2350 (secondary): https://www.tomshardware.com/raspberry-pi/raspberry-pi-pico/raspberry-pi-pico-2-developer-demonstrates-running-doom-on-rp2350-powered-def-con-32-badge
