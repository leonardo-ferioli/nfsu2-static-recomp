#!/usr/bin/env python3
"""The single-precision version of the x87 runs (x87v.hpp finsn, generate_fast.py x87_float_text) against the double version it stands in front
of: random runs of the encodings a run may hold, on random stacks, operands and control words. Both must leave the same bytes in the register
file and in memory. No game data; the host's own compiler (clang++ from the PATH, or $CXX).

    python tools/test_x87_float_runs.py [runs] [trials per run] [seed]
"""
import os
import random
import subprocess
import sys
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(root / "tools"))
import generate_fast as GF  # noqa: E402

# FXAM is not in the table: it reports the sign of a NaN, which is the compiler's choice (see the comparison below).
runs = int(sys.argv[1]) if len(sys.argv) > 1 else 300
trials = sys.argv[2] if len(sys.argv) > 2 else "4000"
rng = random.Random(int(sys.argv[3]) if len(sys.argv) > 3 else 24)

ARITH = (0, 1, 4, 5, 6, 7)
# memory forms: (opcode, reg field, kind of the operand, weight)
MEMORY = ([(0xd8, r, "f32", 6) for r in ARITH] + [(0xd8, 2, "f32", 2), (0xd8, 3, "f32", 2)]
          + [(0xdc, r, "f64", 2) for r in ARITH] + [(0xdc, 2, "f64", 1), (0xdc, 3, "f64", 1)]
          + [(0xda, r, "i32", 1) for r in ARITH] + [(0xda, 2, "i32", 1), (0xda, 3, "i32", 1)]
          + [(0xde, r, "i16", 1) for r in ARITH] + [(0xde, 2, "i16", 1), (0xde, 3, "i16", 1)]
          + [(0xd9, 0, "f32", 30), (0xd9, 2, "w32", 6), (0xd9, 3, "w32", 14), (0xd9, 5, "cw", 1), (0xd9, 7, "w16", 1)]
          + [(0xdb, 0, "i32", 4), (0xdb, 2, "w32", 2), (0xdb, 3, "w32", 3), (0xdb, 5, "m80", 1), (0xdb, 7, "w80", 1)]
          + [(0xdd, 0, "f64", 5), (0xdd, 2, "w64", 2), (0xdd, 3, "w64", 3), (0xdd, 1, "w64", 1)]
          + [(0xdf, 0, "i16", 3), (0xdf, 2, "w16", 1), (0xdf, 3, "w16", 1), (0xdf, 5, "i64", 1), (0xdf, 7, "w64", 1)])
# register forms: (opcode, modrm, weight)
REGISTER = ([(0xd8, 0xc0 | r << 3 | i, 3) for r in ARITH for i in range(4)] + [(0xd8, 0xd0 | i, 1) for i in range(3)] + [(0xd8, 0xd8 | i, 1) for i in range(3)]
            + [(0xdc, 0xc0 | r << 3 | i, 2) for r in ARITH for i in range(1, 4)]
            + [(0xde, 0xc0 | r << 3 | i, 4) for r in ARITH for i in range(1, 4)] + [(0xde, 0xd9, 2), (0xda, 0xe9, 2)]
            + [(0xd9, 0xc0 | i, 6) for i in range(4)] + [(0xd9, 0xc8 | i, 6) for i in range(1, 4)]
            + [(0xd9, m, w) for m, w in ((0xd0, 1), (0xe0, 6), (0xe1, 6), (0xe4, 3), (0xe8, 4), (0xee, 4), (0xeb, 1), (0xe9, 1), (0xea, 1), (0xec, 1),
                                         (0xed, 1), (0xfa, 10), (0xfc, 2), (0xfd, 1), (0xf8, 1), (0xf5, 1), (0xfe, 1), (0xff, 1), (0xfb, 1), (0xf2, 1), (0xf3, 1),
                                         (0xf1, 1), (0xf0, 1), (0xf9, 1))]
            + [(0xdd, 0xc0, 1)] + [(0xdd, 0xd0 | i, 2) for i in range(4)] + [(0xdd, 0xd8 | i, 4) for i in range(4)]
            + [(0xdd, 0xe0 | i, 2) for i in range(1, 4)] + [(0xdd, 0xe8 | i, 2) for i in range(1, 4)])


def pick():
    table = MEMORY if rng.random() < 0.62 else REGISTER
    return rng.choices(table, weights=[e[-1] for e in table])[0]


KINDS = ["f32", "f64", "i16", "i32", "i64", "m80", "cw", "w16", "w32", "w64", "w80"]
source = ['#include "x87v.hpp"', "#include <cstdio>", "#include <cstdlib>", "#include <cstring>", "#include <random>",
          "using namespace nfsu2raw;", "#define gp(a) static_cast<void*>(M + (a))"]
