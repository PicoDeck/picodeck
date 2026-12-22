#include "uf2_plan.h"

#include <string.h>

// UF2 block header (boot/uf2.h; no SDK headers here).
#define MAGIC_START0        0x0A324655u
#define MAGIC_START1        0x9E5D5157u
#define MAGIC_END           0x0AB16F30u
#define FLAG_NOT_MAIN_FLASH 0x00000001u
#define FLAG_FAMILY_ID      0x00002000u
#define FAMILY_RP2040       0xe48bff56u
#define FAMILY_ABSOLUTE     0xe48bff57u  // the RP2350-E10 workaround block
#define FAMILY_ARM_S        0xe48bff59u
#define FAMILY_RISCV        0xe48bff5au
#define FAMILY_ARM_NS       0xe48bff5bu

// picobin (boot/picobin.h), read as the bootrom does (varm_blocks.c).
#define BLOCK_START        0xffffded3u
#define BLOCK_END          0xab123579u
#define BLOCK_BUFFER_SIZE  0x280u  // the bootrom's: all it sees of a block
#define IMAGE_DEF_MAX_SIZE 0x180u
#define ITEM_2BS_SIZE      0x80u   // item type bit: its size is 16 bits
#define ITEM_SIGNATURE     0x09u
#define ITEM_PARTITION     0x0au
#define ITEM_SALT          0x0cu
#define ITEM_HASH_DEF      0x47u
#define ITEM_HASH_VALUE    0x4bu
#define ITEM_IGNORED       0x7eu
#define ITEM_STOP          0x7fu   // ends the bootrom's parse of a block early
#define ITEM_LAST          0xffu
// A block is an IMAGE_DEF if its first item starts 0x42 (IMAGE_TYPE), 1 word.
#define IMAGE_DEF_ITEM     0x0142u
// IMAGE_TYPE: type, security, CPU, chip and "try before you buy" fields,
// wanted EXE, S, Arm, RP2350, not TBYB (rom_chain_image() refuses TBYB).
#define IMAGE_TYPE_MASK    0xf73fu
#define IMAGE_TYPE_WANT    0x1021u
// The one word of the SDK's own IMAGE_TYPE item, no option set.
#define IMAGE_TYPE_PLAIN   0x10210142u
// The first word of the SDK's VERSION item: 2 words, no OTP rows, so no rollback
// version.  The bootrom only compares the other word between IMAGE_DEFs.
#define VERSION_PLAIN      0x00000248u
#define FLASH_END          (UF2_IMAGE_BASE + 0x1000000u)  // the XIP window

#define IMAGE_DEF_WINDOW 4096u  // the bootrom looks for a block here
#define MAX_LOOP_BLOCKS  16     // SDK images have 1 or 2

// Binary Info (pico/binary_info).
#define BI_MARKER_START   0x7188ebf2u
#define BI_MARKER_END     0xe71aa390u
#define BI_SEARCH_BYTES   1024u
#define BI_TYPE_ID_STRING 6u
#define BI_TAG_RP         0x5052u
#define BI_ID_PROGRAM     0x02031c86u
#define BI_MAX_ENTRIES    256u
#define BI_MAX_COPIES     8u

static uint32_t rd16(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static uint32_t rd32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, sizeof(v));  // RP2350 and the hosts are little-endian
    return v;
}

static bool bit_get(const uint8_t *map, uint32_t i) {
    return map[i / 8] & (1u << (i % 8));
}

static void bit_set(uint8_t *map, uint32_t i) {
    map[i / 8] |= (uint8_t)(1u << (i % 8));
}

void uf2_plan_init(uf2_plan_t *plan) { memset(plan, 0, sizeof(*plan)); }

