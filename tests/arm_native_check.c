// Each lifted instruction next to the instruction itself, on an Arm host. tests/arm_native_check.py writes the table of
// both (tests[]) and the operands, and builds and runs this.
//
//     arm_native_check <operands> <cases> <seed>
//
// Registers, flags and memory have to be the same bit by bit. With NATIVE, the form of our builds (RT_FPNATIVE), clang may
// exchange the operands of a sum or a product, so a NaN there may be another one; such results are counted apart.
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ucontext.h>

#include "cpu.h"
#include "platform/plat_asm.h"

#ifndef __APPLE__
#error "the signal handler knows macOS only"
#endif

typedef struct { uint32_t word; int memory; LiftedFn lifted; const char *body; } Test;
extern const Test tests[];
extern const unsigned test_count;
extern const uint32_t instructions[];   // pairs of the instruction and RET

enum { BUFFER = 0x14000, MIDDLE = 0x2000 };
static _Alignas(16384) uint8_t buffer[BUFFER], first[BUFFER], theirs_after[BUFFER];

typedef struct { _Alignas(16) uint64_t x[32]; uint64_t nzcv, fpcr; __uint128_t v[32]; } State;
_Static_assert(offsetof(State, nzcv) == 256 && offsetof(State, v) == 272, "run_instruction has these offsets");

// Runs the code at `code` from the registers of s and leaves them there. Neither X18, which is the system's, nor X30, which
// holds the way back, nor SP takes part.
void run_instruction(State *s, const uint32_t *code);
#define PAIRS(what, base)                                                                                       \
    what " x2, x3, [" base ", #16]\n" what " x4, x5, [" base ", #32]\n" what " x6, x7, [" base ", #48]\n"           \
    what " x8, x9, [" base ", #64]\n" what " x10, x11, [" base ", #80]\n" what " x12, x13, [" base ", #96]\n"       \
    what " x14, x15, [" base ", #112]\n" what " x16, x17, [" base ", #128]\n" what " x20, x21, [" base ", #160]\n"  \
    what " x22, x23, [" base ", #176]\n" what " x24, x25, [" base ", #192]\n" what " x26, x27, [" base ", #208]\n"  \
    what " x28, x29, [" base ", #224]\n"
#define VECTOR_2(what, base, n, m) what " q" #n ", q" #m ", [" base ", #272 + 16 * " #n "]\n"
#define VECTORS(what, base)                                                                                     \
    VECTOR_2(what, base, 0, 1) VECTOR_2(what, base, 2, 3) VECTOR_2(what, base, 4, 5) VECTOR_2(what, base, 6, 7)     \
    VECTOR_2(what, base, 8, 9) VECTOR_2(what, base, 10, 11) VECTOR_2(what, base, 12, 13) VECTOR_2(what, base, 14, 15) \
    VECTOR_2(what, base, 16, 17) VECTOR_2(what, base, 18, 19) VECTOR_2(what, base, 20, 21) VECTOR_2(what, base, 22, 23) \
    VECTOR_2(what, base, 24, 25) VECTOR_2(what, base, 26, 27) VECTOR_2(what, base, 28, 29) VECTOR_2(what, base, 30, 31)
__asm__(PLAT_ASM_START("run_instruction")
        "stp x29, x30, [sp, #-192]!\nmov x29, sp\n"
        "stp x19, x20, [sp, #16]\nstp x21, x22, [sp, #32]\nstp x23, x24, [sp, #48]\nstp x25, x26, [sp, #64]\nstp x27, x28, [sp, #80]\n"
        "stp d8, d9, [sp, #96]\nstp d10, d11, [sp, #112]\nstp d12, d13, [sp, #128]\nstp d14, d15, [sp, #144]\n"
        "mrs x9, fpcr\nstp x0, x9, [sp, #160]\n"
        "ldp x9, x10, [x0, #256]\nmsr nzcv, x9\nmsr fpcr, x10\n"
        "mov x30, x1\n" VECTORS("ldp", "x0") PAIRS("ldp", "x0")
        "ldr x19, [x0, #152]\nldp x0, x1, [x0]\n"
        "blr x30\n"
        "ldr x30, [sp, #160]\n"
        "stp x0, x1, [x30]\nstr x19, [x30, #152]\n" PAIRS("stp", "x30") VECTORS("stp", "x30")
        "mrs x9, nzcv\nstr x9, [x30, #256]\nldr x9, [sp, #168]\nmsr fpcr, x9\n"
        "ldp d14, d15, [sp, #144]\nldp d12, d13, [sp, #128]\nldp d10, d11, [sp, #112]\nldp d8, d9, [sp, #96]\n"
        "ldp x27, x28, [sp, #80]\nldp x25, x26, [sp, #64]\nldp x23, x24, [sp, #48]\nldp x21, x22, [sp, #32]\nldp x19, x20, [sp, #16]\n"
        "ldp x29, x30, [sp], #192\nret\n" PLAT_ASM_END("run_instruction"));

