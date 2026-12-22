#!/usr/bin/env python3
"""Run PicoDeck's UF2 validation (src/os/uf2_plan.c) and, for programs that save
to flash, its patcher (src/os/uf2_patch.c) and start stub (src/os/uf2_stub.c)
over a folder of UF2s.

    python3 tools/uf2_check.py <folder or file.uf2>...

Builds a small host driver for the module with $CC (default cc) in a temporary
directory and prints one verdict line per file; for a program that saves to
flash, the patcher's and the stub's.
"""

import os
import subprocess
import sys
import tempfile
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "src" / "os"

DRIVER = r"""
#include "uf2_patch.h"
#include "uf2_plan.h"
#include "uf2_stub.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const uint8_t *s_image;
static uint32_t s_len;

static bool rd(void *ctx, uint32_t off, void *dst, uint32_t n) {
    (void)ctx;
    if (off > s_len || n > s_len - off)
        return false;
    memcpy(dst, s_image + off, n);
    return true;
}

int main(int argc, char **argv) {
    uint8_t *image = malloc(UF2_SLOT_SIZE);
    uf2_plan_t *plan = malloc(sizeof(*plan));
    for (int i = 1; i < argc; i++) {
        const char *base = strrchr(argv[i], '/');
        base = base ? base + 1 : argv[i];
        FILE *f = fopen(argv[i], "rb");
        if (!f) {
            printf("%-44s cannot open\n", base);
            continue;
        }
        uf2_plan_init(plan);
        uf2_err_t err = UF2_OK;
        uint8_t block[UF2_BLOCK_SIZE];
        size_t got;
        while (err == UF2_OK && (got = fread(block, 1, sizeof(block), f)) > 0)
            err = got == sizeof(block)
                      ? uf2_plan_block(plan, block, image, UF2_SLOT_SIZE)
                      : UF2_ERR_MAGIC;
        fclose(f);
        if (err == UF2_OK)
            err = uf2_plan_finish(plan, image);
        uint32_t writers = 0, len = plan->image_len;
        uf2_err_t patch = UF2_OK, stub = UF2_OK;
        char name[64] = "";
        if (err == UF2_OK) {
            s_image = image;
            s_len = plan->image_len;
            uf2_program_name(rd, NULL, name, sizeof(name));
            writers = uf2_scan_flash_writers(image, plan->image_len);
            if (writers) {
                patch = uf2_patch_flash_writers(image, len, 0x400000);
                stub = uf2_add_start_stub(image, &len, UF2_SLOT_SIZE, 3, 3);
                err = patch != UF2_OK ? patch : stub;
            }
        }
        if (err == UF2_OK)
            printf("%-44s %s  %u KB, name \"%s\"", base,
                   writers ? "PATCH " : "ACCEPT",
                   (unsigned)(plan->image_len / 1024), name);
        else if (writers)
            printf("%-44s REFUSE  %s [%s%s%s]", base, uf2_err_text(err),
                   writers & UF2_WRITER_RE ? " RE" : "",
                   writers & UF2_WRITER_RP ? " RP" : "",
                   writers & UF2_WRITER_FO ? " FO" : "");
        else
            printf("%-44s REFUSE  %s", base, uf2_err_text(err));
        if (writers && stub == UF2_OK)
            printf("  (patch %s, stub at 0x%x)", patch == UF2_OK ? "ok" : "refused",
                   (unsigned)(image[4] | image[5] << 8 | image[6] << 16) - 1);
        else if (writers)
            printf("  (patch %s, stub refused: %s)",
                   patch == UF2_OK ? "ok" : "refused", uf2_err_text(stub));
        printf("\n");
    }
    return 0;
}
"""


def main(argv):
    if not argv:
        sys.exit(__doc__)
    files = []
    for arg in map(Path, argv):
        if arg.is_dir():
            files += sorted(p for p in arg.iterdir()
                            if p.suffix.lower() == ".uf2")
        else:
            files.append(arg)
    if not files:
        sys.exit("no .uf2 files")
    with tempfile.TemporaryDirectory() as tmp:
        driver = Path(tmp) / "driver.c"
        driver.write_text(DRIVER)
        exe = Path(tmp) / "uf2_check"
        subprocess.run([os.environ.get("CC", "cc"), "-O2", "-Wall", "-I", SRC,
                        driver, SRC / "uf2_plan.c", SRC / "uf2_patch.c",
                        SRC / "uf2_stub.c", "-o", exe], check=True)
        subprocess.run([exe, *files], check=True)


if __name__ == "__main__":
    main(sys.argv[1:])
