#!/usr/bin/env python3
"""Run real guests' flash functions, as src/os/uf2_patch.c patches them, in the
simulator's Unicorn, and check what reaches the boot ROM.

    make simulator   # builds Unicorn
    python3 tools/uf2_patch_check.py <file.uf2>...

The guest's own code runs, SDK helpers and assertion included; only the boot ROM
is replaced.  Each function is called with offsets inside, across and outside
the slot, and with sums that wrap.  Exits non-zero if any call goes wrong.
A file the patcher refuses is reported and skipped.  Local use: the guests are
other people's programs and are not in the repo.
"""

import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "src" / "os"
UNICORN = ROOT / "build_sim" / "_deps"

DRIVER = r"""
#include "uf2_patch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unicorn/unicorn.h>

#define LOOKUP 0x100u   // in the ROM; the functions it returns follow
#define FUNCS  0x200u
#define DONE   0x300u
#define STACK  0x20081000u

static uint8_t *s_img;
static uint32_t s_len;
static struct { int calls, bad; bool asserted; uint32_t code, arg[4]; } s_run;

static uint32_t hw(uint32_t o) { return s_img[o] | (uint32_t)s_img[o + 1] << 8; }
static uint32_t wd(uint32_t o) { return hw(o) | hw(o + 2) << 16; }

// hard_assertion_failure(): push {r3, lr}; ldr r0, ="Hard assert"; bl panic
static bool is_assert(uint32_t o) {
    if (o + 12 > s_len || wd(o) != 0x4801b508u)
        return false;
    uint32_t s = wd(((o + 6) & ~3u) + 4) - UF2_IMAGE_BASE;
    return s < s_len - 12 && memcmp(s_img + s, "Hard assert", 12) == 0;
}

static void on_code(uc_engine *uc, uint64_t pc, uint32_t size, void *user) {
    static const uint32_t codes[] = {0x4649, 0x5845, 0x4552, 0x5052, 0x4346, 0x4446};
    static const int regs[] = {UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2,
                               UC_ARM_REG_R3, UC_ARM_REG_R12};
    (void)size, (void)user;
    uint32_t r[5];
    if (pc >= UF2_IMAGE_BASE && pc < UF2_IMAGE_BASE + s_len &&
        is_assert((uint32_t)pc - UF2_IMAGE_BASE)) {
        s_run.asserted = true;
        uc_emu_stop(uc);
    }
    if (pc != LOOKUP && (pc < FUNCS || pc >= DONE))
        return;
    for (int i = 0; i < 5; i++)
        uc_reg_read(uc, regs[i], &r[i]);
    uint32_t ret = 0xdead0000u;
    if (pc == LOOKUP) {
        uint32_t n = 0;
        while (n < 6 && codes[n] != r[0])
            n++;
        // FLASH_DEVINFO is data (flag 0x40): a pointer to a pointer to it.
        s_run.bad |= n == 6 || r[1] != (n == 5 ? 0x40u : 4u);
        ret = n == 5 ? 0x400u : (FUNCS + n * 16) | 1;
    } else if (pc == FUNCS + 2 * 16 || pc == FUNCS + 3 * 16) {
        s_run.calls++;
        s_run.code = codes[(pc - FUNCS) / 16];
        memcpy(s_run.arg, r, sizeof(s_run.arg));
    }
    for (int i = 0; i < 5; i++)
        r[i] = i ? 0xdead0000u | (uint32_t)i : ret;
    for (int i = 0; i < 5; i++)
        uc_reg_write(uc, regs[i], &r[i]);
}

// False if it neither returned properly nor asserted.
static bool call(uint32_t entry, uint32_t a0, uint32_t a1, uint32_t a2) {
    static const uint32_t maps[][2] = {
        {0x18000000, 0x4000000}, {0x20000000, 0x82000},  // cache maintenance, SRAM
        {0x40040000, 0x4000}, {0x400d0000, 0x4000}, {0x400e0000, 0x1000}};
    uc_engine *uc;
    uc_hook hook;
    if (uc_open(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS, &uc) != UC_ERR_OK)
        exit(2);
    uint8_t rom[0x1000];
    for (uint32_t i = 0; i < sizeof(rom); i += 2)
        rom[i] = 0x70, rom[i + 1] = 0x47;  // bx lr
    uint32_t info[2] = {0x404, 0}, lookup = LOOKUP | 1;
    memcpy(rom + 0x16, &lookup, 2);
    memcpy(rom + 0x400, info, 8);
    uc_mem_map(uc, 0, sizeof(rom), UC_PROT_ALL);
    uc_mem_write(uc, 0, rom, sizeof(rom));
    for (unsigned i = 0; i < sizeof(maps) / sizeof(maps[0]); i++)
        uc_mem_map(uc, maps[i][0], maps[i][1], UC_PROT_ALL);
    uc_mem_write(uc, 0x400e0000, rom + 0x500, 256);  // the XIP setup function
    uc_mem_map(uc, UF2_IMAGE_BASE, UF2_SLOT_SIZE, UC_PROT_READ | UC_PROT_EXEC);
    uc_mem_write(uc, UF2_IMAGE_BASE, s_img, s_len);
    uc_hook_add(uc, &hook, UC_HOOK_CODE, (void *)on_code, NULL, 1, 0);

    uint32_t in[16] = {a0, a1, a2}, out;
    for (uint32_t i = 3; i < 13; i++)
        in[i] = 0xcafe0000u | i;
    in[13] = STACK, in[14] = DONE | 1;
    for (int i = 0; i < 13; i++)
        uc_reg_write(uc, UC_ARM_REG_R0 + i, &in[i]);
    uc_reg_write(uc, UC_ARM_REG_SP, &in[13]);
    uc_reg_write(uc, UC_ARM_REG_LR, &in[14]);
    memset(&s_run, 0, sizeof(s_run));
    uc_err err = uc_emu_start(uc, (UF2_IMAGE_BASE + entry) | 1, DONE, 0, 1000000);
    bool ok = err == UC_ERR_OK && !s_run.bad;
    if (err != UC_ERR_OK) {
        uc_reg_read(uc, UC_ARM_REG_PC, &out);
        printf("    %s at 0x%x\n", uc_strerror(err), (unsigned)out);
    }
    if (ok && !s_run.asserted) {
        uc_reg_read(uc, UC_ARM_REG_PC, &out);
        ok = out == DONE;
        uc_reg_read(uc, UC_ARM_REG_SP, &out);
        ok &= out == STACK;
        for (int i = 4; i < 12; i++) {
            uc_reg_read(uc, UC_ARM_REG_R0 + i, &out);
            ok &= out == in[i];
        }
    }
    uc_close(uc);
    return ok;
}

static bool load(const char *path, uf2_plan_t *plan) {
    uint8_t block[UF2_BLOCK_SIZE];
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    uf2_plan_init(plan);
    while (fread(block, 1, sizeof(block), f) == sizeof(block))
        if (uf2_plan_block(plan, block, s_img, UF2_SLOT_SIZE) != UF2_OK)
            break;
    fclose(f);
    s_len = plan->image_len;
    return uf2_plan_finish(plan, s_img) == UF2_OK;
}

int main(int argc, char **argv) {
    static const uint32_t in[][2] = {
        {0, 0x1000}, {0x1000, 0x3000}, {0x3ff000, 0x1000}, {0x123000, 0x100},
        {0, 0x400000}, {0x400000, 0},
        {0x3ff000, 0x2000}, {0x400000, 0x1000}, {0x800000, 0x1000},  // outside
        {0xfffff000, 0x1000}, {0xfffff000, 0x2000}, {0x1000, 0xfffff000},  // wrap
        {0x80000000, 0x80000000}};
    const uint32_t data = 0x20012340;
    uf2_plan_t *plan = malloc(sizeof(*plan));
    uint8_t *was = malloc(UF2_SLOT_SIZE);
    s_img = malloc(UF2_SLOT_SIZE);
    int bad = 0;
    for (int a = 1; a < argc; a++) {
        const char *base = strrchr(argv[a], '/');
        base = base ? base + 1 : argv[a];
        for (uint32_t slot = 0x400000; slot <= 0x800000; slot += 0x400000) {
            if (!load(argv[a], plan)) {
                printf("%s: not a valid guest\n", base);
                break;
            }
            memcpy(was, s_img, s_len);
            if (uf2_patch_flash_writers(s_img, s_len, slot) != UF2_OK) {
                printf("%s: the patcher refuses it\n", base);
                break;
            }
            int found = 0, right = 0, wrong = 0, wraps = 0;
            for (uint32_t o = 0; o < s_len; o += 2) {
                if (memcmp(was + o, s_img + o, 2) == 0)
                    continue;
                uint32_t entry = o, end = o + UF2_PATCH_BYTES;
                while (hw(entry) != 0xe92d)
                    entry -= 2;
                for (unsigned i = 0; i < sizeof(in) / sizeof(in[0]); i++) {
                    uint32_t off = in[i][0], n = in[i][1];
                    bool prog = found == 1;  // they are in source order
                    bool out = (uint64_t)off + n > 0x400000;
                    bool ok = call(entry, off, prog ? data : n, prog ? n : 0x5555);
                    if (out)
                        ok &= s_run.asserted && !s_run.calls;
                    else
                        ok &= !s_run.asserted && s_run.calls == 1 &&
                              s_run.code == (prog ? 0x5052 : 0x4552) &&
                              s_run.arg[0] == off + slot &&
                              s_run.arg[1] == (prog ? data : n) &&
                              s_run.arg[2] == (prog ? n : 0x10000) &&
                              (prog || s_run.arg[3] == 0xd8);
                    ok ? right++ : wrong++;
                    if (!ok)
                        printf("  WRONG: %s(0x%x, 0x%x)\n", prog ? "program" : "erase",
                               (unsigned)off, (unsigned)n);
                    // For the record: does the original let this through?
                    uint8_t *patched = s_img;
                    s_img = was;
                    call(entry, off, prog ? data : n, prog ? n : 0x5555);
                    wraps += out && s_run.calls;
                    s_img = patched;
                }
                found++;
                o = end - 2;
            }
            wrong += found != 2;
            printf("%s, slot at 0x%x: %d functions, %d calls right, %d wrong "
                   "(unpatched, %d out-of-range calls reach the ROM)\n",
                   base, (unsigned)slot, found, right, wrong, wraps);
            bad += wrong;
        }
    }
    return bad != 0;
}
"""


def main(argv):
    if not argv:
        sys.exit(__doc__)
    libs = [UNICORN / "unicorn-build" / f"lib{n}.a"
            for n in ("unicorn-static", "arm-softmmu", "unicorn-common")]
    if not all(lib.exists() for lib in libs):
        sys.exit("no Unicorn in build_sim: run make simulator first")
    with tempfile.TemporaryDirectory() as tmp:
        driver = Path(tmp) / "driver.c"
        driver.write_text(DRIVER)
        exe = Path(tmp) / "uf2_patch_check"
        subprocess.run([os.environ.get("CC", "cc"), "-O2", "-Wall", "-I", SRC,
                        "-I", UNICORN / "unicorn-src" / "include", driver,
                        SRC / "uf2_plan.c", SRC / "uf2_patch.c", "-o", exe,
                        "-Wl,--start-group", *libs, "-Wl,--end-group",
                        "-lpthread", "-lm"], check=True)
        sys.exit(subprocess.run([exe, *argv]).returncode)


if __name__ == "__main__":
    main(sys.argv[1:])
