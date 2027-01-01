// The FP helpers of one precision on an Arm host, with the names and the meaning of those in simd_fp.h. simd.h includes this
// for FP_BITS 32 and 64, and FN(name) is name_s or name_d.
//
// The host has the very instructions that were lifted, and its FPCR is the game's (cpu.h rt_fpcr_sync): which NaN comes
// through, denormal numbers and the rounding modes all come out right by themselves. An asm statement keeps clang from
// swapping operands, which changes the NaN, and from computing in its own mode. RT_FPNATIVE, on in the builds, gives both up
// for the plain operations, which clang then combines with the code around them.
#if FP_BITS == 32
#define FN(name) SIMD_JOIN(name, s)
#define T float
#define U uint32_t
#define VT vf32
#define VU vu32
#define VS vs32
#define LANES 4
#define FRACTION 23
#define ONE "s"        // how an asm statement calls a register with one number, and one with a vector
#define ALL "4s"
#else
#define FN(name) SIMD_JOIN(name, d)
#define T double
#define U uint64_t
#define VT vf64
#define VU vu64
#define VS vs64
#define LANES 2
#define FRACTION 52
#define ONE "d"
#define ALL "2d"
#endif
#define SIGN ((U)1 << (FP_BITS - 1))

CPU_INLINE U FN(bits)(T x) { return ((union { T value; U bits; }){x}).bits; }
CPU_INLINE T FN(from)(U bits) { return ((union { U bits; T value; }){bits}).value; }
CPU_INLINE T FN(neg)(T x) { return FN(from)(FN(bits)(x) ^ SIGN); }
CPU_INLINE VT FN(vneg)(VT v) { return (VT)((VU)v ^ SIGN); }
CPU_INLINE VT FN(vsplat)(VT v, int lane, int Q) { return (VT)(Q || LANES == 2 ? (VU){} + ((VU)v)[lane] : (VU){((VU)v)[lane], ((VU)v)[lane]}); }

// One instruction on one number and on all lanes
#define ONE_1(name, r, a) __asm__(name " %" ONE "0, %" ONE "1" : "=w"(r) : "w"(a))
#define ONE_2(name, r, a, b) __asm__(name " %" ONE "0, %" ONE "1, %" ONE "2" : "=w"(r) : "w"(a), "w"(b))
#define ALL_1(name, r, a) __asm__(name " %0." ALL ", %1." ALL : "=w"(r) : "w"(a))
#define ALL_2(name, r, a, b) __asm__(name " %0." ALL ", %1." ALL ", %2." ALL : "=w"(r) : "w"(a), "w"(b))

// ---------------------------------------------------------------- arithmetic

// FMADD is a + b * d. FRECPS and FRSQRTS come with their first operand negated, which the instructions do themselves.
CPU_INLINE T FN(op)(Cpu *c, int op, T a, T b, T d) {
    (void)c;
    T r;
#ifdef RT_FPNATIVE
    switch (op) {
    case FOP_ADD: return a + b;
    case FOP_SUB: return a - b;
    case FOP_MUL: return a * b;
    case FOP_NMUL: return -(a * b);
    case FOP_DIV: return a / b;
    case FOP_SQRT: return __builtin_elementwise_sqrt(a);
    case FOP_ABD: return __builtin_elementwise_abs(a - b);
    case FOP_MADD: return __builtin_elementwise_fma(b, d, a);
    }
#endif
    switch (op) {
    case FOP_ADD: ONE_2("fadd", r, a, b); break;
    case FOP_SUB: ONE_2("fsub", r, a, b); break;
    case FOP_MUL: ONE_2("fmul", r, a, b); break;
    case FOP_NMUL: ONE_2("fnmul", r, a, b); break;
    case FOP_DIV: ONE_2("fdiv", r, a, b); break;
    case FOP_SQRT: ONE_1("fsqrt", r, a); break;
    case FOP_ABD: ONE_2("fabd", r, a, b); break;
    case FOP_MADD: __asm__("fmadd %" ONE "0, %" ONE "1, %" ONE "2, %" ONE "3" : "=w"(r) : "w"(b), "w"(d), "w"(a)); break;
    case FOP_MULX: ONE_2("fmulx", r, a, b); break;
    case FOP_RECPS: ONE_2("frecps", r, FN(neg)(a), b); break;
    case FOP_RSQRTS: ONE_2("frsqrts", r, FN(neg)(a), b); break;
    case FOP_MAX: ONE_2("fmax", r, a, b); break;
    case FOP_MIN: ONE_2("fmin", r, a, b); break;
    case FOP_MAXNM: ONE_2("fmaxnm", r, a, b); break;
    case FOP_MINNM: ONE_2("fminnm", r, a, b); break;
    default: __builtin_unreachable();
    }
    return r;
}