static uf2_err_t take_block(uf2_plan_t *plan, const uint8_t *block,
                            uint8_t *image, uint32_t cap) {
    if (rd32(block) != MAGIC_START0 || rd32(block + 4) != MAGIC_START1 ||
        rd32(block + 508) != MAGIC_END)
        return UF2_ERR_MAGIC;
    uint32_t flags = rd32(block + 8);
    if (flags & FLAG_NOT_MAIN_FLASH)
        return UF2_OK;
    if (!(flags & FLAG_FAMILY_ID))
        return UF2_ERR_NO_FAMILY;
    switch (rd32(block + 28)) {
    case FAMILY_ARM_S:    break;
    case FAMILY_ABSOLUTE: return UF2_OK;  // never written
    case FAMILY_RP2040:   return UF2_ERR_RP2040;
    case FAMILY_RISCV:    return UF2_ERR_RISCV;
    case FAMILY_ARM_NS:   return UF2_ERR_NONSECURE;
    default:              return UF2_ERR_FAMILY;
    }

    uint32_t addr = rd32(block + 12);
    if (rd32(block + 16) != UF2_PAGE_SIZE || addr % UF2_PAGE_SIZE)
        return UF2_ERR_PAGE;
    if (addr >> 28 == 2)
        return UF2_ERR_RAM_ONLY;
    if (addr < UF2_IMAGE_BASE || addr >= FLASH_END)
        return UF2_ERR_NOT_FLASH;
    if (addr - UF2_IMAGE_BASE >= UF2_SLOT_SIZE)
        return UF2_ERR_RANGE;
    uint32_t off = addr - UF2_IMAGE_BASE;
    if (off + UF2_PAGE_SIZE > cap)
        return UF2_ERR_NO_MEMORY;

    uint32_t no = rd32(block + 20), num = rd32(block + 24);
    if (num > UF2_MAX_PAGES || no >= num ||
        (plan->num_blocks && num != plan->num_blocks))
        return UF2_ERR_NUMBERING;
    plan->num_blocks = num;

    const uint8_t *data = block + 32;
    uint32_t page = off / UF2_PAGE_SIZE;
    if (bit_get(plan->pages, page)) {
        if (memcmp(image + off, data, UF2_PAGE_SIZE) != 0)
            return UF2_ERR_OVERLAP;
    } else {
        if (bit_get(plan->numbers, no))
            return UF2_ERR_NUMBERING;  // one number, two addresses
        if (off > plan->image_len)
            memset(image + plan->image_len, 0xFF, off - plan->image_len);
        memcpy(image + off, data, UF2_PAGE_SIZE);
        bit_set(plan->pages, page);
        if (off + UF2_PAGE_SIZE > plan->image_len)
            plan->image_len = off + UF2_PAGE_SIZE;
    }
    if (!bit_get(plan->numbers, no)) {
        bit_set(plan->numbers, no);
        plan->got_blocks++;
    }
    return UF2_OK;
}

uf2_err_t uf2_plan_block(uf2_plan_t *plan, const uint8_t block[UF2_BLOCK_SIZE],
                         uint8_t *image, uint32_t cap) {
    if (plan->err == UF2_OK)
        plan->err = take_block(plan, block, image, cap);
    return plan->err;
}

typedef struct {
    uint32_t link;       // signed offset to the next block in the loop
    bool image_def;      // an IMAGE_DEF
    bool wrong_type;     // ... that is not an Arm secure RP2350 EXE
    bool partition;      // has a partition table
    bool sealed;         // has a hash, signature or salt
    bool other;          // has an item uf2_boot_t's plain does not allow
    uint32_t size;       // markers included
} picobin_t;

typedef enum {
    BLOCK_OK,
    BLOCK_NONE,     // no start marker here
    BLOCK_OVERRUN,  // items run past the buffer: the bootrom searches on
    BLOCK_BAD,      // malformed: the bootrom gives up on the image
} block_t;

// The block at off (< len, word aligned).  Past len is erased flash, which
// reads as a LAST item of the wrong size: BLOCK_BAD.
static block_t parse_block(const uint8_t *img, uint32_t len, uint32_t off,
                           picobin_t *b) {
    memset(b, 0, sizeof(*b));
    if (len - off < 4 || rd32(img + off) != BLOCK_START)
        return BLOCK_NONE;
    const uint8_t *p = img + off;
    uint32_t avail = len - off;
    uint32_t pos = 4;
    bool rejected = false;
    while (pos < BLOCK_BUFFER_SIZE) {
        if (pos + 4 > avail)
            return BLOCK_BAD;
        uint8_t type = p[pos];
        uint32_t words =
            (type & ITEM_2BS_SIZE) ? rd16(p + pos + 1) : p[pos + 1];
        if (words == 0)
            return BLOCK_BAD;
        if (type == ITEM_LAST) {
            // LAST holds the size of the items before it; then link, marker.
            if (rejected || words != (pos - 4) / 4 || pos + 12 > BLOCK_BUFFER_SIZE ||
                pos + 12 > avail || rd32(p + pos + 8) != BLOCK_END)
                return BLOCK_BAD;
            b->link = rd32(p + pos + 4);
            b->size = pos + 12;
            if (rd16(p + 4) == IMAGE_DEF_ITEM) {
                b->image_def = true;
                // Oversized is wrong too: the bootrom still reads it.
                b->wrong_type =
                    (rd16(p + 6) & IMAGE_TYPE_MASK) != IMAGE_TYPE_WANT ||
                    pos + 12 > IMAGE_DEF_MAX_SIZE;
            }
            return BLOCK_OK;
        }
        // Bit 7 of the type only says how wide the size is.
        uint32_t item = type & ~ITEM_2BS_SIZE;
        if (item == ITEM_PARTITION)
            b->partition = true;
        if (item == ITEM_HASH_DEF || item == ITEM_HASH_VALUE ||
            item == ITEM_SIGNATURE || item == ITEM_SALT)
            b->sealed = true;
        if (item != ITEM_IGNORED && rd32(p + pos) != VERSION_PLAIN &&
            !(pos == 4 && rd32(p + pos) == IMAGE_TYPE_PLAIN))
            b->other = true;
        // The bootrom stops parsing at type 0x7f, then finds the size short
        // unless that was the one word left before LAST.
        if (item == ITEM_STOP &&
            !(words == 1 && pos + 8 <= avail && p[pos + 4] == ITEM_LAST))
            rejected = true;
        pos += words * 4;
    }
    return BLOCK_OVERRUN;
}

