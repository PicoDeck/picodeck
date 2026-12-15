// See gfx3d.h. Built at -O2 with -ffp-contract=off on every target (shared
// triangle edges must evaluate bit-identically).
#include "gfx3d.h"
// The out-of-line blits only a sprite's fill calls go in the fill's slot in src/hot_gfx.ld:
// display_clip.h puts them in these sections (DISP_SPRITE_AUX, DISP_SPRITE_RUNS, DISP_SPRITE_IDX).
#ifdef __ELF__
#define DISP_SPRITE_AUX __attribute__((section(".gfx3d_sprite_aux_text")))
#define DISP_SPRITE_RUNS __attribute__((section(".gfx3d_sprite_runs_text")))
#define DISP_SPRITE_IDX(part) __attribute__((section(".gfx3d_sprite_idx_" #part "_text")))
#endif
#include "display_clip.h"
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#ifndef GFX3D_MALLOC
#include "umm_malloc.h"
#define GFX3D_MALLOC umm_malloc
#define GFX3D_FREE umm_free
#endif

// The firmware's triangle rasteriser runs from SRAM: its loops then fetch nothing
// through the XIP cache both cores share. -Os for its bytes, which keeps
// -ffp-contract=off (a VMLA rounds its product, so only VFMA would change a bit).
#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#define GFX3D_RAM_FUNC __attribute__((section(".time_critical.gfx3d_raster"), noinline, optimize("Os")))
#else
#define GFX3D_RAM_FUNC
#endif

// Textured code has a section of its own, which src/hot_gfx.ld and the perf rig's link
// script put after everything else: a scene with no textured triangle runs from the
// cache sets it always did, however much this code grows.
#ifdef __ELF__
#define GFX3D_TEX_FUNC __attribute__((section(".gfx3d_tex_text")))
#else
#define GFX3D_TEX_FUNC
#endif

// The flat mesh's transform, which is most of a flat scene's time, has a section of its own
// too, which src/hot_gfx.ld and the perf rig's link script put first: no change elsewhere in
// this file moves it to other cache sets (GCC does not emit functions in the file's order).
// noinline, or a copy inlined into its callers would run from wherever they are;
// tools/check_hot_text.py fails the build unless it sits at __hot_gfx_start__.
#ifdef __ELF__
#define GFX3D_MESH_FUNC __attribute__((section(".gfx3d_mesh_text"), noinline))
#else
#define GFX3D_MESH_FUNC
#endif

// A sprite's fill has a slot of fixed size in src/hot_gfx.ld, right after process_mesh:
// raster_sprite at its start (GFX3D_SPRITE_FUNC; check_hot_text.py fails the build unless it
// is at __hot_gfx_sprite__), then what only it calls (GFX3D_SPRITE_AUX: fog_table, and
// display_clip.h's table blit through DISP_SPRITE_AUX above; then its replaying blits,
// DISP_SPRITE_RUNS), then room to grow. So a change to the fill moves nothing else, and a change
// elsewhere in this file does not move the fill.
// The blits that draw a sprite from its palette indices (display_clip.h's DISP_SPRITE_IDX) come
// after them, each where src/hot_gfx.ld puts it: on the cache sets of the code it stands in for.
#ifdef __ELF__
#define GFX3D_SPRITE_FUNC __attribute__((section(".gfx3d_sprite_text"), noinline))
#define GFX3D_SPRITE_AUX __attribute__((section(".gfx3d_sprite_aux_text"), noinline))
#else
#define GFX3D_SPRITE_FUNC __attribute__((noinline))
#define GFX3D_SPRITE_AUX __attribute__((noinline))
#endif

// What makes an image's indices (img_colours, img_index, gfx3d_image_add_indexed), once an image,
// and its palettes (spr_palette_make), once a gfx3d_end, has a section of its own, in the room left
// in the sprite fill's slot: none of it is hot, and there it moves nothing. So has what draws a
// sprite through its image's own palette where gfx3d_end has none made for it (raster_sprite_own),
// after the last of the indexed blits: cold on the device, where the lent block nearly always has
// room for the palettes.
#ifdef __ELF__
#define GFX3D_LOAD_FUNC __attribute__((section(".gfx3d_load_text"), noinline))
#define GFX3D_SPRITE_OWN __attribute__((section(".gfx3d_sprite_own_text"), noinline))
#else
#define GFX3D_LOAD_FUNC __attribute__((noinline))
#define GFX3D_SPRITE_OWN __attribute__((noinline))
#endif

// A record's next index, with REC_OTHER set on a record that is no flat triangle, so the
// rasteriser's one test per record is all flat triangles ever pay for the other kinds.
#define REC_END 0x7FFFu
#define REC_OTHER 0x8000u
// Such a record's `color`: 0 for a sprite; for a textured triangle, these. A mirrored sprite
// goes with them, REC_TEX | REC_SPR_FLIP, so that a flat scene's dispatch stays as it was.
#define REC_TEX 0x8000u
#define REC_TEX_BLEND 0x4000u
#define REC_SPR_FLIP 0x2000u
#define REC_TEX_SLOT 0x3Fu
_Static_assert(GFX3D_MAX_TEXTURES <= REC_TEX_SLOT + 1, "a texture's slot fits a record");
_Static_assert(GFX3D_REC_LIMIT <= REC_END && GFX3D_CAPACITY <= GFX3D_REC_LIMIT,
               "record indices are 15 bits with REC_END as the terminator");
#define BG_BUCKET GFX3D_BUCKETS  // the highest, so the first rasterised
#define USED_WORDS ((GFX3D_BUCKETS + 1 + 31) / 32)

// 28 bytes: in PSRAM every byte of a record is a write and a read of that line.
typedef struct {
  union {
    struct {
      float x[3], y[3];
    } tri;
    struct {
      int16_t x, y, w, h, sx, sy, sw, sh;
      uint16_t slot;
      uint8_t fog;  // 0..31: how far towards the fog colour; 0 when sprite fog is off
      float depth;  // its painter's depth, bias included: sprites of a bucket draw far to near
    } spr;
  } u;
  uint16_t color;  // triangles
  uint16_t next;
} gfx3d_rec_t;
_Static_assert(sizeof(gfx3d_rec_t) == 28, "see above");

// A textured triangle's record holds its screen positions, in the mesh's vertex order, and
// its texture in `color`. This is the rest of it, at xrec[i] for record i: there is no index
// to keep or run out of, and the lent SRAM's first records work as they do for flat triangles.
// It is in PSRAM, where a byte stored costs a line filled, written back and read again. So
// the uv stays in the mesh, by reference, as those lines are only read; the colours are here,
// with the fog in them, so the rasteriser needs neither the mesh's colours nor the fog.
typedef struct {
  float iw[3];                // focal / depth: tex_tri wants only the ratios of 1/z
  const gfx3d_tmesh_t *mesh;  // its uv by triangle: idx, then uv. NULL: fan[tri]
  uint16_t tri;
  uint16_t color[3];  // host RGB565, fog mixed in
} gfx3d_xrec_t;
_Static_assert(sizeof(void *) != 4 || sizeof(gfx3d_xrec_t) == 24, "three of the XIP cache's lines");

typedef struct {
  float depth;
  uint16_t rec;
} gfx3d_order_t;

// A transformed vertex: view space, then screen space when in front of the
// near plane.
typedef struct {
  float x, y, z, sx, sy;
} gfx3d_vert_t;

// The same for a textured mesh, in the same scratch.
typedef struct {
  float x, y, z, sx, sy;
  float iw;        // focal / depth, as sx and sy when in front of the near plane
  uint16_t color;  // fog mixed in
} gfx3d_tvert_t;

// head and tail share a line, and mean something only if the bucket's bit in
// `used` is set, so a frame's beginScene clears 132 bytes, not 4 KB of PSRAM.
typedef struct {
  uint16_t head, tail;
} gfx3d_bucket_t;

// What a scene's records touch for every triangle, in lent SRAM when there is
// some (gfx3d_sram_tier): the bitmap, the buckets and as many records as fit,
// the first ones. A record's index means the same in either home, so taking the
// block back is a copy (gfx3d_sram_take_back).
typedef struct {
  uint32_t used[USED_WORDS];
  gfx3d_bucket_t bucket[GFX3D_BUCKETS + 1];
  gfx3d_rec_t rec[];
} gfx3d_tier_t;

typedef struct {
  uint16_t *px;  // all mip levels, packed
  uint8_t lg_w, lg_h, nmips;
  bool scrolled;  // gfx3d_tex_scroll: an offset in `scroll` that is not 0
} gfx3d_tex_t;

// An image of at most 256 colours is kept only as 8-bit indices into its palette, made at
// gfx3d_image_add (img_index): one block of the indices, a byte a pixel row by row, then the
// palette, ncol host RGB565 colours ascending, from the next 2-byte boundary (img_idx, img_pal,
// IMG_IDX_BYTES). Every sprite of it is drawn from the indices (raster_sprite). An image of more
// colours keeps its RGB565 pixels instead, ncol IMG_RGB565. ncol is in what was the struct's
// padding.
typedef struct {
  void *data;  // the indices and palette, or the RGB565 pixels
  uint16_t w, h, key;
  uint16_t ncol;  // 1..256, or IMG_RGB565
} gfx3d_image_t;
#define IMG_RGB565 0xFFFFu
_Static_assert(sizeof(void *) != 4 || sizeof(gfx3d_image_t) == 12,
               "ncol is in the padding: the context's fields stay on the lines they were");
#define IMG_IDX_BYTES(n, ncol) ((n) + ((n) & 1u) + 2u * (size_t)(ncol))
__attribute__((always_inline)) static inline const uint8_t *img_idx(const gfx3d_image_t *im) {
  return (const uint8_t *)im->data;
}
__attribute__((always_inline)) static inline const uint16_t *img_pal(const gfx3d_image_t *im) {
  const size_t n = (size_t)im->w * im->h;
  return (const uint16_t *)(const void *)((const uint8_t *)im->data + n + (n & 1u));
}

struct gfx3d {
  int vx, vy, vw, vh;
  float fov_y, znear, zfar;
  float focal, cxs, cys;             // px per unit at depth 1; projection centre
  float tan_x, tan_y, inv_x, inv_y;  // frustum side planes
  float V[9], cam[3];                // view = V (p - cam)
  float light[3], ambient;
  bool fog_on;
  bool sprite_fog;  // gfx3d_set_sprite_fog: sprites take the scene's fog
  bool mirror;      // gfx3d_set_mirror: V and cam are the reflected camera
  bool sky_limited;  // gfx3d_set_sky_rows: sky_y0 and sky_y1 say
  float fog_near, fog_far;
  uint16_t fog_color;
  uint8_t sky_slot1;  // gfx3d_set_sky_image: its slot + 1; 0: none
  int nsky;
  float sky_angle[GFX3D_MAX_SKY_BANDS];
  uint16_t sky_color[GFX3D_MAX_SKY_BANDS];
  bool clear;
  uint16_t clear_color;
  int cap;           // records per scene
  gfx3d_tex_t tex[GFX3D_MAX_TEXTURES];
  gfx3d_image_t img[GFX3D_MAX_IMAGES];
  int ntex, nimg;
  gfx3d_rec_t *rec;  // cap records: all but the first ntrec are here
  gfx3d_rec_t *trec;  // the lent block's records, or NULL
  int ntrec;
  int nrec;
  uint32_t *used;  // bit b of word w: bucket 32 * w + b has records
  gfx3d_bucket_t *bucket;
  uint32_t own_used[USED_WORDS];  // their home when no block is lent
  gfx3d_bucket_t own_bucket[GFX3D_BUCKETS + 1];
  gfx3d_vert_t *verts;  // vcap vertices, when the lent SRAM is not available
  int vcap;
  gfx3d_order_t *order;  // sort_as_one scratch
  // While a gfx3d_draw_tmesh_at call runs: its triangles, gathered to sort far to near and file
  // at the depth given (at_order NULL the rest of the time).
  gfx3d_order_t *at_order;
  int at_n, at_cap;
  int ocap;
  gfx3d_stats_t stats;
  // Made at the first textured draw: a scene with none has nothing here.
  void *xblock;
  gfx3d_xrec_t *xrec;  // cap of them, starting on a cache line
  float (*fan)[6];     // GFX3D_TM_FANS triangles' uv, for those the near plane cut
  int nfan;
  // Here at the end, so that what a flat scene reads stays on the lines it was, and few, so
  // that the blocks after this one stay too: the allocator's blocks are 200 B.
  float (*scroll)[2];        // gfx3d_tex_scroll, by slot: fractions of a repeat. In xblock
  int sky_row;               // gfx3d_set_sky_image: its horizon_row
  int sky_y0, sky_y1;        // gfx3d_set_sky_rows
  float yaw;                 // gfx3d_set_camera's as it was given; NaN: V's
  float mirror_y;            // 2 * plane_y
  float real_cam_y;          // the camera's own y while cam[1] is its reflection's
  float par_split[2][2];     // gfx3d_end's first row (or column) of the second core, as a
                             // fraction of the clip's, by axis and mirror; 0: not yet split
  bool has_sprites;          // a sprite filed since gfx3d_begin: the target's function is called
};

// ── Small vector helpers ────────────────────────────────────────────────────

static void mat_mul(float o[9], const float a[9], const float b[9]) {
  for (int r = 0; r < 3; r++)
    for (int c = 0; c < 3; c++)
      o[r * 3 + c] = a[r * 3] * b[c] + a[r * 3 + 1] * b[3 + c] +
                     a[r * 3 + 2] * b[6 + c];
}

static void mat_t(float o[9], const float a[9]) {
  for (int r = 0; r < 3; r++)
    for (int c = 0; c < 3; c++) o[c * 3 + r] = a[r * 3 + c];
}

static void mat_vec(float o[3], const float m[9], const float v[3]) {
  for (int r = 0; r < 3; r++)
    o[r] = m[r * 3] * v[0] + m[r * 3 + 1] * v[1] + m[r * 3 + 2] * v[2];
}

static float dot3(const float a[3], const float b[3]) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross3(float o[3], const float a[3], const float b[3]) {
  o[0] = a[1] * b[2] - a[2] * b[1];
  o[1] = a[2] * b[0] - a[0] * b[2];
  o[2] = a[0] * b[1] - a[1] * b[0];
}

static bool norm3(float v[3]) {
  float l = sqrtf(dot3(v, v));
  if (!(l > 1e-12f)) return false;
  v[0] /= l;
  v[1] /= l;
  v[2] /= l;
  return true;
}

void gfx3d_rot_euler(float out[9], float yaw, float pitch, float roll) {
  const float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
  const float cr = cosf(roll), sr = sinf(roll);
  const float ry[9] = {cy, 0, sy, 0, 1, 0, -sy, 0, cy};
  const float rx[9] = {1, 0, 0, 0, cp, -sp, 0, sp, cp};
  const float rz[9] = {cr, -sr, 0, sr, cr, 0, 0, 0, 1};
  float t[9];
  mat_mul(t, rx, rz);
  mat_mul(out, ry, t);
}

bool gfx3d_rot_basis(float out[9], const float fwd[3], const float up[3]) {
  float z[3] = {-fwd[0], -fwd[1], -fwd[2]}, x[3], y[3];
  if (!norm3(z)) return false;
  cross3(x, up, z);
  if (!norm3(x)) return false;
  cross3(y, z, x);
  out[0] = x[0]; out[1] = y[0]; out[2] = z[0];
  out[3] = x[1]; out[4] = y[1]; out[5] = z[1];
  out[6] = x[2]; out[7] = y[2]; out[8] = z[2];
  return true;
}

// ── Meshes ──────────────────────────────────────────────────────────────────

