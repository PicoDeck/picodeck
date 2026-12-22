// Synthetic guest images holding the SDK's flash_range_erase() and
// flash_range_program(), and a small Thumb interpreter to call them, for the
// tests and the fuzzer of src/os/uf2_patch.c.
//
// The images are assembled here, by hand, in the three shapes seen in real
// guests: they differ in registers, order, and what follows a failed check.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define FW_LEN     0x400u
#define FW_HARD    0x40u   // hard_assertion_failure(), in "flash"
#define FW_TEXT    0x60u   // "Hard assert"
#define FW_HELPERS 0x80u   // five, 4 bytes apart
#define FW_ERASE   0x100u

typedef struct {
  uint8_t off, cnt, data;  // callee-saved registers of the arguments
  uint8_t fn[4];           // ... and of the four functions
  uint8_t look, tmp;       // lookup function and tt temporary
  uint8_t shifted[4];      // destinations of the lsls
  uint8_t locals;          // words
  bool pushed_locals;      // program makes room by pushing r0-r3
  bool late_copies;        // arguments saved after the check
  enum { FAIL_LAST, FAIL_BACK, FAIL_INLINE } fail;
  bool long_veneer;
  uint8_t helpers;         // before the calls: 2 or 3
} fw_shape_t;

static const fw_shape_t fw_shapes[3] = {
    // r8, noreturn failure call after the function (as in BareMSX)
    {8, 9, 10, {7, 6, 5, 4}, 2, 3, {4, 0, 1, 3}, 11, false, true, FAIL_LAST,
     false, 2},
    // r4, a branch back behind the failure call (as in pshell)
    {4, 5, 8, {9, 10, 7, 6}, 3, 2, {6, 0, 1, 2}, 5, false, false, FAIL_BACK,
     true, 3},
    // r8, failure call inline (as in MicroPython)
    {8, 9, 10, {7, 6, 5, 4}, 3, 2, {4, 0, 1, 2}, 5, true, false, FAIL_INLINE,
     false, 3},
};

typedef struct {
  uint8_t img[FW_LEN];
  uint32_t len;
  uint32_t entry[2], end[2];  // erase, program
  uint32_t patch[2];          // the sequence that is replaced
  uint32_t bound[2];          // the cmp.w
  uint32_t call[2];           // the blx to the ROM function
  uint32_t save[2];           // the mov that saves the offset
  uint32_t veneer;
} fw_image_t;

static inline uint32_t fw_get(const uint8_t *img, uint32_t off) {
  return (uint32_t)img[off] | (uint32_t)img[off + 1] << 8;
}

static inline void fw_put(uint8_t *img, uint32_t off, uint32_t v) {
  img[off] = (uint8_t)v;
  img[off + 1] = (uint8_t)(v >> 8);
}

static inline void fw_bl(uint8_t *img, uint32_t at, uint32_t to) {
  uint32_t d = to - (at + 4), s = d >> 31;
  fw_put(img, at, 0xf000u | s << 10 | (d >> 12 & 0x3ffu));
  fw_put(img, at + 2, 0xd000u | (!(d >> 23 & 1) ^ s) << 13 |
                          (!(d >> 22 & 1) ^ s) << 11 | (d >> 1 & 0x7ffu));
}

static inline void fw_emit(fw_image_t *f, uint32_t h) {
  fw_put(f->img, f->len, h);
  f->len += 2;
}

static inline void fw_emit_bl(fw_image_t *f, uint32_t to) {
  fw_bl(f->img, f->len, to);
  f->len += 4;
}

static inline void fw_mov(fw_image_t *f, uint32_t rd, uint32_t rm) {
  fw_emit(f, 0x4600u | (rd & 8) << 4 | rm << 3 | (rd & 7));
}

static inline void fw_movw_r0(fw_image_t *f, uint32_t v) {
  fw_emit(f, 0xf240u | v >> 12 | (v >> 11 & 1) << 10);
  fw_emit(f, (v >> 8 & 7) << 12 | (v & 0xffu));
}

