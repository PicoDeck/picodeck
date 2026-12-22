#include "uf2_patch.h"

#include <string.h>

// Boot ROM function codes (pico/bootrom_constants.h; no SDK headers here).
#define ROM_IF 0x4649u  // connect_internal_flash
#define ROM_EX 0x5845u  // flash_exit_xip
#define ROM_RE 0x4552u  // flash_range_erase
#define ROM_RP 0x5052u  // flash_range_program
#define ROM_FC 0x4346u  // flash_flush_cache
#define ROM_FO 0x4f46u  // flash_op
#define ROM_FA 0x4146u  // flash_runtime_to_storage_addr
#define ROM_EB 0x4245u  // explicit_buy: erases a sector

#define QMI_BASE       0x400d0000u  // DIRECT_CSR; DIRECT_TX is next
#define MAX_BOUND      UF2_SLOT_SIZE
#define ENTRY_SEARCH   0x80u  // entry to the RE/RP lookup; 0x58 to 0x5c seen
#define MAX_STEPS      96u    // instructions in one function; about 60 seen
#define MAX_HELPERS    6u     // SDK helpers called; 4 or 5 seen
#define CALLER_SAVED   0x100fu  // r0-r3, r12

typedef struct {
    const uint8_t *p;
    uint32_t len;
} img_t;

// Past the end reads as 0, which no pattern here accepts.
static uint32_t hw(const img_t *m, uint32_t off) {
    return off < m->len && m->len - off >= 2
               ? (uint32_t)m->p[off] | (uint32_t)m->p[off + 1] << 8
               : 0;
}

static uint32_t word(const img_t *m, uint32_t off) {
    return hw(m, off) | hw(m, off + 2) << 16;
}

static bool is_movw(uint32_t h, uint32_t h2) {
    return (h & 0xfbf0u) == 0xf240u && !(h2 & 0x8000u);
}

static uint32_t movw_imm(uint32_t h, uint32_t h2) {
    return (h & 0xfu) << 12 | (h & 0x400u) << 1 | (h2 & 0x7000u) >> 4 |
           (h2 & 0xffu);
}

// A Thumb-2 modified immediate of the rotated kind; 0 for the others, which
// the callers refuse.
static uint32_t rotated_imm(uint32_t h, uint32_t h2) {
    uint32_t imm12 = (h & 0x400u) << 1 | (h2 & 0x7000u) >> 4 | (h2 & 0xffu);
    uint32_t rot = imm12 >> 7, v = 0x80u | (imm12 & 0x7fu);
    return rot >= 8 ? v >> rot | v << (32 - rot) : 0;
}

static bool is_bl(uint32_t h, uint32_t h2) {
    return (h & 0xf800u) == 0xf000u && (h2 & 0xd000u) == 0xd000u;
}

// Target of a bl or b.w at off.
static uint32_t far_target(uint32_t off, uint32_t h, uint32_t h2) {
    uint32_t s = h >> 10 & 1, i1 = !((h2 >> 13 & 1) ^ s),
             i2 = !((h2 >> 11 & 1) ^ s);
    return off + 4 + ((s ? 0xff000000u : 0) | i1 << 23 | i2 << 22 |
                      (h & 0x3ffu) << 12 | (h2 & 0x7ffu) << 1);
}

// Target of a b<cond>.n at off.
static uint32_t near_target(uint32_t off, uint32_t h) {
    return off + 4 + (h & 0xffu) * 2 - (h & 0x80u ? 0x200u : 0);
}

// Target of any direct branch at off, or false.
static bool branch_target(const img_t *m, uint32_t off, uint32_t *to) {
    uint32_t h = hw(m, off), h2 = hw(m, off + 2);
    if ((h & 0xf800u) == 0xe000u)  // b.n
        *to = off + 4 + (h & 0x7ffu) * 2 - (h & 0x400u ? 0x1000u : 0);
    else if ((h & 0xf000u) == 0xd000u && (h & 0xe00u) != 0xe00u)
        *to = near_target(off, h);
    else if ((h & 0xf500u) == 0xb100u)  // cbz, cbnz
        *to = off + 4 + ((h & 0x200u) >> 3 | (h & 0xf8u) >> 2);
    else if (is_bl(h, h2) ||
             ((h & 0xf800u) == 0xf000u && (h2 & 0xd000u) == 0x9000u))
        *to = far_target(off, h, h2);
    else if ((h & 0xf800u) == 0xf000u && (h2 & 0xd000u) == 0x8000u &&
             (h & 0x380u) != 0x380u)  // b<cond>.w
        *to = off + 4 + ((h & 0x400u ? 0xfff00000u : 0) | (h2 & 0x800u) << 8 |
                         (h2 & 0x2000u) << 5 | (h & 0x3fu) << 12 |
                         (h2 & 0x7ffu) << 1);
    else
        return false;
    return true;
}

