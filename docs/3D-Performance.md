---
title: "3D Performance on the RP2350"
---

How to get the most frames out of the device for a 3D game: where the time goes in a real scene, what the chip offers a software renderer, the budgets to design to, and what is left to try. [3D Graphics](API-3D.md) describes the API and [Writing Fast Apps](Writing-Fast-Apps.md) the memory system in general. The research behind it, with its sources, is in `src/os/gfx3d_rp2350_research.md`.

Figures are marked as **measured** on the device, **derived** from the RP2350 datasheet's timings or from measurements, or **untested**.

## Where a frame goes

Meander, the 3D demo, flies a fixed path through a valley at 320 x 320: textured terrain with fog, a river that reflects, sky image, and up to a few thousand tree, flower and grass sprites a frame. It is a native app at 300 MHz.

| Measured, one core | |
|---|---|
| Whole run | 10.3 fps average, 97 ms a frame |
| Geometry (transform, cull, bin: the app's `draw` calls) | 21 ms |
| Raster (`endScene`: fills, triangles, sprites) | 76 ms |
| Heaviest section (flowers) | 9.0 fps; about 613,000 pixels drawn a frame, 6 times the screen |
| The same run at 200 MHz | 7.5 fps |
| With both cores drawing and the mip change below | 11.1 fps; raster 67 ms, geometry 22.5 ms |
| Both cores, left and right split (the default now) | 11.6 fps |
| The same, PSRAM at 100 MHz (opt-in, item 1 below) | 12.9 fps; raster 57.7 ms, geometry 19.4 ms |

Two things follow.

- **Most of the time is fill.** The raster is three quarters of the frame. In the flower meadow it comes to about 150 ns, 45 cycles, per pixel drawn: sprites, textured terrain and the passes that cover the same pixel again. Pixels drawn, not triangles submitted, set the frame rate.
- **About two thirds of the frame scales with the CPU clock, one third with PSRAM's** (derived). From 200 to 300 MHz the CPU went 1.5 times faster but PSRAM only 1.125 times: at 200 MHz its clock divider gives 66.7 MHz, at 300 MHz 75 MHz. The frame went 1.37 times faster. Fitting time = CPU part / CPU clock + memory part / PSRAM clock to those two runs gives about 64 ms of the 97 that follow the CPU clock and 33 ms spent waiting on PSRAM. This is a two-point estimate, but it says both halves matter: faster code, and fewer or faster PSRAM reads.

## The machine, as a renderer sees it

**Clock.** The RP2350's two Cortex-M33 cores are rated for 150 MHz. An app may ask for up to 300 MHz in its manifest, and the launcher raises the core voltage to 1.20 V for it. Reports from boards without a heatsink put the limit at 1.10 V between 276 and 336 MHz, and at 1.25 to 1.30 V around 360 to 420 MHz. Anything above 150 MHz is outside the datasheet.

**Memory.**

- 520 KB of SRAM, single-cycle. Two 200 KB framebuffers take most of it, and the OS the rest. An app has none to spare: its image, heap and stack are in PSRAM.
- 8 MB of PSRAM on the QSPI bus, through a **16 KB cache with 8-byte lines** (2-way, random replacement). Flash, where the OS's code lives, shares that cache, and so do both cores. A hit costs a cycle. A miss costs about 100 cycles at 300 MHz (derived), for 8 bytes: four RGB565 texels.
- So a texture read along its rows costs a miss every four texels, one read down its columns a miss nearly every texel, and a 64 x 64 RGB565 texture with its mips (10.9 KB) is two thirds of the cache by itself.
- Writes to PSRAM through the cache are much slower than reads (third-party measurements: 2 to 4 times).

**Compute.**

- **FPU** (single precision). Add and multiply issue every cycle when independent. A fused multiply-add holds the FPU for 3 cycles, so separate multiply and add can be faster (GCC fuses by default; `-ffp-contract=off` stops it). Divide and square root hold the FPU for 14 cycles, but the integer core runs on meanwhile: a perspective divide started before an integer pixel loop costs nothing. `double` goes through a coprocessor and is much slower: build with `-Wdouble-promotion`.
- **DSP instructions**: two 16-bit or four 8-bit lanes in a register (`SADD16`, `UHADD8`, `SEL`, `SMLAD`...). Two u,v coordinates can step in one `SADD16`. RGB565's 5-6-5 fields do not fit the lanes: a 50% blend of two pixels a word is `(a & b) + (((a ^ b) & 0xF7DEF7DE) >> 1)`.
- **Interpolators**: two per core, each turning an accumulator and a base into a wrapped texel address for a single load. The RP2350's are changed from the RP2040's: the shift is a rotate, and erratum RP2350-E1 makes the overflow flags unreliable, so clip spans before the loop.
- No hardware divider in SIO (the M33 divides in 2 to 12 cycles).

## What gfx3d already does for you

- **A painter's renderer with 1024 depth buckets.** Records are kept in fast memory where it can lend some, and the hot code is placed in SRAM or held in the cache.
- **Textured triangles**: a hand-written M33 pixel loop, affine where the depth barely changes, and perspective-correct one divide per 8 pixels. Each triangle picks a mip level from its texels per pixel: level 0 up to 1.41, one level further for each doubling.
- **Sprites from 8-bit palette indices** when an image has at most 256 colours, at half the reads of RGB565 and about half its memory: such an image is kept only as indices and its palette. Fog goes through tables, and a magnified sprite's repeated rows are copied, not sampled again.
- **Sprites that share a depth bucket are drawn far to near** by their own depth, so two that overlap never swap order as the camera moves.
- **A shrunk sprite samples the middle of the texels each pixel stands for**, so a sprite of a pixel or two shows its centre and not its corner.
- **Both cores raster.** The scene is split into a left and a right part; the second core draws one while the first draws the other, and the split moves each frame towards equal times. Each core walks every record and draws what reaches its part. A textured span the split cuts keeps the scene's 8-pixel stretches, so the picture is the same pixel for pixel as one core's. A scene with sprites is split only when they are the context's own images, as a native app's are, because the second core must call nothing of the app's: a Lua scene's sprites come through Lua, so a Lua scene is split only when it has none. Measured in Meander (the `par modes` dev command alternates two ways frame by frame over the same flight; the time is `gfx3d_end`'s, per scene): one core 46.2 ms, top and bottom 44.0 ms, left and right 41.4 ms. The cache hit rate barely moves (98.5% one core, 98.2% top and bottom), so the parts are not evicting each other. Where the rest goes (`par modes 0 3` and `2 3`; mode 3 draws the two parts one after the other, so each is timed with the other core idle):

| | ms per scene | first core's part | second core's part |
|---|---|---|---|
| One core | 45.5 | | |
| Parts one after the other | 54.5 | 27.0 | 27.3 |
| Parts at once, left and right | 41.3 | 41.0 | 40.2 |

  Two things. Each part costs more than half the whole: 27 ms, not 23, because both cores walk every record and set up every triangle that reaches them, some 9 ms a scene done twice. And run at once, each part slows from 27 to 41 ms: the cores contend for something they share, and the evidence points at the QMI, the one PSRAM bus behind the shared cache. A miss on one core holds the bus while the other waits. So the second core cannot add much until the scene reads less from PSRAM: fewer pixels drawn over and over, smaller texels, or hot data in SRAM.

## Budgets for a game

These follow from the above: aim to meet them.

- **Pixels drawn are the budget.** At about 150 ns a pixel on one core, 30 fps leaves room for roughly 200,000 pixels a frame, twice the screen (derived, before the second core). Count what you draw (`stats.pixels`), not what you submit.
- **Overdraw is the first thing to cut.** Every layer of sprites over terrain over sky pays again. Fewer, larger sprites cost less than many small ones that pile up; thin vegetation with distance rather than drawing it all.
- **Give every sprite levels of detail**, each made with a proper filter (area average, or each pixel the colour that covers most of its area), and draw each from the finest level no more than about 3 times its screen height. An image sampled one pixel in many twinkles as it moves, and reads lines it barely uses.
- **Keep sprite images to 256 colours** so they are drawn from indices.
- **Textures**: 64 x 64 or smaller, with mips, a few per frame. Each one more spreads the cache thinner. Use flat-coloured triangles for anything the eye won't read as textured: they cost no texel reads at all.
- **Triangles**: geometry was a fifth of Meander's frame. Cull whole objects before submitting them, submit nearest first (a scene's record limit drops the last ones), and give distant objects fewer triangles.
- **Leave the cache to the renderer.** A native app runs from PSRAM: per-frame code that is large, or walks large tables, evicts texels the raster then misses on.
- **Sky**: a sky image costs one PSRAM row read per screen row. Bands of colour cost no memory reads.

## What is left to try

In rough order of gain for effort. The first is done, as an opt-in mode; none of the others is.

1. **PSRAM at 100 MHz instead of 75.** At 300 MHz a divider of 3 gives 100 MHz, within the chip's rating at 3.3 V (109 MHz). Derived: about a quarter off the 33 ms of PSRAM waiting, some 8 ms a frame, and less contention between the cores. The firmware caps it at 75 MHz by default (`QMI_PSRAM_MAX_SCK_HZ`, qmi_psram.h): at 83 MHz the delay calibrated at boot and scaled for the clock failed the self-test and corrupted the Lua heap, and trying delays while live data sit in PSRAM risks crashes from bad reads. An opt-in mode now does it the safe way: `qpsram fast on` and a reboot sweep every delay at 200 and 300 MHz at boot, before anything is in PSRAM, and run only one that passed with a passing delay on either side. Measured in Meander on one board (the default split, the same 1,800-frame flight): 11.6 fps at 75 MHz, 12.9 fps at 100 MHz, 41.4 against 37.8 ms a scene; one core, 45.5 against 42.6 ms. That board's sweep passed delays 2 to 7 at 300 MHz (it runs 5) and only 2 to 4 at 200 MHz (it runs 3, the least margin the mode accepts). A 2-hour soak then ran 50 back-to-back Meander flights at 300/100 (2026-12-14): every one 12.90 to 12.92 fps, no crash, no reboot, fast mode on throughout. That is one board: keep it opt-in until other boards have been swept, since the 200 MHz margin here is the narrowest the mode accepts. The same mode also sweeps 266 MHz at divider 2, a 133 MHz PSRAM clock above the part's 3.3 V rating: on this board delays 3 to 5 passed (it runs 4, again the least margin accepted), and Meander flew at 13.11 fps against 12.91 at 300/100 in the same build (gfx3d_end 38.1 against 37.8 ms a scene; the rest of the frame about 1.6 ms faster). One flight each: about even, so 300/100 stays the recommendation, with 266/133 for an app that wants a little more at the same 1.20 V. One of the 300 MHz sweeps passed only delays 3 to 7 (0xf8) where the others passed 2 to 7: the low edge moves from boot to boot, which is why the mode wants a passing delay on either side.
2. **Geometry for the next frame on the second core** while the first rasterises this one. It hides up to the 21 ms of geometry, but needs a second set of records and vertices in memory.
3. **Opaque geometry front to back with span coverage**, then water and sprites back to front against it. Each pixel is then drawn about once, as in the RP2040 port of Doom, where it is 6 times now in a meadow. This is a big change to the renderer.
4. **Pre-shaded palettes for textures**: 8-bit textures with a palette per light level (Doom's COLORMAP), in place of a multiply per pixel. That halves the texture's size in the cache and removes the per-pixel modulate.
5. **Render in horizontal bands** into a smaller SRAM buffer that the display is fed from. That frees part of the 400 KB of framebuffers for a texture cache in SRAM, filled by DMA. The renderer can already split a scene by rows (`par modes 1`), so it is half way there. It also needs the display flush reworked.
6. **Interpolator or `SADD16` stepping** in the textured pixel loop once it is no longer waiting on memory: a cycle or two a pixel.
7. **A modest overclock**, 360 MHz at 1.25 to 1.30 V, with the PSRAM divider moved to keep it near 100 MHz. The obvious divider gives 72 MHz at 360 MHz: slower PSRAM. Soak-test it for hours, and keep 300 MHz as a fallback. At most 20% on the CPU-bound two thirds.
8. **`-ffp-contract=off` on the geometry code** (see FPU above), measured before and after.
9. **Fewer far sprites, not fewer far pixels.** Meander's distant pines are small (a few dozen pixels each) but many: leaving out every pine beyond 60 m (2026-12-14, one flight, 300/100) took 12.9 fps to 14.6, raster 57.7 to 49.1 ms a frame, though it removed only 60k pixels of 300k. In the overlook it removed 430 of 461 sprites and 39k pixels and saved about 8 ms: there the cost is the sprite record, not its pixels. Distant flowers are the opposite: leaving out every flower beyond 10 m changed under 2% of any section's pixels, because the thinning and small levels Meander already has leave few. So a game's LOD should cut how many sprites a far stand of trees is (one image of a group, or the forest in the ground's texture), and the renderer's per-sprite cost is worth profiling for itself. Half of each sprite image's box is also transparent: per-row opaque spans would halve near sprites' pixel work.

## Measuring

- **On the device only.** The simulator has no cache and predicts nothing about speed.
- **Whole frames:** `picocalc.perf.getFrameTime()`, or for a native app its own timing around `beginScene` to `endScene`. Meander's `tools/run_bench.py` gives the average, by section, with the geometry and raster split.
- **What the renderer did:** `picocalc.gfx3d.getStats()` (a native app: its 3D API's `getStats`) gives triangles drawn, sprites, and pixels.
- **The cache:** the XIP controller counts accesses and hits (`xip_ctrl_hw->ctr_acc`, `ctr_hit`). Read them around a frame to see the hit rate.
- **Cycles:** the M33's cycle counter (DWT CYCCNT) around one piece of code.
- **Turn WiFi off** while benchmarking: it runs on the second core, which now also draws.