static inline void fw_function(fw_image_t *f, const fw_shape_t *s, bool prog) {
  static const uint32_t codes[4] = {0x4649, 0x5845, 0x4552, 0x4346};
  uint32_t veneer = f->veneer, k = prog;
  uint32_t list = prog ? 0x47f0u : (s->fn[0] == 9 ? 0x47f0u : 0x43f0u);
  uint32_t room = s->locals, arg_cnt = prog ? 2 : 1;
  f->entry[k] = f->len;
  if (prog && s->pushed_locals) {
    list |= 0xfu;
    room = 4;
  }
  fw_emit(f, 0xe92du);
  fw_emit(f, list);
  fw_emit(f, 0x1800u | arg_cnt << 6 | 3);  // adds r3, r0, count
  f->bound[k] = f->len;
  fw_emit(f, 0xf5b3u);                     // cmp.w r3, #0x400000
  fw_emit(f, 0x0f80u);
  uint32_t branch = 0;
  for (int pass = 0; pass < 2; pass++) {
    if (pass == s->late_copies) {
      f->save[k] = f->len;
      fw_mov(f, s->off, 0);
      fw_mov(f, s->cnt, arg_cnt);
      if (prog)
        fw_mov(f, s->data, 1);
    }
    if (pass == 0) {
      if (!(list & 0xfu))
        fw_emit(f, 0xb080u | room);        // sub sp
      branch = f->len;
      fw_emit(f, s->fail == FAIL_INLINE ? 0xd901u : 0xd800u);
      if (s->fail == FAIL_INLINE)
        fw_emit_bl(f, veneer);
    }
  }
  for (uint32_t i = 0; i < 4; i++) {
    fw_emit(f, 0x2300u);                   // movs r3, #0
    if (i)
      fw_mov(f, s->fn[i - 1], 0);
    fw_emit(f, 0x8ac0u | 3 << 3 | s->look);  // ldrh look, [r3, #22]
    if (!i)
      f->patch[k] = f->len;
    fw_emit(f, 0x2000u | s->tmp << 8);
    fw_emit(f, 0xe840u | s->tmp);
    fw_emit(f, 0xf000u | s->tmp << 8);
    fw_emit(f, 0x0240u | s->tmp << 3 | s->shifted[i]);
    fw_emit(f, 0xbf54u);
    fw_emit(f, 0x2110u);
    fw_emit(f, 0x2104u);
    fw_movw_r0(f, i == 2 && prog ? 0x5052u : codes[i]);
    fw_emit(f, 0x4780u | s->look << 3);
  }
  fw_mov(f, s->fn[3], 0);
  fw_emit_bl(f, FW_HELPERS);
  if (s->helpers == 3)
    fw_emit_bl(f, FW_HELPERS + 4);
  fw_emit(f, 0xa801u);                     // add r0, sp, #4
  fw_emit_bl(f, FW_HELPERS + 8);
  fw_emit(f, 0x4780u | s->fn[0] << 3);
  fw_emit(f, 0x4780u | s->fn[1] << 3);
  if (prog) {
    fw_mov(f, 2, s->cnt);
    fw_mov(f, 1, s->data);
  } else {
    fw_emit(f, 0x23d8u);                   // movs r3, #0xd8
    fw_emit(f, 0xf44fu);                   // mov.w r2, #0x10000
    fw_emit(f, 0x3280u);
    fw_mov(f, 1, s->cnt);
  }
  fw_mov(f, 0, s->off);
  f->call[k] = f->len;
  fw_emit(f, 0x4780u | s->fn[2] << 3);
  fw_emit(f, 0x4780u | s->fn[3] << 3);
  fw_emit_bl(f, FW_HELPERS + 12);
  fw_emit(f, 0xa801u);
  fw_emit_bl(f, FW_HELPERS + 16);
  fw_emit(f, 0xb000u | room);              // add sp
  fw_emit(f, 0xe8bdu);
  fw_emit(f, (list & 0x0ff0u) | 0x8000u);
  f->end[k] = f->len;
  if (s->fail == FAIL_INLINE)
    return;
  fw_put(f->img, branch, 0xd800u | (f->len - (branch + 4)) >> 1);
  fw_emit_bl(f, veneer);
  if (s->fail == FAIL_BACK)
    fw_emit(f, 0xe000u | (((branch + 2) - (f->len + 4)) >> 1 & 0x7ffu));
  if (f->len & 2)
    fw_emit(f, 0xbf00u);
}