// The first block in the first 4 KB, and the loop it starts.
uf2_err_t uf2_boot_info(const uint8_t *img, uint32_t len, uf2_boot_t *info) {
    picobin_t b;
    uf2_boot_t found = {.plain = true};
    uint32_t first = 0;
    for (;; first += 4) {
        if (first >= IMAGE_DEF_WINDOW || first >= len)
            return UF2_ERR_NO_IMAGE_DEF;
        block_t r = parse_block(img, len, first, &b);
        if (r == BLOCK_OK)
            break;
        if (r == BLOCK_BAD)
            return UF2_ERR_BOOT_INFO;
    }
    bool early_def = false, wrong = false, partition = false;
    uint32_t off = first;
    for (int n = 0;; n++) {
        early_def |= b.image_def && off < IMAGE_DEF_WINDOW;
        wrong |= b.wrong_type;
        partition |= b.partition;
        found.sealed |= b.sealed;
        found.plain &= !b.other;
        if (off + b.size > found.end)
            found.end = off + b.size;
        uint32_t next = off + b.link;  // wraps for a negative link
        if (next == first)
            break;
        if (n + 1 >= MAX_LOOP_BLOCKS || next >= len || next % 4 ||
            parse_block(img, len, next, &b) != BLOCK_OK)
            return UF2_ERR_BOOT_INFO;
        off = next;
    }
    if (partition)
        return UF2_ERR_PARTITION;
    if (wrong)
        return UF2_ERR_IMAGE_TYPE;
    if (!early_def)
        return UF2_ERR_NO_IMAGE_DEF;
    *info = found;
    return UF2_OK;
}

typedef struct {
    uf2_read_fn read;
    void *ctx;
    uint32_t copies; // entries used in copy[]
    struct { uint32_t src, dst, end; } copy[BI_MAX_COPIES];
} bi_t;

// Image offset of a Binary Info pointer: flash, or RAM the copy table fills.
static bool bi_offset(const bi_t *bi, uint32_t addr, uint32_t *off) {
    for (uint32_t i = 0; i < bi->copies; i++) {
        if (addr >= bi->copy[i].dst && addr < bi->copy[i].end) {
            addr = bi->copy[i].src + (addr - bi->copy[i].dst);
            break;
        }
    }
    if (addr < UF2_IMAGE_BASE || addr - UF2_IMAGE_BASE >= UF2_SLOT_SIZE)
        return false;
    *off = addr - UF2_IMAGE_BASE;
    return true;
}

static bool bi_string(const bi_t *bi, uint32_t off, char *out, size_t cap) {
    uint8_t chunk[16];
    uint32_t have = 0, used = 0;
    size_t n = 0;
    while (n + 1 < cap) {
        if (used == have) {
            // A whole chunk may run past the image; then byte by byte.
            have = sizeof(chunk);
            if (!bi->read(bi->ctx, off, chunk, have)) {
                have = 1;
                if (!bi->read(bi->ctx, off, chunk, have))
                    break;
            }
            off += have;
            used = 0;
        }
        uint8_t c = chunk[used++];
        if (!c)
            break;
        out[n++] = (c >= 0x20 && c <= 0x7e) ? (char)c : '?';
    }
    out[n] = '\0';
    return n > 0;
}