gfx3d_mesh_t *gfx3d_mesh_alloc(int nverts, int ntris) {
  if (nverts < 1 || nverts > GFX3D_MAX_VERTS || ntris < 1 ||
      ntris > GFX3D_MAX_TRIS)
    return NULL;
  const size_t head = (sizeof(gfx3d_mesh_t) + 7u) & ~(size_t)7u;
  const size_t floats = sizeof(float) * (3u * (size_t)nverts + 4u * (size_t)ntris);
  const size_t shorts = sizeof(uint16_t) * 4u * (size_t)ntris;  // idx + color
  const size_t total = head + floats + shorts + (size_t)ntris;
  uint8_t *b = (uint8_t *)GFX3D_MALLOC(total);
  if (!b) return NULL;
  memset(b, 0, total);
  gfx3d_mesh_t *m = (gfx3d_mesh_t *)(void *)b;
  m->nverts = nverts;
  m->ntris = ntris;
  m->xyz = (float *)(void *)(b + head);
  m->plane = m->xyz + 3 * nverts;
  m->idx = (uint16_t *)(void *)(m->plane + 4 * ntris);
  m->color = m->idx + 3 * ntris;
  m->flags = (uint8_t *)(void *)(m->color + ntris);
  return m;
}

void gfx3d_mesh_free(gfx3d_mesh_t *m) {
  if (m) GFX3D_FREE(m);
}

const char *gfx3d_mesh_finish(gfx3d_mesh_t *m) {
  for (int i = 0; i < 3 * m->nverts; i++)
    if (!isfinite(m->xyz[i])) return "vertex coordinates must be finite";
  for (int i = 0; i < 3 * m->ntris; i++)
    if (m->idx[i] >= m->nverts) return "triangle vertex index out of range";
  for (int t = 0; t < m->ntris; t++) {
    const float *a = &m->xyz[3 * m->idx[3 * t]];
    const float *b = &m->xyz[3 * m->idx[3 * t + 1]];
    const float *c = &m->xyz[3 * m->idx[3 * t + 2]];
    float ab[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    float ac[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]}, n[3];
    cross3(n, ab, ac);
    float *pl = &m->plane[4 * t];
    if (norm3(n)) {
      pl[0] = n[0];
      pl[1] = n[1];
      pl[2] = n[2];
      pl[3] = dot3(n, a);
    } else {  // zero area: never faces the eye; draws nothing even double-sided
      pl[0] = pl[1] = pl[2] = 0.0f;
      pl[3] = 1.0f;
    }
    m->flags[t] &= GFX3D_FLAG_MASK;
  }
  float lo[3] = {m->xyz[0], m->xyz[1], m->xyz[2]}, hi[3] = {lo[0], lo[1], lo[2]};
  for (int i = 1; i < m->nverts; i++)
    for (int k = 0; k < 3; k++) {
      float v = m->xyz[3 * i + k];
      if (v < lo[k]) lo[k] = v;
      if (v > hi[k]) hi[k] = v;
    }
  for (int k = 0; k < 3; k++) m->center[k] = 0.5f * (lo[k] + hi[k]);
  float r2 = 0.0f;
  for (int i = 0; i < m->nverts; i++) {
    float dx = m->xyz[3 * i] - m->center[0], dy = m->xyz[3 * i + 1] - m->center[1];
    float dz = m->xyz[3 * i + 2] - m->center[2];
    float d2 = dx * dx + dy * dy + dz * dz;
    if (d2 > r2) r2 = d2;
  }
  m->radius = sqrtf(r2);
  return NULL;
}

// ── Textured meshes ─────────────────────────────────────────────────────────

// gfx3d_tmesh_t is in gfx3d.h.
gfx3d_tmesh_t *gfx3d_tmesh_new(const gfx3d_tmesh_desc_t *d) {
  if (!d || d->nverts < 1 || d->nverts > GFX3D_MAX_VERTS || d->ntris < 1 ||
      d->ntris > GFX3D_MAX_TRIS || !d->xyz || !d->uv || !d->color || !d->idx ||
      !d->tex)
    return NULL;
  const int nv = d->nverts, nt = d->ntris;
  for (int i = 0; i < 3 * nv; i++)
    if (!isfinite(d->xyz[i])) return NULL;
  for (int i = 0; i < 2 * nv; i++)
    if (!isfinite(d->uv[i])) return NULL;
  for (int i = 0; i < 3 * nt; i++)
    if (d->idx[i] >= nv) return NULL;
  const size_t head = (sizeof(gfx3d_tmesh_t) + 7u) & ~(size_t)7u;
  const size_t total = head + sizeof(float) * 5u * (size_t)nv + 7u +
                       sizeof(uint16_t) * ((size_t)nv + 3u * (size_t)nt) +
                       2u * (size_t)nt;
  uint8_t *b = (uint8_t *)GFX3D_MALLOC(total);
  if (!b) return NULL;
  gfx3d_tmesh_t *m = (gfx3d_tmesh_t *)(void *)b;
  m->nverts = nv;
  m->ntris = nt;
  m->xyz = (float *)(void *)(b + head);
  // Each vertex's uv in one of the XIP cache's lines: the rasteriser reads three a triangle.
  m->uv = (float *)(((uintptr_t)(m->xyz + 3 * nv) + 7u) & ~(uintptr_t)7u);
  m->color = (uint16_t *)(void *)(m->uv + 2 * nv);
  m->idx = m->color + nv;
  m->tex = (uint8_t *)(void *)(m->idx + 3 * nt);
  m->flags = m->tex + nt;
  memcpy(m->xyz, d->xyz, sizeof(float) * 3u * (size_t)nv);
  memcpy(m->uv, d->uv, sizeof(float) * 2u * (size_t)nv);
  memcpy(m->color, d->color, sizeof(uint16_t) * (size_t)nv);
  memcpy(m->idx, d->idx, sizeof(uint16_t) * 3u * (size_t)nt);
  memcpy(m->tex, d->tex, (size_t)nt);
  if (d->flags) {
    for (int t = 0; t < nt; t++) m->flags[t] = d->flags[t] & 7u;
  } else {
    memset(m->flags, 0, (size_t)nt);
  }
  float lo[3] = {m->xyz[0], m->xyz[1], m->xyz[2]}, hi[3] = {lo[0], lo[1], lo[2]};
  for (int i = 1; i < nv; i++)
    for (int k = 0; k < 3; k++) {
      const float v = m->xyz[3 * i + k];
      if (v < lo[k]) lo[k] = v;
      if (v > hi[k]) hi[k] = v;
    }
  for (int k = 0; k < 3; k++) m->center[k] = 0.5f * (lo[k] + hi[k]);
  float r2 = 0.0f;
  for (int i = 0; i < nv; i++) {
    const float dx = m->xyz[3 * i] - m->center[0], dy = m->xyz[3 * i + 1] - m->center[1];
    const float dz = m->xyz[3 * i + 2] - m->center[2];
    const float d2 = dx * dx + dy * dy + dz * dz;
    if (d2 > r2) r2 = d2;
  }
  m->radius = sqrtf(r2);
  return m;
}

GFX3D_TEX_FUNC void gfx3d_tmesh_free(gfx3d_tmesh_t *m) {
  if (m) GFX3D_FREE(m);
}

// ── Context ─────────────────────────────────────────────────────────────────

static void update_projection(gfx3d_t *g) {
  const float t = tanf(0.5f * g->fov_y);
  g->focal = 0.5f * (float)g->vh / t;
  g->cxs = (float)g->vx + 0.5f * (float)g->vw;
  g->cys = (float)g->vy + 0.5f * (float)g->vh;
  g->tan_y = t;
  g->tan_x = 0.5f * (float)g->vw / g->focal;
  g->inv_x = 1.0f / sqrtf(1.0f + g->tan_x * g->tan_x);
  g->inv_y = 1.0f / sqrtf(1.0f + g->tan_y * g->tan_y);
}

// The context holding the lent block. One at a time: an app has one context.
static gfx3d_t *s_tier_user;

__attribute__((weak)) void *gfx3d_sram_tier(size_t *bytes) {
  (void)bytes;
  return NULL;
}

void gfx3d_sram_take_back(void) {
  gfx3d_t *const g = s_tier_user;
  if (!g) return;
  s_tier_user = NULL;
  const int n = g->nrec < g->ntrec ? g->nrec : g->ntrec;
  if (n > 0) memcpy(g->rec, g->trec, (size_t)n * sizeof *g->rec);
  memcpy(g->own_used, g->used, sizeof g->own_used);
  memcpy(g->own_bucket, g->bucket, sizeof g->own_bucket);
  g->used = g->own_used;
  g->bucket = g->own_bucket;
  g->trec = NULL;
  g->ntrec = 0;
}

// At every scene's start, so a block given back since the last one is used again.
static void tier_acquire(gfx3d_t *g) {
  if (s_tier_user == g) return;  // a lender takes it back before it needs it
  gfx3d_sram_take_back();        // another context's
  size_t have = 0;
  gfx3d_tier_t *const t = (gfx3d_tier_t *)gfx3d_sram_tier(&have);
  if (!t || have < sizeof *t + sizeof t->rec[0]) return;
  const size_t n = (have - sizeof *t) / sizeof t->rec[0];
  g->ntrec = n < (size_t)g->cap ? (int)n : g->cap;
  g->trec = t->rec;
  g->used = t->used;
  g->bucket = t->bucket;
  s_tier_user = g;
}

gfx3d_t *gfx3d_new(int screen_w, int screen_h) {
  return gfx3d_new_ex(screen_w, screen_h, GFX3D_CAPACITY);
}