static inline void fw_build(fw_image_t *f, const fw_shape_t *s) {
  memset(f, 0, sizeof(*f));
  f->len = FW_HARD;
  fw_emit(f, 0xb508u);                     // push {r3, lr}
  fw_emit(f, 0x4801u);                     // ldr r0, [pc, #4]
  fw_emit_bl(f, 0x10);                     // panic()
  fw_emit(f, FW_TEXT);
  fw_emit(f, 0x1000u);
  memcpy(f->img + FW_TEXT, "Hard assert", 12);
  for (uint32_t i = 0; i < 5; i++)
    fw_put(f->img, FW_HELPERS + i * 4, 0x4770u);  // bx lr
  f->veneer = f->len = FW_HELPERS + 0x20;
  if (s->long_veneer) {
    fw_emit(f, 0xb401u);
    fw_emit(f, 0x4802u);
    fw_emit(f, 0x4684u);
    fw_emit(f, 0xbc01u);
    fw_emit(f, 0x4760u);
    fw_emit(f, 0xbf00u);
  } else {
    fw_emit(f, 0xf85fu);
    fw_emit(f, 0xf000u);
  }
  fw_emit(f, FW_HARD | 1);
  fw_emit(f, 0x1000u);
  f->len = FW_ERASE;
  fw_function(f, s, false);
  fw_function(f, s, true);
}

// ── The interpreter ──────────────────────────────────────────────────────

typedef enum {
  FW_RETURNED,
  FW_ASSERTED,  // reached the failure veneer
  FW_LOST,      // did something this interpreter does not know
} fw_end_t;

typedef struct {
  fw_end_t end;
  uint32_t calls;    // to the erase or program function
  uint32_t code;     // which
  uint32_t arg[4];
} fw_run_t;

#define FW_LOOKUP_FN 0xb0071001u
#define FW_ROM_FN    0xb0080000u  // | code
#define FW_JUNK      0xdead0000u

