// sdk/host: the gfx3d table an app gets on the device (src/os/gfx3d_api.c over src/os/gfx3d.c),
// built for the host and drawing into a buffer the test owns. Apps use it to put every frame
// through the real renderer in their own host tests.
#include "check.h"
#include "gfx3d_host.h"

#include <stdlib.h>

#define W 320
#define H 320
#define CLEAR 0x001Fu  // blue

static uint16_t s_fb[W * H];

static int red(uint16_t c) { return c >> 11; }
static int green(uint16_t c) { return (c >> 5) & 63; }
static int blue(uint16_t c) { return c & 31; }

static void test_gfx3d_host_draws_triangle(void) {
  CHECK(gfx3d_host_target(s_fb, W, H));
  CHECK(!gfx3d_host_target(s_fb, 64, 64));  // the renderer's screen is FB_WIDTH x FB_HEIGHT
  CHECK(gfx3d_host_target(s_fb, W, H));
  const picocalc_gfx3d_t *g3 = gfx3d_host_api();
  pc3d_t g = g3->create(0);
  CHECK(g != NULL);
  const uint16_t texel = 0xF800u;  // red
  const int tex = g3->texAdd(g, 0, 0, 1, &texel);
  CHECK_EQ_INT(tex, 0);
  const float xyz[9] = {-1, -1, -5, 1, -1, -5, 0, 1, -5};
  const float uv[6] = {0, 0, 0, 0, 0, 0};
  const uint16_t color[3] = {0xAD55u, 0xAD55u, 0xAD55u};
  const uint16_t idx[3] = {0, 1, 2};
  const uint8_t texs[1] = {0};
  const pc3d_mesh_desc_t d = {3, 1, xyz, uv, color, idx, texs, NULL};
  pc3dmesh_t m = g3->meshNew(&d);
  CHECK(m != NULL);
  const float eye[3] = {0, 0, 0};
  g3->setCamera(g, eye, 0, 0, 0);
  g3->begin(g, true, CLEAR);
  g3->drawMesh(g, m, NULL, eye, 1.0f, 0.0f);
  g3->end(g);
  pc3d_stats_t st;
  g3->getStats(g, &st);
  CHECK_EQ_INT(st.drawn, 1);
  CHECK_EQ_INT(st.overflow, 0);
  const uint16_t mid = s_fb[(H / 2) * W + W / 2];
  CHECK(red(mid) > 0 && green(mid) == 0 && blue(mid) == 0);
  CHECK_EQ_U32(s_fb[0], CLEAR);
  CHECK_EQ_U32(s_fb[W * H - 1], CLEAR);

  // A clip rect keeps the scene inside it: the top rows stay as they were.
  for (int i = 0; i < W * H; i++) s_fb[i] = 0;
  gfx3d_host_clip(0, 20, W - 1, H - 1);
  g3->begin(g, true, CLEAR);
  g3->drawMesh(g, m, NULL, eye, 1.0f, 0.0f);
  g3->end(g);
  CHECK_EQ_U32(s_fb[10 * W + 5], 0);
  CHECK_EQ_U32(s_fb[30 * W + 5], CLEAR);

  g3->meshFree(m);
  g3->destroy(g);
}

int main(void) {
  test_gfx3d_host_draws_triangle();
  return check_report("test_gfx3d_host");
}