gfx3d_t *gfx3d_new_ex(int screen_w, int screen_h, int capacity) {
  if (capacity < 1 || capacity > GFX3D_REC_LIMIT) return NULL;
  gfx3d_t *g = (gfx3d_t *)GFX3D_MALLOC(sizeof *g);
  if (!g) return NULL;
  memset(g, 0, sizeof *g);
  g->used = g->own_used;
  g->bucket = g->own_bucket;
  g->cap = capacity;
  g->rec = (gfx3d_rec_t *)GFX3D_MALLOC(sizeof(gfx3d_rec_t) * (size_t)capacity);
  if (!g->rec) {
    GFX3D_FREE(g);
    return NULL;
  }
  g->vw = screen_w;
  g->vh = screen_h;
  g->fov_y = 1.0471976f;
  g->znear = 0.5f;
  g->zfar = 1000.0f;
  update_projection(g);
  const float id[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
  memcpy(g->V, id, sizeof id);
  gfx3d_set_light(g, 0.3f, 1.0f, 0.5f, 0.25f);
  gfx3d_begin(g, false, 0);
  return g;
}

void gfx3d_free(gfx3d_t *g) {
  if (!g) return;
  if (s_tier_user == g) s_tier_user = NULL;
  GFX3D_FREE(g->rec);
  for (int i = 0; i < g->ntex; i++) GFX3D_FREE(g->tex[i].px);
  for (int i = 0; i < g->nimg; i++) GFX3D_FREE(g->img[i].data);
  if (g->verts) GFX3D_FREE(g->verts);
  if (g->order) GFX3D_FREE(g->order);
  if (g->xblock) GFX3D_FREE(g->xblock);
  GFX3D_FREE(g);
}

int gfx3d_tex_add(gfx3d_t *g, int lg_w, int lg_h, int nmips, const uint16_t *pixels) {
  if (!g || !pixels || g->ntex >= GFX3D_MAX_TEXTURES || lg_w < 0 || lg_w > 10 ||
      lg_h < 0 || lg_h > 10 || nmips < 1)
    return -1;
  if (nmips - 1 > (lg_w < lg_h ? lg_w : lg_h)) return -1;
  size_t n = 0;
  for (int k = 0; k < nmips; k++) n += (size_t)1u << (lg_w - k + lg_h - k);
  uint16_t *px = (uint16_t *)GFX3D_MALLOC(n * sizeof *px);
  if (!px) return -1;
  memcpy(px, pixels, n * sizeof *px);
  gfx3d_tex_t *t = &g->tex[g->ntex];
  t->px = px;
  t->lg_w = (uint8_t)lg_w;
  t->lg_h = (uint8_t)lg_h;
  t->nmips = (uint8_t)nmips;
  return g->ntex++;
}

// The first of k ascending colours that is not below v (k if none).
__attribute__((always_inline)) static inline unsigned pal_find(const uint16_t *pal, unsigned k,
                                                               uint16_t v) {
  unsigned lo = 0, hi = k;
  while (lo < hi) {
    const unsigned m = (lo + hi) / 2u;
    if (pal[m] < v)
      lo = m + 1u;
    else
      hi = m;
  }
  return lo;
}

// Adds v to k ascending colours, each once, in pal (room for 256): the new count, 257 when v would
// be the 257th.
__attribute__((always_inline)) static inline unsigned pal_add(uint16_t *pal, unsigned k, uint16_t v) {
  const unsigned at = pal_find(pal, k, v);
  if (at < k && pal[at] == v) return k;
  if (k == 256u) return 257u;
  memmove(&pal[at + 1u], &pal[at], (k - at) * sizeof *pal);
  pal[at] = v;
  return k + 1u;
}

// The next image's slot, holding `data` (from GFX3D_MALLOC; its own now) and ncol colours or
// IMG_RGB565.
static int img_push(gfx3d_t *g, void *data, int w, int h, uint16_t key, unsigned ncol) {
  gfx3d_image_t *const im = &g->img[g->nimg];
  im->data = data;
  im->w = (uint16_t)w;
  im->h = (uint16_t)h;
  im->key = key;
  im->ncol = (uint16_t)ncol;
  return g->nimg++;
}

// The block of an image of n pixels and k colours (pal, ascending): its indices, each pixel's
// colour's, then the palette. NULL without the memory.
GFX3D_LOAD_FUNC static uint8_t *img_index(const uint16_t *px, size_t n, const uint16_t *pal,
                                          unsigned k) {
  uint8_t *const b = (uint8_t *)GFX3D_MALLOC(IMG_IDX_BYTES(n, k));
  if (!b) return NULL;
  uint16_t last = px[0];
  uint8_t at = (uint8_t)pal_find(pal, k, last);
  for (size_t i = 0; i < n; i++) {
    if (px[i] != last) last = px[i], at = (uint8_t)pal_find(pal, k, last);
    b[i] = at;
  }
  memcpy(b + n + (n & 1u), pal, k * sizeof *pal);
  return b;
}

// The distinct colours of n pixels into pal (room for 256), ascending: how many, 257 for more.
GFX3D_LOAD_FUNC static unsigned img_colours(const uint16_t *px, size_t n, uint16_t *pal) {
  unsigned k = 0;
  for (size_t i = 0; i < n && k <= 256u; i++)
    if (!i || px[i] != px[i - 1]) k = pal_add(pal, k, px[i]);
  return k;
}

static bool img_args(const gfx3d_t *g, int w, int h, const void *pixels) {
  return g && pixels && g->nimg < GFX3D_MAX_IMAGES && w >= 1 && w <= 1024 && h >= 1 && h <= 1024;
}

int gfx3d_image_add(gfx3d_t *g, int w, int h, uint16_t key, const uint16_t *pixels) {
  if (!img_args(g, w, h, pixels)) return -1;
  const size_t n = (size_t)w * (size_t)h;
  uint16_t pal[256];  // the colours, ascending
  const unsigned k = img_colours(pixels, n, pal);
  if (k <= 256u) {
    uint8_t *const b = img_index(pixels, n, pal, k);
    return b ? img_push(g, b, w, h, key, k) : -1;
  }
  uint16_t *const px = (uint16_t *)GFX3D_MALLOC(n * sizeof *px);
  if (!px) return -1;
  memcpy(px, pixels, n * sizeof *px);
  return img_push(g, px, w, h, key, IMG_RGB565);
}

GFX3D_LOAD_FUNC int gfx3d_image_add_indexed(gfx3d_t *g, int w, int h, uint16_t key,
                                            const uint8_t *idx, const uint16_t *pal, int ncol) {
  if (!img_args(g, w, h, idx) || !pal || ncol < 1 || ncol > 256) return -1;
  const size_t n = (size_t)w * (size_t)h;
  // The colours the pixels use, ascending, each once (several entries may share one, some none
  // use): the image gfx3d_image_add makes of the same pixels.
  uint8_t used[256] = {0};
  for (size_t i = 0; i < n; i++) {
    if (idx[i] >= (unsigned)ncol) return -1;
    used[idx[i]] = 1;
  }
  uint16_t sorted[256];
  unsigned k = 0;
  for (int j = 0; j < ncol; j++)
    if (used[j]) k = pal_add(sorted, k, pal[j]);
  uint8_t *const b = (uint8_t *)GFX3D_MALLOC(IMG_IDX_BYTES(n, k));
  if (!b) return -1;
  uint8_t map[256];
  for (int j = 0; j < ncol; j++) map[j] = (uint8_t)pal_find(sorted, k, pal[j]);
  for (size_t i = 0; i < n; i++) b[i] = map[idx[i]];
  memcpy(b + n + (n & 1u), sorted, k * sizeof *sorted);
  return img_push(g, b, w, h, key, k);
}

bool gfx3d_image_resolve(void *ctx, int slot, const uint16_t **data, int *w, int *h,
                         uint16_t *key) {
  const gfx3d_t *g = (const gfx3d_t *)ctx;
  if (!g || slot < 0 || slot >= g->nimg) return false;
  const gfx3d_image_t *im = &g->img[slot];
  if (im->ncol != IMG_RGB565) return false;  // indices only: no RGB565 to hand
  *data = (const uint16_t *)im->data;
  *w = im->w;
  *h = im->h;
  *key = im->key;
  return true;
}

void gfx3d_set_viewport(gfx3d_t *g, int x, int y, int w, int h) {
  g->vx = x;
  g->vy = y;
  g->vw = w;
  g->vh = h;
  update_projection(g);
}

bool gfx3d_set_projection(gfx3d_t *g, float fov_y, float znear, float zfar) {
  if (!(fov_y >= 0.01f && fov_y <= 3.0f) || !(znear > 0.0f) || !(zfar > znear))
    return false;
  g->fov_y = fov_y;
  g->znear = znear;
  g->zfar = zfar;
  update_projection(g);
  return true;
}

// The mirror is a reflected camera. With S the sign change of y and m the reflection in the
// plane, V (m(p) - cam) = V S (p - m(cam)). So with V S in V and m(cam) in cam, every world
// point draws at its reflection, and every path that reads them is mirrored with no test of
// its own: a flat scene pays nothing for it. Only winding has to know. A flat mesh's facing
// comes from its planes and the eye, which come out right; a textured mesh's comes from its
// screen area, which this turns round (process_tmesh, tmesh_cut). The real camera's y is kept,
// not worked back, so that turning the mirror off restores it to the bit.
GFX3D_TEX_FUNC static void camera_negate_y_column(gfx3d_t *g) {
  g->V[1] = -g->V[1];
  g->V[4] = -g->V[4];
  g->V[7] = -g->V[7];
}

__attribute__((noinline)) GFX3D_TEX_FUNC static void camera_reflect(gfx3d_t *g) {
  g->real_cam_y = g->cam[1];
  g->cam[1] = g->mirror_y - g->cam[1];
  camera_negate_y_column(g);
}

GFX3D_TEX_FUNC void gfx3d_set_mirror(gfx3d_t *g, bool on, float plane_y) {
  if (g->mirror) {
    g->cam[1] = g->real_cam_y;
    camera_negate_y_column(g);
  }
  const float y = 2.0f * plane_y;
  g->mirror = on && isfinite(y);
  if (g->mirror) {
    g->mirror_y = y;
    camera_reflect(g);
  }
}

// After V and cam are the real camera's.
__attribute__((noinline)) GFX3D_TEX_FUNC static void camera_moved(gfx3d_t *g, float yaw) {
  g->yaw = yaw;
  if (g->mirror) camera_reflect(g);
}

// Returns true for gfx3d_look_at to tail-call it.
__attribute__((noinline)) GFX3D_TEX_FUNC static bool camera_looked(gfx3d_t *g) {
  camera_moved(g, NAN);  // the sky image finds it in V, if it comes to that
  return true;
}

void gfx3d_set_camera(gfx3d_t *g, const float pos[3], float yaw, float pitch,
                      float roll) {
  float r[9];
  gfx3d_rot_euler(r, yaw, pitch, roll);
  mat_t(g->V, r);
  memcpy(g->cam, pos, sizeof g->cam);
  camera_moved(g, yaw);
}

bool gfx3d_look_at(gfx3d_t *g, const float eye[3], const float target[3],
                   const float up[3]) {
  const float f[3] = {target[0] - eye[0], target[1] - eye[1], target[2] - eye[2]};
  float r[9];
  if (!gfx3d_rot_basis(r, f, up)) return false;
  mat_t(g->V, r);
  memcpy(g->cam, eye, sizeof g->cam);
  return camera_looked(g);
}

bool gfx3d_set_light(gfx3d_t *g, float dx, float dy, float dz, float ambient) {
  float l[3] = {dx, dy, dz};
  if (!norm3(l)) return false;
  memcpy(g->light, l, sizeof l);
  g->ambient = ambient < 0.0f ? 0.0f : ambient > 1.0f ? 1.0f : ambient;
  return true;
}

GFX3D_TEX_FUNC void gfx3d_set_sprite_fog(gfx3d_t *g, bool on) { g->sprite_fog = on; }

void gfx3d_set_fog(gfx3d_t *g, bool on, float fnear, float ffar, uint16_t color) {
  g->fog_on = on && ffar > fnear;
  g->fog_near = fnear;
  g->fog_far = ffar;
  g->fog_color = color;
}

bool gfx3d_set_sky(gfx3d_t *g, const float *angles, const uint16_t *colors,
                   int n) {
  if (n < 0 || n > GFX3D_MAX_SKY_BANDS) return false;
  for (int i = 0; i < n; i++) {
    if (!(angles[i] > -1.5533430f && angles[i] < 1.5533430f)) return false;
    if (i > 0 && !(angles[i] > angles[i - 1])) return false;
  }
  for (int i = 0; i < n; i++) {
    g->sky_angle[i] = angles[i];
    g->sky_color[i] = colors[i];
  }
  g->nsky = n;
  return true;
}

GFX3D_TEX_FUNC bool gfx3d_set_sky_image(gfx3d_t *g, int tex_slot, int horizon_row) {
  if (tex_slot < 0) {
    g->sky_slot1 = 0;
    return true;
  }
  if (tex_slot >= g->ntex || horizon_row < 0 || horizon_row > 1 << g->tex[tex_slot].lg_h)
    return false;
  g->sky_slot1 = (uint8_t)(tex_slot + 1);
  g->sky_row = horizon_row;
  return true;
}

GFX3D_TEX_FUNC void gfx3d_set_sky_rows(gfx3d_t *g, int y0, int y1) {
  g->sky_limited = true;
  g->sky_y0 = y0;
  g->sky_y1 = y1;
}

bool gfx3d_project(const gfx3d_t *g, const float p[3], float *sx, float *sy,
                   float *depth) {
  const float d[3] = {p[0] - g->cam[0], p[1] - g->cam[1], p[2] - g->cam[2]};
  float v[3];
  mat_vec(v, g->V, d);
  const float z = -v[2];
  if (!(z >= g->znear)) return false;
  const float k = g->focal / z;
  *sx = g->cxs + v[0] * k;
  *sy = g->cys - v[1] * k;
  *depth = z;
  return true;
}

const gfx3d_stats_t *gfx3d_get_stats(const gfx3d_t *g) { return &g->stats; }

void gfx3d_begin(gfx3d_t *g, bool clear, uint16_t clear_color) {
  g->clear = clear;
  g->clear_color = clear_color;
  g->nrec = 0;
  g->nfan = 0;
  tier_acquire(g);
  memset(g->used, 0, sizeof g->own_used);
  memset(&g->stats, 0, sizeof g->stats);
  g->has_sprites = false;
}

// ── Scene building ──────────────────────────────────────────────────────────

__attribute__((always_inline)) static inline int bucket_of(float znear, float range, float depth) {
  const float t = (depth - znear) / range;
  if (!(t > 0.0f)) return 0;
  if (t >= 1.0f) return GFX3D_BUCKETS - 1;
  return (int)(sqrtf(t) * (float)(GFX3D_BUCKETS - 1));
}

static inline gfx3d_rec_t *rec_at(const gfx3d_t *g, int i) {
  return i < g->ntrec ? &g->trec[i] : &g->rec[i];
}

// Appends record i to bucket b (submission order is kept within a bucket).
// `kind` is 0 for a flat triangle, else REC_OTHER.
static void link_rec(gfx3d_t *g, int b, int i, uint16_t kind) {
  rec_at(g, i)->next = kind | REC_END;
  gfx3d_bucket_t *const bk = &g->bucket[b];
  uint32_t *const w = &g->used[b >> 5];
  const uint32_t bit = 1u << (b & 31);
  if (!(*w & bit)) {
    *w |= bit;
    bk->head = (uint16_t)i;
  } else {
    gfx3d_rec_t *const last = rec_at(g, bk->tail);
    last->next = (uint16_t)((last->next & REC_OTHER) | i);
  }
  bk->tail = (uint16_t)i;
}

static int new_rec(gfx3d_t *g) {
  if (g->nrec >= g->cap) {
    g->stats.overflow++;
    return -1;
  }
  return g->nrec++;
}

__attribute__((always_inline)) static inline uint16_t rgb565f(float r, float gch, float b) {
  int ri = (int)(r + 0.5f), gi = (int)(gch + 0.5f), bi = (int)(b + 0.5f);
  ri = ri < 0 ? 0 : ri > 31 ? 31 : ri;
  gi = gi < 0 ? 0 : gi > 63 ? 63 : gi;
  bi = bi < 0 ? 0 : bi > 31 ? 31 : bi;
  return (uint16_t)((ri << 11) | (gi << 5) | bi);
}

static uint16_t shade(uint16_t c, float k) {
  return rgb565f((float)((c >> 11) & 31) * k, (float)((c >> 5) & 63) * k,
                 (float)(c & 31) * k);
}

// (fr, fg, fb): the fog colour's channels as floats; range = fog_far - fog_near.
__attribute__((always_inline)) static inline uint16_t fog_mix(float fog_near, float range, float fr,
                                                              float fg, float fb, uint16_t c,
                                                              float depth) {
  float t = (depth - fog_near) / range;
  if (!(t > 0.0f)) return c;
  if (t > 1.0f) t = 1.0f;
  const float r = (float)((c >> 11) & 31), gg = (float)((c >> 5) & 63);
  const float b = (float)(c & 31);
  return rgb565f(r + (fr - r) * t, gg + (fg - gg) * t, b + (fb - b) * t);
}

// True when the sphere (view space) is entirely outside the frustum.
static bool sphere_outside(const gfx3d_t *g, const float c[3], float r,
                           bool background) {
  const float depth = -c[2];
  if (depth + r < g->znear) return true;
  if (!background && depth - r > g->zfar) return true;
  if ((c[0] - depth * g->tan_x) * g->inv_x > r) return true;
  if ((-c[0] - depth * g->tan_x) * g->inv_x > r) return true;
  if ((c[1] - depth * g->tan_y) * g->inv_y > r) return true;
  if ((-c[1] - depth * g->tan_y) * g->inv_y > r) return true;
  return false;
}

__attribute__((weak)) void *gfx3d_sram_scratch(size_t *bytes) {
  (void)bytes;
  return NULL;
}

// Room for one mesh's vertices and sort entries, until process_mesh returns: in
// the lent SRAM when they fit (no XIP cache line touched, and PSRAM's stays
// unallocated), else blocks kept for the next mesh.
__attribute__((always_inline)) static inline bool get_scratch(gfx3d_t *g, int nverts, int norder,
                                                              gfx3d_vert_t **verts,
                                                              gfx3d_order_t **order) {
  const size_t vbytes = sizeof(gfx3d_vert_t) * (size_t)nverts;
  size_t have = 0;
  uint8_t *const sram = (uint8_t *)gfx3d_sram_scratch(&have);
  if (sram && vbytes + sizeof(gfx3d_order_t) * (size_t)norder <= have) {
    *verts = (gfx3d_vert_t *)(void *)sram;
    *order = (gfx3d_order_t *)(void *)(sram + vbytes);
    return true;
  }
  if (nverts > g->vcap) {
    gfx3d_vert_t *v = (gfx3d_vert_t *)GFX3D_MALLOC(vbytes);
    if (!v) return false;
    if (g->verts) GFX3D_FREE(g->verts);
    g->verts = v;
    g->vcap = nverts;
  }
  if (norder > g->ocap) {
    gfx3d_order_t *o =
        (gfx3d_order_t *)GFX3D_MALLOC(sizeof(gfx3d_order_t) * (size_t)norder);
    if (!o) return false;
    if (g->order) GFX3D_FREE(g->order);
    g->order = o;
    g->ocap = norder;
  }
  *verts = g->verts;
  *order = g->order;
  return true;
}

// Clips the view-space triangle (a, b, c) against the near plane and
// projects the result (3 or 4 vertices) into ox/oy. Each crossing is
// interpolated from its inside end, so two triangles sharing the edge get
// the same point.
static int clip_near(const gfx3d_t *g, const float *a, const float *b,
                     const float *c, float *ox, float *oy) {
  const float *in[3] = {a, b, c};
  float p[4][3];
  int n = 0;
  for (int i = 0; i < 3; i++) {
    const float *u = in[i], *w = in[(i + 1) % 3];
    const float du = -u[2] - g->znear, dw = -w[2] - g->znear;  // >= 0: inside
    if (du >= 0.0f) {
      memcpy(p[n], u, sizeof p[0]);
      n++;
    }
    if ((du >= 0.0f) != (dw >= 0.0f)) {
      const float *s = du >= 0.0f ? u : w, *o = du >= 0.0f ? w : u;
      const float ds = du >= 0.0f ? du : dw, dd = du >= 0.0f ? dw : du;
      const float t = ds / (ds - dd);
      for (int k = 0; k < 3; k++) p[n][k] = s[k] + (o[k] - s[k]) * t;
      n++;
    }
  }
  for (int i = 0; i < n; i++) {
    const float k = g->focal / fmaxf(-p[i][2], g->znear);
    ox[i] = g->cxs + p[i][0] * k;
    oy[i] = g->cys - p[i][1] * k;
  }
  return n;
}

__attribute__((always_inline)) static inline bool offscreen(float x0, float x1, float y0, float y1,
                                                            const float *x, const float *y, int n) {
  bool left = true, right = true, top = true, bottom = true;
  for (int i = 0; i < n; i++) {
    if (x[i] >= x0) left = false;
    if (x[i] <= x1) right = false;
    if (y[i] >= y0) top = false;
    if (y[i] <= y1) bottom = false;
  }
  return left || right || top || bottom;
}

static int order_cmp(const void *pa, const void *pb) {
  const gfx3d_order_t *a = (const gfx3d_order_t *)pa, *b = (const gfx3d_order_t *)pb;
  if (a->depth > b->depth) return -1;  // far first
  if (a->depth < b->depth) return 1;
  return (int)a->rec - (int)b->rec;    // then submission order
}

// Files one triangle; false when the scene is full. Its vertices are sorted here,
// once, for the rasteriser; a non-finite one gets zero height, so draws nothing.
static inline bool add_tri(gfx3d_t *g, gfx3d_order_t *order, int *n_one, bool one,
                           int bucket, uint16_t col, float depth, float x0,
                           float y0, float x1, float y1, float x2, float y2) {
  const int ri = new_rec(g);
  if (ri < 0) return false;
  if (!disp_tri_sort(&x0, &y0, &x1, &y1, &x2, &y2)) y0 = y1 = y2 = 0.0f;
  gfx3d_rec_t *const r = rec_at(g, ri);
  r->u.tri.x[0] = x0;
  r->u.tri.y[0] = y0;
  r->u.tri.x[1] = x1;
  r->u.tri.y[1] = y1;
  r->u.tri.x[2] = x2;
  r->u.tri.y[2] = y2;
  r->color = col;
  if (one) {
    order[*n_one].depth = depth;
    order[*n_one].rec = (uint16_t)ri;
    (*n_one)++;
  } else {
    link_rec(g, bucket, ri, 0);
  }
  return true;
}

// Everything the loops read from g, m and xf is a local first: a store through
// a float * could change any float in them, so the compiler would read them
// again from PSRAM on every iteration. Lighting and fog wait for the off-screen
// test, whose triangles keep no colour.
GFX3D_MESH_FUNC static void process_mesh(gfx3d_t *g, const gfx3d_mesh_t *m,
                                         const gfx3d_xform_t *xf, bool bg, float bias, bool one,
                                         float inst_depth) {
  const int nverts = m->nverts, ntris = m->ntris;
  gfx3d_vert_t *vs;
  gfx3d_order_t *order;
  if (!get_scratch(g, nverts, one ? 2 * ntris : 0, &vs, &order)) {
    g->stats.overflow += (uint32_t)ntris;
    return;
  }
  const float zn = g->znear, zf = g->zfar, zrange = zf - zn;
  {
    const float focal = g->focal, cxs = g->cxs, cys = g->cys;
    const float a0 = xf->A[0], a1 = xf->A[1], a2 = xf->A[2];
    const float a3 = xf->A[3], a4 = xf->A[4], a5 = xf->A[5];
    const float a6 = xf->A[6], a7 = xf->A[7], a8 = xf->A[8];
    const float t0 = xf->t[0], t1 = xf->t[1], t2 = xf->t[2];
    const float *p = m->xyz;
    gfx3d_vert_t *v = vs;
    for (int i = 0; i < nverts; i++, p += 3, v++) {
      const float px = p[0], py = p[1], pz = p[2];
      const float x = a0 * px + a1 * py + a2 * pz + t0;
      const float y = a3 * px + a4 * py + a5 * pz + t1;
      const float z = a6 * px + a7 * py + a8 * pz + t2;
      v->x = x;
      v->y = y;
      v->z = z;
      const float depth = -z;
      if (depth >= zn) {
        const float k = focal / depth;
        v->sx = cxs + x * k;
        v->sy = cys - y * k;
      }
    }
  }
  const float ex = xf->eye[0], ey = xf->eye[1], ez = xf->eye[2];
  const float lx = xf->light[0], ly = xf->light[1], lz = xf->light[2];
  const float ambient = g->ambient, diffuse = 1.0f - ambient;
  const float vx0 = (float)g->vx, vx1 = (float)(g->vx + g->vw);
  const float vy0 = (float)g->vy, vy1 = (float)(g->vy + g->vh);
  const bool fog = !bg && g->fog_on;
  const float fog_near = g->fog_near, fog_range = g->fog_far - g->fog_near;
  const uint16_t fc = g->fog_color;
  const float fog_r = (float)((fc >> 11) & 31), fog_g = (float)((fc >> 5) & 63);
  const float fog_b = (float)(fc & 31);
  const float *restrict pl = m->plane;
  const uint16_t *restrict idx = m->idx;
  const uint16_t *restrict colors = m->color;
  const uint8_t *restrict flags = m->flags;
  uint32_t culled = 0, clipped = 0;
  int n_one = 0;
  for (int t = 0; t < ntris; t++, pl += 4, idx += 3) {
    const float n0 = pl[0], n1 = pl[1], n2 = pl[2];
    if (n0 == 0.0f && n1 == 0.0f && n2 == 0.0f) {
      // Zero-area triangle (gfx3d_mesh_finish): never faces the eye, so it
      // never draws, even DOUBLE_SIDED.
      culled++;
      continue;
    }
    const unsigned fl = flags[t];
    const bool front = n0 * ex + n1 * ey + n2 * ez - pl[3] > 0.0f;
    if (!front && !(fl & GFX3D_DOUBLE_SIDED)) {
      culled++;
      continue;
    }
    const gfx3d_vert_t *const va = &vs[idx[0]], *const vb = &vs[idx[1]];
    const gfx3d_vert_t *const vc = &vs[idx[2]];
    const float da = -va->z, db = -vb->z, dc = -vc->z;
    if (da < zn && db < zn && dc < zn) {
      culled++;
      continue;
    }
    if (!bg && da > zf && db > zf && dc > zf) {
      culled++;
      continue;
    }
    float tx[4], ty[4];
    int nv = 3;
    const bool whole = da >= zn && db >= zn && dc >= zn;
    if (whole) {
      const float xa = va->sx, xb = vb->sx, xc = vc->sx;
      const float ya = va->sy, yb = vb->sy, yc = vc->sy;
      if ((!(xa >= vx0) && !(xb >= vx0) && !(xc >= vx0)) ||
          (!(xa <= vx1) && !(xb <= vx1) && !(xc <= vx1)) ||
          (!(ya >= vy0) && !(yb >= vy0) && !(yc >= vy0)) ||
          (!(ya <= vy1) && !(yb <= vy1) && !(yc <= vy1))) {
        culled++;
        continue;
      }
    } else {
      nv = clip_near(g, (const float *)(const void *)va,
                     (const float *)(const void *)vb,
                     (const float *)(const void *)vc, tx, ty);
      clipped++;
      if (offscreen(vx0, vx1, vy0, vy1, tx, ty, nv)) {
        culled++;
        continue;
      }
    }
    uint16_t col = colors[t];
    if (!(fl & GFX3D_UNLIT)) {
      float nl = n0 * lx + n1 * ly + n2 * lz;
      if (!front) nl = -nl;
      col = shade(col, ambient + diffuse * (nl > 0.0f ? nl : 0.0f));
    }
    const float depth = (fmaxf(da, zn) + fmaxf(db, zn) + fmaxf(dc, zn)) * (1.0f / 3.0f);
    if (fog && !(fl & GFX3D_NO_FOG))
      col = fog_mix(fog_near, fog_range, fog_r, fog_g, fog_b, col, depth);
    const int bucket = bg ? BG_BUCKET : bucket_of(zn, zrange, depth + bias);
    if (whole) {
      add_tri(g, order, &n_one, one, bucket, col, depth, va->sx, va->sy, vb->sx,
              vb->sy, vc->sx, vc->sy);
    } else {
      for (int k = 1; k + 1 < nv; k++)
        if (!add_tri(g, order, &n_one, one, bucket, col, depth, tx[0], ty[0],
                     tx[k], ty[k], tx[k + 1], ty[k + 1]))
          break;
    }
  }
  g->stats.culled += culled;
  g->stats.clipped += clipped;
  if (one && n_one > 0) {
    qsort(order, (size_t)n_one, sizeof *order, order_cmp);
    const int b = bucket_of(zn, zrange, inst_depth + bias);
    for (int i = 0; i < n_one; i++) link_rec(g, b, order[i].rec, 0);
  }
}

void gfx3d_xform(const gfx3d_t *g, const float rot[9], const float pos[3],
                 float scale, gfx3d_xform_t *xf) {
  float vr[9], rt[9];
  const float d[3] = {pos[0] - g->cam[0], pos[1] - g->cam[1], pos[2] - g->cam[2]};
  mat_mul(vr, g->V, rot);
  for (int i = 0; i < 9; i++) xf->A[i] = vr[i] * scale;
  mat_vec(xf->t, g->V, d);
  mat_t(rt, rot);
  const float back[3] = {-d[0] / scale, -d[1] / scale, -d[2] / scale};
  mat_vec(xf->eye, rt, back);
  mat_vec(xf->light, rt, g->light);
  xf->scale = scale;
}

void gfx3d_draw_xf(gfx3d_t *g, const gfx3d_mesh_t *m, const gfx3d_xform_t *xf,
                   float bias, bool sort_as_one) {
  g->stats.tris_in += (uint32_t)m->ntris;
  float c[3];
  mat_vec(c, xf->A, m->center);
  c[0] += xf->t[0];
  c[1] += xf->t[1];
  c[2] += xf->t[2];
  if (sphere_outside(g, c, m->radius * xf->scale, false)) {
    g->stats.culled += (uint32_t)m->ntris;
    return;
  }
  process_mesh(g, m, xf, false, bias, sort_as_one, -xf->t[2]);
}

void gfx3d_draw(gfx3d_t *g, const gfx3d_mesh_t *m, const float rot[9],
                const float pos[3], float scale, float bias, bool sort_as_one) {
  gfx3d_xform_t xf;
  gfx3d_xform(g, rot, pos, scale, &xf);
  gfx3d_draw_xf(g, m, &xf, bias, sort_as_one);
}

void gfx3d_draw_background(gfx3d_t *g, const gfx3d_mesh_t *m) {
  g->stats.tris_in += (uint32_t)m->ntris;
  gfx3d_xform_t xf;
  memcpy(xf.A, g->V, sizeof xf.A);
  xf.t[0] = xf.t[1] = xf.t[2] = 0.0f;
  xf.eye[0] = xf.eye[1] = xf.eye[2] = 0.0f;  // the camera sits at the origin
  memcpy(xf.light, g->light, sizeof xf.light);
  float c[3];
  mat_vec(c, xf.A, m->center);
  if (sphere_outside(g, c, m->radius, true)) {
    g->stats.culled += (uint32_t)m->ntris;
    return;
  }
  process_mesh(g, m, &xf, true, 0.0f, false, 0.0f);
}

// Where a sprite's corner may be and still be converted to an int and added to its width,
// which is at most 4096. Any screen is inside this, so anything past it is off the view.
#define SPR_POS_LIMIT 1e9f

// Files n sprites. With ssw == 0 each is its slot's whole image (gfx3d_image_add's, whose
// size is read now); else the one sprite shows (ssx, ssy, ssw, ssh) of whatever the target
// resolves for its slot. Returns how many were filed. Everything it reads from `g` goes
// into locals first: the stores to the records could alias any of it, and each reload
// would be a read from PSRAM. Positions are an app's own numbers: one that is not finite, or
// projects past SPR_POS_LIMIT, counts as culled, as (int) of those would be undefined.
static int file_sprites(gfx3d_t *g, const gfx3d_sprite_t *s, int n, float bias, int ssx, int ssy,
                        int ssw, int ssh) {
  float V[9], cam[3];
  memcpy(V, g->V, sizeof V);
  memcpy(cam, g->cam, sizeof cam);
  const float focal = g->focal, zn = g->znear, zf = g->zfar, zrange = zf - zn;
  const float cxs = g->cxs, cys = g->cys;
  const int vx0 = g->vx, vy0 = g->vy, vx1 = g->vx + g->vw, vy1 = g->vy + g->vh;
  const bool fog = g->sprite_fog && g->fog_on;
  const float fog_near = g->fog_near, fog_range = g->fog_far - g->fog_near;
  gfx3d_rec_t *const rec = g->rec, *const trec = g->trec;
  const int ntrec = g->ntrec, cap = g->cap, nimg = g->nimg;
  uint32_t *const used = g->used;
  gfx3d_bucket_t *const bucket = g->bucket;
  int nrec = g->nrec;
  uint32_t culled = 0, overflow = 0;
  int filed = 0;
  for (int i = 0; i < n; i++) {
    const float size = s[i].size;
    const uint32_t slot = s[i].slot;
    int sw = ssw, sh = ssh;
    if (!(size > 0.0f)) continue;
    if (ssw == 0) {
      if (slot >= (uint32_t)nimg) continue;
      sw = g->img[slot].w;
      sh = g->img[slot].h;
    }
    const float d[3] = {s[i].x - cam[0], s[i].y - cam[1], s[i].z - cam[2]};
    float v[3];
    mat_vec(v, V, d);
    const float depth = -v[2];
    const float k = focal / depth;
    const float h = size * k, w = h * (float)sw / (float)sh;
    const float fx = cxs + v[0] * k - 0.5f * w + 0.5f, fy = cys - v[1] * k - 0.5f * h + 0.5f;
    if (!(depth >= zn) || depth > zf || !(h <= 4096.0f) || !(w <= 4096.0f) ||
        !(fabsf(fx) < SPR_POS_LIMIT) || !(fabsf(fy) < SPR_POS_LIMIT)) {
      culled++;
      continue;
    }
    const int iw = (int)(w + 0.5f), ih = (int)(h + 0.5f);
    const int ix = (int)floorf(fx);
    const int iy = (int)floorf(fy);
    if (iw < 1 || ih < 1 || ix >= vx1 || iy >= vy1 || ix + iw <= vx0 || iy + ih <= vy0) {
      culled++;
      continue;
    }
    if (nrec >= cap) {
      overflow++;
      continue;
    }
    unsigned level = 0;
    if (fog) {
      const float ft = (depth - fog_near) / fog_range;
      level = !(ft > 0.0f) ? 0u : ft >= 1.0f ? 31u : (unsigned)(ft * 31.0f + 0.5f);
    }
    const int ri = nrec++;
    gfx3d_rec_t *const r = ri < ntrec ? &trec[ri] : &rec[ri];
    r->u.spr.x = (int16_t)ix;
    r->u.spr.y = (int16_t)iy;
    r->u.spr.w = (int16_t)iw;
    r->u.spr.h = (int16_t)ih;
    r->u.spr.sx = (int16_t)ssx;
    r->u.spr.sy = (int16_t)ssy;
    r->u.spr.sw = (int16_t)sw;
    r->u.spr.sh = (int16_t)sh;
    r->u.spr.slot = (uint16_t)slot;
    r->u.spr.fog = (uint8_t)level;
    r->u.spr.depth = depth + bias;
    r->color = 0;
    r->next = REC_OTHER | REC_END;
    const int b = bucket_of(zn, zrange, depth + bias);
    gfx3d_bucket_t *const bk = &bucket[b];
    uint32_t *const uw = &used[b >> 5];
    const uint32_t bit = 1u << (b & 31);
    if (!(*uw & bit)) {
      *uw |= bit;
      bk->head = (uint16_t)ri;
    } else {
      const unsigned ti = bk->tail;
      gfx3d_rec_t *const last = ti < (unsigned)ntrec ? &trec[ti] : &rec[ti];
      last->next = (uint16_t)((last->next & REC_OTHER) | ri);
    }
    bk->tail = (uint16_t)ri;
    filed++;
  }
  g->nrec = nrec;
  g->stats.culled += culled;
  g->stats.overflow += overflow;
  return filed;
}

// file_sprites under the mirror. The reflected camera has placed them; what is left is to mark
// the records just filed, as they flip when drawn. Apart, so that file_sprites' loop stays as
// it was for a flat scene's sprites.
__attribute__((noinline)) GFX3D_TEX_FUNC static int file_sprites_flipped(gfx3d_t *g,
                                                                         const gfx3d_sprite_t *s,
                                                                         int n, float bias, int ssx,
                                                                         int ssy, int ssw, int ssh) {
  const int first = g->nrec;
  const int filed = file_sprites(g, s, n, bias, ssx, ssy, ssw, ssh);
  for (int i = first; i < g->nrec; i++) rec_at(g, i)->color = REC_TEX | REC_SPR_FLIP;
  return filed;
}

bool gfx3d_draw_sprite(gfx3d_t *g, int slot, const float pos[3], float size,
                       int sx, int sy, int sw, int sh, float bias) {
  if (slot < 0 || slot > 0xFFFE || sw <= 0 || sh <= 0 || sx < 0 || sy < 0 ||
      sx > 0x7FFF || sy > 0x7FFF || sw > 0x7FFF || sh > 0x7FFF || !(size > 0.0f))
    return false;
  const gfx3d_sprite_t one = {pos[0], pos[1], pos[2], size, (uint32_t)slot};
  const bool filed = (g->mirror ? file_sprites_flipped : file_sprites)(g, &one, 1, bias, sx, sy, sw, sh) == 1;
  g->has_sprites |= filed;
  return filed;
}

GFX3D_TEX_FUNC int gfx3d_draw_sprites(gfx3d_t *g, const gfx3d_sprite_t *s, int n, float bias) {
  if (!s || n <= 0) return 0;
  const int filed = (g->mirror ? file_sprites_flipped : file_sprites)(g, s, n, bias, 0, 0, 0, 0);
  if (filed > 0) g->has_sprites = true;
  return filed;
}

// ── Textured meshes in a scene ──────────────────────────────────────────────

GFX3D_TEX_FUNC static bool tmesh_scene_alloc(gfx3d_t *g) {
  const size_t rec = sizeof(gfx3d_xrec_t) * (size_t)g->cap, fan = sizeof(float[6]) * GFX3D_TM_FANS;
  const size_t scroll = sizeof(float[2]) * GFX3D_MAX_TEXTURES;
  uint8_t *const b = (uint8_t *)GFX3D_MALLOC(rec + fan + scroll + 7u);
  if (!b) return false;
  g->xblock = b;
  g->xrec = (gfx3d_xrec_t *)(void *)(((uintptr_t)b + 7u) & ~(uintptr_t)7u);
  g->fan = (float (*)[6])(void *)(g->xrec + g->cap);
  g->scroll = (float (*)[2])(void *)(g->fan + GFX3D_TM_FANS);
  memset(g->scroll, 0, scroll);
  return true;
}

GFX3D_TEX_FUNC void gfx3d_tex_scroll(gfx3d_t *g, int slot, float du, float dv) {
  if (slot < 0 || slot >= g->ntex || !isfinite(du) || !isfinite(dv)) return;
  if (!g->scroll && !tmesh_scene_alloc(g)) return;
  // Whole repeats would only cost the uv they are added to its low bits. This is exact, as a
  // float and its floor share their bits, and at most 1: the tiniest negative rounds up to it.
  const float fu = du - floorf(du), fv = dv - floorf(dv);
  g->scroll[slot][0] = fu;
  g->scroll[slot][1] = fv;
  g->tex[slot].scrolled = fu != 0.0f || fv != 0.0f;
}

// A record's `color` for this triangle.
__attribute__((always_inline)) static inline uint16_t tmesh_kind(unsigned flags, unsigned slot) {
  return (uint16_t)(REC_TEX | ((flags & GFX3D_TM_BLEND) ? REC_TEX_BLEND : 0u) | slot);
}

// Files a textured record in bucket b, or, inside a gfx3d_draw_tmesh_at call, gathers it with
// its own depth to sort and file at the call's depth.
static inline void tm_link(gfx3d_t *g, int b, int ri, float depth) {
  if (g->at_order && g->at_n < g->at_cap) {
    g->at_order[g->at_n].depth = depth;
    g->at_order[g->at_n].rec = (uint16_t)ri;
    g->at_n++;
    return;
  }
  link_rec(g, b, ri, REC_OTHER);
}

// A triangle the near plane cuts, as clip_near does it and to the same points, so that it
// has the flat path's outline: each crossing is interpolated from its inside end, so two
// triangles sharing the edge get the same one, in position, uv and colour alike. The fan's
// pieces hold their uv in the arena. Not inlined: few triangles a frame come here.
__attribute__((noinline)) GFX3D_TEX_FUNC static void tmesh_cut(gfx3d_t *g, const gfx3d_tmesh_t *m,
                                                               int tri, const gfx3d_tvert_t *va,
                                                               const gfx3d_tvert_t *vb,
                                                               const gfx3d_tvert_t *vc, float bias) {
  const unsigned fl = m->flags[tri], slot = m->tex[tri];
  // No screen position yet to tell which way it faces: < 0 faces the eye, at the origin.
  // A mirror turns the winding round.
  const float ux = vb->x - va->x, uy = vb->y - va->y, uz = vb->z - va->z;
  const float wx = vc->x - va->x, wy = vc->y - va->y, wz = vc->z - va->z;
  float facing = (uy * wz - uz * wy) * va->x + (uz * wx - ux * wz) * va->y +
                 (ux * wy - uy * wx) * va->z;
  if (g->mirror) facing = -facing;
  if ((fl & GFX3D_TM_DOUBLE_SIDED) ? facing == 0.0f : !(facing < 0.0f)) {
    g->stats.culled++;
    return;
  }
  const gfx3d_tvert_t *const in[3] = {va, vb, vc};
  const uint16_t *const idx = &m->idx[3 * tri];
  const float zn = g->znear;
  uint16_t col[3];
  for (int i = 0; i < 3; i++) col[i] = (fl & GFX3D_TM_NO_FOG) ? m->color[idx[i]] : in[i]->color;
  float ox[4], oy[4], oiw[4], ou[4], ov[4];
  uint16_t oc[4];
  int n = 0;
  for (int i = 0; i < 3; i++) {
    const int j = (i + 1) % 3;
    const float du = -in[i]->z - zn, dw = -in[j]->z - zn;  // >= 0: inside
    if (du >= 0.0f) {
      const float *const uv = &m->uv[2 * idx[i]];
      ox[n] = in[i]->sx;
      oy[n] = in[i]->sy;
      oiw[n] = in[i]->iw;
      ou[n] = uv[0];
      ov[n] = uv[1];
      oc[n] = col[i];
      n++;
    }
    if ((du >= 0.0f) != (dw >= 0.0f)) {
      const int si = du >= 0.0f ? i : j, oi = du >= 0.0f ? j : i;
      const gfx3d_tvert_t *const s = in[si], *const o = in[oi];
      const float ds = du >= 0.0f ? du : dw, dd = du >= 0.0f ? dw : du;
      // Limited only where it is inf / inf, beyond any world, as a colour may not be NaN.
      const float t = fminf(fmaxf(ds / (ds - dd), 0.0f), 1.0f);
      const float k = g->focal / fmaxf(-(s->z + (o->z - s->z) * t), zn);
      const float *const us = &m->uv[2 * idx[si]], *const uo = &m->uv[2 * idx[oi]];
      ox[n] = g->cxs + (s->x + (o->x - s->x) * t) * k;
      oy[n] = g->cys - (s->y + (o->y - s->y) * t) * k;
      oiw[n] = k;
      ou[n] = us[0] + (uo[0] - us[0]) * t;
      ov[n] = us[1] + (uo[1] - us[1]) * t;
      const unsigned cs = col[si], co = col[oi];
      const float r0 = (float)(cs >> 11), g0 = (float)((cs >> 5) & 63), b0 = (float)(cs & 31);
      oc[n] = rgb565f(r0 + ((float)(co >> 11) - r0) * t, g0 + ((float)((co >> 5) & 63) - g0) * t,
                      b0 + ((float)(co & 31) - b0) * t);
      n++;
    }
  }
  g->stats.clipped++;
  if (offscreen((float)g->vx, (float)(g->vx + g->vw), (float)g->vy, (float)(g->vy + g->vh), ox, oy,
                n) ||
      (int)slot >= g->ntex) {
    g->stats.culled++;
    return;
  }
  const float depth = (fmaxf(-va->z, zn) + fmaxf(-vb->z, zn) + fmaxf(-vc->z, zn)) * (1.0f / 3.0f);
  const int bucket = bucket_of(zn, g->zfar - zn, depth + bias);
  for (int k = 1; k + 1 < n; k++) {
    if (g->nfan >= GFX3D_TM_FANS) {
      g->stats.overflow++;
      break;
    }
    const int ri = new_rec(g);
    if (ri < 0) break;
    const int v[3] = {0, k, k + 1};
    gfx3d_rec_t *const r = rec_at(g, ri);
    gfx3d_xrec_t *const x = &g->xrec[ri];
    float *const uv = g->fan[g->nfan];
    for (int c = 0; c < 3; c++) {
      r->u.tri.x[c] = ox[v[c]];
      r->u.tri.y[c] = oy[v[c]];
      x->iw[c] = oiw[v[c]];
      x->color[c] = oc[v[c]];
      uv[2 * c] = ou[v[c]];
      uv[2 * c + 1] = ov[v[c]];
    }
    r->color = tmesh_kind(fl, slot);
    x->mesh = NULL;
    x->tri = (uint16_t)g->nfan++;
    tm_link(g, bucket, ri, depth);
  }
}

// As process_mesh: everything the loops read from g and m is a local first. Which way a
// triangle faces comes from its screen area, as a mesh of this kind has no planes.
// at: the call is one unit at at_depth (gfx3d_draw_tmesh_at): its triangles, near-plane pieces
// included (at most two a triangle), sort far to near among themselves and file in at_depth's
// bucket, after what is already there.
GFX3D_TEX_FUNC static void process_tmesh(gfx3d_t *g, const gfx3d_tmesh_t *m, const float a[9],
                                         const float t[3], float bias, bool at, float at_depth) {
  const int nverts = m->nverts, ntris = m->ntris;
  gfx3d_vert_t *scratch;
  gfx3d_order_t *order;
  const size_t vbytes = sizeof(gfx3d_tvert_t) * (size_t)nverts;
  if (!get_scratch(g, (int)((vbytes + sizeof(gfx3d_vert_t) - 1u) / sizeof(gfx3d_vert_t)),
                   at ? 2 * ntris : 0, &scratch, &order)) {
    g->stats.overflow += (uint32_t)ntris;
    return;
  }
  if (at) {
    g->at_order = order;
    g->at_n = 0;
    g->at_cap = 2 * ntris;
  }
  gfx3d_tvert_t *const vs = (gfx3d_tvert_t *)(void *)scratch;
  const float zn = g->znear, zf = g->zfar, zrange = zf - zn;
  {
    const bool fog = g->fog_on;
    const float fog_near = g->fog_near, fog_range = g->fog_far - g->fog_near;
    const uint16_t fc = g->fog_color;
    const float fog_r = (float)((fc >> 11) & 31), fog_g = (float)((fc >> 5) & 63);
    const float fog_b = (float)(fc & 31);
    const float focal = g->focal, cxs = g->cxs, cys = g->cys;
    const float a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3], a4 = a[4], a5 = a[5];
    const float a6 = a[6], a7 = a[7], a8 = a[8], t0 = t[0], t1 = t[1], t2 = t[2];
    const float *p = m->xyz;
    const uint16_t *restrict colors = m->color;
    gfx3d_tvert_t *v = vs;
    for (int i = 0; i < nverts; i++, p += 3, v++) {
      const float px = p[0], py = p[1], pz = p[2];
      const float x = a0 * px + a1 * py + a2 * pz + t0;
      const float y = a3 * px + a4 * py + a5 * pz + t1;
      const float z = a6 * px + a7 * py + a8 * pz + t2;
      v->x = x;
      v->y = y;
      v->z = z;
      const float depth = -z;
      if (depth >= zn) {
        const float k = focal / depth;
        v->sx = cxs + x * k;
        v->sy = cys - y * k;
        v->iw = k;
      }
      const uint16_t c = colors[i];
      v->color = fog ? fog_mix(fog_near, fog_range, fog_r, fog_g, fog_b, c, depth) : c;
    }
  }
  const float vx0 = (float)g->vx, vx1 = (float)(g->vx + g->vw);
  const float vy0 = (float)g->vy, vy1 = (float)(g->vy + g->vh);
  const unsigned ntex = (unsigned)g->ntex;
  const float winding = g->mirror ? -1.0f : 1.0f;
  const uint16_t *restrict idx = m->idx;
  const uint16_t *restrict colors = m->color;
  const uint8_t *restrict tex = m->tex;
  const uint8_t *restrict flags = m->flags;
  gfx3d_xrec_t *const xrec = g->xrec;
  uint32_t culled = 0;
  for (int i = 0; i < ntris; i++, idx += 3) {
    const unsigned ia = idx[0], ib = idx[1], ic = idx[2];
    const gfx3d_tvert_t *const va = &vs[ia], *const vb = &vs[ib], *const vc = &vs[ic];
    const float da = -va->z, db = -vb->z, dc = -vc->z;
    if ((da < zn && db < zn && dc < zn) || (da > zf && db > zf && dc > zf)) {
      culled++;
      continue;
    }
    if (!(da >= zn && db >= zn && dc >= zn)) {
      tmesh_cut(g, m, i, va, vb, vc, bias);
      continue;
    }
    const unsigned fl = flags[i], slot = tex[i];
    const float xa = va->sx, xb = vb->sx, xc = vc->sx, ya = va->sy, yb = vb->sy, yc = vc->sy;
    // Below 0 it faces the eye: screen y runs down, and its front is counter-clockwise.
    const float area = ((xb - xa) * (yc - ya) - (xc - xa) * (yb - ya)) * winding;
    if (((fl & GFX3D_TM_DOUBLE_SIDED) ? area == 0.0f : !(area < 0.0f)) ||
        (!(xa >= vx0) && !(xb >= vx0) && !(xc >= vx0)) ||
        (!(xa <= vx1) && !(xb <= vx1) && !(xc <= vx1)) ||
        (!(ya >= vy0) && !(yb >= vy0) && !(yc >= vy0)) ||
        (!(ya <= vy1) && !(yb <= vy1) && !(yc <= vy1)) || slot >= ntex) {
      culled++;
      continue;
    }
    const int ri = new_rec(g);
    if (ri < 0) continue;
    gfx3d_rec_t *const r = rec_at(g, ri);
    r->u.tri.x[0] = xa;
    r->u.tri.y[0] = ya;
    r->u.tri.x[1] = xb;
    r->u.tri.y[1] = yb;
    r->u.tri.x[2] = xc;
    r->u.tri.y[2] = yc;
    r->color = tmesh_kind(fl, slot);
    gfx3d_xrec_t *const x = &xrec[ri];
    x->iw[0] = va->iw;
    x->iw[1] = vb->iw;
    x->iw[2] = vc->iw;
    x->mesh = m;
    x->tri = (uint16_t)i;
    if (fl & GFX3D_TM_NO_FOG) {
      x->color[0] = colors[ia];
      x->color[1] = colors[ib];
      x->color[2] = colors[ic];
    } else {
      x->color[0] = va->color;
      x->color[1] = vb->color;
      x->color[2] = vc->color;
    }
    const float depth = (da + db + dc) * (1.0f / 3.0f);
    tm_link(g, bucket_of(zn, zrange, depth + bias), ri, depth);
  }
  g->stats.culled += culled;
  if (at) {
    // A cell's mesh is a few triangles: sorted in place here, in RAM, rather than by qsort from
    // flash, whose call costs more than the sort (1 ms a frame over a level's cells on the
    // device). The same order as order_cmp; qsort for a big mesh.
    if (g->at_n <= 32) {
      for (int i = 1; i < g->at_n; i++) {
        const gfx3d_order_t o = order[i];
        int j = i;
        for (; j > 0 && (order[j - 1].depth < o.depth ||
                         (order[j - 1].depth == o.depth && order[j - 1].rec > o.rec)); j--)
          order[j] = order[j - 1];
        order[j] = o;
      }
    } else {
      qsort(order, (size_t)g->at_n, sizeof *order, order_cmp);
    }
    const int b = bucket_of(zn, zrange, at_depth);
    for (int i = 0; i < g->at_n; i++) link_rec(g, b, order[i].rec, REC_OTHER);
    g->at_order = NULL;
  }
}

