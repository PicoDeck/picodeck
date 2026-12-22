#pragma once

// How the guest was entered, taken before the SDK's start-up code changes it:
// since SDK 2.2.0 that code enables interrupts itself, and a guest built with
// an older one runs with whatever it was given.
#include "hardware/structs/nvic.h"
#include "pico/runtime.h"
#include "pico/runtime_init.h"

#include <stdint.h>
#include <stdio.h>

static uint32_t s_entry_primask, s_entry_enabled[2];

static void note_entry(void) {
    __asm volatile("mrs %0, PRIMASK" : "=r"(s_entry_primask));
    s_entry_enabled[0] = nvic_hw->iser[0];
    s_entry_enabled[1] = nvic_hw->iser[1];
}
PICO_RUNTIME_INIT_FUNC_RUNTIME(note_entry, "00000");

static inline void print_entry(void) {
    printf("GUEST entry primask=%lu enabled=%08lx,%08lx\n",
           (unsigned long)s_entry_primask, (unsigned long)s_entry_enabled[0],
           (unsigned long)s_entry_enabled[1]);
}