CPU_INLINE VT FN(vop)(Cpu *c, int op, VT a, VT b, VT d) {
    (void)c;
    VT r;
#ifdef RT_FPNATIVE
    switch (op) {
    case FOP_ADD: return a + b;
    case FOP_SUB: return a - b;
    case FOP_MUL: return a * b;
    case FOP_NMUL: return -(a * b);
    case FOP_DIV: return a / b;
    case FOP_SQRT: return __builtin_elementwise_sqrt(a);
    case FOP_ABD: return __builtin_elementwise_abs(a - b);
    case FOP_MADD: return __builtin_elementwise_fma(b, d, a);
    }
#endif
    switch (op) {
    case FOP_ADD: ALL_2("fadd", r, a, b); break;
    case FOP_SUB: ALL_2("fsub", r, a, b); break;
    case FOP_MUL: ALL_2("fmul", r, a, b); break;
    case FOP_NMUL: ALL_2("fmul", r, a, b); r = FN(vneg)(r); break;
    case FOP_DIV: ALL_2("fdiv", r, a, b); break;
    case FOP_SQRT: ALL_1("fsqrt", r, a); break;
    case FOP_ABD: ALL_2("fabd", r, a, b); break;
    case FOP_MADD: r = a; __asm__("fmla %0." ALL ", %1." ALL ", %2." ALL : "+w"(r) : "w"(b), "w"(d)); break;
    case FOP_MULX: ALL_2("fmulx", r, a, b); break;
    case FOP_RECPS: ALL_2("frecps", r, FN(vneg)(a), b); break;
    case FOP_RSQRTS: ALL_2("frsqrts", r, FN(vneg)(a), b); break;
    case FOP_MAX: ALL_2("fmax", r, a, b); break;
    case FOP_MIN: ALL_2("fmin", r, a, b); break;
    case FOP_MAXNM: ALL_2("fmaxnm", r, a, b); break;
    case FOP_MINNM: ALL_2("fminnm", r, a, b); break;
    default: __builtin_unreachable();
    }
    return r;
}

// ---------------------------------------------------------------- comparisons

// FCMP: the flags for equal, less, greater, and unordered
CPU_INLINE uint64_t FN(cmp)(Cpu *c, T a, T b) {
    (void)c;
    if (a == b) return 6u << 28;
    if (a < b) return 8u << 28;
    return a > b ? 2u << 28 : 3u << 28;
}

// FCMEQ, FCMGE, FCMGT and, of the absolute values, FACGE and FACGT (op 0 to 4): all bits of a lane where it holds
CPU_INLINE VU FN(vcmp)(Cpu *c, int op, VT a, VT b) {
    (void)c;
    if (op > 2) a = __builtin_elementwise_abs(a), b = __builtin_elementwise_abs(b);
    return (VU)(op == 0 ? a == b : op & 1 ? a >= b : a > b);
}

// ---------------------------------------------------------------- rounding, to and from integers

CPU_INLINE T FN(frint)(Cpu *c, T x, int rounding) {
    (void)c;
    T r;
    switch (rounding) {
    case ROUND_N: ONE_1("frintn", r, x); break;
    case ROUND_P: ONE_1("frintp", r, x); break;
    case ROUND_M: ONE_1("frintm", r, x); break;
    case ROUND_Z: ONE_1("frintz", r, x); break;
    case ROUND_A: ONE_1("frinta", r, x); break;
    default: ONE_1("frinti", r, x);      // FRINTX too, whose exception nobody sees
    }
    return r;
}
CPU_INLINE VT FN(vfrint)(Cpu *c, VT v, int rounding) {
    (void)c;
    VT r;
    switch (rounding) {
    case ROUND_N: ALL_1("frintn", r, v); break;
    case ROUND_P: ALL_1("frintp", r, v); break;
    case ROUND_M: ALL_1("frintm", r, v); break;
    case ROUND_Z: ALL_1("frintz", r, v); break;
    case ROUND_A: ALL_1("frinta", r, v); break;
    default: ALL_1("frinti", r, v);
    }
    return r;
}

#define TWO_TO(n) ((T)((u128)1 << (n)))   // n up to 64

// To an integer of `bits` bits, or to fixed point with `fraction` bits after the point, which is exact or saturates all the
// same. Out of range gives the nearest integer there is, and a NaN zero, as in the game.
#define TO_GENERAL(name, width, r, x) __asm__(name " %" width "0, %" ONE "1" : "=r"(r) : "w"(x))
CPU_INLINE uint64_t FN(toint)(Cpu *c, T x, int rounding, int fraction, int bits, int is_unsigned) {
    uint64_t r;
    uint32_t w;
    if (fraction) x *= TWO_TO(fraction);
    if (rounding != ROUND_Z) x = FN(frint)(c, x, rounding);
    if (bits == 32) {
        if (is_unsigned) TO_GENERAL("fcvtzu", "w", w, x);
        else TO_GENERAL("fcvtzs", "w", w, x);
        return w;
    }
    if (is_unsigned) TO_GENERAL("fcvtzu", "x", r, x);
    else TO_GENERAL("fcvtzs", "x", r, x);
    return r;
}
#undef TO_GENERAL
CPU_INLINE VU FN(vtoint)(Cpu *c, VT v, int rounding, int fraction, int is_unsigned) {
    VT x = fraction ? v * TWO_TO(fraction) : v;
    VU r;
    if (rounding != ROUND_Z) x = FN(vfrint)(c, x, rounding);
    if (is_unsigned) ALL_1("fcvtzu", r, x);
    else ALL_1("fcvtzs", r, x);
    return r;
}