GFX3D_TEX_FUNC static void draw_tmesh(gfx3d_t *g, const gfx3d_tmesh_t *m, const float rot[9],
                                      const float pos[3], float scale, float bias, bool at,
                                      float at_depth) {
  g->stats.tris_in += (uint32_t)m->ntris;
  float a[9], t[3], c[3];
  if (rot) {
    mat_mul(a, g->V, rot);
  } else {
    memcpy(a, g->V, sizeof a);
  }
  for (int i = 0; i < 9; i++) a[i] *= scale;
  const float d[3] = {pos[0] - g->cam[0], pos[1] - g->cam[1], pos[2] - g->cam[2]};
  mat_vec(t, g->V, d);
  mat_vec(c, a, m->center);
  c[0] += t[0];
  c[1] += t[1];
  c[2] += t[2];
  if (sphere_outside(g, c, m->radius * fabsf(scale), false)) {
    g->stats.culled += (uint32_t)m->ntris;
    return;
  }
  if (!g->xrec && !tmesh_scene_alloc(g)) {
    g->stats.overflow += (uint32_t)m->ntris;
    return;
  }
  process_tmesh(g, m, a, t, bias, at, at_depth);
}

GFX3D_TEX_FUNC void gfx3d_draw_tmesh(gfx3d_t *g, const gfx3d_tmesh_t *m, const float rot[9],
                                     const float pos[3], float scale, float bias) {
  draw_tmesh(g, m, rot, pos, scale, bias, false, 0.0f);
}

