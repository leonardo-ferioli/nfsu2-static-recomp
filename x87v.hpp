#pragma once
// Virtual x87 FPU for generated code (generate_fast.py --x87 double | soft80): the guest's FPU stack lives in Cpu::regs instead
// of on the host FPU, so translated code runs on hosts without an x87 (arm64) and the arithmetic is the same on every host.
//
//   * the eight physical registers are the 16-byte slots at 0x1100 (the SLEIGH ST0..ST7 / MM0..MM7 registers), TOP is bits 11-13
//     of the status word at 0x10a2, C0..C3 are the bytes at 0x1090..0x1093, the control word is at 0x10a0 (0 reads as 0x27f, the
//     Win32 default: a freshly cleared processor needs no initialisation);
//   * double: a slot holds a double; arithmetic is done in double and, when the precision control says 24 bits, rounded to float
//     (double rounding is innocuous for + - * / sqrt at 24 bits), so it is bit-exact for the Win32 precision settings (24 and 53
//     bits) except for values that need the extended exponent or the 64-bit significand, rounding control is honoured only by
//     FRNDINT and FIST/FISTP, and the transcendental functions are libm's;
//   * soft80: a slot holds the 80-bit extended value and the arithmetic is x87_soft.hpp's (exact, all rounding and precision
//     modes); transcendental functions are computed in double and rounded (the real FPU's own are not correctly rounded either).
// Exception flags and the tag word are not modelled (masked exceptions, well-formed code), stack faults do not occur.
// insn<opcode, modrm>(R, operand) executes one instruction; the operand pointer is the effective address of a memory form.
#include "fast.hpp"
#include "x87_soft.hpp"
#include <cmath>
#include <cstdio>