// From an integer, rounded in the FPCR mode. The scaling of fixed point is exact.
#define FROM_GENERAL(name, width, r, v) __asm__(name " %" ONE "0, %" width "1" : "=w"(r) : "r"(v))
CPU_INLINE T FN(fromint)(Cpu *c, uint64_t v, int bits, int is_unsigned, int fraction) {
    (void)c;
    T r;
#ifdef RT_FPNATIVE
    r = bits == 32 ? is_unsigned ? (T)(uint32_t)v : (T)(int32_t)v : is_unsigned ? (T)v : (T)(int64_t)v;
#else
    if (bits == 32 && is_unsigned) FROM_GENERAL("ucvtf", "w", r, (uint32_t)v);
    else if (bits == 32) FROM_GENERAL("scvtf", "w", r, (uint32_t)v);
    else if (is_unsigned) FROM_GENERAL("ucvtf", "x", r, v);
    else FROM_GENERAL("scvtf", "x", r, v);
#endif
    return fraction ? r * (1 / TWO_TO(fraction)) : r;
}
#undef FROM_GENERAL
CPU_INLINE VT FN(vfromint)(Cpu *c, VU v, int fraction, int is_unsigned) {
    (void)c;
    VT r;
#ifdef RT_FPNATIVE
    r = is_unsigned ? CVT(v, VT) : CVT((VS)v, VT);
#else
    if (is_unsigned) ALL_1("ucvtf", r, v);
    else ALL_1("scvtf", r, v);
#endif
    return fraction ? r * (1 / TWO_TO(fraction)) : r;
}

// ---------------------------------------------------------------- estimates

CPU_INLINE T FN(recpe)(Cpu *c, T x) { T r; (void)c; ONE_1("frecpe", r, x); return r; }
CPU_INLINE T FN(rsqrte)(Cpu *c, T x) { T r; (void)c; ONE_1("frsqrte", r, x); return r; }
CPU_INLINE T FN(recpx)(Cpu *c, T x) { T r; (void)c; ONE_1("frecpx", r, x); return r; }
CPU_INLINE VT FN(vrecpe)(Cpu *c, VT v) { VT r; (void)c; ALL_1("frecpe", r, v); return r; }
CPU_INLINE VT FN(vrsqrte)(Cpu *c, VT v) { VT r; (void)c; ALL_1("frsqrte", r, v); return r; }

// ---------------------------------------------------------------- the forms the generator writes with registers
#if FP_BITS == 32
#define fp_op_s(c, op, d, n, m) FP_SETS(d, op_s(c, op, VSF32(n), VSF32(m), 0))
#define fp_fma_s(c, minus_a, minus_n, d, n, m, a)                                                               \
    FP_SETS(d, op_s(c, FOP_MADD, (minus_a) ? neg_s(VSF32(a)) : VSF32(a), (minus_n) ? neg_s(VSF32(n)) : VSF32(n), VSF32(m)))
#define SV_FOP_S(op, Q, d, a, b, e) VW(vf32, Q, d, vop_s(c, op, a, b, e))
// FMAXV and the like: of both halves, then of the two results
CPU_INLINE float across_lanes_s(Cpu *c, int op, vf32 v) {
    return op_s(c, op, op_s(c, op, v[0], v[1], 0), op_s(c, op, v[2], v[3], 0), 0);
}
#define sv_fred_s(c, op, d, n) FP_SETS(d, across_lanes_s(c, op, VREG(vf32, n)))
#else
#define fp_op_d(c, op, d, n, m) FP_SETD(d, op_d(c, op, VSF64(n), VSF64(m), 0))
#define fp_fma_d(c, minus_a, minus_n, d, n, m, a)                                                               \
    FP_SETD(d, op_d(c, FOP_MADD, (minus_a) ? neg_d(VSF64(a)) : VSF64(a), (minus_n) ? neg_d(VSF64(n)) : VSF64(n), VSF64(m)))
#define SV_FOP_D(op, Q, d, a, b, e) VW(vf64, Q, d, vop_d(c, op, a, b, e))
#endif
CPU_INLINE T FN(pair)(Cpu *c, int op, T a, T b) { return FN(op)(c, op, a, b, 0); }

#undef FN
#undef T
#undef U
#undef VT
#undef VU
#undef VS
#undef LANES
#undef FRACTION
#undef ONE
#undef ALL
#undef SIGN
#undef ONE_1
#undef ONE_2
#undef ALL_1
#undef ALL_2
#undef TWO_TO
