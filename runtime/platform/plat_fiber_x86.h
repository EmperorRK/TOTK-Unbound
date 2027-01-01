// The assembly of plat_fiber_posix.c for x86-64. The System V calling convention has a called function keep rbx, rbp, r12 to
// r15 and the floating-point control state; everything else is the caller's to save.
#pragma once

typedef struct {
    uint32_t mxcsr, x87;
    uint64_t rbx, rbp, r12, r13, r14, r15;
    void (*resume)(void);
} Frame;
_Static_assert(sizeof(Frame) == 64, "fiber_swap pushes this layout");

#define FRAME_OF(fn, arg) \
    {.mxcsr = 0x1f80, .x87 = 0x037f, .r12 = (uint64_t)(uintptr_t)(fn), .r13 = (uint64_t)(uintptr_t)(arg), .resume = plat_fiber_first}

#define PLAT_FIBER_CODE \
    ".text\n.p2align 4\n.globl plat_fiber_swap\n.type plat_fiber_swap, @function\n" \
    "plat_fiber_swap:\n" \
    ".cfi_startproc\n" \
    "leaq -56(%rsp), %rsp\n" \
    ".cfi_adjust_cfa_offset 56\n" \
    "stmxcsr (%rsp)\n" \
    "fnstcw 4(%rsp)\n" \
    "movq %rbx, 8(%rsp)\n" \
    "movq %rbp, 16(%rsp)\n" \
    "movq %r12, 24(%rsp)\n" \
    "movq %r13, 32(%rsp)\n" \
    "movq %r14, 40(%rsp)\n" \
    "movq %r15, 48(%rsp)\n" \
    "movq %rsp, (%rdi)\n" \
    "movq %rsi, %rsp\n"        /* from here on the other fiber's stack, laid out the same */ \
    "ldmxcsr (%rsp)\n" \
    "fldcw 4(%rsp)\n" \
    "movq 8(%rsp), %rbx\n" \
    "movq 16(%rsp), %rbp\n" \
    "movq 24(%rsp), %r12\n" \
    "movq 32(%rsp), %r13\n" \
    "movq 40(%rsp), %r14\n" \
    "movq 48(%rsp), %r15\n" \
    "leaq 56(%rsp), %rsp\n" \
    ".cfi_adjust_cfa_offset -56\n" \
    "ret\n" \
    ".cfi_endproc\n.size plat_fiber_swap, .-plat_fiber_swap\n" \
    /* Where a new fiber's first switch returns to: r12 is its function, r13 the argument. The function has to start */ \
    /* with rsp 8 below a multiple of 16, which the call makes so from an aligned one; aligned locals rely on it. */ \
    ".p2align 4\n.globl plat_fiber_first\n.type plat_fiber_first, @function\n" \
    "plat_fiber_first:\n" \
    ".cfi_startproc\n.cfi_undefined rip\n"   /* the outermost frame: stack walks end here */ \
    "andq $-16, %rsp\n" \
    "movq %r13, %rdi\n" \
    "callq *%r12\n" \
    "ud2\n" \
    ".cfi_endproc\n.size plat_fiber_first, .-plat_fiber_first\n"

// jumps: the kept registers, the return address, the stack pointer after the return and the control state
enum { JMP_SLOTS = 9 };
#define PLAT_JMP_CODE \
    ".text\n.p2align 4\n.globl plat_jmp_save\n.type plat_jmp_save, @function\n" \
    "plat_jmp_save:\n" \
    "movq (%rsp), %rdx\n" \
    "leaq 8(%rsp), %rax\n" \
    "movq %rdx, (%rdi)\n" \
    "movq %rax, 8(%rdi)\n" \
    "movq %rbx, 16(%rdi)\n" \
    "movq %rbp, 24(%rdi)\n" \
    "movq %r12, 32(%rdi)\n" \
    "movq %r13, 40(%rdi)\n" \
    "movq %r14, 48(%rdi)\n" \
    "movq %r15, 56(%rdi)\n" \
    "stmxcsr 64(%rdi)\n" \
    "fnstcw 68(%rdi)\n" \
    "xorl %eax, %eax\n" \
    "ret\n" \
    ".size plat_jmp_save, .-plat_jmp_save\n" \
    ".p2align 4\n.globl plat_jmp_go\n.type plat_jmp_go, @function\n" \
    "plat_jmp_go:\n" \
    "ldmxcsr 64(%rdi)\n" \
    "fldcw 68(%rdi)\n" \
    "movq 16(%rdi), %rbx\n" \
    "movq 24(%rdi), %rbp\n" \
    "movq 32(%rdi), %r12\n" \
    "movq 40(%rdi), %r13\n" \
    "movq 48(%rdi), %r14\n" \
    "movq 56(%rdi), %r15\n" \
    "movl $1, %eax\n" \
    "movq (%rdi), %rdx\n" \
    "movq 8(%rdi), %rsp\n" \
    "jmpq *%rdx\n" \
    ".size plat_jmp_go, .-plat_jmp_go\n"
