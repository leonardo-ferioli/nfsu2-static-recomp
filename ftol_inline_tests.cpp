// The in-place __ftol that gen_regs.py puts in place of `CALL 0x75dd28` (virtual x87 builds) against the function it replaces, step by step.
//   ftol_inline_tests <snippet.inc> is not read at run time: tools/test_ftol_inline.py generates the snippet (the statement block the generator emits for
//   a CALL to __ftol, as it stands in a generated page) into ftol_inline_snippet.inc and compiles this file with it.
// The oracle is the function written out instruction by instruction on a register structure (PUSH EBP, MOV EBP,ESP, ADD ESP,-12 with its flags,
// FSTCW, MOV AX, OR AH,12 with its flags, MOV [EBP-4],AX, FLDCW, FISTP, FLDCW, MOV EAX, MOV EDX, LEAVE, RET), using the same x87v operations for
// the FPU instructions. Compared after both: the eight registers, the five flags the function writes (and that no other flag byte moved), the whole
// virtual x87 state (stack, TOP, control word), the guest memory, the instruction budget.
#include "x87v.hpp"
#include "fast_regs.hpp"
#include "fast_arena.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

namespace nfsu2::guest {
uint8_t* g_arena_base = nullptr;
uint64_t g_arena_size = 0;
[[noreturn]] void fault_not_in_arena(const void*) { std::abort(); }
}

using namespace nfsu2raw;

struct St {
    u32 r[8];       // EAX ECX EDX EBX ESP EBP ESI EDI
    u8 f[32];       // flag bytes, offset = register file offset - 0x200
    s32 bud;
};
enum { EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI };
constexpr unsigned CF = 0, PF = 2, ZF = 6, SF = 7, OF = 11;

static u8 parity_even(u8 v) { return (__builtin_popcount(v) & 1) == 0; }

// The function, instruction by instruction.
static void reference(St& s, u8* R) {
    [[maybe_unused]] u8* const AB_ = nfsu2::guest::g_arena_base;
    s.bud -= 15;
    s.r[ESP] -= 4; s4(s.r[ESP], s.r[EBP]);                          // PUSH EBP
    s.r[EBP] = s.r[ESP];                                           // MOV EBP,ESP
    {   // ADD ESP,-0xc (flags: all five are overwritten by the OR below)
        const u32 a = s.r[ESP], b = 0xfffffff4u, res = a + b;
        s.r[ESP] = res;
        s.f[CF] = res < a; s.f[PF] = parity_even(u8(res)); s.f[ZF] = res == 0; s.f[SF] = res >> 31;
        s.f[OF] = ((~(a ^ b) & (a ^ res)) >> 31) & 1;
    }
    x87v::insn<0xd9, 0x38>(R, gp(s.r[EBP] - 2));                    // FSTCW [EBP-2]
    s.r[EAX] = (s.r[EAX] & 0xffff0000u) | m2(s.r[EBP] - 2);        // MOV AX,[EBP-2]
    {   // OR AH,0xc
        const u8 ah = u8(((s.r[EAX] >> 8) & 0xff) | 0x0c);
        s.r[EAX] = (s.r[EAX] & 0xffff00ffu) | (u32(ah) << 8);
        s.f[CF] = 0; s.f[OF] = 0; s.f[SF] = ah >> 7; s.f[ZF] = ah == 0; s.f[PF] = parity_even(ah);
    }
    s2(s.r[EBP] - 4, u16(s.r[EAX]));                               // MOV [EBP-4],AX
    x87v::insn<0xd9, 0x28>(R, gp(s.r[EBP] - 4));                    // FLDCW [EBP-4]
    x87v::insn<0xdf, 0x38>(R, gp(s.r[EBP] - 12));                   // FISTP qword [EBP-12]
    x87v::insn<0xd9, 0x28>(R, gp(s.r[EBP] - 2));                    // FLDCW [EBP-2]
    s.r[EAX] = m4(s.r[EBP] - 12);                                  // MOV EAX,[EBP-12]
    s.r[EDX] = m4(s.r[EBP] - 8);                                   // MOV EDX,[EBP-8]
    s.r[ESP] = s.r[EBP]; s.r[EBP] = m4(s.r[ESP]); s.r[ESP] += 4;   // LEAVE
    s.r[ESP] += 4;                                                 // RET (the return address was pushed by the caller)
}