// Does the call at off go to the SDK's hard_assertion_failure()?  It is in
// flash and the caller in RAM, so the call goes through a linker veneer.
static bool is_hard_assert(const img_t *m, uint32_t off) {
    static const char text[] = "Hard assert";
    uint32_t h = hw(m, off), h2 = hw(m, off + 2);
    if (!is_bl(h, h2))
        return false;
    uint32_t v = far_target(off, h, h2), fn;
    if (word(m, v) == 0xf000f85fu)  // ldr.w pc, [pc]
        fn = word(m, (v + 4) & ~3u);
    // push {r0}; ldr r0, [pc, #8]; mov ip, r0; pop {r0}; bx ip
    else if (word(m, v) == 0x4802b401u && word(m, v + 4) == 0xbc014684u &&
             hw(m, v + 8) == 0x4760u)
        fn = word(m, ((v + 6) & ~3u) + 8);
    else
        return false;
    fn -= UF2_IMAGE_BASE + 1;  // a Thumb address
    // push {r3, lr}; ldr r0, [pc, #4]; bl panic
    if ((fn & 1) || word(m, fn) != 0x4801b508u ||
        !is_bl(hw(m, fn + 4), hw(m, fn + 6)))
        return false;
    uint32_t s = word(m, ((fn + 6) & ~3u) + 4) - UF2_IMAGE_BASE;
    return s < m->len && m->len - s >= sizeof(text) &&
           memcmp(m->p + s, text, sizeof(text)) == 0;
}

// What a register holds.
typedef enum {
    V_UNKNOWN = 0,  // reading it is a refusal
    V_OFFSET,       // the caller's arguments
    V_DATA,
    V_COUNT,
    V_SUM,          // offset + count
    V_CONST,
    V_SP,
    V_LOOKUP,       // the boot ROM's lookup function
    V_SECURE,       // its flags argument
    V_FN,           // + 0 to 3: what the four lookups returned
} value_t;

typedef struct {
    // Results.
    uint32_t entry, end;  // the function, without an out-of-line failure call
    uint32_t bound;
    uint32_t fail;        // the call to hard_assertion_failure()
    uint32_t checked;     // where a passed check continues
    uint32_t patch;       // the sequence to replace; 0 until it is reached
    uint8_t offset_reg, count_reg;
    uint32_t helper[MAX_HELPERS];  // targets; bit 0: r0 pointed to the stack
    uint32_t sp_arg;               // ... at this offset, in words
    // The walk.
    uint32_t saved;       // registers pushed
    uint32_t helpers, lookups, calls;
    uint32_t imm[13];     // of a V_CONST
    uint8_t val[13];
    bool cmp_live;        // the flags are the bounds comparison's
} writer_t;

static bool set(writer_t *w, uint32_t r, uint32_t v, uint32_t imm) {
    // Not the traced offset, and not what the caller expects preserved.
    if (r > 12 || (w->patch && r == w->offset_reg) ||
        !((w->saved | CALLER_SAVED) & 1u << r))
        return false;
    w->val[r] = (uint8_t)v;
    w->imm[r] = imm;
    return true;
}

static void clobber(writer_t *w) {
    for (uint32_t r = 0; r < 13; r++)
        if (CALLER_SAVED & 1u << r)
            w->val[r] = V_UNKNOWN;
    w->cmp_live = false;
}

// The one register a call preserves that holds v; 0 if none or several.
static uint32_t saved_in(const writer_t *w, uint32_t v) {
    uint32_t found = 0;
    for (uint32_t r = 4; r < 12; r++) {
        if (w->val[r] == v) {
            if (found)
                return 0;
            found = r;
        }
    }
    return found;
}

// movs rT, #0; tt rT, rT; lsls rA, rT, #9; ite pl; movpl r1, #16;
// movmi r1, #4: pico_processor_state_is_nonsecure() choosing the lookup flags.
static bool is_secure_query(const img_t *m, uint32_t off) {
    uint32_t t = hw(m, off) >> 8 & 7;
    return hw(m, off) == (0x2000u | t << 8) && hw(m, off + 2) == (0xe840u | t) &&
           hw(m, off + 4) == (0xf000u | t << 8) &&
           (hw(m, off + 6) & 0xfff8u) == (0x0240u | t << 3) &&
           hw(m, off + 8) == 0xbf54u && hw(m, off + 10) == 0x2110u &&
           hw(m, off + 12) == 0x2104u;
}

