#pragma once

// Pure UF2 validation for guest firmware.
//
// Decides whether a third-party UF2 may be installed into a guest slot.  No
// Pico SDK, no I/O, no allocation: callers read the file and own every buffer.
//
//   1. uf2_plan_init()
//   2. uf2_plan_block()  - once per 512-byte block, in file order.  Accepted
//                          pages are copied into the caller's image buffer
//                          (gaps filled with 0xFF).  Stop at the first error.
//   3. uf2_plan_finish() - completeness, IMAGE_DEF, partition table and
//                          program name.
//
// uf2_scan_flash_writers() is separate: finish does not call it.
//
// uf2_plan_t is about 4 KB (two bitmaps): allocate it in PSRAM, not on a stack.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UF2_BLOCK_SIZE 512u
#define UF2_PAGE_SIZE  256u
#define UF2_IMAGE_BASE 0x10000000u  // image buffer offset 0
#define UF2_SLOT_SIZE  0x400000u    // nothing may lie past base + this
#define UF2_MAX_PAGES  (UF2_SLOT_SIZE / UF2_PAGE_SIZE)

// uf2_scan_flash_writers() flags: the bootrom function being looked up.
#define UF2_WRITER_RE 0x1u  // flash_range_erase
#define UF2_WRITER_RP 0x2u  // flash_range_program
#define UF2_WRITER_FO 0x4u  // flash_op

typedef enum {
    UF2_OK = 0,
    UF2_ERR_MAGIC,          // bad block magics
    UF2_ERR_PAGE,           // payload not 256 bytes on a 256-byte boundary
    UF2_ERR_NUMBERING,      // block_no / num_blocks inconsistent
    UF2_ERR_NO_FAMILY,      // block without a family id
    UF2_ERR_RP2040,
    UF2_ERR_RISCV,
    UF2_ERR_NONSECURE,
    UF2_ERR_FAMILY,         // any other family
    UF2_ERR_RAM_ONLY,       // targets SRAM
    UF2_ERR_NOT_FLASH,      // outside the flash window altogether
    UF2_ERR_RANGE,          // in flash, past base + UF2_SLOT_SIZE
    UF2_ERR_NO_MEMORY,      // inside the slot but past the caller's cap
    UF2_ERR_OVERLAP,        // same address, different content
    UF2_ERR_MISSING,        // not every block number arrived
    UF2_ERR_EMPTY,          // no rp2350-arm-s block at all
    UF2_ERR_NO_IMAGE_DEF,   // none in the first 4 KB
    UF2_ERR_BOOT_INFO,      // picobin block loop broken or too long
    UF2_ERR_IMAGE_TYPE,     // IMAGE_DEF is not an Arm secure RP2350 EXE
    UF2_ERR_PARTITION,      // partition table in the block loop
    UF2_ERR_PICODECK,       // program name is picodeck
    UF2_ERR_SAVES_TO_FLASH, // for callers of uf2_scan_flash_writers()
    UF2_ERR_WRITER_UNKNOWN, // from uf2_patch_flash_writers()
    UF2_ERR_SEALED,         // from uf2_add_start_stub(), as are the next two
    UF2_ERR_START_UNKNOWN,
    UF2_ERR_NO_ROOM,
} uf2_err_t;

typedef struct {
    uint32_t image_len;  // end of the highest page received
    uint32_t num_blocks; // from the accepted blocks; 0 before the first
    uint32_t got_blocks; // distinct block numbers received
    uf2_err_t err;       // first block error; later calls return it
    uint8_t pages[UF2_MAX_PAGES / 8];
    uint8_t numbers[UF2_MAX_PAGES / 8];
} uf2_plan_t;

void uf2_plan_init(uf2_plan_t *plan);

// image represents cap bytes from UF2_IMAGE_BASE upward.
uf2_err_t uf2_plan_block(uf2_plan_t *plan, const uint8_t block[UF2_BLOCK_SIZE],
                         uint8_t *image, uint32_t cap);

// image is the buffer the blocks went into.
uf2_err_t uf2_plan_finish(uf2_plan_t *plan, const uint8_t *image);

// What uf2_plan_finish() checks of the boot information, for code that changes
// an image it accepted.
typedef struct {
    uint32_t end;  // of the block that ends highest in the image
    bool sealed;   // a hash, signature or salt item, in any block
    bool plain;    // no item but IMAGE_TYPE (exactly an Arm secure RP2350 EXE),
                   // VERSION without a rollback version, and IGNORED: the
                   // bootrom takes SP and the entry point from the vector
                   // table at the image's start
} uf2_boot_t;

// Same errors as uf2_plan_finish(); info is set only on UF2_OK.
uf2_err_t uf2_boot_info(const uint8_t *image, uint32_t len, uf2_boot_t *info);

// Copies n bytes at image offset image_off; false if it cannot.
typedef bool (*uf2_read_fn)(void *ctx, uint32_t image_off, void *dst,
                            uint32_t n);

// The Binary Info program name, as printable ASCII (other bytes become '?'),
// truncated to cap - 1.  False if the image has none.  Makes a few hundred
// short reads at the very most, about 150 on the largest real firmware seen.
bool uf2_program_name(uf2_read_fn read, void *ctx, char *out, size_t cap);

// UF2_WRITER_* flags for every bootrom flash-write lookup code loaded into r0.
// A heuristic: code that drives the flash chip itself is not seen.
uint32_t uf2_scan_flash_writers(const uint8_t *image, uint32_t len);

// One sentence for the screen, saying what is wrong with the file.
const char *uf2_err_text(uf2_err_t err);