GFX3D_TEX_FUNC void gfx3d_draw_tmesh_at(gfx3d_t *g, const gfx3d_tmesh_t *m, const float rot[9],
                                        const float pos[3], float scale, float depth) {
  draw_tmesh(g, m, rot, pos, scale, 0.0f, true, depth);
}

// ── Rasterisation ───────────────────────────────────────────────────────────

static void fill_rect(const gfx3d_target_t *t, const disp_clip_t *c, uint16_t v) {
  const int x0 = c->x0, x1 = c->x1, y1 = c->y1;
  uint16_t *const fb = t->fb;
  const int stride = t->stride;
  for (int y = c->y0; y <= y1; y++) disp_span16(fb + (size_t)y * stride, x0, x1, v);
}

// Smallest integer >= v (strict: > v), clamped to [lo, hi].
static int first_px(float v, bool strict, int lo, int hi) {
  if (!(v > (float)lo - 1.0f)) return lo;
  if (v >= (float)hi) return hi;
  int p = (int)ceilf(v);
  if (strict && (float)p == v) p++;
  return p < lo ? lo : p > hi ? hi : p;
}

// Colour bands parallel to the horizon. h(X, Y) = A*X + B*Y + C is the signed
// pixel distance of the pixel centre (X, Y) from the horizon line (positive
// towards the sky); band i begins where h >= focal * tan(angle[i]). Exact at
// the horizon, an approximation for other angles away from the centre.
__attribute__((always_inline)) static inline void fill_sky(const gfx3d_t *g, const gfx3d_target_t *t,
                                                            const disp_clip_t *c) {
  const int n = g->nsky;
  uint16_t col[GFX3D_MAX_SKY_BANDS];
  float th[GFX3D_MAX_SKY_BANDS];
  for (int i = 0; i < n; i++) {
    col[i] = disp_px(g->sky_color[i], t->swap);
    th[i] = g->focal * tanf(g->sky_angle[i]);
  }
  const float ux = g->V[1], uy = g->V[4], uz = g->V[7];  // world up, view space
  const float nrm = sqrtf(ux * ux + uy * uy);
  if (nrm < 1e-6f) {  // looking straight up or down: one band everywhere
    fill_rect(t, c, col[uz < 0.0f ? n - 1 : 0]);
    return;
  }
  const float A = ux / nrm, B = -uy / nrm;
  const float C = (-ux * g->cxs + uy * g->cys - uz * g->focal) / nrm;
  const int cx0 = c->x0, cx1 = c->x1, cy1 = c->y1;
  uint16_t *const fb = t->fb;
  const int stride = t->stride;
  for (int y = c->y0; y <= cy1; y++) {
    uint16_t *row = fb + (size_t)y * stride;
    const float h0 = B * ((float)y + 0.5f) + C;  // h = A*(px + 0.5) + h0
    int x = cx0, b = 0;
    const float hx = A * ((float)x + 0.5f) + h0;
    while (b + 1 < n && hx >= th[b + 1]) b++;
    while (x <= cx1) {
      int end = cx1 + 1, nb = b;
      if (A > 0.0f && b + 1 < n) {  // h rises: band b+1 from h >= th[b+1]
        end = first_px((th[b + 1] - h0) / A - 0.5f, false, x, cx1 + 1);
        nb = b + 1;
      } else if (A < 0.0f && b > 0) {  // h falls: band b-1 once h < th[b]
        end = first_px((th[b] - h0) / A - 0.5f, true, x, cx1 + 1);
        nb = b - 1;
      }
      if (end > x) {
        disp_span16(row, x, end - 1, col[b]);
        x = end;
      }
      if (nb == b) break;
      b = nb;
    }
  }
}