static bool take_secure_query(const img_t *m, writer_t *w, uint32_t off) {
    if (!w->patch) {
        // The patch goes here: the bounds check is done, and the offset is in
        // one register that lasts.  Any other copy is out of date from here.
        w->offset_reg = (uint8_t)saved_in(w, V_OFFSET);
        w->count_reg = (uint8_t)saved_in(w, V_COUNT);
        int32_t bne = (int32_t)(w->fail - (off + 10));
        if (!w->fail || !w->offset_reg || !w->count_reg || bne < -256 ||
            bne > 254)
            return false;
        for (uint32_t r = 0; r < 4; r++)
            if (w->val[r] == V_OFFSET)
                w->val[r] = V_UNKNOWN;
        w->patch = off;
    }
    w->cmp_live = false;
    return set(w, hw(m, off) >> 8 & 7, V_UNKNOWN, 0) &&
           set(w, hw(m, off + 6) & 7, V_UNKNOWN, 0) && set(w, 1, V_SECURE, 0);
}

static bool is_const(const writer_t *w, uint32_t r, uint32_t v) {
    return w->val[r] == V_CONST && w->imm[r] == v;
}

// blx rM: the lookup function, or one of the four functions, in order.
static bool take_blx(writer_t *w, uint32_t rm, bool program) {
    const uint32_t code[4] = {ROM_IF, ROM_EX, program ? ROM_RP : ROM_RE, ROM_FC};
    if (rm > 12)
        return false;
    if (w->val[rm] == V_LOOKUP) {
        if (w->lookups >= 4 || !is_const(w, 0, code[w->lookups]) ||
            w->val[1] != V_SECURE)
            return false;
        clobber(w);
        return set(w, 0, V_FN + w->lookups++, 0);
    }
    if (w->lookups != 4 || !w->helpers || w->calls >= 4 ||
        w->val[rm] != V_FN + w->calls)
        return false;
    if (w->calls == 2) {
        // r0 is V_OFFSET only if it was copied after the patch.
        bool ok = w->val[0] == V_OFFSET &&
                  (program ? w->val[1] == V_DATA && w->val[2] == V_COUNT
                           : w->val[1] == V_COUNT && is_const(w, 2, 0x10000u) &&
                                 is_const(w, 3, 0xd8u));
        if (!ok)
            return false;
    }
    w->calls++;
    clobber(w);
    return true;
}

// bl: an SDK helper, before connect_internal_flash or after the cache flush.
static bool take_bl(const img_t *m, writer_t *w, uint32_t to) {
    if (w->lookups != 4 || (w->calls != 0 && w->calls != 4) ||
        w->helpers >= MAX_HELPERS || to >= m->len)
        return false;
    for (uint32_t r = 0; r < 4; r++)
        if (w->val[r] == V_OFFSET)
            return false;
    w->helper[w->helpers++] = to | (w->val[0] == V_SP);
    clobber(w);
    return true;
}