tables = []
for n in range(runs):
    length = rng.randint(2, 12)
    items, generic, kinds = [], [], []
    for k in range(length):
        e = pick()
        label = 0x1000 * (n + 1) + k
        if len(e) == 4:
            opcode, reg, kind, _w = e
            modrm, expression = reg << 3, f"u32({16 * k}u)"
            stop = opcode == 0xd9 and reg == 5
            generic.append(f"XG{label:x}:;{{u32 ea_={expression};x87v::cinsn<0x{opcode:02x},0x{modrm:02x}>(R,XV,XDp,XDm,gp(ea_));}}")
        else:
            opcode, modrm, _w = e
            kind, expression, stop = "f32", None, False
            generic.append(f"XG{label:x}:;x87v::cinsn<0x{opcode:02x},0x{modrm:02x}>(R,XV,XDp,XDm,nullptr);")
        items.append((label, opcode, modrm, expression, stop))
        kinds.append(KINDS.index(kind))
    last = items[-1][0]
    source.append(f"static void gen_{n}(u8* R,u8* M){{X87_RUN_VARS (void)XF;(void)XFm;XB();" + "".join(generic) + f"XN{last:x}:;XE();}}")
    source.append(f"static void flt_{n}(u8* R,u8* M){{X87_RUN_VARS XB();" + GF.x87_float_text(items) + "".join(generic) + f"XN{last:x}:;XE();}}")
    tables.append((length, kinds, " ".join(f"{i[1]:02x}/{i[2]:02x}" for i in items)))