namespace nfsu2raw::x87v {
using x87soft::Ctl;
enum : u32 { O_C0 = 0x1090, O_CW = 0x10a0, O_SW = 0x10a2, O_TW = 0x10a4, O_DEPTH = 0x10b0, O_TOP = 0x10b1, O_ST = 0x1100 };

inline u16 control_word(const u8* R) { const u16 c = r2(R + O_CW); return c ? c : u16(0x27f); }
inline unsigned top(const u8* R) { return R[O_TOP]; }                      // TOP lives in its own byte; the status word is composed on demand
inline void set_top(u8* R, unsigned t) { R[O_TOP] = u8(t & 7); }
inline u8* slot(u8* R, unsigned i) { return R + O_ST + 16 * ((top(R) + i) & 7); }
inline u16 status_word(const u8* R) {   // the stored word keeps the exception flags (only the sticky stack fault is ever set)
    return u16((r2(R + O_SW) & 0xff) | (top(R) << 11) | (R[O_C0] << 8) | (R[O_C0 + 1] << 9) | (R[O_C0 + 2] << 10) | (R[O_C0 + 3] << 14));
}
inline void set_status_word(u8* R, u16 sw) {
    w2(R + O_SW, sw & 0xff); set_top(R, (sw >> 11) & 7); R[O_C0] = (sw >> 8) & 1; R[O_C0 + 1] = (sw >> 9) & 1; R[O_C0 + 2] = (sw >> 10) & 1; R[O_C0 + 3] = (sw >> 14) & 1;
}
inline void set_cc(u8* R, unsigned c0, unsigned c1, unsigned c2, unsigned c3) { R[O_C0] = u8(c0); R[O_C0 + 1] = u8(c1); R[O_C0 + 2] = u8(c2); R[O_C0 + 3] = u8(c3); }

// ---- the two arithmetic back ends -----------------------------------------------------------------------------------------
struct SoftP {
    using T = x87soft::Ext;
    static T rd(const u8* p) { return x87soft::load(p); }
    static void wr(u8* p, T v) { x87soft::store(p, v); }
    static T add(T a, T b, const Ctl& c) { return x87soft::add(a, b, c); }
    static T sub(T a, T b, const Ctl& c) { return x87soft::add(a, b, c, true); }
    static T mul(T a, T b, const Ctl& c) { return x87soft::mul(a, b, c); }
    static T div(T a, T b, const Ctl& c) { return x87soft::div(a, b, c); }
    static T sqrt(T a, const Ctl& c) { return x87soft::sqrt(a, c); }
    static T rnd(T a, const Ctl& c) { return x87soft::rndint(a, c); }
    static T neg(T a) { return x87soft::negate(a); }
    static T abs(T a) { return x87soft::absolute(a); }
    static T from32(u32 b) { return x87soft::from_f32(b); }
    static T from64(u64 b) { return x87soft::from_f64(b); }
    static T fromi(s64 v) { return x87soft::from_int(v); }
    static T fromi16(s16 v) { return x87soft::from_int(v); }
    static T from80(const u8* p) { return x87soft::load(p); }
    static void to80(u8* p, T v) { x87soft::store(p, v); }
    static u32 to32(T v, const Ctl& c) { return x87soft::to_f32(v, c); }
    static u64 to64(T v, const Ctl& c) { return x87soft::to_f64(v, c); }
    static x87soft::IntResult toint(T v, unsigned rc, unsigned bits) { return x87soft::to_int(v, rc, bits); }
    static unsigned cmp(T a, T b) { return unsigned(x87soft::compare(a, b)); }   // 0 less, 1 equal, 2 greater, 3 unordered
    static double dbl(T v) { return std::bit_cast<double>(x87soft::to_f64(v, x87soft::Ctl{0, 53})); }
    static T fromd(double d) { return x87soft::from_f64(std::bit_cast<u64>(d)); }
    static T zero() { return x87soft::make_zero(false); }
    static T one() { return {0x8000000000000000ull, 0x3fff}; }
    // The constants are rounded as the rounding control says: nearest and up use the upper neighbour, down and zero the lower.
    static T pi(unsigned rc) { return {0xC90FDAA22168C234ull + (rc == 0 || rc == 2), 0x4000}; }
    static T ln2(unsigned rc) { return {0xB17217F7D1CF79ABull + (rc == 0 || rc == 2), 0x3ffe}; }
    static T l2t(unsigned rc) { return {0xD49A784BCD1B8AFEull + (rc == 2), 0x4000}; }
    static T l2e(unsigned rc) { return {0xB8AA3B295C17F0BBull + (rc == 0 || rc == 2), 0x3fff}; }
    static T lg2(unsigned rc) { return {0x9A209A84FBCFF798ull + (rc == 0 || rc == 2), 0x3ffd}; }
    // FPREM / FPREM1 completely reduced: remainder of a by b, q receives the low three bits of the quotient.
    static T fprem(T a, T b, bool nearest, unsigned& q) {
        using namespace x87soft;
        q = 0;
        const Un x = unpack(a), y = unpack(b);
        if (x.k == NAN_ || y.k == NAN_) return nan_of(a, b);
        if (x.k == INF || y.k == ZERO) return indefinite;
        if (y.k == INF || x.k == ZERO) return a;
        const int d = x.e - y.e;
        if (d < -1) return a;                        // |x| < |y| / 2: quotient 0 either way
        u128 r = x.sig, Y = y.sig;
        int unit = y.e;                              // r and Y are in units of 2^(unit - 63)
        unsigned qq = 0;
        if (d >= 0) {
            for (int i = 0; i <= d; ++i) {
                qq <<= 1;
                if (r >= Y) { r -= Y; qq |= 1; }
                if (i != d) r <<= 1;
            }
        } else { Y <<= 1; unit = y.e - 1; }          // d == -1: |x| < |y|, quotient 0 before rounding
        bool neg = x.neg;
        if (nearest) {
            const u128 twice = r << 1;
            if (twice > Y || (twice == Y && (qq & 1))) { r = Y - r; ++qq; neg = !neg; }
        }
        q = qq & 7;
        if (r == 0) return make_zero(neg);
        const int sh = clz128(r) - 64;
        return finish(neg, unit - sh, u64(r) << sh, 0, Ctl{0, 64});
    }
    static T scale(T a, T n, const Ctl& c) {   // a * 2^trunc(n)
        const x87soft::Un u = x87soft::unpack(a), k = x87soft::unpack(n);
        if (u.k == x87soft::NAN_ || k.k == x87soft::NAN_) return x87soft::nan_of(a, n);
        if (k.k == x87soft::INF) return k.neg ? (u.k == x87soft::INF ? x87soft::indefinite : x87soft::make_zero(u.neg)) : (u.k == x87soft::ZERO ? x87soft::indefinite : x87soft::make_inf(u.neg));
        if (u.k != x87soft::NORMAL) return a;
        const x87soft::IntResult r = x87soft::to_int(n, 3, 64);
        long long s = r.ok ? r.value : (k.neg ? -100000 : 100000);
        if (s > 100000) s = 100000; if (s < -100000) s = -100000;
        return x87soft::finish(u.neg, u.e + int(s), u.sig, 0, x87soft::Ctl{c.rc, 64});   // FSCALE is exact: no precision rounding
    }
    // 0 normal, 1 zero, 2 infinity, 3 NaN, 4 denormal; sign
    static unsigned klass(T v, bool& neg) {
        const x87soft::Un u = x87soft::unpack(v); neg = u.neg;
        if (u.k == x87soft::NAN_) return 3; if (u.k == x87soft::INF) return 2; if (u.k == x87soft::ZERO) return 1;
        return (v.se & 0x7fff) == 0 ? 4 : 0;
    }
};
struct DblP {
    using T = double;
    static T rd(const u8* p) { return std::bit_cast<double>(r8(p)); }
    static void wr(u8* p, T v) { w8(p, std::bit_cast<u64>(v)); }
    // Precision control 24: round to a 24-bit significand, nearest-even, keeping the (extended) exponent range of the x87. Inside the range of
    // normal floats that is the conversion to float and back (two instructions); outside it (below 1.2e-38 or above 3.4e38, where a float would
    // denormalise or overflow and the real FPU does not) the significand is rounded on the bits.
    // The test is on the float itself (no constants to load, one compare): a result with a biased exponent of 2..254 is a normal float of at
    // least 2^-125, so r was in the float's normal range and the conversion rounded it to 24 bits exactly as the x87 does. Below that (zero,
    // the float's subnormals, its lowest binade) and at overflow the bits are rounded; both give the same value wherever both apply.
    static T round24(T r) {
        const float f = float(r);
        if (__builtin_expect(u32(((std::bit_cast<u32>(f) >> 23) & 0xff) - 2u) < 253u, 1)) return double(f);
        u64 u = std::bit_cast<u64>(r);
        if (((u >> 52) & 0x7ff) == 0x7ff) return r;                       // infinity, NaN
        u += 0x0fffffffull + ((u >> 29) & 1);                                // add half an ulp (ties to even), carry into the exponent is right
        return std::bit_cast<T>(u & ~0x1fffffffull);
    }
    static T pcr(T r, const Ctl& c) { return c.pcb == 24 ? round24(r) : r; }
    static T add(T a, T b, const Ctl& c) { return pcr(a + b, c); }
    static T sub(T a, T b, const Ctl& c) { return pcr(a - b, c); }
    static T mul(T a, T b, const Ctl& c) { return pcr(a * b, c); }
    static T div(T a, T b, const Ctl& c) { return pcr(a / b, c); }
    static T sqrt(T a, const Ctl& c) { return pcr(std::sqrt(a), c); }
    static T rnd(T a, const Ctl& c) {
        switch (c.rc) { case 0: return std::nearbyint(a); case 1: return std::floor(a); case 2: return std::ceil(a); default: return std::trunc(a); }
    }
    static T neg(T a) { return -a; }
    static T abs(T a) { return std::fabs(a); }
    static T from32(u32 b) { return double(std::bit_cast<float>(b)); }
    static T from64(u64 b) { return std::bit_cast<double>(b); }
    static T fromi(s64 v) { return double(v); }
    static T fromi16(s16 v) { return double(v); }
    static T from80(const u8* p) { return std::bit_cast<double>(x87soft::to_f64(x87soft::load(p), x87soft::Ctl{0, 53})); }
    static void to80(u8* p, T v) { x87soft::store(p, x87soft::from_f64(std::bit_cast<u64>(v))); }
    static u32 to32(T v, const Ctl&) { return std::bit_cast<u32>(float(v)); }
    static u64 to64(T v, const Ctl&) { return std::bit_cast<u64>(v); }
    static x87soft::IntResult toint(T v, unsigned rc, unsigned bits) {
        if (std::isnan(v) || std::isinf(v)) return {false, 0};
        const T r = rnd(v, x87soft::Ctl{rc, 64});
        const double limit = std::ldexp(1.0, int(bits - 1));
        if (r >= limit || r < -limit) return {false, 0};
        return {true, s64(r)};
    }
    static unsigned cmp(T a, T b) { return std::isunordered(a, b) ? 3 : (a < b ? 0 : (a == b ? 1 : 2)); }
    static double dbl(T v) { return v; }
    static T fromd(double d) { return d; }
    static T zero() { return 0.0; }
    static T one() { return 1.0; }
    static T pi(unsigned) { return 3.14159265358979323846; }
    static T ln2(unsigned) { return 0.69314718055994530942; }
    static T l2t(unsigned) { return 3.32192809488736234787; }
    static T l2e(unsigned) { return 1.44269504088896340736; }
    static T lg2(unsigned) { return 0.30102999566398119521; }
    static T fprem(T a, T b, bool nearest, unsigned& q) {
        q = 0;
        if (std::isnan(a) || std::isnan(b) || std::isinf(a) || b == 0) return std::nan("");
        const double r = nearest ? std::remainder(a, b) : std::fmod(a, b);            // exact
        double d = nearest ? std::nearbyint(a / b) : std::trunc(a / b);              // the quotient, possibly off by one near an integer
        if (std::fabs(d) >= 4503599627370496.0) {   // the quotient does not fit a double's significand: its low bits come from the exact algorithm
            unsigned exact;
            SoftP::fprem(SoftP::fromd(a), SoftP::fromd(b), nearest, exact);
            q = exact;
            return r;
        }
        d += (std::fma(-d, b, a) - r) / b;                                          // a - d*b is exact in fma: correct d by the difference to the exact remainder
        q = unsigned((unsigned long long)std::fabs(d) & 7);
        return nearest ? std::remainder(a, b) : std::fmod(a, b);
    }
    static T scale(T a, T n, const Ctl&) {
        if (std::isinf(n)) return n > 0 ? (a == 0 ? std::nan("") : (std::isinf(a) ? a : std::copysign(INFINITY, a))) : (std::isinf(a) ? std::nan("") : std::copysign(0.0, a));
        return std::ldexp(a, int(std::trunc(std::fmax(-100000.0, std::fmin(100000.0, n)))));
    }
    static unsigned klass(T v, bool& neg) {
        neg = std::signbit(v);
        switch (std::fpclassify(v)) { case FP_NAN: return 3; case FP_INFINITE: return 2; case FP_ZERO: return 1; case FP_SUBNORMAL: return 4; default: return 0; }
    }
};
#if defined(NFSU2_X87_SOFT80)
using Policy = SoftP;
#else
using Policy = DblP;
#endif

// ---- the stack an instruction works on --------------------------------------------------------------------------------------
// MemStack: the eight slots and TOP in Cpu::regs. CacheStack (double policy): a run of x87 instructions of one translated function
// (generate_fast.py x87_run_plan) works on eight doubles v[] rotated by the TOP read when the run began; d is the depth relative to it and m
// the slots changed. Every index is a constant once the run's instructions are inlined, so the compiler keeps the stack in registers. XB()
// starts a run, XE() writes the changed slots and TOP back.
template<class P> struct MemStack {
    using T = typename P::T;
    u8* R;
    NFSU2_AI T get(unsigned i) const { return P::rd(slot(R, i)); }
    NFSU2_AI void put(unsigned i, T v) const { P::wr(slot(R, i), v); }
#ifdef NFSU2_X87_CHECK_STACK
    NFSU2_AI void push(T v) const { if (R[O_DEPTH] >= 8) w2(R + O_SW, r2(R + O_SW) | 0x40); else ++R[O_DEPTH]; set_top(R, top(R) - 1); put(0, v); }
    NFSU2_AI void pop() const { if (R[O_DEPTH] == 0) w2(R + O_SW, r2(R + O_SW) | 0x40); else --R[O_DEPTH]; set_top(R, top(R) + 1); }
#else
    NFSU2_AI void push(T v) const { set_top(R, top(R) - 1); put(0, v); }
    NFSU2_AI void pop() const { set_top(R, top(R) + 1); }
#endif
};
struct CacheStack {
    u8* R;
    double* v;
    int& d;
    unsigned& m;
    NFSU2_AI double get(unsigned i) const { return v[(unsigned(d) + i) & 7]; }
    NFSU2_AI void put(unsigned i, double x) const { const unsigned k = (unsigned(d) + i) & 7; v[k] = x; m |= 1u << k; }
    NFSU2_AI void push(double x) const { --d; put(0, x); }
    NFSU2_AI void pop() const { ++d; }
};

// ---- instruction semantics ------------------------------------------------------------------------------------------------
template<class P> struct Fpu {
    using T = typename P::T;
    static T get(u8* R, unsigned i) { return P::rd(slot(R, i)); }
    static void put(u8* R, unsigned i, T v) { P::wr(slot(R, i), v); }
#ifdef NFSU2_X87_CHECK_STACK
    // Validation builds (generate_fast.py --x87-check): the depth of the stack is counted so that, like the real FPU, an overflow or
    // underflow sets the sticky stack-fault flag (status word bit 6). Product builds do not model it.
    static void push(u8* R, T v) { if (R[O_DEPTH] >= 8) w2(R + O_SW, r2(R + O_SW) | 0x40); else ++R[O_DEPTH]; set_top(R, top(R) - 1); put(R, 0, v); }
    static void pop(u8* R) { if (R[O_DEPTH] == 0) w2(R + O_SW, r2(R + O_SW) | 0x40); else --R[O_DEPTH]; set_top(R, top(R) + 1); }
#else
    static void push(u8* R, T v) { set_top(R, top(R) - 1); put(R, 0, v); }
    static void pop(u8* R) { set_top(R, top(R) + 1); }
#endif
    static Ctl ctl(const u8* R) { return x87soft::control(control_word(R)); }
    // kind: 0 a+b, 1 a*b, 4 a-b, 5 b-a, 6 a/b, 7 b/a
    static T arith(unsigned kind, T a, T b, const Ctl& c) {
        switch (kind) {
            case 0: return P::add(a, b, c);
            case 1: return P::mul(a, b, c);
            case 4: return P::sub(a, b, c);
            case 5: return P::sub(b, a, c);
            case 6: return P::div(a, b, c);
            default: return P::div(b, a, c);
        }
    }
    NFSU2_AI static void compare(u8* R, T a, T b) {
        switch (P::cmp(a, b)) { case 0: set_cc(R, 1, 0, 0, 0); break; case 1: set_cc(R, 0, 0, 0, 1); break; case 2: set_cc(R, 0, 0, 0, 0); break; default: set_cc(R, 1, 0, 1, 1); break; }
    }
    NFSU2_AI static void store_int(void* ea, T v, unsigned bits, const u8* R) {
        const x87soft::IntResult r = P::toint(v, ctl(R).rc, bits);
        if (bits == 16) w2(ea, r.ok ? u16(r.value) : u16(0x8000));
        else if (bits == 32) w4(ea, r.ok ? u32(r.value) : 0x80000000u);
        else w8(ea, r.ok ? u64(r.value) : 0x8000000000000000ull);
    }
    NFSU2_AI static T load_int(const void* ea, unsigned bits) {
        if (bits == 16) return P::fromi16(s16(r2(ea)));
        if (bits == 32) return P::fromi(s32(r4(ea)));
        return P::fromi(s64(r8(ea)));
    }
    static void env_store(u8* R, u8* m) {   // 32-bit protected-mode FNSTENV image (28 bytes)
        std::memset(m, 0, 28);
        w2(m, control_word(R)); w2(m + 4, status_word(R)); w2(m + 8, r2(R + O_TW));
    }
    static void env_load(u8* R, const u8* m) { w2(R + O_CW, r2(m)); set_status_word(R, r2(m + 4)); w2(R + O_TW, r2(m + 8)); }
    template<u32 CODE, class S> NFSU2_AI static void transcend(S& s) {
        u8* const R = s.R; (void)R;
        if constexpr (CODE == 0xf0) s.put(0, P::fromd(std::expm1(P::dbl(s.get(0)) * 0.69314718055994530942)));   // F2XM1: 2^x - 1
        else if constexpr (CODE == 0xf1) { const double r = P::dbl(s.get(1)) * std::log2(P::dbl(s.get(0))); s.pop(); s.put(0, P::fromd(r)); }       // FYL2X
        else if constexpr (CODE == 0xf9) { const double r = P::dbl(s.get(1)) * std::log2(P::dbl(s.get(0)) + 1.0); s.pop(); s.put(0, P::fromd(r)); }   // FYL2XP1
        else if constexpr (CODE == 0xf2) { const double v = std::tan(P::dbl(s.get(0))); s.put(0, P::fromd(v)); s.push(P::one()); R[O_C0 + 2] = 0; }   // FPTAN
        else if constexpr (CODE == 0xf3) { const double r = std::atan2(P::dbl(s.get(1)), P::dbl(s.get(0))); s.pop(); s.put(0, P::fromd(r)); }         // FPATAN
        else if constexpr (CODE == 0xfe) { s.put(0, P::fromd(std::sin(P::dbl(s.get(0))))); R[O_C0 + 2] = 0; }
        else if constexpr (CODE == 0xff) { s.put(0, P::fromd(std::cos(P::dbl(s.get(0))))); R[O_C0 + 2] = 0; }
        else if constexpr (CODE == 0xfb) { const double v = P::dbl(s.get(0)); s.put(0, P::fromd(std::sin(v))); s.push(P::fromd(std::cos(v))); R[O_C0 + 2] = 0; }
        else static_assert(CODE == 0, "unsupported D9 register form");
    }
    template<class S> NFSU2_AI static void prem(S& s, bool ieee) {
        u8* const R = s.R;   // FPREM (truncating quotient) / FPREM1 (nearest): complete reduction, C2 = 0
        unsigned q;
        const T r = P::fprem(s.get(0), s.get(1), ieee, q);
        s.put(0, r);
        set_cc(R, (q >> 2) & 1, q & 1, 0, (q >> 1) & 1);
    }
    // returns AX for FNSTSW AX, 0 otherwise
    template<u32 OP, u32 MODRM> static u32 run(u8* R, void* ea) { MemStack<P> s{R}; return run_on<OP, MODRM>(s, ea); }
    template<u32 OP, u32 MODRM, class S> NFSU2_AI static u32 run_on(S& s, void* ea) {
        u8* const R = s.R;
        constexpr u32 reg = (MODRM >> 3) & 7, rm = MODRM & 7;
        constexpr bool mem = (MODRM >> 6) != 3;
        const Ctl c = ctl(R);
        if constexpr (OP == 0xd8 || OP == 0xdc || OP == 0xda || OP == 0xde) {
            // arithmetic: ST0 op operand (D8 m32 / DC m64 / DA m32int / DE m16int, D8 ST(i)); DC and DE register forms write ST(i)
            if constexpr (mem) {
                T b;
                if constexpr (OP == 0xd8) b = P::from32(r4(ea));
                else if constexpr (OP == 0xdc) b = P::from64(r8(ea));
                else if constexpr (OP == 0xda) b = load_int(ea, 32);
                else b = load_int(ea, 16);
                const T a = s.get(0);
                if constexpr (reg == 2 || reg == 3) { compare(R, a, b); if constexpr (reg == 3) s.pop(); }
                else s.put(0, arith(reg, a, b, c));
            } else if constexpr (OP == 0xd8) {
                const T a = s.get(0), b = s.get(rm);
                if constexpr (reg == 2 || reg == 3) { compare(R, a, b); if constexpr (reg == 3) s.pop(); }
                else s.put(0, arith(reg, a, b, c));
            } else if constexpr (OP == 0xdc) {
                static_assert(reg != 2 && reg != 3, "FCOM2/FCOMP3 aliases are not used");
                s.put(rm, arith(reg >= 4 ? reg ^ 1 : reg, s.get(rm), s.get(0), c));
            } else if constexpr (OP == 0xde) {
                if constexpr (reg == 3) { static_assert(MODRM == 0xd9, "FCOMPP"); compare(R, s.get(0), s.get(1)); s.pop(); s.pop(); }
                else { s.put(rm, arith(reg >= 4 ? reg ^ 1 : reg, s.get(rm), s.get(0), c)); s.pop(); }
            } else {   // DA register forms: FUCOMPP (FCMOVcc are not used by the game)
                static_assert(MODRM == 0xe9, "unsupported DA register form");
                compare(R, s.get(0), s.get(1)); s.pop(); s.pop();
            }
        } else if constexpr (OP == 0xd9) {
            if constexpr (mem) {
                if constexpr (reg == 0) s.push(P::from32(r4(ea)));
                else if constexpr (reg == 2 || reg == 3) { w4(ea, P::to32(s.get(0), c)); if constexpr (reg == 3) s.pop(); }
                else if constexpr (reg == 4) env_load(R, static_cast<const u8*>(ea));
                else if constexpr (reg == 5) w2(R + O_CW, r2(ea));
                else if constexpr (reg == 6) env_store(R, static_cast<u8*>(ea));
                else w2(ea, control_word(R));
            } else if constexpr (MODRM < 0xc8) s.push(s.get(rm));                              // FLD ST(i)
            else if constexpr (MODRM < 0xd0) { const T a = s.get(0), b = s.get(rm); s.put(0, b); s.put(rm, a); }   // FXCH
            else if constexpr (MODRM == 0xd0) {}                                                 // FNOP
            else if constexpr (MODRM == 0xe0) s.put(0, P::neg(s.get(0)));
            else if constexpr (MODRM == 0xe1) s.put(0, P::abs(s.get(0)));
            else if constexpr (MODRM == 0xe4) compare(R, s.get(0), P::zero());                  // FTST
            else if constexpr (MODRM == 0xe5) {                                                  // FXAM
                bool neg; const unsigned k = P::klass(s.get(0), neg);
                const unsigned code[5][3] = {{0, 1, 0}, {1, 0, 0}, {0, 1, 1}, {0, 0, 1}, {1, 1, 0}};   // C3 C2 C0: normal, zero, infinity, NaN, denormal
                set_cc(R, code[k][2], neg, code[k][1], code[k][0]);
            }
            else if constexpr (MODRM == 0xe8) s.push(P::one());
            else if constexpr (MODRM == 0xe9) s.push(P::l2t(c.rc));
            else if constexpr (MODRM == 0xea) s.push(P::l2e(c.rc));
            else if constexpr (MODRM == 0xeb) s.push(P::pi(c.rc));
            else if constexpr (MODRM == 0xec) s.push(P::lg2(c.rc));
            else if constexpr (MODRM == 0xed) s.push(P::ln2(c.rc));
            else if constexpr (MODRM == 0xee) s.push(P::zero());
            else if constexpr (MODRM == 0xf6) set_top(R, top(R) - 1);                            // FDECSTP
            else if constexpr (MODRM == 0xf7) set_top(R, top(R) + 1);                            // FINCSTP
            else if constexpr (MODRM == 0xf8) prem(s, false);
            else if constexpr (MODRM == 0xf5) prem(s, true);
            else if constexpr (MODRM == 0xfa) s.put(0, P::sqrt(s.get(0), c));
            else if constexpr (MODRM == 0xfc) s.put(0, P::rnd(s.get(0), c));
            else if constexpr (MODRM == 0xfd) s.put(0, P::scale(s.get(0), s.get(1), c));      // FSCALE
            else transcend<MODRM>(s);
        } else if constexpr (OP == 0xdb) {
            if constexpr (mem) {
                if constexpr (reg == 0) s.push(load_int(ea, 32));
                else if constexpr (reg == 1 || reg == 2 || reg == 3) { store_int(ea, s.get(0), 32, R); if constexpr (reg != 2) s.pop(); }
                else if constexpr (reg == 5) s.push(P::from80(static_cast<const u8*>(ea)));
                else { static_assert(reg == 7, "unsupported DB form"); P::to80(static_cast<u8*>(ea), s.get(0)); s.pop(); }
            } else if constexpr (MODRM == 0xe2) {}                                               // FNCLEX
            else { static_assert(MODRM == 0xe3, "unsupported DB register form");                 // FNINIT
                w2(R + O_CW, 0x37f); set_status_word(R, 0); w2(R + O_TW, 0xffff); }
        } else if constexpr (OP == 0xdd) {
            if constexpr (mem) {
                if constexpr (reg == 0) s.push(P::from64(r8(ea)));
                else if constexpr (reg == 1 || reg == 2 || reg == 3) { if constexpr (reg == 1) store_int(ea, s.get(0), 64, R); else w8(ea, P::to64(s.get(0), c)); if constexpr (reg != 2) s.pop(); }
                else if constexpr (reg == 4) {   // FRSTOR
                    const u8* m = static_cast<const u8*>(ea); env_load(R, m);
                    for (unsigned i = 0; i < 8; ++i) P::wr(slot(R, i), P::from80(m + 28 + 10 * i));
                } else if constexpr (reg == 6) {   // FNSAVE
                    u8* m = static_cast<u8*>(ea); env_store(R, m);
                    for (unsigned i = 0; i < 8; ++i) P::to80(m + 28 + 10 * i, s.get(i));
                    w2(R + O_CW, 0x37f); set_status_word(R, 0); w2(R + O_TW, 0xffff);
                } else { static_assert(reg == 7, "unsupported DD form"); w2(ea, status_word(R)); }   // FNSTSW m16
            } else if constexpr (MODRM < 0xd0) {}                                                // FFREE: tags are not modelled
            else if constexpr (MODRM < 0xe0) { s.put(rm, s.get(0)); if constexpr (MODRM >= 0xd8) s.pop(); }   // FST / FSTP ST(i)
            else { compare(R, s.get(0), s.get(rm)); if constexpr (MODRM >= 0xe8) s.pop(); }    // FUCOM / FUCOMP
        } else {
            static_assert(OP == 0xdf, "not an x87 opcode");
            if constexpr (mem) {
                if constexpr (reg == 0) s.push(load_int(ea, 16));
                else if constexpr (reg == 1 || reg == 2 || reg == 3) { store_int(ea, s.get(0), 16, R); if constexpr (reg != 2) s.pop(); }
                else if constexpr (reg == 5) s.push(load_int(ea, 64));
                else { static_assert(reg == 7, "unsupported DF form"); store_int(ea, s.get(0), 64, R); s.pop(); }
            } else { static_assert(MODRM == 0xe0, "unsupported DF register form"); return status_word(R); }   // FNSTSW AX
        }
        return 0;
    }
};
// Equality of a host extended value and a stored value in the policy's format (tests and the shadow mode); `raw80` says the stored bytes are
// an 80-bit image (an FSAVE image) rather than a slot.
inline bool shadow_equal_for_tests(const x87soft::Ext& h, const u8* bytes, bool raw80 = false) {
    x87soft::Ext v;
    if (raw80 || std::is_same_v<Policy, SoftP>) v = x87soft::load(bytes); else v = x87soft::from_f64(r8(bytes));
    x87soft::Ext hh = h;
    if (!raw80 && !std::is_same_v<Policy, SoftP>) hh = x87soft::from_f64(x87soft::to_f64(h, x87soft::Ctl{0, 53}));
    if (raw80 && !std::is_same_v<Policy, SoftP>) { x87soft::Ext d = x87soft::from_f64(x87soft::to_f64(h, x87soft::Ctl{0, 53})); hh = d; v = x87soft::from_f64(x87soft::to_f64(v, x87soft::Ctl{0, 53})); }
    if (hh.sig == v.sig && hh.se == v.se) return true;
    return x87soft::unpack(h).k == x87soft::NAN_ && x87soft::unpack(v).k == x87soft::NAN_;
}
#ifdef NFSU2_X87_SHADOW
// Shadow mode (generate_fast.py --x87-shadow, x86 hosts only, a validation build): every instruction runs on BOTH the virtual FPU and the
// host FPU, in lock step, and the results are compared; the host's result is the one the program continues with (memory operands are
// taken from the host run and the virtual stack is re-synchronised from the host after a difference), so the program behaves exactly
// as with the host FPU while stderr lists every place where the virtual FPU would have differed (first 200, a total at exit).
inline long g_shadow_checked = 0, g_shadow_bad = 0;
inline void shadow_summary() { if (g_shadow_checked) std::fprintf(stderr, "x87 shadow: %ld instructions checked, %ld differ" "\n", g_shadow_checked, g_shadow_bad); }
struct ShadowReporter { ~ShadowReporter() { shadow_summary(); } };
inline ShadowReporter g_shadow_reporter;
inline unsigned operand_bytes(u32 op, u32 modrm) {
    const u32 reg = (modrm >> 3) & 7;
    if ((modrm >> 6) == 3) return 0;
    switch (op) {
        case 0xd8: case 0xda: return 4;
        case 0xdc: return 8;
        case 0xde: return 2;
        case 0xd9: return reg == 4 || reg == 6 ? 28 : (reg == 5 || reg == 7 ? 2 : 4);
        case 0xdb: return reg == 5 || reg == 7 ? 10 : 4;
        case 0xdd: return reg == 4 || reg == 6 ? 108 : (reg == 7 ? 2 : 8);
        default: return reg == 5 || reg == 7 ? 8 : 2;
    }
}
inline bool shadow_same(const x87soft::Ext& h, const u8* slot_bytes, bool approx) {
    x87soft::Ext v;
    if constexpr (std::is_same_v<Policy, SoftP>) v = x87soft::load(slot_bytes);
    else v = x87soft::from_f64(r8(slot_bytes));
    x87soft::Ext hh = h;
    if constexpr (!std::is_same_v<Policy, SoftP>) hh = x87soft::from_f64(x87soft::to_f64(h, x87soft::Ctl{0, 53}));
    if (hh.sig == v.sig && hh.se == v.se) return true;
    if (x87soft::unpack(h).k == x87soft::NAN_ && x87soft::unpack(v).k == x87soft::NAN_) return true;
    if (!approx) return false;
    const double x = std::bit_cast<double>(x87soft::to_f64(h, x87soft::Ctl{0, 53})), y = std::bit_cast<double>(x87soft::to_f64(v, x87soft::Ctl{0, 53}));
    return std::fabs(x - y) <= 1e-14 * std::fmax(1.0, std::fabs(x));
}
template<u32 OP, u32 MODRM> inline u32 insn(u8* R, void* ea) {
    constexpr bool mem = (MODRM >> 6) != 3;
    constexpr u32 reg = (MODRM >> 3) & 7;
    constexpr bool approx = OP == 0xd9 && (MODRM == 0xf0 || MODRM == 0xf1 || MODRM == 0xf2 || MODRM == 0xf3 || MODRM == 0xf9 || MODRM == 0xfb || MODRM == 0xfe || MODRM == 0xff);
    const unsigned n = operand_bytes(OP, MODRM);
    u8 before[112], host_after[112];
    if (mem) std::memcpy(before, ea, n);
    u32 ax_h = 0;
    if constexpr (OP == 0xdf && MODRM == 0xe0) { u32 r; asm volatile(".byte %c1,%c2" : "=a"(r) : "i"(OP), "i"(MODRM) : "memory"); ax_h = r & 0xffff; }
    else if constexpr (mem) asm volatile(".byte %c1,%c2" ::"a"(ea), "i"(OP), "i"(MODRM) : "memory");
    else asm volatile(".byte %c0,%c1" ::"i"(OP), "i"(MODRM) : "memory");
    if (mem) { std::memcpy(host_after, ea, n); std::memcpy(ea, before, n); }
    Fpu<Policy>::run<OP, MODRM>(R, ea);
    u8 env[108];
    asm volatile("fnsave %0" : "=m"(env)::"memory");
    asm volatile("frstor %0" ::"m"(env) : "memory");
    u16 sw_h, cw_h, tw_h; std::memcpy(&sw_h, env + 4, 2); std::memcpy(&cw_h, env, 2); std::memcpy(&tw_h, env + 8, 2);
    const unsigned top_h = (sw_h >> 11) & 7;
    bool ok = top_h == top(R);
    if ((cw_h & 0x0f3f) != (control_word(R) & 0x0f3f)) ok = false;
    const unsigned cc_h = ((sw_h >> 8) & 1) | (((sw_h >> 9) & 1) << 1) | (((sw_h >> 10) & 1) << 2) | (((sw_h >> 14) & 1) << 3);
    const unsigned cc_v = R[O_C0] | (R[O_C0 + 1] << 1) | (R[O_C0 + 2] << 2) | (R[O_C0 + 3] << 3);
    const bool compare_op = ((OP == 0xd8 || OP == 0xdc) && (reg == 2 || reg == 3)) || (OP == 0xd9 && MODRM == 0xe4) || (OP == 0xdd && !mem && MODRM >= 0xe0) || (OP == 0xda && !mem) || (OP == 0xde && MODRM == 0xd9);
    const unsigned cc_mask = compare_op ? 0xdu : ((OP == 0xd9 && (MODRM == 0xe5 || MODRM == 0xf8 || MODRM == 0xf5)) ? 0xfu : 0u);
    const bool partial_prem = OP == 0xd9 && (MODRM == 0xf8 || MODRM == 0xf5) && (cc_h & 4);
    if (!partial_prem && (cc_h & cc_mask) != (cc_v & cc_mask)) ok = false;
    if (ok && !partial_prem) {
        for (unsigned i = 0; i < 8; ++i) {
            if (((tw_h >> (2 * ((top_h + i) & 7))) & 3) == 3) continue;                     // empty on the host
            if (!shadow_same(x87soft::load(env + 28 + 10 * i), slot(R, i), approx)) { ok = false; break; }
        }
    }
    if (mem && !(OP == 0xd9 && (reg == 4 || reg == 6 || reg == 7)) && !(OP == 0xdd && (reg == 4 || reg == 6 || reg == 7)) && std::memcmp(host_after, before, n) != 0) {
        const bool both_nan32 = n == 4 && (std::bit_cast<float>(r4(host_after)) != std::bit_cast<float>(r4(host_after)));
        const bool both_nan64 = n == 8 && (std::bit_cast<double>(r8(host_after)) != std::bit_cast<double>(r8(host_after)));
        if (std::memcmp(host_after, ea, n) != 0 && !both_nan32 && !both_nan64 && !(n == 10 && !std::is_same_v<Policy, SoftP>)) ok = false;
    }
    ++g_shadow_checked;
    if (mem) std::memcpy(ea, host_after, n);
    if (!ok) {
        if (++g_shadow_bad <= 200) {
            std::fprintf(stderr, "x87 shadow MISMATCH %02x/%02x top host %u virtual %u cc host %x virtual %x control word host %04x virtual %04x tags host %04x" "\n", OP, MODRM, top_h, top(R), cc_h, cc_v, cw_h, control_word(R), tw_h);
            for (unsigned i = 0; i < 8; ++i) {
                const unsigned p = (top_h + i) & 7;
                if (((tw_h >> (2 * p)) & 3) == 3) continue;
                const x87soft::Ext hv = x87soft::load(env + 28 + 10 * i);
                const x87soft::Ext vv = std::is_same_v<Policy, SoftP> ? x87soft::load(slot(R, i)) : x87soft::from_f64(r8(slot(R, i)));
                std::fprintf(stderr, "    ST(%u) host %04x:%016llx virtual %04x:%016llx" "\n", i, hv.se, (unsigned long long)hv.sig, vv.se, (unsigned long long)vv.sig);
            }
        }
        for (unsigned i = 0; i < 8; ++i) {   // the program continues with the host's state
            const unsigned p = (top_h + i) & 7;
            if (((tw_h >> (2 * p)) & 3) != 3) Policy::wr(R + O_ST + 16 * p, Policy::from80(env + 28 + 10 * i));
        }
        set_top(R, top_h);
        R[O_C0] = cc_h & 1; R[O_C0 + 1] = (cc_h >> 1) & 1; R[O_C0 + 2] = (cc_h >> 2) & 1; R[O_C0 + 3] = (cc_h >> 3) & 1;
    }
    return ax_h;
}
#else
template<u32 OP, u32 MODRM> inline u32 insn(u8* R, void* ea) { return Fpu<Policy>::run<OP, MODRM>(R, ea); }
#endif
// One instruction of a run on the cached stack (CacheStack): only the double policy, never with the shadow or the depth check (the generator
// emits runs only then).
template<u32 OP, u32 MODRM> NFSU2_AI void cinsn(u8* R, double* v, int& d, unsigned& m, void* ea) {
    CacheStack s{R, v, d, m};
    Fpu<DblP>::run_on<OP, MODRM>(s, ea);
}

// ---- a run at precision control 24 in single precision (generate_fast.py x87_float_plan, 64-bit hosts) ------------------------------
// At precision control 24 (the game's setting) every arithmetic result of the double policy is a float value, and the double policy pays for
// that with a conversion to float and back per operation, on the dependency chain of the next one. Here a slot of the cached stack is either a
// double or, where the instructions of the run say so, a float: what FLD m32, FILD m16, FLD1/FLDZ push and what every + - * / sqrt leaves.
// Which one is known when the run is compiled (the mask `fm` is a constant after inlining, like the depth), so a chain of float operations
// is float arithmetic from end to end, and stores to m32 and compares take the float as it is.
// Same results as the double policy:
//   * float(a) op float(b) is the correctly rounded 24-bit result, and so is float(double(a) op double(b)) (double rounding is innocuous for
//     + - * / sqrt with 53 >= 2*24+2 bits); round24() returns that value whenever the float's biased exponent is 2..254;
//   * an exact zero (the double operation gives 0) is that zero in both;
//   * everything else (a result below the float's normal range, where the x87 keeps the extended exponent; overflow; infinity; NaN) is not
//     computed here: finsn() returns false BEFORE it changes anything, and the generated code turns the float slots back into doubles (XFL)
//     and continues at that instruction in the double version of the run, which is the code that ran before. So is FLDCW.
// An instruction that is not arithmetic runs the common semantics (Fpu::run_on) on the two kinds of value; a float is widened where the
// double policy holds a double (the same value) and stored to m32 as its bits (the double policy converts the same value back).
struct FV { double d; float f; bool isf; };
NFSU2_AI FV fv_f(float f) { return {0.0, f, true}; }
NFSU2_AI FV fv_d(double d) { return {d, 0.0f, false}; }
struct F24P {
    using T = FV;
    NFSU2_AI static double dbl(T v) { return v.isf ? double(v.f) : v.d; }
    NFSU2_AI static T rd(const u8* p) { return fv_d(DblP::rd(p)); }
    NFSU2_AI static void wr(u8* p, T v) { DblP::wr(p, dbl(v)); }
    NFSU2_AI static T rnd(T a, const Ctl& c) { return fv_d(DblP::rnd(dbl(a), c)); }
    NFSU2_AI static T neg(T a) { return a.isf ? fv_f(-a.f) : fv_d(-a.d); }
    NFSU2_AI static T abs(T a) { return a.isf ? fv_f(std::fabs(a.f)) : fv_d(std::fabs(a.d)); }
    NFSU2_AI static T from32(u32 b) { return fv_f(std::bit_cast<float>(b)); }
    NFSU2_AI static T from64(u64 b) { return fv_d(std::bit_cast<double>(b)); }
    NFSU2_AI static T fromi(s64 v) { return fv_d(double(v)); }
    NFSU2_AI static T fromi16(s16 v) { return fv_f(float(v)); }
    NFSU2_AI static T from80(const u8* p) { return fv_d(DblP::from80(p)); }
    NFSU2_AI static void to80(u8* p, T v) { DblP::to80(p, dbl(v)); }
    NFSU2_AI static u32 to32(T v, const Ctl&) { return std::bit_cast<u32>(v.isf ? v.f : float(v.d)); }
    NFSU2_AI static u64 to64(T v, const Ctl&) { return std::bit_cast<u64>(dbl(v)); }
    NFSU2_AI static x87soft::IntResult toint(T v, unsigned rc, unsigned bits) { return DblP::toint(dbl(v), rc, bits); }
    NFSU2_AI static unsigned cmp(T a, T b) {
        if (a.isf && b.isf) return std::isunordered(a.f, b.f) ? 3 : (a.f < b.f ? 0 : (a.f == b.f ? 1 : 2));
        return DblP::cmp(dbl(a), dbl(b));
    }
    NFSU2_AI static T fromd(double d) { return fv_d(d); }
    NFSU2_AI static T zero() { return fv_f(0.0f); }
    NFSU2_AI static T one() { return fv_f(1.0f); }
    NFSU2_AI static T pi(unsigned rc) { return fv_d(DblP::pi(rc)); }
    NFSU2_AI static T ln2(unsigned rc) { return fv_d(DblP::ln2(rc)); }
    NFSU2_AI static T l2t(unsigned rc) { return fv_d(DblP::l2t(rc)); }
    NFSU2_AI static T l2e(unsigned rc) { return fv_d(DblP::l2e(rc)); }
    NFSU2_AI static T lg2(unsigned rc) { return fv_d(DblP::lg2(rc)); }
    NFSU2_AI static T fprem(T a, T b, bool nearest, unsigned& q) { return fv_d(DblP::fprem(dbl(a), dbl(b), nearest, q)); }
    NFSU2_AI static T scale(T a, T n, const Ctl& c) { return fv_d(DblP::scale(dbl(a), dbl(n), c)); }
    NFSU2_AI static unsigned klass(T v, bool& neg) { return DblP::klass(dbl(v), neg); }
};
struct FltStack {
    u8* R;
    double* v;
    float* f;
    int& d;
    unsigned& m;
    unsigned& fm;
    NFSU2_AI FV get(unsigned i) const { const unsigned k = (unsigned(d) + i) & 7; return (fm >> k) & 1 ? fv_f(f[k]) : fv_d(v[k]); }
    NFSU2_AI void put(unsigned i, FV x) const {
        const unsigned k = (unsigned(d) + i) & 7;
        if (x.isf) { f[k] = x.f; fm |= 1u << k; } else { v[k] = x.d; fm &= ~(1u << k); }
        m |= 1u << k;
    }
    NFSU2_AI void push(FV x) const { --d; put(0, x); }
    NFSU2_AI void pop() const { ++d; }
};
NFSU2_AI bool pc24(const u8* R) { return (control_word(R) & 0x300) == 0; }
NFSU2_AI bool f24_ok(float r) { return u32(((std::bit_cast<u32>(r) >> 23) & 0xff) - 2u) < 253u; }   // the test of DblP::round24
// kind as in Fpu::arith: 0 a+b, 1 a*b, 4 a-b, 5 b-a, 6 a/b, 7 b/a
template<class X> NFSU2_AI X f24_op(unsigned kind, X a, X b) {
    switch (kind) { case 0: return a + b; case 1: return a * b; case 4: return a - b; case 5: return b - a; case 6: return a / b; default: return b / a; }
}
NFSU2_AI bool f24_arith(unsigned kind, FV a, FV b, FV& out) {
    if (a.isf && b.isf) {
        const float r = f24_op(kind, a.f, b.f);
        if (__builtin_expect(f24_ok(r), 1)) { out = fv_f(r); return true; }
        if (f24_op(kind, double(a.f), double(b.f)) == 0.0) { out = fv_f(r); return true; }   // an exact zero: the float is the same zero
        return false;
    }
    const double x = f24_op(kind, F24P::dbl(a), F24P::dbl(b));
    const float r = float(x);
    if (__builtin_expect(f24_ok(r), 1)) { out = fv_f(r); return true; }
    if (x == 0.0) { out = fv_f(r); return true; }
    return false;
}
NFSU2_AI bool f24_sqrt(FV a, FV& out) {
    const float r = a.isf ? std::sqrt(a.f) : float(std::sqrt(a.d));
    if (__builtin_expect(f24_ok(r), 1)) { out = fv_f(r); return true; }
    if (std::sqrt(F24P::dbl(a)) == 0.0) { out = fv_f(r); return true; }
    return false;
}
// One instruction of the single-precision version of a run. false: nothing was changed and the instruction has to run in the double version.
template<u32 OP, u32 MODRM> NFSU2_AI bool finsn(u8* R, double* v, float* f, int& d, unsigned& m, unsigned& fm, void* ea) {
    FltStack s{R, v, f, d, m, fm};
    constexpr u32 reg = (MODRM >> 3) & 7, rm = MODRM & 7;
    constexpr bool mem = (MODRM >> 6) != 3;
    constexpr bool group = OP == 0xd8 || OP == 0xdc || OP == 0xda || OP == 0xde;
    constexpr bool compare = reg == 2 || reg == 3;
    if constexpr (group && mem && !compare) {
        FV b, r;
        if constexpr (OP == 0xd8) b = F24P::from32(r4(ea));
        else if constexpr (OP == 0xdc) b = F24P::from64(r8(ea));
        else if constexpr (OP == 0xda) b = F24P::fromi(s32(r4(ea)));
        else b = F24P::fromi16(s16(r2(ea)));
        if (!f24_arith(reg, s.get(0), b, r)) return false;
        s.put(0, r);
    } else if constexpr (OP == 0xd8 && !mem && !compare) {
        FV r;
        if (!f24_arith(reg, s.get(0), s.get(rm), r)) return false;
        s.put(0, r);
    } else if constexpr ((OP == 0xdc || OP == 0xde) && !mem && !(OP == 0xde && reg == 3)) {
        FV r;
        if (!f24_arith(reg >= 4 ? reg ^ 1 : reg, s.get(rm), s.get(0), r)) return false;
        s.put(rm, r);
        if constexpr (OP == 0xde) s.pop();
    } else if constexpr (OP == 0xd9 && MODRM == 0xfa) {
        FV r;
        if (!f24_sqrt(s.get(0), r)) return false;
        s.put(0, r);
    } else if constexpr (OP == 0xd9 && mem && reg == 5) {
        return false;                                   // FLDCW: the precision may change
    } else {
        Fpu<F24P>::run_on<OP, MODRM>(s, ea);
    }
    return true;
}
}
// The function-level state of the runs and their two ends (generated code: `R` is the function's register file).
#define X87_RUN_VARS alignas(16) double XV[8]; float XF[8]; int XDp; unsigned XDm, XT, XFm;
#define XF24() (::nfsu2raw::x87v::pc24(R))
#define X87_FL_(k) if (XFm & (1u << (k))) XV[k] = double(XF[k]);
#define XFL() do { X87_FL_(0) X87_FL_(1) X87_FL_(2) X87_FL_(3) X87_FL_(4) X87_FL_(5) X87_FL_(6) X87_FL_(7) XFm = 0; } while (0)
#define X87_SLOT_(k) (R + ::nfsu2raw::x87v::O_ST + 16 * ((XT + (k)) & 7))
#define XB() do { XT = ::nfsu2raw::x87v::top(R); XDp = 0; XDm = 0; \
    XV[0] = ::nfsu2raw::x87v::DblP::rd(X87_SLOT_(0)); XV[1] = ::nfsu2raw::x87v::DblP::rd(X87_SLOT_(1)); \
    XV[2] = ::nfsu2raw::x87v::DblP::rd(X87_SLOT_(2)); XV[3] = ::nfsu2raw::x87v::DblP::rd(X87_SLOT_(3)); \
    XV[4] = ::nfsu2raw::x87v::DblP::rd(X87_SLOT_(4)); XV[5] = ::nfsu2raw::x87v::DblP::rd(X87_SLOT_(5)); \
    XV[6] = ::nfsu2raw::x87v::DblP::rd(X87_SLOT_(6)); XV[7] = ::nfsu2raw::x87v::DblP::rd(X87_SLOT_(7)); } while (0)
#define X87_WB_(k) if (XDm & (1u << (k))) ::nfsu2raw::x87v::DblP::wr(X87_SLOT_(k), XV[k]);
#define XE() do { X87_WB_(0) X87_WB_(1) X87_WB_(2) X87_WB_(3) X87_WB_(4) X87_WB_(5) X87_WB_(6) X87_WB_(7) \
    ::nfsu2raw::x87v::set_top(R, XT + unsigned(XDp)); } while (0)