// Follows the function from w->entry to its return.  Every instruction must be
// one of those the SDK's source compiles to, reading only values it may.
static bool walk(const img_t *m, writer_t *w, bool program) {
    uint32_t off = w->entry, frame, extra = 0;
    uint32_t list = hw(m, off + 2);
    if (hw(m, off) != 0xe92du || (list & 0xf000u) != 0x4000u)
        return false;
    w->saved = list & 0xff0u;
    for (uint32_t r = 0; r < 4; r++)  // pushed only to make room
        extra += list >> r & 1;
    frame = extra;
    w->val[0] = V_OFFSET;
    w->val[1] = program ? V_DATA : V_COUNT;
    w->val[2] = program ? V_COUNT : V_UNKNOWN;
    off += 4;

    for (uint32_t step = 0; step < MAX_STEPS; step++) {
        uint32_t h = hw(m, off), h2 = hw(m, off + 2);
        uint32_t lo = h & 7, mid = h >> 3 & 7;
        if (is_secure_query(m, off)) {
            if (!take_secure_query(m, w, off))
                return false;
            off += UF2_PATCH_BYTES;
        } else if ((h & 0xf800u) == 0x2000u) {  // movs rD, #imm8
            if (!set(w, h >> 8 & 7, V_CONST, h & 0xffu))
                return false;
            w->cmp_live = false;
            off += 2;
        } else if ((h & 0xff00u) == 0x4600u) {  // mov rD, rM
            uint32_t rd = lo | (h >> 4 & 8), rm = h >> 3 & 0xf;
            if (rm > 12)
                return false;
            uint32_t v = w->val[rm];
            if (v != V_OFFSET && v != V_DATA && v != V_COUNT && v < V_FN)
                return false;
            // Once the slot is added, the offset only goes to the ROM call.
            if (v == V_OFFSET && w->patch &&
                (rm != w->offset_reg || rd != 0 || w->calls != 2))
                return false;
            if (!set(w, rd, v, 0))
                return false;
            off += 2;
        } else if ((h & 0xfe00u) == 0x1800u) {  // adds rD, rN, rM
            uint32_t a = w->val[mid], b = w->val[h >> 6 & 7];
            if (w->fail || !((a == V_OFFSET && b == V_COUNT) ||
                             (a == V_COUNT && b == V_OFFSET)) ||
                !set(w, lo, V_SUM, 0))
                return false;
            w->cmp_live = false;
            off += 2;
        } else if ((h & 0xfbf0u) == 0xf1b0u && (h2 & 0x8f00u) == 0x0f00u) {
            // cmp.w rN, #imm
            w->bound = rotated_imm(h, h2);
            if (w->fail || (h & 0xf) > 12 || w->val[h & 0xf] != V_SUM ||
                !w->bound || w->bound > MAX_BOUND)
                return false;
            w->cmp_live = true;
            off += 4;
        } else if ((h & 0xfe00u) == 0xd800u) {  // bhi.n, bls.n
            uint32_t to = near_target(off, h);
            bool inline_call = h & 0x100u;  // bls skips it
            if (w->fail || !w->cmp_live || (inline_call && to != off + 6))
                return false;
            w->fail = inline_call ? off + 2 : to;
            if (!is_hard_assert(m, w->fail))
                return false;
            off = inline_call ? to : off + 2;
            w->checked = off;
        } else if ((h & 0xffc0u) == 0x8ac0u) {  // ldrh rT, [rN, #22]
            if (!is_const(w, mid, 0) || !set(w, lo, V_LOOKUP, 0))
                return false;
            off += 2;
        } else if (is_movw(h, h2)) {
            if (!set(w, h2 >> 8 & 0xf, V_CONST, movw_imm(h, h2)))
                return false;
            off += 4;
        } else if ((h & 0xfbffu) == 0xf04fu && !(h2 & 0x8000u)) {  // mov.w
            uint32_t v = rotated_imm(h, h2);
            if (!v || !set(w, h2 >> 8 & 0xf, V_CONST, v))
                return false;
            off += 4;
        } else if ((h & 0xff87u) == 0x4780u) {  // blx rM
            if (!take_blx(w, h >> 3 & 0xf, program))
                return false;
            off += 2;
        } else if (is_bl(h, h2)) {
            if (!take_bl(m, w, far_target(off, h, h2)))
                return false;
            off += 4;
        } else if ((h & 0xff00u) == 0xa800u) {  // add r0, sp, #imm
            if ((w->sp_arg && w->sp_arg != (h & 0xffu)) || !(h & 0xffu) ||
                !set(w, 0, V_SP, 0))
                return false;
            w->sp_arg = h & 0xffu;
            off += 2;
        } else if ((h & 0xff80u) == 0xb080u) {  // sub sp, #imm
            if (frame != extra || w->patch)
                return false;
            frame += h & 0x7fu;
            off += 2;
        } else if ((h & 0xff80u) == 0xb000u) {  // add sp, #imm; pop.w {.., pc}
            w->end = off + 6;
            return w->calls == 4 && (h & 0x7fu) == frame && h2 == 0xe8bdu &&
                   hw(m, off + 4) == (w->saved | 0x8000u);
        } else {
            return false;
        }
    }
    return false;
}

// The entry is the nearest push of lr before the lookup.
static bool find_writer(const img_t *m, uint32_t lookup, bool program,
                        writer_t *w) {
    memset(w, 0, sizeof(*w));
    for (uint32_t back = 2; back <= ENTRY_SEARCH && back <= lookup; back += 2) {
        w->entry = lookup - back;
        if (hw(m, w->entry) == 0xe92du && (hw(m, w->entry + 2) & 0x4000u))
            return walk(m, w, program);
    }
    return false;
}

static bool is_flash_code(uint32_t v) {
    return v == ROM_IF || v == ROM_EX || v == ROM_RE || v == ROM_RP ||
           v == ROM_FO || v == ROM_FA || v == ROM_EB;
}