#include "gfx3d_tex.h"

// Mip `level` of a texture (past the last: the last).
GFX3D_TEX_FUNC static const uint16_t *tex_level(const gfx3d_tex_t *t, int level, int *lw, int *lh) {
  if (level > t->nmips - 1) level = t->nmips - 1;
  const uint16_t *px = t->px;
  int w = t->lg_w, h = t->lg_h;
  for (int k = 0; k < level; k++, w--, h--) px += (size_t)1u << (w + h);
  *lw = w;
  *lh = h;
  return px;
}

// A triangle's mip, from its texels per pixel along its longest edge on screen: level 0
// below TEX_MIP_RATIO, then one more per doubling. Squared, to spare the two roots, so
// each level is four times the last.
__attribute__((always_inline)) static inline int tex_mip(const gfx3d_tex_t *t, const tex_vert_t *v) {
  const int last = t->nmips - 1;
  if (last <= 0) return 0;
  const float e0x = v[1].x - v[0].x, e0y = v[1].y - v[0].y;
  const float e1x = v[2].x - v[1].x, e1y = v[2].y - v[1].y;
  const float e2x = v[0].x - v[2].x, e2y = v[0].y - v[2].y;
  const float l0 = e0x * e0x + e0y * e0y, l1 = e1x * e1x + e1y * e1y, l2 = e2x * e2x + e2y * e2y;
  const tex_vert_t *p = &v[0], *q = &v[1];
  float len = l0;
  if (l1 > len) {
    len = l1;
    p = &v[1];
    q = &v[2];
  }
  if (l2 > len) {
    len = l2;
    p = &v[2];
    q = &v[0];
  }
  const float du = (q->u - p->u) * (float)(1 << t->lg_w), dv = (q->v - p->v) * (float)(1 << t->lg_h);
  const float texels = du * du + dv * dv;
  float limit = len * (TEX_MIP_RATIO * TEX_MIP_RATIO);
  int level = 0;
  while (level < last && texels >= limit) {
    level++;
    limit *= 4.0f;
  }
  return level;
}

// What a core's raster counts into: the scene's stats for the first rows, or s_par_stats for
// the rows gfx3d_end hands the second core, whichever core draws them (par_band), of which
// gfx3d_end keeps only the pixels: the rest are counted for every record by both.
static gfx3d_stats_t s_par_stats;
static gfx3d_stats_t *s_stats_to[2];
#define RSTAT(g, field) (s_stats_to[GFX3D_CORE_ID()] ? s_stats_to[GFX3D_CORE_ID()] : &(g)->stats)->field

// The scene's columns, which a textured triangle's attributes start from whatever part of them
// a core draws (tex_tri): gfx3d_end's clip.
static int s_ref_x0, s_ref_x1;

// The vertices tex_tri reads, a core's own: in SRAM on the device, where the stack is PSRAM.
static tex_vert_t s_tex_verts[2][3];

// A textured record: everything is read here, once, and the rest is tex_tri's.
__attribute__((noinline)) GFX3D_TEX_FUNC static void raster_tex_tri(gfx3d_t *g, const gfx3d_target_t *t,
                                                                    const disp_clip_t *c,
                                                                    const gfx3d_rec_t *r) {
  // A triangle wholly above or below the rows (the other core's, when gfx3d_end splits them),
  // before its vertices' lines are read.
  const float ylo = fminf(fminf(r->u.tri.y[0], r->u.tri.y[1]), r->u.tri.y[2]);
  const float yhi = fmaxf(fmaxf(r->u.tri.y[0], r->u.tri.y[1]), r->u.tri.y[2]);
  const float xlo = fminf(fminf(r->u.tri.x[0], r->u.tri.x[1]), r->u.tri.x[2]);
  const float xhi = fmaxf(fmaxf(r->u.tri.x[0], r->u.tri.x[1]), r->u.tri.x[2]);
  if (ylo > (float)c->y1 + 1.0f || yhi < (float)c->y0 || xlo > (float)c->x1 + 1.0f ||
      xhi < (float)c->x0) {
    RSTAT(g, drawn)++;
    return;
  }
  const unsigned kind = r->color;
  const size_t in_tier = (uintptr_t)r - (uintptr_t)g->trec;
  const size_t i = in_tier < (size_t)g->ntrec * sizeof *r ? in_tier / sizeof *r : (size_t)(r - g->rec);
  const gfx3d_xrec_t *const x = &g->xrec[i];
  const gfx3d_tmesh_t *const m = x->mesh;
  tex_vert_t *const v = s_tex_verts[GFX3D_CORE_ID()];
  if (m) {
    const uint16_t *const idx = &m->idx[3u * x->tri];
    const float *const uv = m->uv;
    for (int k = 0; k < 3; k++) {
      const float *const p = &uv[2u * idx[k]];
      v[k].u = p[0];
      v[k].v = p[1];
    }
  } else {
    const float *const p = g->fan[x->tri];
    for (int k = 0; k < 3; k++) {
      v[k].u = p[2 * k];
      v[k].v = p[2 * k + 1];
    }
  }
  for (int k = 0; k < 3; k++) {
    v[k].x = r->u.tri.x[k];
    v[k].y = r->u.tri.y[k];
    v[k].iw = x->iw[k];
    v[k].color = x->color[k];
  }
  const gfx3d_tex_t *const tx = &g->tex[kind & REC_TEX_SLOT];
  if (tx->scrolled) {  // a line of PSRAM only for what moves
    const float su = g->scroll[kind & REC_TEX_SLOT][0], sv = g->scroll[kind & REC_TEX_SLOT][1];
    for (int k = 0; k < 3; k++) {
      v[k].u += su;
      v[k].v += sv;
    }
  }
  int lw, lh;
  const uint16_t *const px = tex_level(tx, tex_mip(tx, v), &lw, &lh);
  RSTAT(g, pixels) += tex_tri(t->fb, t->stride, c->x0, c->y0, c->x1, c->y1, s_ref_x0, s_ref_x1,
                              &v[0], &v[1], &v[2], px,
                             lw, lh, (kind & REC_TEX_BLEND) != 0, t->swap);
  RSTAT(g, drawn)++;
}

// What a sprite's fill keeps at the start of the SRAM a draw call borrows for its vertices
// (gfx3d_sram_scratch), for one gfx3d_end (nothing else runs until it returns): the fog's tables
// (disp_fog_lut), one per level 1..31 at s_fog_lut[(level - 1) * DISP_FOG_LUT_LEN], each made the
// first time gfx3d_end meets its level; then a magnified keyed sprite's runs (disp_scaled_keyed),
// of which a 320-pixel row has at most 160; then the palettes of the images drawn from their
// indices (spr_pals_t). Without that block (s_fog_lut NULL) a sprite's pixels are mixed one by
// one, to the same values, every row is sampled, and an image of indices is read through its own
// palette (raster_sprite_own).
#define FOG_LUT_BYTES (31u * DISP_FOG_LUT_LEN * sizeof(uint16_t))
#define SPR_RUNS 160
#define SPR_PALS_AT (FOG_LUT_BYTES + SPR_RUNS * sizeof(disp_run_t))
// The palettes' room: what the firmware's block has left before gfx3d_end's stack, rounded so that
// gfx3d_end's two tests of the block's size stay one instruction each.
#define SPR_PALS_BYTES 7168u
#define SPR_LENT_BYTES (SPR_PALS_AT + SPR_PALS_BYTES)
static uint16_t *s_fog_lut;
static uint32_t s_fog_made;  // bit l: level l's table is made; bit 0: spr_pals_t is set up
// Each core's runs: the first's after the fog's tables, the second's on its own stack (par_band).
static disp_run_t *s_runs[2];
// Both cores may want a table or a palette made at once: one makes it, under this, and sets
// what says it is made (s_fog_made's bit, the palette's entry) only after it, so that a look
// without the lock sees either nothing made or all of it.
static uint32_t s_make_lock;
__attribute__((always_inline)) static inline void make_lock(void) {
  while (__atomic_exchange_n(&s_make_lock, 1u, __ATOMIC_ACQUIRE)) {
  }
}
__attribute__((always_inline)) static inline void make_unlock(void) {
  __atomic_store_n(&s_make_lock, 0u, __ATOMIC_RELEASE);
}

// Each image's palette for this gfx3d_end, made the first time a sprite of it is drawn from its
// indices (spr_palette): at[2 * slot] in the target's byte order (the plain blits), at[2 * slot + 1]
// in host order (the fogged ones look it up in the fog's tables). An entry is where it starts in
// pal, or SPR_PAL_NONE (not made) or SPR_PAL_FULL (no room: drawn through the image's own palette,
// raster_sprite_own); pal[at] is the key's index (256: none) and the colours follow.
#define SPR_PAL_NONE 0xFFFFu
#define SPR_PAL_FULL 0xFFFEu
typedef struct {
  uint16_t at[2 * GFX3D_MAX_IMAGES];
  uint16_t used;
  uint16_t pal[(SPR_PALS_BYTES - (2 * GFX3D_MAX_IMAGES + 1) * sizeof(uint16_t)) / sizeof(uint16_t)];
} spr_pals_t;
_Static_assert(sizeof(spr_pals_t) <= SPR_PALS_BYTES, "the palettes fit their room");
_Static_assert(SPR_PALS_AT % 4 == 0, "the palettes follow the runs, aligned");
_Static_assert(sizeof(((spr_pals_t *)0)->pal) / 2 < SPR_PAL_FULL, "an entry never reads as a mark");

#ifdef GFX3D_TEST
int gfx3d_test_idx_sprites, gfx3d_test_idx_no_room, gfx3d_test_idx_own;
int gfx3d_test_idx_by_slot[GFX3D_MAX_IMAGES];
#endif

// Level `level`'s table for this gfx3d_end, or NULL.
GFX3D_SPRITE_AUX static const uint16_t *fog_table(const gfx3d_t *g, unsigned level, bool swap) {
  if (!s_fog_lut) return NULL;
  uint16_t *const lut = s_fog_lut + (size_t)(level - 1u) * DISP_FOG_LUT_LEN;
  if (!(__atomic_load_n(&s_fog_made, __ATOMIC_ACQUIRE) & (1u << level))) {
    make_lock();
    if (!(s_fog_made & (1u << level))) {
      disp_fog_lut(lut, g->fog_color, level, swap);
      __atomic_fetch_or(&s_fog_made, 1u << level, __ATOMIC_RELEASE);
    }
    make_unlock();
  }
  return lut;
}

// The index of an image's key in its palette, or 256 for none (no key, or one the image never uses).
__attribute__((always_inline)) static inline unsigned img_key_index(const gfx3d_image_t *im,
                                                                    const uint16_t *pal) {
  const unsigned n = im->ncol, k = pal_find(pal, n, im->key);
  return im->key && k < n && pal[k] == im->key ? k : 256u;
}

// Image `slot`'s palette in spr_pals_t for this gfx3d_end, in host order or the target's, made now
// (an image of indices: ncol is not IMG_RGB565): [0] is the key's index, 256 for none, and the
// colours follow. NULL for a palette that finds no room.
GFX3D_LOAD_FUNC static const uint16_t *spr_palette_make(gfx3d_t *g, unsigned slot, bool host,
                                                        bool swap) {
  spr_pals_t *const p = (spr_pals_t *)(void *)((uint8_t *)s_fog_lut + SPR_PALS_AT);
  make_lock();
  if (!(s_fog_made & 1u)) {
    memset(p->at, 0xFF, sizeof p->at);  // SPR_PAL_NONE
    p->used = 0;
    __atomic_fetch_or(&s_fog_made, 1u, __ATOMIC_RELEASE);
  }
  uint16_t *const at = &p->at[2u * slot + host];
  if (*at == SPR_PAL_NONE) {
    const gfx3d_image_t *const im = &g->img[slot];
    const unsigned n = im->ncol;
    if (p->used + 1u + n > sizeof p->pal / sizeof p->pal[0]) {
      __atomic_store_n(at, (uint16_t)SPR_PAL_FULL, __ATOMIC_RELEASE);
    } else {
      uint16_t *const d = &p->pal[p->used];
      const uint16_t *const src = img_pal(im);
      d[0] = (uint16_t)img_key_index(im, src);
      for (unsigned i = 0; i < n; i++) d[1u + i] = host ? src[i] : disp_px(src[i], swap);
      __atomic_store_n(at, p->used, __ATOMIC_RELEASE);
      p->used = (uint16_t)(p->used + 1u + n);
    }
  }
  const unsigned made = *at;
  make_unlock();
  if (made == SPR_PAL_FULL) {
#ifdef GFX3D_TEST
    gfx3d_test_idx_no_room++;
#endif
    return NULL;
  }
  return &p->pal[made];
}

