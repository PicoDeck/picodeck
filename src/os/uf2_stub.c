#include "uf2_stub.h"

#include <string.h>

#define SECTOR        4096u
#define SRAM_BASE     0x20000000u
#define SRAM_END      0x20082000u
#define XIP_WORDS     0x400e000cu  // boot RAM words 3 and 4
#define VECTORS_USED  8u           // SP and reset, all the boot ROM reads

// The listing in the header, as arm-none-eabi-as encodes it.  The literals
// follow: XIP_WORDS, mode, clkdiv, entry.
static const uint16_t s_code[10] = {
    0xb403,          // push  {r0, r1}
    0x4804,          // ldr   r0, [pc, #16]
    0x4904,          // ldr   r1, [pc, #16]
    0x6001,          // str   r1, [r0, #0]
    0x4904,          // ldr   r1, [pc, #16]
    0x6041,          // str   r1, [r0, #4]
    0xbc03,          // pop   {r0, r1}
    0xf8df, 0xf010,  // ldr.w pc, [pc, #16]
    0xbf00,          // nop: aligns the literals
};

_Static_assert(sizeof(s_code) + 16 == UF2_STUB_BYTES, "stub size");

static uint32_t rd32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, sizeof(v));  // RP2350 and the hosts are little-endian
    return v;
}

static void wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, sizeof(v)); }

bool uf2_xip_words_ok(uint32_t mode, uint32_t clkdiv) {
    return mode <= 3 && clkdiv >= 3 && clkdiv <= 24;
}

uf2_err_t uf2_add_start_stub(uint8_t *image, uint32_t *len, uint32_t cap,
                             uint32_t mode, uint32_t clkdiv) {
    uint32_t n = *len;
    if (!uf2_xip_words_ok(mode, clkdiv) || n == 0 || n % UF2_PAGE_SIZE ||
        n > cap || n > UF2_SLOT_SIZE)
        return UF2_ERR_START_UNKNOWN;

    uf2_boot_t boot;
    uf2_err_t err = uf2_boot_info(image, n, &boot);
    if (err != UF2_OK)
        return err;
    if (boot.sealed)
        return UF2_ERR_SEALED;
    // The SDK's linker script puts the end block last.  Anything after it, but
    // for the zeros that fill its page, may be a storage area of the guest's
    // that came with the file, and then the last sector is not safe.
    if (!boot.plain || boot.end <= n - UF2_PAGE_SIZE)
        return UF2_ERR_START_UNKNOWN;
    for (uint32_t i = boot.end; i < n; i++)
        if (image[i])
            return UF2_ERR_START_UNKNOWN;

    // The stub pushes 8 bytes, and enters the guest where the boot ROM would.
    uint32_t sp = rd32(image), entry = rd32(image + 4);
    if (sp % 8 || sp < SRAM_BASE + 8 || sp > SRAM_END || !(entry & 1) ||
        entry < UF2_IMAGE_BASE + VECTORS_USED ||
        entry >= UF2_IMAGE_BASE + boot.end)
        return UF2_ERR_START_UNKNOWN;

    uint32_t at = n, grow = UF2_PAGE_SIZE;
    if (n % SECTOR == 0) {
        at = (boot.end + 3) & ~3u;
        grow = 0;
        if (at > n || n - at < UF2_STUB_BYTES)
            return UF2_ERR_NO_ROOM;
    } else if (cap - n < grow) {
        return UF2_ERR_NO_MEMORY;
    }

    uint8_t *stub = image + at;
    memset(stub, 0xFF, grow);
    memcpy(stub, s_code, sizeof(s_code));
    wr32(stub + sizeof(s_code), XIP_WORDS);
    wr32(stub + sizeof(s_code) + 4, mode);
    wr32(stub + sizeof(s_code) + 8, clkdiv);
    wr32(stub + sizeof(s_code) + 12, entry);
    wr32(image + 4, (UF2_IMAGE_BASE + at) | 1);
    *len = n + grow;
    return UF2_OK;
}