source.append("struct Run{void(*gen)(u8*,u8*);void(*flt)(u8*,u8*);int n;unsigned char kind[12];const char* text;};")
source.append("static const Run kRuns[]={" + ",".join(f"{{gen_{n},flt_{n},{length},{{{','.join(map(str, kinds))}}},\"{text}\"}}" for n, (length, kinds, text) in enumerate(tables)) + "};")
source.append(r'''
static std::mt19937_64 rng(2024);
static float random_float() {
    switch (rng() % 16) {
        case 0: return 0.0f; case 1: return -0.0f; case 2: return 1.0f; case 3: return -1.0f;
        case 4: return std::bit_cast<float>(u32(rng()) & 0x807fffffu);                         // a subnormal
        case 5: return std::bit_cast<float>((u32(rng()) & 0x80000000u) | 0x7f800000u);         // an infinity
        case 6: return std::bit_cast<float>(u32(rng()) | 0x7fc00000u);                         // a quiet NaN
        case 7: return std::ldexp(float(int(rng() % 4001) - 2000), -int(rng() % 150));         // towards the float's low end
        case 8: return std::ldexp(float(int(rng() % 4001) - 2000), int(rng() % 118));          // towards its high end
        case 9: { u32 b = u32(rng()); if (((b >> 23) & 0xff) == 0xff) b &= ~0x00800000u; return std::bit_cast<float>(b); }   // any finite float
        case 10: return float(int(rng() % 65) - 32);
        default: return std::ldexp(float(int(rng() % 2000001) - 1000000), -int(rng() % 24));    // ordinary values
    }
}
static double random_double() {
    switch (rng() % 8) {
        case 0: return double(random_float());
        case 1: return double(random_float());
        case 2: return std::ldexp(double(s64(rng()) >> 11), int(rng() % 200) - 152);          // 53 significant bits
        case 3: return std::ldexp(double(s64(rng()) >> 11), int(rng() % 2000) - 1052);        // any exponent
        case 4: return std::bit_cast<double>((u64(rng()) & 0x8000000000000000ull) | 0x7ff0000000000000ull);
        case 5: return std::bit_cast<double>(u64(rng()) | 0x7ff8000000000000ull);
        case 6: return double(s64(rng()) >> (rng() % 64));
        default: return std::ldexp(double(int(rng() % 2000001) - 1000000), -int(rng() % 24));
    }
}
int main(int argc, char** argv) {
    const long trials = argc > 1 ? std::atol(argv[1]) : 4000;
    static u8 RA[0x4000], RB[0x4000], R0[0x4000], MA[256], MB[256], M0[256];
    static const u16 words[] = {0x007f, 0x007f, 0x007f, 0x007f, 0x047f, 0x0c7f, 0x027f, 0x037f, 0x0000, 0x0e7f};
    long bad = 0, total = 0;
    for (const Run& run : kRuns) {
        for (long t = 0; t < trials; ++t) {
            std::memset(RA, 0, sizeof(RA)); std::memset(MA, 0, sizeof(MA));
            w2(RA + x87v::O_CW, words[rng() % (sizeof(words) / sizeof(words[0]))]);
            RA[x87v::O_TOP] = u8(rng() & 7);
            for (unsigned i = 0; i < 8; ++i) w8(RA + x87v::O_ST + 16 * i, std::bit_cast<u64>(random_double()));
            for (int k = 0; k < run.n; ++k) {
                u8* m = MA + 16 * k;
                switch (run.kind[k]) {
                    case 0: w4(m, std::bit_cast<u32>(random_float())); break;
                    case 1: w8(m, std::bit_cast<u64>(random_double())); break;
                    case 2: w2(m, u16(rng())); break;
                    case 3: w4(m, rng() % 4 ? u32(s32(rng() % 2000001) - 1000000) : u32(rng())); break;
                    case 4: w8(m, u64(s64(rng()) >> (rng() % 64))); break;
                    case 5: x87v::DblP::to80(m, random_double()); break;
                    case 6: w2(m, words[rng() % (sizeof(words) / sizeof(words[0]))]); break;
                    default: w8(m, rng()); w8(m + 8, rng()); break;                                   // a destination: whatever was there
                }
            }
            std::memcpy(RB, RA, sizeof(RA)); std::memcpy(MB, MA, sizeof(MA));
            std::memcpy(R0, RA, sizeof(RA)); std::memcpy(M0, MA, sizeof(MA));
            run.gen(RA, MA);
            run.flt(RB, MB);
            // Which NaN an operation on NaNs or an invalid operation gives (sign, payload) is not a property of the double policy: the compiler may
            // commute the operands or move a negation into them, and does so differently in two functions. Every NaN is the same NaN here.
            for (u8* r : {RA, RB}) for (unsigned i = 0; i < 8; ++i) { u8* q = r + x87v::O_ST + 16 * i; if (std::isnan(std::bit_cast<double>(r8(q)))) w8(q, 0x7ff8000000000000ull); }
            for (u8* m : {MA, MB}) for (int k = 0; k < run.n; ++k) {
                u8* q = m + 16 * k;
                if (run.kind[k] == 8 && std::isnan(std::bit_cast<float>(r4(q)))) w4(q, 0x7fc00000u);
                if (run.kind[k] == 9 && std::isnan(std::bit_cast<double>(r8(q)))) w8(q, 0x7ff8000000000000ull);
                if (run.kind[k] == 10 && (r2(q + 8) & 0x7fff) == 0x7fff && (r8(q) << 1) != 0) { w8(q, 0xc000000000000000ull); w2(q + 8, 0x7fff); }
            }
            ++total;
            if (std::memcmp(RA, RB, sizeof(RA)) || std::memcmp(MA, MB, sizeof(MA))) {
                if (++bad <= 20) {
                    std::printf("MISMATCH in run %d (%s), trial %ld" "\n", int(&run - kRuns), run.text, t);
                    for (unsigned i = 0; i < sizeof(RA); ++i) if (RA[i] != RB[i]) {
                        std::printf("  register file +0x%x: %02x / %02x" "\n", i, RA[i], RB[i]);
                        if (i >= x87v::O_ST) { const unsigned k = (i - x87v::O_ST) / 16; std::printf("  slot %u: %016llx / %016llx" "\n", k, (unsigned long long)r8(RA + x87v::O_ST + 16 * k), (unsigned long long)r8(RB + x87v::O_ST + 16 * k)); }
                        break;
                    }
                    std::printf("  before: control %04x top %u stack", unsigned(r2(R0 + x87v::O_CW)), unsigned(R0[x87v::O_TOP]));
                    for (unsigned i = 0; i < 8; ++i) std::printf(" %016llx", (unsigned long long)r8(R0 + x87v::O_ST + 16 * i));
                    std::printf("\n  operands");
                    for (int k = 0; k < run.n; ++k) std::printf(" %016llx", (unsigned long long)r8(M0 + 16 * k));
                    std::printf("\n");
                    for (unsigned i = 0; i < sizeof(MA); ++i) if (MA[i] != MB[i]) { std::printf("  memory +%u: %02x / %02x" "\n", i, MA[i], MB[i]); break; }
                }
            }
        }
    }
    std::printf("x87 float runs: %d runs, %ld trials, %ld mismatches" "\n", int(sizeof(kRuns) / sizeof(kRuns[0])), total, bad);
    return bad ? 1 : 0;
}
''')
cxx = os.environ.get("CXX", "clang++")
with tempfile.TemporaryDirectory() as tmp:
    cpp = Path(tmp) / "x87_float_runs.cpp"
    cpp.write_text("\n".join(source), encoding="utf-8")
    exe = Path(tmp) / "x87_float_runs.exe"
    subprocess.run([cxx, "-std=c++20", "-O2", "-fno-fast-math", "-DNFSU2_X87_VIRTUAL=1", "-Wno-unused-label", "-w", "-I", str(root), str(cpp), "-o", str(exe)], check=True)
    sys.exit(subprocess.run([str(exe), trials]).returncode)