// The same, in line where it is made already: every sprite but the first of its image asks.
__attribute__((always_inline)) static inline const uint16_t *spr_palette(gfx3d_t *g, unsigned slot,
                                                                         bool host, bool swap) {
  if (__atomic_load_n(&s_fog_made, __ATOMIC_ACQUIRE) & 1u) {
    const spr_pals_t *const p = (const spr_pals_t *)(void *)((uint8_t *)s_fog_lut + SPR_PALS_AT);
    const unsigned at = __atomic_load_n(&p->at[2u * slot + host], __ATOMIC_ACQUIRE);
    if (at < SPR_PAL_FULL) return &p->pal[at];
  }
  return spr_palette_make(g, slot, host, swap);
}

// A sprite of an image of palette indices with no palette made for it in the lent block (no block,
// no room left there, or another context's image): through the image's own palette, in host order,
// each colour put in the target's byte order, or into the fog's tables, or mixed into the fog, as
// it is drawn. The pixels and return of the RGB565 blits raster_sprite would call (disp_idx_px).
// Cold, out of line: on the device the lent block is nearly always there and has room.
GFX3D_SPRITE_OWN static uint32_t raster_sprite_own(const gfx3d_image_t *im, const gfx3d_target_t *t,
                                                  const disp_clip_t *c, int x, int y, int sx,
                                                  int sy, int sw, int sh, int w, int h,
                                                  const uint16_t *lut, uint16_t fogc,
                                                  unsigned level) {
  const uint8_t *const ix = img_idx(im);
  const uint16_t *const pal = img_pal(im);
  const unsigned kidx = img_key_index(im, pal);
  const int iw = im->w;
  const bool swap = t->swap;
#ifdef GFX3D_TEST
  gfx3d_test_idx_own++;
#endif
  // Replayed where the RGB565 path replays: keyed, magnified, with the block.
  disp_run_t *const runs = im->key && h > sh && s_fog_lut ? s_runs[GFX3D_CORE_ID()] : NULL;
  if (lut)
    return runs ? disp_blit_scaled_rect_idx_lut_runs(t->fb, t->stride, c, x, y, ix, iw, sx, sy, sw,
                                                     sh, w, h, kidx, pal, lut, runs, SPR_RUNS)
                : disp_blit_scaled_rect_idx_lut(t->fb, t->stride, c, x, y, ix, iw, sx, sy, sw, sh, w,
                                                h, kidx, pal, lut);
  if (runs)
    return level ? disp_scaled_keyed_idx(t->fb, t->stride, c, x, y, ix, iw, sx, sy, sw, sh, w, h,
                                         kidx, pal, DISP_IDX_FOG, NULL, swap, fogc, level, runs,
                                         SPR_RUNS)
                 : disp_scaled_keyed_idx(t->fb, t->stride, c, x, y, ix, iw, sx, sy, sw, sh, w, h,
                                         kidx, pal, DISP_IDX_SWAP, NULL, swap, 0, 0, runs, SPR_RUNS);
  return level ? disp_scaled_idx(t->fb, t->stride, c, x, y, ix, iw, sx, sy, sw, sh, w, h, kidx, pal,
                                 DISP_IDX_FOG, NULL, swap, fogc, level)
               : disp_scaled_idx(t->fb, t->stride, c, x, y, ix, iw, sx, sy, sw, sh, w, h, kidx, pal,
                                 DISP_IDX_SWAP, NULL, swap, 0, 0);
}

// A sprite record. The one-texel and 2 x 2 ones, which are most of a valley's, skip the
// blitter's setup: the pixels are the ones it would make, sampled the same way.
// pixels counts what the call covers inside the clip, the keyed ones too.
GFX3D_SPRITE_FUNC static void raster_sprite(gfx3d_t *g, const gfx3d_target_t *t,
                                            const disp_clip_t *c, const gfx3d_rec_t *r) {
  const unsigned slot = r->u.spr.slot;
  const uint16_t *data;
  int iw, ih;
  uint16_t key;
  // A context's own image (the target's function is gfx3d_image_resolve) is read here, as it is
  // held: im is set for one of palette indices, which has no RGB565 pixels (data NULL).
  const gfx3d_image_t *im = NULL;
  if (t->sprite == gfx3d_image_resolve) {
    const gfx3d_t *const ig = (const gfx3d_t *)t->ud;
    if (!ig || slot >= (unsigned)ig->nimg) return;
    const gfx3d_image_t *const own = &ig->img[slot];
    iw = own->w;
    ih = own->h;
    key = own->key;
    data = own->ncol == IMG_RGB565 ? (const uint16_t *)own->data : NULL;
    if (!data) im = own;
  } else if (!t->sprite || !t->sprite(t->ud, (int)slot, &data, &iw, &ih, &key)) {
    return;
  }
  const int sw = r->u.spr.sw, sh = r->u.spr.sh;
  if (r->u.spr.sx + sw > iw || r->u.spr.sy + sh > ih) return;  // the image is smaller than when it was queued
  const int x = r->u.spr.x, y = r->u.spr.y, w = r->u.spr.w, h = r->u.spr.h;
  // Shrunk, a pixel samples the middle of the k = sw / w texels it stands for rather than
  // the first: a far sprite of a pixel or two shows its middle, not its corner (most often
  // the key, so it went out and came back as its size changed), and a shrinking one stays
  // centred. Every sample stays in the rect, as floor(k / 2) < ceil(k) for k >= 1; grown,
  // the offset is 0.
  const int sx = r->u.spr.sx + sw / (2 * w), sy = r->u.spr.sy + sh / (2 * h);
  RSTAT(g, sprites)++;
  // The other core's part, when gfx3d_end splits the scene.
  if (y > c->y1 || y + h <= c->y0 || x > c->x1 || x + w <= c->x0) return;
  const unsigned level = r->u.spr.fog;
  const uint16_t fogc = g->fog_color;
  const uint16_t *const lut = level ? fog_table(g, level, t->swap) : NULL;
  if (w <= 2 && h <= 2) {
    // Destination (dx, dy) samples source (sx + dx * sw / w, sy + dy * sh / h); with w, h
    // at most 2, dx * sw / w is 0 or sw / 2.
    const int colx[2] = {0, sw / 2}, rowy[2] = {0, sh / 2};
    const uint8_t *const tix = im ? img_idx(im) : NULL;
    const uint16_t *const tpal = im ? img_pal(im) : NULL;
    uint32_t covered = 0;
    for (int dy = 0; dy < h; dy++) {
      const int py = y + dy;
      if (py < c->y0 || py > c->y1) continue;
      const size_t at = (size_t)(sy + rowy[dy]) * (size_t)iw + (size_t)sx;
      for (int dx = 0; dx < w; dx++) {
        const int px = x + dx;
        if (px < c->x0 || px > c->x1) continue;
        covered++;
        const uint16_t v = tix ? tpal[tix[at + colx[dx]]] : data[at + colx[dx]];
        if (key && v == key) continue;
        t->fb[(ptrdiff_t)py * t->stride + px] =
            lut     ? disp_fog_lut_px(lut, v)
            : level ? disp_px(disp_fog_px(v, fogc, level), t->swap)
                    : disp_px(v, t->swap);
      }
    }
    RSTAT(g, pixels) += covered;
    return;
  }
  // An image of palette indices: through its palette made for this gfx3d_end in the lent block, a
  // byte a texel, to the pixels its RGB565 drew; or, with no block, no room left in it or another
  // context's image, through its own palette (raster_sprite_own).
  if (im) {
    const uint16_t *const pal =
        s_fog_lut && im == &g->img[slot] ? spr_palette(g, slot, lut != NULL, t->swap) : NULL;
    const uint8_t *const ix = img_idx(im);
    if (!pal) {
      RSTAT(g, pixels) += raster_sprite_own(im, t, c, x, y, sx, sy, sw, sh, w, h, lut, fogc, level);
      return;
    }
    const unsigned kidx = pal[0];
#ifdef GFX3D_TEST
    gfx3d_test_idx_sprites++;
    gfx3d_test_idx_by_slot[slot]++;
#endif
    if (key && h > sh) {  // replayed, as below
      disp_run_t *const runs = s_runs[GFX3D_CORE_ID()];
      RSTAT(g, pixels) += lut ? disp_blit_scaled_rect_idx_lut_runs(t->fb, t->stride, c, x, y, ix, iw,
                                                                  sx, sy, sw, sh, w, h, kidx,
                                                                  pal + 1, lut, runs, SPR_RUNS)
                             : disp_blit_scaled_rect_idx_runs(t->fb, t->stride, c, x, y, ix, iw, sx,
                                                              sy, sw, sh, w, h, kidx, pal + 1,
                                                              runs, SPR_RUNS);
    } else {
      RSTAT(g, pixels) += lut ? disp_blit_scaled_rect_idx_lut(t->fb, t->stride, c, x, y, ix, iw, sx,
                                                             sy, sw, sh, w, h, kidx, pal + 1, lut)
                             : disp_blit_scaled_rect_idx(t->fb, t->stride, c, x, y, ix, iw, sx, sy,
                                                         sw, sh, w, h, kidx, pal + 1);
    }
    return;
  }
  // A keyed sprite taller on screen than its source part repeats source rows: those replay the
  // row above's runs, kept after the fog's tables (with the tables, so lut is set when level is).
  disp_run_t *const runs = key && h > sh && s_fog_lut ? s_runs[GFX3D_CORE_ID()] : NULL;
  if (runs) {
    RSTAT(g, pixels) +=
        lut ? disp_blit_scaled_rect_lut_runs(t->fb, t->stride, c, x, y, data, iw, sx, sy, sw, sh, w,
                                             h, key, lut, runs, SPR_RUNS)
            : disp_blit_scaled_rect_keyed(t->fb, t->stride, c, x, y, data, iw, sx, sy, sw, sh, w, h,
                                          key, t->swap, runs, SPR_RUNS);
    return;
  }
  RSTAT(g, pixels) += lut     ? disp_blit_scaled_rect_lut(t->fb, t->stride, c, x, y, data, iw, sx,
                                                         sy, sw, sh, w, h, key, lut)
                     : level ? disp_blit_scaled_rect_fog(t->fb, t->stride, c, x, y, data, iw, sx,
                                                         sy, sw, sh, w, h, key, t->swap, fogc, level)
                             : disp_blit_scaled_rect(t->fb, t->stride, c, x, y, data, iw, sx, sy,
                                                     sw, sh, w, h, key, t->swap);
}

// A mirrored sprite: raster_sprite's own picture the other way up, whichever path it takes,
// as it is handed the screen from the clip's last row upwards. Row 0 of that view is that row,
// so every pointer stays in the clip, and the sprite's first row in the view is its last on
// screen. Costs a copy on the stack, and few sprites are mirrored.
__attribute__((noinline)) GFX3D_TEX_FUNC static void raster_sprite_flipped(gfx3d_t *g,
                                                                           const gfx3d_target_t *t,
                                                                           const disp_clip_t *c,
                                                                           const gfx3d_rec_t *r) {
  gfx3d_target_t up = *t;
  up.fb = t->fb + (ptrdiff_t)c->y1 * t->stride;
  up.stride = -t->stride;
  const disp_clip_t view = {c->x0, 0, c->x1, c->y1 - c->y0};
  gfx3d_rec_t turned = *r;
  turned.u.spr.y = (int16_t)(c->y1 - (r->u.spr.y + r->u.spr.h - 1));
  raster_sprite(g, &up, &view, &turned);
}

// REC_TEX's two kinds. Two tail calls, as raster_tex_tri's frame is big for a sprite to pay.
__attribute__((noinline)) GFX3D_TEX_FUNC static void raster_tex(gfx3d_t *g, const gfx3d_target_t *t,
                                                                const disp_clip_t *c,
                                                                const gfx3d_rec_t *r) {
  if (r->color & REC_SPR_FLIP)
    raster_sprite_flipped(g, t, c, r);
  else
    raster_tex_tri(g, t, c, r);
}

// A record that is no flat triangle: two tail calls, so no frame of its own.
__attribute__((noinline)) static void raster_other(gfx3d_t *g, const gfx3d_target_t *t,
                                                   const disp_clip_t *c,
                                                   const gfx3d_rec_t *r) {
  if (r->color & REC_TEX)
    raster_tex(g, t, c, r);
  else
    raster_sprite(g, t, c, r);
}

// A sprite record: one with REC_OTHER whose colour is 0, or a mirrored one's mark.
__attribute__((always_inline)) static inline bool rec_is_sprite(const gfx3d_rec_t *r) {
  return (r->next & REC_OTHER) && (r->color == 0 || (r->color & REC_SPR_FLIP));
}

// The most sprites in a row of a bucket that are drawn sorted; a longer row's rest follow in
// the order they were filed.
#define SPR_SORT_RUN 48

// A bucket's sprites that follow one another, from record i (a sprite whose next is a sprite),
// drawn far to near by their own depth rather than in the order they were filed: two that
// overlap and share a bucket would otherwise swap over, a frame, as the boundary between two
// buckets passed between them. Sorted stably (insertion), so equal depths keep their order.
// Returns the record after the row.
__attribute__((noinline)) GFX3D_TEX_FUNC static uint32_t raster_sprite_run(gfx3d_t *g,
                                                                           const gfx3d_target_t *t,
                                                                           const disp_clip_t *c,
                                                                           uint32_t i) {
  const gfx3d_rec_t *const rec = g->rec, *const trec = g->trec;
  const uint32_t ntrec = (uint32_t)g->ntrec;
  const gfx3d_rec_t *run[SPR_SORT_RUN];
  int n = 0;
  while (i != REC_END && n < SPR_SORT_RUN) {
    const gfx3d_rec_t *const r = i < ntrec ? &trec[i] : &rec[i];
    if (!rec_is_sprite(r)) break;
    const float d = r->u.spr.depth;
    int k = n++;
    while (k > 0 && run[k - 1]->u.spr.depth < d) {  // nearer ones move after it
      run[k] = run[k - 1];
      k--;
    }
    run[k] = r;
    i = r->next & ~REC_OTHER;
  }
  for (int k = 0; k < n; k++) raster_other(g, t, c, run[k]);
  return i;
}

// Every record, the background bucket then far to near. Only the buckets in use
// are looked at (of 1025, a frame has a few hundred).
GFX3D_RAM_FUNC static void raster_scene(gfx3d_t *g, const gfx3d_target_t *t,
                                        const disp_clip_t *c) {
  const gfx3d_rec_t *const rec = g->rec, *const trec = g->trec;
  const uint32_t ntrec = (uint32_t)g->ntrec;
  const uint32_t *const used = g->used;
  const gfx3d_bucket_t *const bucket = g->bucket;
  uint16_t *const fb = t->fb;
  const int stride = t->stride;
  const int cx0 = c->x0, cy0 = c->y0, cx1 = c->x1, cy1 = c->y1;
  const bool swap = t->swap;
  uint32_t drawn = 0;
  for (int w = USED_WORDS - 1; w >= 0; w--) {
    uint32_t bits = used[w];
    while (bits) {
      const int bit = 31 - __builtin_clz(bits);
      bits &= ~(1u << bit);
      uint32_t i = bucket[w * 32 + bit].head;
      while (i != REC_END) {
        const gfx3d_rec_t *const r = i < ntrec ? &trec[i] : &rec[i];
        const uint32_t next = r->next;
        if (next & REC_OTHER) {
          const uint32_t j = next & ~REC_OTHER;
          if (j != REC_END && rec_is_sprite(r) && rec_is_sprite(j < ntrec ? &trec[j] : &rec[j])) {
            i = raster_sprite_run(g, t, c, i);
            continue;
          }
          raster_other(g, t, c, r);
        } else {
          disp_fill_tri_sorted(fb, stride, cx0, cy0, cx1, cy1, r->u.tri.x[0],
                               r->u.tri.y[0], r->u.tri.x[1], r->u.tri.y[1],
                               r->u.tri.x[2], r->u.tri.y[2],
                               disp_px(r->color, swap));
          drawn++;
        }
        i = next & ~REC_OTHER;
      }
    }
  }
  RSTAT(g, drawn) += drawn;
}

