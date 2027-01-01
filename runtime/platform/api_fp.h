// The processor's floating-point control register: the MXCSR of an x86 processor, the FPCR of an Arm one. Lifted code sets
// the rounding mode and the treatment of denormals for every guest instruction that depends on them, so this is inline.
#pragma once
#include <stdint.h>
#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#define PLAT_FP_DAZ (1u << 6)       // denormals that are read count as 0
#define PLAT_FP_RC_MASK (3u << 13)  // rounding: 0 to nearest, 1 << 13 down, 2 << 13 up, 3 << 13 towards 0
#define PLAT_FP_FTZ (1u << 15)      // results that would be denormal become 0
static inline uint32_t plat_fp_get(void) { return _mm_getcsr(); }
static inline void plat_fp_set(uint32_t bits) { _mm_setcsr(bits); }
static inline void plat_pause(void) { _mm_pause(); }   // tells the processor that this loop waits for another thread
#elif defined(__aarch64__)
#define PLAT_FP_DAZ (1u << 24)      // FZ does both
#define PLAT_FP_RC_MASK (3u << 22)  // rounding: 0 to nearest, 1 << 22 up, 2 << 22 down, 3 << 22 towards 0
#define PLAT_FP_FTZ (1u << 24)
static inline uint32_t plat_fp_get(void) {
    uint64_t bits;
    __asm__ volatile("mrs %0, fpcr" : "=r"(bits));
    return (uint32_t)bits;
}
static inline void plat_fp_set(uint32_t bits) { __asm__ volatile("msr fpcr, %0" : : "r"((uint64_t)bits)); }
static inline void plat_pause(void) { __asm__ volatile("isb"); }   // YIELD does nothing on most; this waits as long as PAUSE does
#else
static inline void plat_pause(void) {}
#endif
