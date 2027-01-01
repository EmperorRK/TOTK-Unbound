// A thread's signal stack, for plat_thread_linux.c and plat_thread_darwin.c.
#pragma once
#include <signal.h>
#include <sys/mman.h>

enum { SIGNAL_STACK = 64 << 10 };   // a signal frame with AVX-512 state alone takes several KiB

static void *signal_stack_add(void) {
    stack_t now;
    if (sigaltstack(NULL, &now) || !(now.ss_flags & SS_DISABLE)) return NULL;   // it has one
    void *p = mmap(NULL, SIGNAL_STACK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return NULL;
    sigaltstack(&(stack_t){.ss_sp = p, .ss_size = SIGNAL_STACK}, NULL);
    return p;
}

void plat_signal_stack(void) { signal_stack_add(); }

// Given back by the thread itself while no handler runs on it. macOS wants a size even then.
static void signal_stack_drop(void *p) {
    if (p && !sigaltstack(&(stack_t){.ss_flags = SS_DISABLE, .ss_size = SIGNAL_STACK}, NULL)) munmap(p, SIGNAL_STACK);
}