#ifdef GFX3D_TEST
void gfx3d_test_tex_tri(gfx3d_t *g, const gfx3d_target_t *t, int slot, int level,
                        const gfx3d_test_vert_t v[3], bool blend, gfx3d_test_tex_info_t *info) {
  tex_vert_t tv[3];
  for (int i = 0; i < 3; i++) {
    tv[i].x = v[i].x;
    tv[i].y = v[i].y;
    tv[i].iw = v[i].iw;
    tv[i].u = v[i].u;
    tv[i].v = v[i].v;
    tv[i].color = v[i].color;
  }
  int lw, lh;
  const uint16_t *px = tex_level(&g->tex[slot], level, &lw, &lh);
  g->stats.pixels += tex_tri(t->fb, t->stride, t->clip_x0, t->clip_y0, t->clip_x1, t->clip_y1,
                             t->clip_x0, t->clip_x1,
                             &tv[0], &tv[1], &tv[2], px, lw, lh, blend, t->swap);
  if (info) {
    info->affine = s_tex_test_affine;
    info->rows = s_tex_test_rows;
  }
}
#endif

// The sky image (gfx3d_set_sky_image has the formulas). Each row is one sequential read of
// PSRAM, a line per four pixels, so what a pixel costs here is mostly that fill, and the copy
// is disp_copy_row's: a word at a time, one REV16 per two pixels, each load in one line.
__attribute__((noinline)) GFX3D_TEX_FUNC static void fill_sky_image(const gfx3d_t *g,
                                                                    const gfx3d_target_t *t,
                                                                    const disp_clip_t *c) {
  const gfx3d_tex_t *const tx = &g->tex[g->sky_slot1 - 1];
  const int lw = tx->lg_w, width = 1 << lw, last_row = (1 << tx->lg_h) - 1;
  // V[6..8] is the camera's z axis in the world, which roll does not move and whose y the
  // mirror has negated.
  const float *const V = g->V;
  const float yaw = isnan(g->yaw) ? atan2f(V[6], V[8]) : g->yaw;
  const float sin_pitch = g->mirror ? V[7] : -V[7];
  const float tan_pitch = sin_pitch / sqrtf(V[6] * V[6] + V[8] * V[8]);
  // Both through tex_f2u: looking straight up, or at a NaN, they are not numbers to convert.
  const uint32_t turn = tex_f2u(floorf(yaw * g->focal + 0.5f));
  const int horizon_y = (int)tex_f2u(floorf(g->cys + g->focal * tan_pitch + 0.5f));
  const int first = (int)(((uint32_t)(c->x0 - g->vx) - turn) & (uint32_t)(width - 1));
  const int n = c->x1 - c->x0 + 1, y1 = c->y1;
  const int step = g->mirror ? -1 : 1;
  int row = g->mirror ? g->sky_row + horizon_y - 1 - c->y0 : g->sky_row + c->y0 - horizon_y;
  const uint16_t *const px = tx->px;
  uint16_t *d = t->fb + (size_t)c->y0 * t->stride + c->x0;
  const int stride = t->stride;
  const bool swap = t->swap;
  for (int y = c->y0; y <= y1; y++, d += stride, row += step) {
    const int r = row < 0 ? 0 : row > last_row ? last_row : row;
    const uint16_t *const src = px + ((size_t)r << lw);
    uint16_t *out = d;
    int col = first, left = n;
    while (left > 0) {
      const int k = left < width - col ? left : width - col;
      disp_copy_row(out, src + col, k, swap);
      out += k;
      left -= k;
      col = 0;
    }
  }
}

// A scene's fill with a sky image or sky rows in it: the same choice as gfx3d_end's, for the
// rows that are allowed. Apart, so that a scene with neither runs what it did.
__attribute__((noinline)) GFX3D_TEX_FUNC static void fill_custom(const gfx3d_t *g,
                                                                 const gfx3d_target_t *t,
                                                                 const disp_clip_t *c) {
  disp_clip_t f = *c;
  if (g->sky_limited) {
    if (f.y0 < g->sky_y0) f.y0 = g->sky_y0;
    if (f.y1 > g->sky_y1) f.y1 = g->sky_y1;
    if (f.y0 > f.y1) return;
  }
  if (g->sky_slot1)
    fill_sky_image(g, t, &f);
  else if (g->nsky > 0)
    fill_sky(g, t, &f);
  else if (g->clear)
    fill_rect(t, &f, disp_px(g->clear_color, t->swap));
}

__attribute__((weak)) bool gfx3d_par_post(void (*fn)(void *), void *arg) {
  (void)fn;
  (void)arg;
  return false;
}
__attribute__((weak)) bool gfx3d_par_join(void) { return false; }
__attribute__((weak)) bool gfx3d_par_done(void) { return true; }
__attribute__((weak)) uint32_t gfx3d_par_now(void) { return 0; }
static uint32_t s_par_last_us[2];
static float s_par_last_split;
// How gfx3d_end uses the cores, frame by frame (gfx3d_par_set_modes): even frames mode [0], odd
// ones [1]; a frame counts from a scene that is not the mirror's. And what each mode cost.
static uint8_t s_par_modes[2] = {GFX3D_PAR_COLS, GFX3D_PAR_COLS};
static uint32_t s_par_frame;
// by mode: scenes, us, cache accesses, cache hits, the first core's part's us, the second's
static uint32_t s_par_mode_stats[GFX3D_PAR_MODES][6];
void gfx3d_par_set_modes(int even, int odd) {
  s_par_modes[0] = (uint8_t)(even < 0 || even >= GFX3D_PAR_MODES ? GFX3D_PAR_COLS : even);
  s_par_modes[1] = (uint8_t)(odd < 0 || odd >= GFX3D_PAR_MODES ? GFX3D_PAR_COLS : odd);
  memset(s_par_mode_stats, 0, sizeof s_par_mode_stats);
}
void gfx3d_par_mode_stats(int mode, uint32_t out[6]) {
  memcpy(out, s_par_mode_stats[mode < 0 || mode >= GFX3D_PAR_MODES ? 0 : mode],
         sizeof s_par_mode_stats[0]);
}
__attribute__((weak)) void gfx3d_par_cache(uint32_t *acc, uint32_t *hit) {
  *acc = 0;
  *hit = 0;
}
void gfx3d_par_last(uint32_t *us0, uint32_t *us1, float *split) {
  *us0 = s_par_last_us[0];
  *us1 = s_par_last_us[1];
  *split = s_par_last_split;
}
#ifdef GFX3D_TEST
unsigned gfx3d_test_core;
#endif

__attribute__((weak)) bool gfx3d_stack_call(void *lo, size_t bytes, void (*fn)(void *), void *arg) {
  (void)lo;
  (void)bytes;
  (void)fn;
  (void)arg;
  return false;
}

// What gfx3d_end's fills and raster run on, at the end of its lent SRAM. Meander's whole run
// peaked at 744 B on the device (the `stack` dev command's raster_peak), interrupts' frames and
// what was then an image's indices made at its first sprite included (now at gfx3d_image_add); a
// Lua scene's, its sprite through Lua's sprite function, 456 B (the hardware E2E's gfx3d_scene);
// the rest is margin. An overflow is a STKOF HardFault (app_stack_call_lent).
#define END_STACK_BYTES 2048u
_Static_assert(SPR_LENT_BYTES + END_STACK_BYTES == GFX3D_LENT_BYTES,
               "gfx3d.h's GFX3D_LENT_BYTES is gfx3d_end's whole lent layout");

typedef struct {
  gfx3d_t *g;
  const gfx3d_target_t *t;
  disp_clip_t c;
  uint8_t par;  // GFX3D_PAR_*: how the scene is split between the cores
} gfx3d_end_t;

// Rows c of the scene: the fill, then every record, as far as they reach into them.
static void end_rows(gfx3d_t *g, const gfx3d_target_t *t, const disp_clip_t *c) {
  if (g->sky_slot1 || g->sky_limited)
    fill_custom(g, t, c);
  else if (g->nsky > 0)
    fill_sky(g, t, c);
  else if (g->clear)
    fill_rect(t, c, disp_px(g->clear_color, t->swap));
  raster_scene(g, t, c);
}

// The rows gfx3d_end hands the second core, and how long they took there.
typedef struct {
  gfx3d_t *g;
  const gfx3d_target_t *t;
  disp_clip_t c;
  uint32_t us;
} gfx3d_band_t;

// The second core's: its runs on its own stack, as the first's are in the lent block.
__attribute__((noinline)) static void band_core1(const gfx3d_band_t *b) {
  disp_run_t runs[SPR_RUNS];
  s_runs[1] = runs;
  end_rows(b->g, b->t, &b->c);
  s_runs[1] = NULL;
}

// The rows gfx3d_par_post hands on, on whichever core runs them (gfx3d_par_join runs them on the
// first if the second has not begun), counting into s_par_stats.
static void par_band(void *arg) {
  gfx3d_band_t *const b = (gfx3d_band_t *)arg;
  const unsigned core = GFX3D_CORE_ID();
  const uint32_t t0 = gfx3d_par_now();
  s_stats_to[core] = &s_par_stats;
  if (core)
    band_core1(b);
  else
    end_rows(b->g, b->t, &b->c);
  s_stats_to[core] = NULL;
  b->us = gfx3d_par_now() - t0;
}

// gfx3d_end's work, on whichever stack it is given. Split, the first core draws the rows (or
// columns) before par_split and the second the rest, each walking every record and drawing what
// reaches its part: a pixel is drawn by the same steps as unsplit, but for a textured triangle's
// colour and texel steps, which each part starts afresh from the triangle's own formula at its
// edge, as a clip's edge does. Where the split falls follows the time each took: equal, in the
// end. By columns, both cores meet the same depths, textures and images at the same time, so a
// line one brings into the shared cache serves the other too; by rows, the upper part is the far
// one and the lower the near, and each evicts what the other reads.
static void end_scene(void *arg) {
  const gfx3d_end_t *const e = (const gfx3d_end_t *)arg;
  gfx3d_t *const g = e->g;
  const gfx3d_target_t *const t = e->t;
  const disp_clip_t *const c = &e->c;
  if (e->par != GFX3D_PAR_OFF) {
    const bool cols = e->par != GFX3D_PAR_ROWS;
    const int lo = cols ? c->x0 : c->y0, hi = cols ? c->x1 : c->y1, n = hi - lo + 1;
    float *const split = &g->par_split[cols][g->mirror ? 1 : 0];
    float f = *split;
    if (!(f >= 0.1f && f <= 0.9f)) f = 0.5f;
    int at = lo + (int)(f * (float)n + 0.5f);
    if (at < lo + 1) at = lo + 1;
    if (at > hi) at = hi;
    gfx3d_band_t second = {g, t, *c, 0};
    disp_clip_t first = *c;
    if (cols) {
      second.c.x0 = at;
      first.x1 = at - 1;
    } else {
      second.c.y0 = at;
      first.y1 = at - 1;
    }
    memset(&s_par_stats, 0, sizeof s_par_stats);
    if (gfx3d_par_post(par_band, &second)) {
      if (e->par == GFX3D_PAR_SERIAL) {
        const uint32_t t1 = gfx3d_par_now();
        while (!gfx3d_par_done() && gfx3d_par_now() - t1 < 1000000u) {
        }
      }
      const uint32_t t0 = gfx3d_par_now();
      end_rows(g, t, &first);
      const uint32_t us = gfx3d_par_now() - t0;
      const bool there = gfx3d_par_join();
      s_par_last_us[0] = us;
      s_par_last_us[1] = second.us;
      s_par_last_split = f;
      g->stats.pixels += s_par_stats.pixels;
      if (there && us && second.us) {
        // Each part's time per row (column), and the split that would give them equal times;
        // halfway there, so that one odd frame moves it little.
        const float n0 = (float)(at - lo), n1 = (float)(hi + 1 - at);
        const float a = (float)us / n0, b = (float)second.us / n1;
        const float even = b / (a + b);
        f = 0.5f * f + 0.5f * even;
        *split = f < 0.15f ? 0.15f : f > 0.85f ? 0.85f : f;
      }
      return;
    }
  }
  end_rows(g, t, c);
}

void gfx3d_end(gfx3d_t *g, const gfx3d_target_t *t) {
  gfx3d_end_t e = {g, t,
                   {t->clip_x0 > g->vx ? t->clip_x0 : g->vx,
                    t->clip_y0 > g->vy ? t->clip_y0 : g->vy,
                    t->clip_x1 < g->vx + g->vw - 1 ? t->clip_x1 : g->vx + g->vw - 1,
                    t->clip_y1 < g->vy + g->vh - 1 ? t->clip_y1 : g->vy + g->vh - 1},
                   GFX3D_PAR_OFF};
  if (e.c.x1 < e.c.x0 || e.c.y1 < e.c.y0) return;
  s_ref_x0 = e.c.x0;
  s_ref_x1 = e.c.x1;
  // The lent SRAM, for this call: the sprite fill's tables, runs and images' palettes at its start
  // (fog_table, spr_pals_t), and at its end the stack the rest runs on, as the app's own stack is
  // PSRAM.
  size_t have = 0;
  uint8_t *const lent = (uint8_t *)gfx3d_sram_scratch(&have);
  s_fog_lut = lent && have >= SPR_LENT_BYTES ? (uint16_t *)(void *)lent : NULL;
  s_fog_made = 0;
  s_runs[0] = s_fog_lut ? (disp_run_t *)(void *)((uint8_t *)s_fog_lut + FOG_LUT_BYTES) : NULL;
  // Two cores only where there are no sprites or they are the context's own (the second core
  // calls nothing of the app's, such as Lua's sprite function), and enough rows to be worth it.
  // Nothing either core does allocates: an image's indices are made at gfx3d_image_add.
  if (!g->mirror) s_par_frame++;
  const unsigned mode = s_par_modes[s_par_frame & 1u];
  const bool may = (!g->has_sprites || !t->sprite || t->sprite == gfx3d_image_resolve) &&
                   e.c.y1 - e.c.y0 >= 31 && e.c.x1 - e.c.x0 >= 31;
  e.par = (uint8_t)(may ? mode : GFX3D_PAR_OFF);
  uint32_t acc0, hit0, acc1, hit1;
  gfx3d_par_cache(&acc0, &hit0);
  const uint32_t t0 = gfx3d_par_now();
  if (!(lent && have >= SPR_LENT_BYTES + END_STACK_BYTES &&
        gfx3d_stack_call(lent + have - END_STACK_BYTES, END_STACK_BYTES, end_scene, &e)))
    end_scene(&e);
  const uint32_t us = gfx3d_par_now() - t0;
  gfx3d_par_cache(&acc1, &hit1);
  uint32_t *const ms = s_par_mode_stats[e.par];
  ms[0]++;
  ms[1] += us;
  if (e.par != GFX3D_PAR_OFF) {
    ms[4] += s_par_last_us[0];
    ms[5] += s_par_last_us[1];
  }
  // Unless something cleared the counters meanwhile (the firmware's xip_stats does).
  if (acc1 >= acc0 && hit1 >= hit0 && hit1 - hit0 <= acc1 - acc0) {
    ms[2] += acc1 - acc0;
    ms[3] += hit1 - hit0;
  }
  s_fog_lut = NULL;  // the block is the next borrower's: nothing keeps pointing into it
  s_runs[0] = NULL;
}
