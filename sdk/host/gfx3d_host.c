// See gfx3d_host.h. gfx3d_api.c asks the display driver for its raster target; on the host this
// file answers instead, with the buffer and clip rect the caller set.
#include "gfx3d_host.h"

#include <stddef.h>

#include "display.h"
#include "display_raster.h"

extern const picocalc_gfx3d_t g_gfx3d_api;

static struct {
  uint16_t *fb;
  int w, h;
  int x0, y0, x1, y1;
} s_t;

const picocalc_gfx3d_t *gfx3d_host_api(void) { return &g_gfx3d_api; }

bool gfx3d_host_target(uint16_t *fb, int w, int h) {
  if (!fb || w != FB_WIDTH || h != FB_HEIGHT) return false;
  s_t.fb = fb;
  s_t.w = w;
  s_t.h = h;
  s_t.x0 = s_t.y0 = 0;
  s_t.x1 = w - 1;
  s_t.y1 = h - 1;
  return true;
}

static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void gfx3d_host_clip(int x0, int y0, int x1, int y1) {
  s_t.x0 = clamp(x0, 0, s_t.w - 1);
  s_t.y0 = clamp(y0, 0, s_t.h - 1);
  s_t.x1 = clamp(x1, 0, s_t.w - 1);
  s_t.y1 = clamp(y1, 0, s_t.h - 1);
}

void display_get_raster_target(display_raster_target_t *t) {
  t->fb = s_t.fb;
  t->stride = s_t.w;
  t->clip_x0 = s_t.x0;
  t->clip_y0 = s_t.y0;
  t->clip_x1 = s_t.x1;
  t->clip_y1 = s_t.y1;
  t->swap = false;
}