// hdr: marker, entries start, entries end, copy table, end marker.
static bool bi_name(bi_t *bi, const uint8_t *hdr, char *out, size_t cap) {
    uint8_t buf[64];
    uint32_t off;
    uint32_t table = rd32(hdr + 12);
    bi->copies = 0;
    if (bi_offset(bi, table, &off)) {
        uint32_t n = 0;
        for (; n < BI_MAX_COPIES; n++, off += 12) {
            if (!bi->read(bi->ctx, off, buf, 12) || rd32(buf) == 0)
                break;
            bi->copy[n].src = rd32(buf);
            bi->copy[n].dst = rd32(buf + 4);
            bi->copy[n].end = rd32(buf + 8);
        }
        bi->copies = n;
    }

    uint32_t start = rd32(hdr + 4), end = rd32(hdr + 8), array;
    if (end <= start || !bi_offset(bi, start, &array))
        return false;
    uint32_t count = (end - start) / 4;
    if (count > BI_MAX_ENTRIES)
        count = BI_MAX_ENTRIES;
    for (uint32_t i = 0; i < count; i += sizeof(buf) / 4) {
        uint32_t batch = count - i;
        if (batch > sizeof(buf) / 4)
            batch = sizeof(buf) / 4;
        if (!bi->read(bi->ctx, array + i * 4, buf, batch * 4))
            return false;
        for (uint32_t j = 0; j < batch; j++) {
            uint8_t e[12];
            if (!bi_offset(bi, rd32(buf + j * 4), &off) ||
                !bi->read(bi->ctx, off, e, sizeof(e)))
                continue;
            if (rd16(e) != BI_TYPE_ID_STRING || rd16(e + 2) != BI_TAG_RP ||
                rd32(e + 4) != BI_ID_PROGRAM)
                continue;
            return bi_offset(bi, rd32(e + 8), &off) &&
                   bi_string(bi, off, out, cap);
        }
    }
    return false;
}

bool uf2_program_name(uf2_read_fn read, void *ctx, char *out, size_t cap) {
    if (!cap)
        return false;
    out[0] = '\0';
    bi_t bi = {.read = read, .ctx = ctx};
    uint8_t chunk[128];
    for (uint32_t base = 0; base < BI_SEARCH_BYTES; base += sizeof(chunk)) {
        if (!read(ctx, base, chunk, sizeof(chunk)))
            break;
        for (uint32_t i = 0; i < sizeof(chunk); i += 4) {
            uint8_t hdr[20];
            if (rd32(chunk + i) == BI_MARKER_START &&
                read(ctx, base + i, hdr, sizeof(hdr)) &&
                rd32(hdr + 16) == BI_MARKER_END)
                return bi_name(&bi, hdr, out, cap);
        }
    }
    return false;
}

typedef struct {
    const uint8_t *p;
    uint32_t len;
} mem_t;

static bool mem_read(void *ctx, uint32_t off, void *dst, uint32_t n) {
    const mem_t *m = ctx;
    if (off > m->len || n > m->len - off)
        return false;
    memcpy(dst, m->p + off, n);
    return true;
}

static bool is_picodeck(const char *name) {
    const char *want = "picodeck";
    while (*want && (*name | 0x20) == *want)
        name++, want++;
    return !*want && !*name;
}

uf2_err_t uf2_plan_finish(uf2_plan_t *plan, const uint8_t *image) {
    if (plan->err != UF2_OK)
        return plan->err;
    if (!plan->num_blocks)
        return UF2_ERR_EMPTY;
    if (plan->got_blocks != plan->num_blocks)
        return UF2_ERR_MISSING;
    if (!bit_get(plan->pages, 0))
        return UF2_ERR_BOOT_INFO;  // no vector table at the image's start
    uf2_boot_t boot;
    uf2_err_t err = uf2_boot_info(image, plan->image_len, &boot);
    if (err != UF2_OK)
        return err;
    mem_t m = {image, plan->image_len};
    char name[16]; // longer than "picodeck", so truncation cannot match it
    if (uf2_program_name(mem_read, &m, name, sizeof(name)) && is_picodeck(name))
        return UF2_ERR_PICODECK;
    return UF2_OK;
}

static uint32_t writer_flag(uint32_t code) {
    switch (code) {
    case 0x4552: return UF2_WRITER_RE;  // 'R','E'
    case 0x5052: return UF2_WRITER_RP;  // 'R','P'
    case 0x4f46: return UF2_WRITER_FO;  // 'F','O'
    default:     return 0;
    }
}

