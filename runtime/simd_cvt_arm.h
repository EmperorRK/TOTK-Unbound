// Conversions between half, single and double precision on an Arm host, with the names of those in simd_cvt.h (part of simd.h).
// Each is the instruction that was lifted, and the host's FPCR is the game's.
#pragma once

#define FP_CONVERT(name, from, from_width, to, to_width, instruction)                                           \
    CPU_INLINE to name(Cpu *c, from x) {                                                                        \
        to r;                                                                                                   \
        (void)c;                                                                                                \
        __asm__(instruction " %" to_width "0, %" from_width "1" : "=w"(r) : "w"(x));                            \
        return r;                                                                                               \
    }
FP_CONVERT(simd_s2d, float, "s", double, "d", "fcvt")
FP_CONVERT(simd_d2s, double, "d", float, "s", "fcvt")
FP_CONVERT(simd_d2s_odd, double, "d", float, "s", "fcvtxn")    // rounds to odd whatever FPCR says
FP_CONVERT(half_from_float, float, "s", float16_t, "h", "fcvt")
FP_CONVERT(half_from_double, double, "d", float16_t, "h", "fcvt")
FP_CONVERT(float_from_half, float16_t, "h", float, "s", "fcvt")
FP_CONVERT(double_from_half, float16_t, "h", double, "d", "fcvt")
#undef FP_CONVERT

CPU_INLINE uint16_t half_bits(float16_t h) { return ((union { float16_t value; uint16_t bits; }){h}).bits; }
CPU_INLINE float16_t simd_half_of(uint16_t bits) { return ((union { uint16_t bits; float16_t value; }){bits}).value; }
CPU_INLINE float simd_h2s(Cpu *c, uint16_t h) { return float_from_half(c, simd_half_of(h)); }
CPU_INLINE double simd_h2d(Cpu *c, uint16_t h) { return double_from_half(c, simd_half_of(h)); }
CPU_INLINE uint16_t simd_s2h(Cpu *c, float x) { return half_bits(half_from_float(c, x)); }
CPU_INLINE uint16_t simd_dd2h(Cpu *c, double x) { return half_bits(half_from_double(c, x)); }

// FCVTL of halves (size 0) or singles, from the lower or the upper half of the register
CPU_INLINE u128 longer_floats(int size, vu64 v, int part) {
    vu64 half = {v[part]}, r;
    if (size == 0) __asm__("fcvtl %0.4s, %1.4h" : "=w"(r) : "w"(half));
    else __asm__("fcvtl %0.2d, %1.2s" : "=w"(r) : "w"(half));
    return (u128)r;
}
#define sv_fcvtl(c, size, part, d, n) VSET(d, longer_floats(size, VREG(vu64, n), part))

// FCVTN to halves (size 0) or singles, and FCVTXN
CPU_INLINE uint64_t shorter_floats(int size, int odd, vu64 v) {
    vu64 r;
    if (size == 0) __asm__("fcvtn %0.4h, %1.4s" : "=w"(r) : "w"(v));
    else if (odd) __asm__("fcvtxn %0.2s, %1.2d" : "=w"(r) : "w"(v));
    else __asm__("fcvtn %0.2s, %1.2d" : "=w"(r) : "w"(v));
    return r[0];
}
#define sv_fcvtn(c, size, part, odd, d, n)                                                                      \
    do {                                                                                                        \
        uint64_t half_ = shorter_floats(size, odd, VREG(vu64, n));                                              \
        VSET(d, (u128)((part) ? (vu64){VS64(d), half_} : (vu64){half_}));                                       \
    } while (0)