// Calls the function at entry.  Any bl but the failure veneer is a helper: it
// returns, and like the ROM functions leaves junk in r0-r3 and r12.
static inline fw_run_t fw_call(const uint8_t *img, uint32_t len,
                               uint32_t entry, uint32_t veneer, uint32_t a0,
                               uint32_t a1, uint32_t a2) {
  fw_run_t run = {.end = FW_LOST};
  uint32_t r[16], stack[64] = {0}, sp = 64, pc = entry;
  bool n = false, z = false, c = false;
  for (uint32_t i = 0; i < 16; i++)
    r[i] = FW_JUNK | i;
  r[0] = a0, r[1] = a1, r[2] = a2;
#define NEED(x) do { if (!(x)) return run; } while (0)
#define JUNK() do { r[0] = r[1] = r[2] = r[3] = r[12] = FW_JUNK | pc; } while (0)
#define NZ(v) (n = (v) >> 31, z = (v) == 0)
  for (int step = 0; step < 300; step++) {
    NEED(pc + 4 <= len);
    uint32_t h = fw_get(img, pc), h2 = fw_get(img, pc + 2);
    uint32_t lo = h & 7, mid = h >> 3 & 7, i12;
    pc += 2;
    if ((h & 0xf800u) == 0x2000u) {
      r[h >> 8 & 7] = h & 0xffu;
      NZ(h & 0xffu);
    } else if ((h & 0xff00u) == 0x4600u) {
      uint32_t rd = lo | (h >> 4 & 8), rm = h >> 3 & 15;
      NEED(rd < 13 && rm < 13);
      r[rd] = r[rm];
    } else if ((h & 0xfe00u) == 0x1800u) {
      uint64_t v = (uint64_t)r[mid] + r[h >> 6 & 7];
      r[lo] = (uint32_t)v;
      NZ(r[lo]);
      c = v >> 32;
    } else if ((h & 0xf800u) == 0x0000u || (h & 0xf800u) == 0x0800u) {
      uint32_t by = h >> 6 & 31, v = r[mid];
      NEED(by);
      c = (h & 0x800u) ? v >> (by - 1) & 1 : v >> (32 - by) & 1;
      r[lo] = (h & 0x800u) ? v >> by : v << by;
      NZ(r[lo]);
    } else if ((h & 0xf000u) == 0xd000u && (h & 0xe00u) != 0xe00u) {
      static const char known[] = {1, 1, 0, 0, 0, 0, 0, 0, 1, 1};
      uint32_t cond = h >> 8 & 15;
      NEED(cond < 10 && known[cond]);
      bool take = cond == 0 ? z : cond == 1 ? !z : cond == 8 ? (c && !z)
                                                             : (!c || z);
      if (take)
        pc += 2 + (h & 0xffu) * 2 - (h & 0x80u ? 0x200u : 0);
    } else if (h == 0xbf54u) {  // ite pl, over two movs
      uint32_t mv = h2, second = fw_get(img, pc + 2 < len ? pc + 2 : 0);
      if (n)
        mv = second;
      NEED((mv & 0xf800u) == 0x2000u && (h2 & 0xf800u) == 0x2000u);
      r[mv >> 8 & 7] = mv & 0xffu;
      pc += 4;
    } else if ((h & 0xf800u) == 0x8800u) {
      NEED(r[mid] + (h >> 6 & 31) * 2 == 0x16);
      r[lo] = FW_LOOKUP_FN;
    } else if ((h & 0xff87u) == 0x4780u) {
      uint32_t fn = r[h >> 3 & 15];
      if (fn == FW_LOOKUP_FN) {
        NEED(r[1] == 4);
        uint32_t code = r[0];
        JUNK();
        r[0] = FW_ROM_FN | code;
      } else {
        NEED((fn & 0xffff0000u) == FW_ROM_FN);
        if ((fn & 0xffffu) == 0x4552u || (fn & 0xffffu) == 0x5052u) {
          run.calls++;
          run.code = fn & 0xffffu;
          memcpy(run.arg, r, sizeof(run.arg));
        }
        JUNK();
      }
    } else if ((h & 0xff00u) == 0xa800u) {
      r[h >> 8 & 7] = 0x20080000u + (sp + (h & 0xffu)) * 4;
    } else if ((h & 0xff80u) == 0xb080u) {
      NEED(sp >= (h & 0x7fu));
      sp -= h & 0x7fu;
    } else if ((h & 0xff80u) == 0xb000u) {
      sp += h & 0x7fu;
      NEED(sp <= 64);
    } else {
      pc += 2;  // the 32-bit ones
      i12 = (h & 0x400u) << 1 | (h2 & 0x7000u) >> 4 | (h2 & 0xffu);
      uint32_t rot = i12 >> 7, imm = 0x80u | (i12 & 0x7fu);
      imm = rot >= 8 ? imm >> rot | imm << (32 - rot) : 0;
      if (h == 0xe92du) {
        for (int i = 14; i >= 0; i--)
          if (h2 >> i & 1) {
            NEED(sp);
            stack[--sp] = r[i];
          }
      } else if (h == 0xe8bdu) {
        NEED(h2 & 0x8000u);
        for (int i = 0; i < 16; i++)
          if (h2 >> i & 1) {
            NEED(sp < 64);
            r[i] = stack[sp++];
          }
        // As the caller left them, stack included.
        NEED(sp == 64 && r[15] == (FW_JUNK | 14));
        for (uint32_t i = 4; i < 12; i++)
          NEED(r[i] == (FW_JUNK | i));
        run.end = FW_RETURNED;
        return run;
      } else if ((h & 0xf800u) == 0xf000u && (h2 & 0xd000u) == 0xd000u) {
        uint32_t s = h >> 10 & 1, i1 = !((h2 >> 13 & 1) ^ s),
                 i2 = !((h2 >> 11 & 1) ^ s);
        uint32_t to = pc + ((s ? 0xff000000u : 0) | i1 << 23 | i2 << 22 |
                            (h & 0x3ffu) << 12 | (h2 & 0x7ffu) << 1);
        if (to == veneer) {
          run.end = FW_ASSERTED;
          return run;
        }
        JUNK();
      } else if ((h & 0xfbf0u) == 0xf240u && !(h2 & 0x8000u)) {
        r[h2 >> 8 & 15] = (h & 15) << 12 | i12;
      } else if ((h & 0xfff0u) == 0xe840u && (h2 & 0xf0ffu) == 0xf000u) {
        NEED(r[h & 15] == 0);
        r[h2 >> 8 & 15] = 1u << 22;  // tt: the S bit
      } else if ((h & 0xfff0u) == 0xea40u && !(h2 & 0xf0f0u)) {
        r[h2 >> 8 & 15] = r[h & 15] | r[h2 & 15];
      } else if (imm && (h & 0xfbf0u) == 0xf1b0u && (h2 & 0x8f00u) == 0x0f00u) {
        uint32_t v = r[h & 15];
        NZ(v - imm);
        c = v >= imm;
      } else if (imm && (h & 0xfbffu) == 0xf04fu && !(h2 & 0x8000u)) {
        r[h2 >> 8 & 15] = imm;
      } else if (imm && (h & 0xfbf0u) == 0xf100u && !(h2 & 0x8000u)) {
        r[h2 >> 8 & 15] = r[h & 15] + imm;
      } else {
        return run;
      }
    }
  }
  return run;
#undef NEED
#undef JUNK
#undef NZ
}