// The generated statement block, as it stands in a page: G (EAX ECX ESP), R (the other registers and the x87), F (the flags), bud.
static void inlined(St& s, u8* R) {
    [[maybe_unused]] u8* const AB_ = nfsu2::guest::g_arena_base;
    alignas(4) u8 G[32]; alignas(16) u8 F[32];
    s32 bud = s.bud;
    std::memset(G, 0, 32); std::memset(F, 0, 32);
    w4(G + 0, s.r[EAX]); w4(G + 4, s.r[ECX]); w4(G + 16, s.r[ESP]);
    w4(R + 8, s.r[EDX]); w4(R + 12, s.r[EBX]); w4(R + 20, s.r[EBP]); w4(R + 24, s.r[ESI]); w4(R + 28, s.r[EDI]);
    std::memcpy(F, s.f, 32);
#include "ftol_inline_snippet.inc"
ftol_done:;
    s.r[EAX] = r4(G + 0); s.r[ECX] = r4(G + 4); s.r[ESP] = r4(G + 16);
    s.r[EDX] = r4(R + 8); s.r[EBX] = r4(R + 12); s.r[EBP] = r4(R + 20); s.r[ESI] = r4(R + 24); s.r[EDI] = r4(R + 28);
    std::memcpy(s.f, F, 32);
    s.bud = bud;
}

static std::mt19937_64 rng(4242);
static double random_double() {
    switch (rng() % 16) {
        case 0: return 0.0; case 1: return -0.0; case 2: return 1.0; case 3: return -1.0; case 4: return 0.5; case 5: return -0.5;
        case 6: return 2147483647.5; case 7: return -2147483648.5; case 8: return 4294967296.0 * ((rng() & 1) ? 1 : -1);
        case 9: return 9223372036854775807.0; case 10: return -9223372036854775808.0; case 11: return 1e30 * ((rng() & 1) ? 1 : -1);
        case 12: return std::numeric_limits<double>::infinity() * ((rng() & 1) ? 1 : -1);
        case 13: return std::numeric_limits<double>::quiet_NaN();
        case 14: return double(float(std::bit_cast<float>(uint32_t(rng()))));
        default: return (double(int64_t(rng()) >> (rng() % 64))) / double(1 + (rng() % 1000));
    }
}

int main(int argc, char** argv) {
    const long trials = argc > 1 ? std::atol(argv[1]) : 20000;
    std::vector<u8> mem0(1 << 16), mem1;
    nfsu2::guest::g_arena_base = mem0.data(); nfsu2::guest::g_arena_size = mem0.size();
    static u8 R0[0x4000], R1[0x4000];
    long bad = 0;
    for (long t = 0; t < trials; ++t) {
        for (auto& b : mem0) b = u8(rng());
        mem1 = mem0;
        std::memset(R0, 0, sizeof R0);
        const u16 cwv[] = {0, 0x27f, 0x7f, 0x37f, 0x127f, 0x67f, 0xa7f, 0xe7f, 0x23f, u16(0x7f | ((rng() % 4) << 8) | ((rng() % 4) << 10))};
        w2(R0 + x87v::O_CW, cwv[rng() % (sizeof cwv / sizeof *cwv)]);
        for (unsigned k = rng() % 3; k > 0; --k) x87v::Fpu<x87v::Policy>::push(R0, x87v::Policy::fromd(random_double()));
        x87v::Fpu<x87v::Policy>::push(R0, x87v::Policy::fromd(random_double()));    // ST0: the value to convert
        std::memcpy(R1, R0, sizeof R0);
        St s;
        for (auto& x : s.r) x = u32(rng());
        s.r[ESP] = 0x100 + u32(rng() % 0xfe00);               // anywhere, aligned or not; the return address is pushed first
        s.r[EBP] = u32(rng()); s.bud = int(rng() % 100000);
        for (auto& x : s.f) x = u8(rng() & 1);
        s.r[ESP] -= 4; { const u32 ra = 0x63f2d2u; std::memcpy(mem0.data() + s.r[ESP], &ra, 4); } mem1 = mem0;       // the CALL's push
        St a = s, b = s;
        // the oracle writes mem0, the generated block mem1: swap the arena base between the two
        nfsu2::guest::g_arena_base = mem0.data(); reference(a, R0);
        nfsu2::guest::g_arena_base = mem1.data(); inlined(b, R1);
        const bool ok = std::memcmp(a.r, b.r, sizeof a.r) == 0 && std::memcmp(a.f, b.f, 32) == 0 && a.bud == b.bud && mem0 == mem1 && std::memcmp(R0 + 0x1000, R1 + 0x1000, sizeof R0 - 0x1000) == 0;
        if (!ok && ++bad <= 5) {
            std::printf("MISMATCH trial %ld: eax %08x/%08x edx %08x/%08x esp %08x/%08x ebp %08x/%08x bud %d/%d flags %s mem %s x87 %s\n", t, a.r[EAX], b.r[EAX], a.r[EDX], b.r[EDX],
                        a.r[ESP], b.r[ESP], a.r[EBP], b.r[EBP], a.bud, b.bud, std::memcmp(a.f, b.f, 32) ? "differ" : "same", mem0 == mem1 ? "same" : "differ",
                        std::memcmp(R0 + 0x1000, R1 + 0x1000, sizeof R0 - 0x1000) ? "differ" : "same");
        }
    }
    std::printf("ftol_inline: %ld trials, %ld mismatches\n", trials, bad);
    return bad ? 1 : 0;
}
