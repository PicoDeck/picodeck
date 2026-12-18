// The gfx3d table a native app gets as api->gfx3d, built for the host: the firmware's own
// src/os/gfx3d_api.c over src/os/gfx3d.c, drawing into a buffer the caller owns. For an app's
// host tests and tools, so every frame they check goes through the real renderer. Counts and
// pixels match the device; timing does not (measure speed on the device).
//
// Build: include gfx3d_host.mk from the app's Makefile (it names the sources and flags), or
// compile gfx3d.c, gfx3d_api.c and gfx3d_host.c with
//   -I<picodeck>/sdk/host -I<picodeck>/src/os -I<picodeck>/src/drivers
//   -DGFX3D_MALLOC=malloc -DGFX3D_FREE=free -ffp-contract=off
// Pixels are host-order RGB565 (the device's back buffer is byte-swapped; this one is not).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "os.h"  // picocalc_gfx3d_t and the pc3d_* types

// The table, as api->gfx3d would be on the device.
const picocalc_gfx3d_t *gfx3d_host_api(void);
// Where `end` draws: a w x h buffer, which must be the screen's size (320 x 320, as the renderer
// projects onto the whole screen); false, changing nothing, for any other size. Resets the clip
// rect to the whole buffer. Call before the first `end`.
bool gfx3d_host_target(uint16_t *fb, int w, int h);
// The clip rect, inclusive, as display->setClipRect sets it on the device (clamped to the
// buffer).
void gfx3d_host_clip(int x0, int y0, int x1, int y1);
