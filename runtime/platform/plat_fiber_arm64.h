// The assembly of plat_fiber_posix.c for 64-bit ARM. A called function keeps x19 to x28, the frame pointer x29, the stack
// pointer, the low halves of v8 to v15 and FPCR. Writing FPCR is slow, so it is written only when it changes.
#pragma once
#include "plat_asm.h"

typedef struct {
    uint64_t x19, x20, x21, x22, x23, x24, x25, x26, x27, x28, x29;
    void (*resume)(void);   // x30
    uint64_t d8_to_d15[8], fpcr, unused;
} Frame;
_Static_assert(sizeof(Frame) == 176, "fiber_swap stores this layout");

#define FRAME_OF(fn, arg) {.x19 = (uint64_t)(uintptr_t)(fn), .x20 = (uint64_t)(uintptr_t)(arg), .resume = plat_fiber_first}

// what is "stp" or "ldp", from a base register
#define ARM64_KEPT(what, base, at) \
    what " x19, x20, [" base ", #" at "]\n" what " x21, x22, [" base ", #" at " + 16]\n" what " x23, x24, [" base ", #" at " + 32]\n" \
    what " x25, x26, [" base ", #" at " + 48]\n" what " x27, x28, [" base ", #" at " + 64]\n" what " x29, x30, [" base ", #" at " + 80]\n" \
    what " d8, d9, [" base ", #" at " + 96]\n" what " d10, d11, [" base ", #" at " + 112]\n" what " d12, d13, [" base ", #" at " + 128]\n" \
    what " d14, d15, [" base ", #" at " + 144]\n"

#define PLAT_FIBER_CODE \
    PLAT_ASM_START("plat_fiber_swap") \
    "sub sp, sp, #176\n" \
    ARM64_KEPT("stp", "sp", "0") \
    "mrs x2, fpcr\n" \
    "str x2, [sp, #160]\n" \
    "mov x3, sp\n" \
    "str x3, [x0]\n" \
    "mov sp, x1\n"          /* from here on the other fiber's stack, laid out the same */ \
    "ldr x3, [sp, #160]\n" \
    "cmp x2, x3\n" \
    "b.eq 1f\n" \
    "msr fpcr, x3\n" \
    "1:\n" \
    ARM64_KEPT("ldp", "sp", "0") \
    "add sp, sp, #176\n" \
    "ret\n" PLAT_ASM_END("plat_fiber_swap") \
    /* where a new fiber's first switch returns to: x19 is its function, x20 the argument; stack walks end here */ \
    PLAT_ASM_START("plat_fiber_first") \
    "mov x29, #0\n" \
    "mov x30, #0\n" \
    "mov x0, x20\n" \
    "blr x19\n" \
    "brk #1\n" PLAT_ASM_END("plat_fiber_first")

// jumps: what a switch keeps, FPCR and the stack pointer
enum { JMP_SLOTS = 22 };
#define PLAT_JMP_CODE \
    PLAT_ASM_START("plat_jmp_save") \
    ARM64_KEPT("stp", "x0", "0") \
    "mrs x2, fpcr\n" \
    "mov x3, sp\n" \
    "stp x2, x3, [x0, #160]\n" \
    "mov w0, #0\n" \
    "ret\n" PLAT_ASM_END("plat_jmp_save") \
    PLAT_ASM_START("plat_jmp_go") \
    ARM64_KEPT("ldp", "x0", "0") \
    "ldp x2, x3, [x0, #160]\n" \
    "msr fpcr, x2\n" \
    "mov sp, x3\n" \
    "mov w0, #1\n" \
    "ret\n" PLAT_ASM_END("plat_jmp_go")