static volatile sig_atomic_t refused;
static void on_signal(int number, siginfo_t *info, void *context) {
    (void)info;
    _STRUCT_ARM_THREAD_STATE64 *regs = &((ucontext_t *)context)->uc_mcontext->__ss;
    if (regs->__pc < (uintptr_t)instructions || regs->__pc >= (uintptr_t)(instructions + 2 * test_count)) signal(number, SIG_DFL);
    else refused = number, regs->__pc += 4;
}

static uint64_t seed;
static uint64_t chance(void) {   // splitmix64
    uint64_t z = seed += 0x9e3779b97f4a7c15ull;
    z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ z >> 27) * 0x94d049bb133111ebull;
    return z ^ z >> 31;
}

static struct { uint64_t v, x; } sizes;   // of the two pools of operands (tests/diff/values.py)
static u128 *v_pool;
static uint64_t *x_pool;
static void read_pools(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f || fread(&sizes, sizeof sizes, 1, f) != 1) exit(2);
    v_pool = malloc(sizes.v * 16), x_pool = malloc(sizes.x * 8);
    if (!v_pool || !x_pool || fread(v_pool, 16, sizes.v, f) != sizes.v || fread(x_pool, 8, sizes.x, f) != sizes.x) exit(2);
    fclose(f);
}

// One source made from another: the same number, the opposite one, or a neighbour. Random ones never meet like that.
static void relate(State *s, uint32_t w) {
    unsigned from = w >> 5 & 31, to = chance() & 1 ? w >> 16 & 31 : w & 31, wide = chance() & 1;
    vu64 v = (vu64)s->v[from];
    vu32 n = (vu32)v;
    switch (chance() % 4) {
    case 1: wide ? (v ^= 1ull << 63) : (n ^= 1u << 31); break;
    case 2: wide ? (v += 1) : (n += 1); break;
    case 3: wide ? (v -= 1) : (n -= 1); break;
    }
    s->v[to] = wide ? (u128)v : (u128)n;
}

static void prepare(State *s, const Test *t) {
    uint32_t w = t->word;
    for (int i = 0; i < 31; i++) s->x[i] = x_pool[chance() % sizes.x];
    for (int i = 0; i < 32; i++) s->v[i] = v_pool[chance() % sizes.v];
    s->x[18] = s->x[30] = s->x[31] = 0;
    s->nzcv = (chance() & 15) << 28;
    s->fpcr = chance() % 10 < 3 ? 0 : (chance() & 31) << 22;
    if ((w >> 25 & 7) == 7 && chance() % 10 < 4) relate(s, w);
    if (!t->memory) return;
    unsigned n = w >> 5 & 31, m = w >> 16 & 31, extend = w >> 13 & 7;
    if ((w & 0x3B200C00) == 0x38200800 && m != 31 && m != n) {   // with an index
        s->x[m] = extend == 2 ? chance() & 255 : (uint64_t)(int64_t)((int)(chance() % 320) - 64);
        if (extend == 2 || extend == 6) s->x[m] = (uint32_t)s->x[m] | chance() << 32;
    }
    int atomic = (w & 0x3F000000) == 0x08000000 || (w & 0x3F200C00) == 0x38200000;
    s->x[n] = (uintptr_t)buffer + MIDDLE + (chance() & 255 & (atomic ? ~15 : ~0));
}

