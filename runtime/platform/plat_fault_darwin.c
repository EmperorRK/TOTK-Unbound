// Faults on macOS (Apple silicon): the guarded read, the memory hook, the way back from an interruption and the crash report
// (platform.h, "virtual memory", "stopping another thread"). One handler takes the signals of a faulting instruction, on the
// thread's signal stack, and is there from the start.
#include "plat_darwin.h"
#include <dlfcn.h>
#include <signal.h>
#include <string.h>
#include <sys/ucontext.h>

#include "plat_asm.h"
#include "plat_fault.h"

__asm__(PLAT_PEEK_CODE);
// Every register has its final value but the stack pointer and the program counter, which only the system can set at once:
// the handler does.
__asm__(PLAT_ASM_START("plat_intr_back") "brk #0x70\n" PLAT_ASM_END("plat_intr_back"));

static int (*memory_hook)(uint64_t addr);
static void (*crash_hook)(const PlatCrash *c);

// The module that holds an address: *offset in it, and its file name as platform.h gives it (NULL for this executable, ""
// for none).
static const char *module_of(uintptr_t pc, uintptr_t *offset) {
    Dl_info of_pc, own;
    *offset = pc;
    if (!dladdr((void *)pc, &of_pc) || !of_pc.dli_fname) return "";
    *offset = pc - (uintptr_t)of_pc.dli_fbase;
    if (dladdr((void *)module_of, &own) && own.dli_fbase == of_pc.dli_fbase) return NULL;
    const char *slash = strrchr(of_pc.dli_fname, '/');
    return slash ? slash + 1 : of_pc.dli_fname;
}

// Apple's convention has every function that calls another keep a chain of frame pointers, each with the return address
// behind it. A function that calls none has its caller in the link register alone.
static void add_frame(PlatCrash *c, uint64_t pc) {
    enum { MOST = sizeof c->frames / sizeof *c->frames };
    if (!pc || c->nframes == MOST || (c->nframes && c->frames[c->nframes - 1] == pc)) return;
    c->frames[c->nframes] = pc;
    c->frame_module[c->nframes] = module_of(pc, &c->frame_offset[c->nframes]);
    c->nframes++;
}
static void add_frames(PlatCrash *c, const _STRUCT_ARM_THREAD_STATE64 *regs) {
    uint64_t at = regs->__fp, next[2];
    add_frame(c, regs->__lr);
    for (int i = 0; i < 64 && at && !(at & 7) && plat_mem_read(at, next, sizeof next); i++) {
        add_frame(c, next[1]);
        if (next[0] <= at) break;   // the stack grows down, so a caller's frame lies above
        at = next[0];
    }
}

enum { FETCH_FROM_BELOW = 0x20, FETCH = 0x21, DATA_FROM_BELOW = 0x24, DATA = 0x25, WRITING = 1 << 6 };   // ESR: its class, and a bit of a data abort
static int is_write(uint32_t esr) { return (esr >> 26 == DATA_FROM_BELOW || esr >> 26 == DATA) && esr & WRITING; }
// Whether the page was the reason: not there, or closed. Any other, such as an atomic store across 16 bytes, is there again
// however often the instruction is tried.
enum { MISALIGNED = 0x21 };
static int is_page(uint32_t esr) { return (esr >> 2 & 15) >= 1 && (esr >> 2 & 15) <= 3; }

static void report(int number, uint64_t addr, uint32_t esr, const _STRUCT_ARM_THREAD_STATE64 *regs) {
    PlatCrash c = {.code = (uint32_t)number, .rip = regs->__pc, .access = -1, .has_regs = 1};
    c.what = number == SIGSEGV || number == SIGBUS ? "access violation" : number == SIGILL ? "illegal instruction"
             : number == SIGTRAP ? "breakpoint" : "arithmetic exception";
    c.module = module_of(c.rip, &c.offset);
    if (number == SIGBUS && (esr & 63) == MISALIGNED) c.what = "misaligned access";
    if (number == SIGSEGV || number == SIGBUS) {
        c.access = esr >> 26 == FETCH_FROM_BELOW || esr >> 26 == FETCH ? 8 : is_write(esr);
        c.addr = addr;
    }
    for (int i = 0; i < 29; i++) c.gpr[i] = regs->__x[i];
    c.gpr[29] = regs->__fp, c.gpr[30] = regs->__lr, c.gpr[31] = regs->__sp;
    add_frames(&c, regs);
    crash_hook(&c);
}

static void on_fault(int number, siginfo_t *info, void *context) {
    _STRUCT_MCONTEXT64 *machine = ((ucontext_t *)context)->uc_mcontext;
    _STRUCT_ARM_THREAD_STATE64 *regs = &machine->__ss;
    (void)info;
    if (number == SIGTRAP && regs->__pc == (uintptr_t)plat_intr_back) {
        const uint64_t *last = (const uint64_t *)regs->__sp;
        regs->__pc = last[0];
        regs->__sp += last[1];
        return;
    }
    uint32_t esr = machine->__es.__esr;
    uint64_t addr = machine->__es.__far;
    // A page that is there but closed gives SIGBUS, one that is not SIGSEGV
    if ((number == SIGSEGV || number == SIGBUS) && is_write(esr) && is_page(esr)) {
        int kept = errno;   // the interrupted code may be about to ask for it
        // The guarded copy may be writing into a page that only the watch has closed. Any other fault in it is its answer
        int again = plat_darwin_written(addr) || (memory_hook && !plat_peek_faulted(regs->__pc) && memory_hook(addr));
        errno = kept;
        if (again) return;
    }
    if (plat_peek_faulted(regs->__pc)) {
        regs->__pc = (uintptr_t)plat_peek_failed;
        return;
    }
    if (crash_hook) report(number, addr, esr, regs);
    signal(number, SIG_DFL);   // the instruction runs again, faults again, and the system ends the process
}

__attribute__((constructor)) static void on_fault_from_start(void) {
    struct sigaction a = {.sa_sigaction = on_fault, .sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER};
    static const int numbers[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP};
    for (size_t i = 0; i < sizeof numbers / sizeof *numbers; i++) sigaction(numbers[i], &a, NULL);
    plat_signal_stack();
}

void plat_mem_fault_hook(int (*fn)(uint64_t addr)) { memory_hook = fn; }
void plat_mem_fault_reads(int on) { (void)on; }   // no page here needs a first read to become real
void plat_crash_hook(void (*fn)(const PlatCrash *c)) { crash_hook = fn; }

int plat_mem_read(uint64_t addr, void *out, size_t n) {
    return addr >= 0x10000 && plat_peek(out, (const void *)(uintptr_t)addr, n);   // nothing is mapped so low: no fault
}

// Not counted, as on Linux
void plat_mem_read_stats(uint64_t *reads, uint64_t *slow, uint64_t *max_ns, int reset) {
    (void)reset;
    *reads = *slow = *max_ns = 0;
}

uintptr_t plat_code_start(uintptr_t pc) {
    (void)pc;   // a stripped program names few functions, so the nearest one is often another function
    return 0;
}