static bool is_flash_word(uint32_t w) {
    if (is_flash_code(w))
        return true;
    switch (w) {
    // DIRECT_TX, and DIRECT_CSR through its xor, set and clear aliases, as in
    // the SDK's flash_do_cmd().  The base alone has innocent uses.
    case QMI_BASE + 4:
    case QMI_BASE + 0x1000u: case QMI_BASE + 0x2000u: case QMI_BASE + 0x3000u:
        return true;
    }
    return false;
}

// Finds the erase and program lookups.  False if there are others, or any sign
// of another way to write to flash.  A code in any register counts, and so does
// one stored as a word (a literal, or a table of codes to look up), or two as
// adjacent halfwords (a table of 16-bit codes).
static bool scan_codes(const img_t *m, uint32_t *erase, uint32_t *program) {
    uint32_t n_re = 0, n_rp = 0, n_if = 0, n_ex = 0;
    for (uint32_t off = 0; off < m->len; off += 2) {
        uint32_t w = word(m, off), h = w & 0xffffu;
        if (!(off & 3) && is_flash_word(w))
            return false;
        uint32_t h2 = w >> 16;
        if ((is_flash_code(h) && (is_flash_code(h2) || h2 == ROM_FC)) ||
            (h == ROM_FC && is_flash_code(h2)))
            return false;
        if (!is_movw(h, h2))
            continue;
        switch (movw_imm(h, h2)) {
        case ROM_RE: *erase = off; n_re++; break;
        case ROM_RP: *program = off; n_rp++; break;
        case ROM_IF: n_if++; break;
        case ROM_EX: n_ex++; break;
        case ROM_FO:
        case ROM_FA:
        case ROM_EB: return false;
        }
    }
    // Both functions look up IF and EX, so a third is something else that
    // takes the flash over: flash_do_cmd() can send it any command.
    return n_re == 1 && n_rp == 1 && n_if == 2 && n_ex == 2;
}

// Nothing outside w branches into it past its entry.
static bool entered_only_at_top(const img_t *m, const writer_t *w) {
    for (uint32_t off = 0; off < m->len; off += 2) {
        uint32_t to;
        if (off == w->entry)
            off = w->end;
        if (!branch_target(m, off, &to) || to <= w->entry || to >= w->end)
            continue;
        // Compilers that do not know the failure call never returns put a
        // branch back behind it.
        if (off != w->fail + 4 || to != w->checked)
            return false;
    }
    // Nor does it call into itself: walk() took any target in the image.
    for (uint32_t i = 0; i < w->helpers; i++)
        if (w->helper[i] >= w->entry && w->helper[i] < w->end)
            return false;
    return true;
}

static void wr16(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void patch(uint8_t *image, const writer_t *w, uint32_t slot_offset) {
    uint8_t *p = image + w->patch;
    uint32_t r = w->offset_reg;
    wr16(p, 0xea40u | r);                  // orr.w r1, offset, count
    wr16(p + 2, 0x0100u | w->count_reg);
    wr16(p + 4, 0x0dc9u);                  // lsrs r1, r1, #23
    wr16(p + 6, 0xd100u | ((w->fail - (w->patch + 10)) >> 1 & 0xffu));  // bne.n
    wr16(p + 8, 0xf500u | r);              // add.w offset, offset, #slot
    wr16(p + 10, (slot_offset == 0x400000u ? 0x0080u : 0x0000u) | r << 8);
    wr16(p + 12, 0x2104u);                 // movs r1, #4
}

uf2_err_t uf2_patch_flash_writers(uint8_t *image, uint32_t len,
                                  uint32_t slot_offset) {
    const img_t m = {image, len};
    writer_t e, p;
    uint32_t erase, program;
    if ((slot_offset != 0x400000u && slot_offset != 0x800000u) ||
        len > UF2_SLOT_SIZE || !scan_codes(&m, &erase, &program) ||
        !find_writer(&m, erase, false, &e) ||
        !find_writer(&m, program, true, &p))
        return UF2_ERR_WRITER_UNKNOWN;
    // Built from the same source: the same bound, and the same helpers called
    // the same way.
    if (e.bound != p.bound || e.helpers != p.helpers || e.sp_arg != p.sp_arg ||
        memcmp(e.helper, p.helper, sizeof(e.helper)) != 0 ||
        !(e.end <= p.entry || p.end <= e.entry) ||
        !entered_only_at_top(&m, &e) || !entered_only_at_top(&m, &p))
        return UF2_ERR_WRITER_UNKNOWN;
    patch(image, &e, slot_offset);
    patch(image, &p, slot_offset);
    return UF2_OK;
}