// The flag for a literal load whose target is image offset at.
static uint32_t literal_flag(const uint8_t *image, uint32_t len, uint32_t at) {
    // at may have wrapped below zero; then it fails the same test.
    return at < len && len - at >= 4 ? writer_flag(rd32(image + at)) : 0;
}

uint32_t uf2_scan_flash_writers(const uint8_t *image, uint32_t len) {
    uint32_t found = 0;
    // Every halfword, as instruction boundaries are unknown.
    for (uint32_t off = 0; off + 2 <= len; off += 2) {
        uint32_t hw = rd16(image + off);
        uint32_t pc = (off + 4) & ~3u;
        if ((hw & 0xff00u) == 0x4800u) {  // ldr r0, [pc, #imm8 * 4]
            found |= literal_flag(image, len, pc + (hw & 0xffu) * 4);
            continue;
        }
        if (hw < 0xf000u || off + 4 > len)
            continue;
        uint32_t hw2 = rd16(image + off + 2);
        if ((hw & 0xfbf0u) == 0xf240u && (hw2 & 0x8f00u) == 0) {  // movw r0
            found |= writer_flag((hw & 0xfu) << 12 | (hw & 0x400u) << 1 |
                                 (hw2 & 0x7000u) >> 4 | (hw2 & 0xffu));
        } else if ((hw & 0xff7fu) == 0xf85fu && (hw2 & 0xf000u) == 0) {
            // ldr.w r0, [pc, #+/-imm12]
            uint32_t imm = hw2 & 0xfffu;
            found |= literal_flag(image, len,
                                  (hw & 0x80u) ? pc + imm : pc - imm);
        }
    }
    return found;
}

const char *uf2_err_text(uf2_err_t err) {
    switch (err) {
    case UF2_OK:                return "OK";
    case UF2_ERR_MAGIC:         return "This is not a UF2 file, or the file is damaged.";
    case UF2_ERR_PAGE:          return "This UF2 file is laid out in a way PicoDeck can't read.";
    case UF2_ERR_NUMBERING:     return "This UF2 file is damaged: its block numbering does not add up.";
    case UF2_ERR_NO_FAMILY:     return "This UF2 file does not say which chip it is for.";
    case UF2_ERR_RP2040:        return "This program is for the RP2040 (Pico 1), not the RP2350.";
    case UF2_ERR_RISCV:         return "This program is built for RISC-V. PicoDeck runs only Arm programs.";
    case UF2_ERR_NONSECURE:     return "This program is built for Arm non-secure mode, which PicoDeck can't run.";
    case UF2_ERR_FAMILY:        return "This UF2 file is not an RP2350 program.";
    case UF2_ERR_RAM_ONLY:      return "This program runs only from RAM, which PicoDeck can't start.";
    case UF2_ERR_NOT_FLASH:     return "This program is built for a memory address that is not in flash.";
    case UF2_ERR_RANGE:         return "This program does not fit in the 4 MB of flash PicoDeck gives it.";
    case UF2_ERR_NO_MEMORY:     return "Not enough free memory to load this program. Reboot and try again.";
    case UF2_ERR_OVERLAP:       return "This UF2 file is damaged: it holds two versions of the same data.";
    case UF2_ERR_MISSING:       return "This UF2 file is incomplete. Copy or download it again.";
    case UF2_ERR_EMPTY:         return "This UF2 file holds no RP2350 program.";
    case UF2_ERR_NO_IMAGE_DEF:  return "This file lacks the start-up information an RP2350 program needs.";
    case UF2_ERR_BOOT_INFO:     return "This program's start-up information is damaged.";
    case UF2_ERR_IMAGE_TYPE:    return "This file is not marked as a program for the RP2350's Arm cores.";
    case UF2_ERR_PARTITION:     return "This file sets up a flash partition table, which PicoDeck can't run.";
    case UF2_ERR_PICODECK:      return "This is PicoDeck itself. Update it from the App Store instead.";
    case UF2_ERR_SAVES_TO_FLASH:
        return "This program saves to flash, which PicoDeck can't run yet.";
    case UF2_ERR_WRITER_UNKNOWN:
        return "PicoDeck doesn't recognise how this program saves to flash.";
    case UF2_ERR_SEALED:
        return "This program is signed or checksummed, so PicoDeck can't adapt it.";
    case UF2_ERR_START_UNKNOWN:
        return "PicoDeck doesn't recognise how this program starts.";
    case UF2_ERR_NO_ROOM:
        return "This program has no room for the start-up code PicoDeck must add.";
    }
    return "PicoDeck can't run this file.";
}
