#!/usr/bin/env python3
"""Start real guests in the simulator's Unicorn as the boot ROM would, with the
start stub of src/os/uf2_stub.c added, and check that it is invisible.

    make simulator   # builds Unicorn
    python3 tools/uf2_stub_check.py <file.uf2>...

Each guest is run as it is, and again padded so that it fills its last sector.
It is patched, given the stub, loaded, and entered at its reset vector
with every register set to a known value, twice: the second time through its own
vector table with other registers.  The stub must write the two words to boot
RAM and nothing else but the 8 bytes below SP, and reach the guest's original
entry point with all registers and flags as they were.  The guest's own
start-up code (the SDK's crt0) then runs to its first call out, with and without
the stub, and must go through the same register values.  Exits non-zero if any guest goes wrong or is
refused.  Local use: the guests are other people's programs and are not in the
repo.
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
#include "uf2_stub.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unicorn/unicorn.h>

#define BOOTRAM 0x400e0000u
#define LR      0xf5u  // the boot ROM's, after its blx
#define NREGS   17
#define MAX_STEPS 5000000u

static const int s_regs[NREGS] = {
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_R4,
    UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7, UC_ARM_REG_R8, UC_ARM_REG_R9,
    UC_ARM_REG_R10, UC_ARM_REG_R11, UC_ARM_REG_R12, UC_ARM_REG_SP,
    UC_ARM_REG_LR, UC_ARM_REG_XPSR, UC_ARM_REG_CONTROL};

static uint8_t *s_img;
static uint32_t s_len, s_sp;
static struct { int code, bootram, stack, other; } s_seen;

static uint32_t wd(uint32_t o) {
    uint32_t v;
    memcpy(&v, s_img + o, 4);
    return v;
}

static void on_code(uc_engine *uc, uint64_t pc, uint32_t size, void *user) {
    (void)uc, (void)pc, (void)size, (void)user;
    s_seen.code++;
}

static void on_write(uc_engine *uc, uc_mem_type type, uint64_t at, int size,
                     int64_t value, void *user) {
    (void)uc, (void)type, (void)value, (void)user;
    if (size == 4 && (at == BOOTRAM + 12 || at == BOOTRAM + 16))
        s_seen.bootram++;
    else if (at >= s_sp - 8 && at + size <= s_sp)
        s_seen.stack++;
    else
        s_seen.other++;
}

static void check(uc_err err) {
    if (err != UC_ERR_OK) {
        printf("  Unicorn: %s\n", uc_strerror(err));
        exit(2);
    }
}

// What the guest's start-up code does until it leaves the image's first 1 KB
// (for runtime_init, or its own XIP setup code on the stack): each register's
// value at every step, hashed.
static uint32_t s_hash, s_steps;
static void on_start(uc_engine *uc, uint64_t pc, uint32_t size, void *user) {
    (void)size, (void)user;
    if (pc >= UF2_IMAGE_BASE + 0x400 || ++s_steps > MAX_STEPS) {
        uc_emu_stop(uc);
        return;
    }
    s_hash = (s_hash ^ (uint32_t)pc) * 0x01000193u;
    for (int i = 0; i < 16; i++) {
        uint32_t v;
        uc_reg_read(uc, s_regs[i], &v);
        s_hash = (s_hash ^ v) * 0x01000193u;
    }
}

static uc_engine *machine(void) {
    static const uint32_t boot_words[8] = {0x6850a201, 0x88526891, 0x04f54710};
    uc_engine *uc;
    check(uc_open(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS, &uc));
    check(uc_ctl_set_cpu_model(uc, UC_CPU_ARM_CORTEX_M33));
    check(uc_mem_map(uc, UF2_IMAGE_BASE, UF2_SLOT_SIZE, UC_PROT_READ | UC_PROT_EXEC));
    check(uc_mem_write(uc, UF2_IMAGE_BASE, s_img, s_len));
    check(uc_mem_map(uc, 0x20000000, 0x82000, UC_PROT_ALL));
    check(uc_mem_map(uc, BOOTRAM, 0x1000, UC_PROT_READ | UC_PROT_WRITE));
    check(uc_mem_write(uc, BOOTRAM, boot_words, sizeof(boot_words)));  // as seen
    check(uc_mem_map(uc, 0xd0000000, 0x1000, UC_PROT_READ | UC_PROT_WRITE));
    return uc;
}

static void set_regs(uc_engine *uc, uint32_t seed, uint32_t *in) {
    for (uint32_t i = 0; i < 13; i++)
        in[i] = seed | i * 0x01010101u;
    in[13] = s_sp;
    in[14] = LR;
    for (int i = 0; i < 15; i++)
        check(uc_reg_write(uc, s_regs[i], &in[i]));
    uint32_t flags = seed & 0xf8000000u;
    check(uc_reg_write(uc, UC_ARM_REG_XPSR_NZCVQ, &flags));
    for (int i = 15; i < NREGS; i++)
        check(uc_reg_read(uc, s_regs[i], &in[i]));
}

static bool enter(uc_engine *uc, uint32_t entry, uint32_t seed) {
    uint32_t in[NREGS], out, pc;
    set_regs(uc, seed, in);
    memset(&s_seen, 0, sizeof(s_seen));
    // As the boot ROM does it: SP and PC from the vector table.
    check(uc_emu_start(uc, wd(4), entry & ~1u, 0, 100));
    bool ok = s_seen.code == 8 && s_seen.bootram == 2 && s_seen.other == 0;
    check(uc_reg_read(uc, UC_ARM_REG_PC, &pc));
    ok &= pc == (entry & ~1u);
    for (int i = 0; i < NREGS; i++) {
        check(uc_reg_read(uc, s_regs[i], &out));
        if (s_regs[i] == UC_ARM_REG_XPSR)
            out &= ~(1u << 24);  // T, which Unicorn sets when it starts
        if (out != in[i])
            printf("  WRONG: register %d is %08x, was %08x\n", i, (unsigned)out,
                   (unsigned)in[i]);
        ok &= out == in[i];
    }
    uint32_t w[8];
    check(uc_mem_read(uc, BOOTRAM, w, sizeof(w)));
    ok &= w[0] == 0x6850a201 && w[1] == 0x88526891 && w[2] == 0x04f54710 &&
          w[3] == 3 && w[4] == 3 && !w[5] && !w[6] && !w[7];
    if (!ok)
        printf("  WRONG: %d instructions, %d boot RAM, %d stack, %d other writes, "
               "pc %08x, words %x %x\n", s_seen.code, s_seen.bootram, s_seen.stack,
               s_seen.other, (unsigned)pc, (unsigned)w[3], (unsigned)w[4]);
    return ok;
}

static uint32_t start_up(uc_engine *uc, uint32_t pc) {
    uc_hook hook;
    s_hash = s_steps = 0;
    check(uc_hook_add(uc, &hook, UC_HOOK_CODE, (void *)on_start, NULL, 1, 0));
    uc_err err = uc_emu_start(uc, pc | 1, 0, 0, 0);
    if (err != UC_ERR_OK || s_steps > MAX_STEPS)
        s_hash = 0;
    return s_hash;
}

// Moves the end block so that the image fills its last sector, with just room
// for the stub after it.
static void fill_sector(void) {
    uint32_t def = 0x100, end;
    while (wd(def) != 0xffffded3u)
        def += 4;
    end = def + wd(def + 12);  // the link follows one item and LAST
    uint32_t len = (s_len + 4095) & ~4095u, to = len - UF2_STUB_BYTES - 20;
    uint8_t block[20];
    memcpy(block, s_img + end, 20);
    memset(s_img + end, 0xA5, len - end);
    memset(s_img + to, 0, len - to);
    memcpy(s_img + to, block, 20);
    uint32_t link = to - def, back = def - to;
    memcpy(s_img + def + 12, &link, 4);
    memcpy(s_img + to + 12, &back, 4);
    s_len = len;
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
    uf2_plan_t *plan = malloc(sizeof(*plan));
    s_img = malloc(UF2_SLOT_SIZE);
    int bad = 0;
    for (int a = 2; a < 2 * argc; a++) {
        const char *path = argv[a / 2], *base = strrchr(path, '/');
        bool full = a % 2;
        base = base ? base + 1 : path;
        uf2_err_t err = load(path, plan) ? UF2_OK : UF2_ERR_MAGIC;
        if (err == UF2_OK)
            err = uf2_patch_flash_writers(s_img, s_len, 0x400000);
        if (err == UF2_OK && full)
            fill_sector();
        uint32_t was_len = s_len, entry = wd(4), in[NREGS];
        s_sp = wd(0);
        uint32_t plain = 0;
        if (err == UF2_OK) {
            uc_engine *uc = machine();
            set_regs(uc, 0xa0000000u, in);
            plain = start_up(uc, entry);
            uc_close(uc);
            err = uf2_add_start_stub(s_img, &s_len, UF2_SLOT_SIZE, 3, 3);
        }
        if (err != UF2_OK) {
            printf("%s: refused: %s\n", base, uf2_err_text(err));
            bad++;
            continue;
        }
        bool placed = full ? s_len == was_len && wd(4) - 1 - UF2_IMAGE_BASE ==
                                                     was_len - UF2_STUB_BYTES
                           : s_len == was_len + UF2_PAGE_SIZE &&
                                 wd(4) - 1 - UF2_IMAGE_BASE == was_len;
        uc_engine *uc = machine();
        uc_hook code, write;
        check(uc_hook_add(uc, &code, UC_HOOK_CODE, (void *)on_code, NULL, 1, 0));
        check(uc_hook_add(uc, &write, UC_HOOK_MEM_WRITE, (void *)on_write, NULL, 1, 0));
        bool ok = enter(uc, entry, 0x50000000u);
        ok &= enter(uc, entry, 0xa0000000u);  // again, as a restart would
        check(uc_hook_del(uc, code));
        check(uc_hook_del(uc, write));
        bool same = plain && start_up(uc, entry) == plain;
        uc_close(uc);
        ok &= placed;
        printf("%s%s: stub at 0x%x, entry 0x%x: %s; its start-up code %s over %u "
               "instructions\n", base, full ? " (full sector)" : "",
               (unsigned)(wd(4) - 1 - UF2_IMAGE_BASE), (unsigned)entry,
               ok ? "right" : "WRONG", same ? "does the same" : "DIFFERS",
               (unsigned)s_steps);
        bad += !ok || !same;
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
        exe = Path(tmp) / "uf2_stub_check"
        subprocess.run([os.environ.get("CC", "cc"), "-O2", "-Wall", "-I", SRC,
                        "-I", UNICORN / "unicorn-src" / "include", driver,
                        SRC / "uf2_plan.c", SRC / "uf2_patch.c",
                        SRC / "uf2_stub.c", "-o", exe,
                        "-Wl,--start-group", *libs, "-Wl,--end-group",
                        "-lpthread", "-lm"], check=True)
        sys.exit(subprocess.run([exe, *argv]).returncode)


if __name__ == "__main__":
    main(sys.argv[1:])
