// Fibers and jumps on Linux and macOS (platform.h, "fibers" and "jumps"). What a called function keeps is the processor's
// business: plat_fiber_x86.h, plat_fiber_arm64.h.
#include "plat_posix.h"
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

#ifndef MAP_STACK
#define MAP_STACK 0
#endif

// ---- fibers: a stack switch of our own, because swapcontext makes a system call on every switch to carry the signal mask,
// and the game switches often.
// A fiber that is not running has its kept registers on its own stack in the order of Frame, and sp points there.
void plat_fiber_swap(void **from_sp, void *to_sp);
void plat_fiber_first(void);
#ifdef __aarch64__
#include "plat_fiber_arm64.h"
#else
#include "plat_fiber_x86.h"
#endif
__asm__(PLAT_FIBER_CODE);

struct PlatFiber {
    void *sp;
    void *stack;   // its mapping; NULL for a thread's own context
    size_t size;
};

static __thread PlatFiber own;        // the calling thread's own context
static __thread PlatFiber *running;   // the fiber the calling thread runs

PlatFiber *plat_fiber_self(void) {
    own = (PlatFiber){0};
    return running = &own;
}

void plat_fiber_unself(void) { running = NULL; }

PlatFiber *plat_fiber_new(size_t stack, void (*fn)(void *arg), void *arg) {
    size_t page = (size_t)sysconf(_SC_PAGESIZE);
    PlatFiber *f = malloc(sizeof *f);
    if (!f) return NULL;
    // Memory is used as the stack grows. The lowest page stays closed, so an overflow faults and is reported.
    f->size = (stack + page - 1) / page * page + page;
    f->stack = mmap(NULL, f->size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_STACK, -1, 0);
    if (f->stack == MAP_FAILED || mprotect((char *)f->stack + page, f->size - page, PROT_READ | PROT_WRITE)) {
        if (f->stack != MAP_FAILED) munmap(f->stack, f->size);
        free(f);
        return NULL;
    }
    Frame *first = (Frame *)((char *)f->stack + f->size) - 2;   // one Frame of room above, never used
    *first = (Frame)FRAME_OF(fn, arg);
    f->sp = first;
    return f;
}

// Never inlined: the thread that comes out of the switch may be another one than went in, and code around an inlined
// copy could keep this thread's address of running.
__attribute__((noinline)) void plat_fiber_switch(PlatFiber *to) {
    PlatFiber *from = running;
    running = to;   // on this thread, which runs it from now on
    plat_fiber_swap(&from->sp, to->sp);
}

void plat_fiber_free(PlatFiber *f) {
    if (f && f->stack) munmap(f->stack, f->size);
    free(f);
}

// ---- jumps
_Static_assert(sizeof(PlatJmp) >= JMP_SLOTS * 8, "the assembly names its slots by offset");
__asm__(PLAT_JMP_CODE);