static int is_nan(uint64_t b, int bits) { return bits == 64 ? b << 1 > 0xffe0000000000000 : (uint32_t)b << 1 > 0xff000000; }
// 0: the same; 1: only NaNs are others; 2: different
static int differs(const State *a, const State *b) {
    int worst = 0;
    if (memcmp(a->x, b->x, sizeof a->x) || a->nzcv != b->nzcv) return 2;
    for (int i = 0; i < 32; i++) {
        if (a->v[i] == b->v[i]) continue;
        vu64 p = (vu64)a->v[i], q = (vu64)b->v[i];
        vu32 r = (vu32)p, t = (vu32)q;
        int as_d = 1, as_s = 1;
        for (int k = 0; k < 2; k++) as_d &= p[k] == q[k] || (is_nan(p[k], 64) && is_nan(q[k], 64));
        for (int k = 0; k < 4; k++) as_s &= r[k] == t[k] || (is_nan(r[k], 32) && is_nan(t[k], 32));
        if (!as_d && !as_s) return 2;
        worst = 1;
    }
    return worst;
}

static void show(const State *at_first, const State *arm, const State *ours) {
    for (int i = 0; i < 31; i++)
        if (arm->x[i] != ours->x[i]) printf("    x%d: was %llx, Arm has %llx, ours %llx\n", i, at_first->x[i], arm->x[i], ours->x[i]);
    if (arm->nzcv != ours->nzcv) printf("    NZCV: was %llx, Arm has %llx, ours %llx\n", at_first->nzcv, arm->nzcv, ours->nzcv);
#define TWO(v) (unsigned long long)((v) >> 64), (unsigned long long)(v)
    for (int i = 0; i < 32; i++)
        if (arm->v[i] != ours->v[i]) printf("    v%d: was %016llx_%016llx, Arm has %016llx_%016llx, ours %016llx_%016llx\n", i, TWO(at_first->v[i]), TWO(arm->v[i]), TWO(ours->v[i]));
}

int main(int argc, char **argv) {
    if (argc < 4) return 2;
    read_pools(argv[1]);
    int cases = atoi(argv[2]), shown = 0;
    seed = strtoull(argv[3], NULL, 0);
    struct sigaction a = {.sa_sigaction = on_signal, .sa_flags = SA_SIGINFO};
    sigaction(SIGILL, &a, NULL), sigaction(SIGBUS, &a, NULL), sigaction(SIGSEGV, &a, NULL);
    for (int i = 0; i < BUFFER; i += 8) *(uint64_t *)(first + i) = chance();
    memcpy(buffer, first, BUFFER);
    uint64_t host = rt_get_fpcr();
    long long ran = 0, nans = 0;
    int wrong = 0, not_here = 0;
    static Cpu c;
    for (unsigned k = 0; k < test_count; k++) {
        const Test *t = &tests[k];
        int bad = 0;
        for (int i = 0; i < cases && !bad; i++) {
            State begin, arm, ours;
            memset(&begin, 0, sizeof begin);
            prepare(&begin, t);
            arm = begin, refused = 0;
            __asm__ volatile("clrex");
            run_instruction(&arm, instructions + 2 * k);
            if (refused) {
                not_here++, printf("%08x: signal %d; %s\n", t->word, (int)refused, t->body);
                break;
            }
            if (t->memory) memcpy(theirs_after, buffer, BUFFER), memcpy(buffer, first, BUFFER);
            memset(&c, 0, sizeof c);
            memcpy(c.x, begin.x, sizeof c.x), memcpy(c.v, begin.v, sizeof c.v);
            c.nzcv = begin.nzcv, c.fpcr = begin.fpcr, c.excl_addr = NO_RESERVATION;
            rt_fpcr_sync(&c);
            t->lifted(CPUB(&c));
            uint64_t left = rt_get_fpcr();
            rt_set_fpcr(host);
            ours = begin;
            memcpy(ours.x, c.x, sizeof c.x), memcpy(ours.v, c.v, sizeof c.v);
            ours.nzcv = c.nzcv & 0xf0000000;
            int how = differs(&arm, &ours), memory = t->memory && memcmp(buffer, theirs_after, BUFFER);
            if (t->memory) memcpy(buffer, first, BUFFER);
            ran++;
#ifdef NATIVE
            nans += how == 1, how = how == 1 ? 0 : how;
#endif
            if (!how && !memory && left == (host | begin.fpcr)) continue;
            bad = 1;
            if (shown++ > 30) continue;
            printf("%08x, FPCR %llx%s%s: %s\n", t->word, begin.fpcr, memory ? ", other memory" : "", left == (host | begin.fpcr) ? "" : ", FPCR changed", t->body);
            show(&begin, &arm, &ours);
        }
        wrong += bad;
    }
    printf("%u instructions, %lld cases, %d wrong, %d not on this processor, %lld with another NaN\n", test_count, ran, wrong, not_here, nans);
    return wrong || not_here;
}