// Does the patched function do its job, for these arguments?  In bounds it
// must call the ROM once, with the slot added and all else unchanged; out of
// bounds it must stop at the assertion.
static inline bool fw_behaves(const fw_image_t *f, bool prog, uint32_t slot,
                              uint32_t bound, uint32_t offset, uint32_t count) {
  const uint32_t data = 0x20001234u;
  uint64_t sum = (uint64_t)offset + count;
  fw_run_t r = prog ? fw_call(f->img, f->len, f->entry[1], f->veneer, offset,
                              data, count)
                    : fw_call(f->img, f->len, f->entry[0], f->veneer, offset,
                              count, 0x5555u);
  if (sum > bound)
    return r.end == FW_ASSERTED && r.calls == 0;
  if (r.end != FW_RETURNED || r.calls != 1 || r.arg[0] != offset + slot)
    return false;
  return prog ? r.code == 0x5052u && r.arg[1] == data && r.arg[2] == count
              : r.code == 0x4552u && r.arg[1] == count &&
                    r.arg[2] == 0x10000u && r.arg[3] == 0xd8u;
}

static const uint32_t fw_samples[][2] = {
    {0, 0x1000},          {0x1000, 0x3000},     {0x3ff000, 0x1000},
    {0, 0x400000},        {0x400000, 0},        {0x3ff000, 0x2000},
    {0x400000, 0x1000},   {0x800000, 0x1000},   {0xc00000, 0x1000},
    {0xfffff000, 0x1000}, {0xfffff000, 0x2000}, {0x1000, 0xfffff000},
    {0xffc00000, 0x400000}, {0x80000000, 0x80000000},
};
#define FW_SAMPLES (sizeof(fw_samples) / sizeof(fw_samples[0]))

// Both functions, over all the samples.
static inline bool fw_all_behave(const fw_image_t *f, uint32_t slot,
                                 uint32_t bound) {
  for (uint32_t i = 0; i < FW_SAMPLES; i++)
    for (int k = 0; k < 2; k++)
      if (!fw_behaves(f, k, slot, bound, fw_samples[i][0], fw_samples[i][1]))
        return false;
  return true;
}
