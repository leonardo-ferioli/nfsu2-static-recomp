"""The PlayStation 2 translator on small programs written here (no game data): each is assembled into an ELF, translated, compiled and run, and what it
leaves in V0/V1 is compared with the value worked out by hand.

    python ps2/ps2_tests.py WORK_DIR [clang++]"""
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import ps2_isa as isa  # noqa: E402

BASE, DATA = 0x100000, 0x180000
REG = {n: i for i, n in enumerate(isa.GPR)}
V0, V1, A0, A1, A2, T0, T1, RA, SP, S0 = (REG[n] for n in "v0 v1 a0 a1 a2 t0 t1 ra sp s0".split())


def i(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | imm & 0xFFFF


def r(fn, rs, rt, rd, sa=0, op=0):
    return op << 26 | rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn


def f(fn, ft, fs, fd):
    return 17 << 26 | 16 << 21 | ft << 16 | fs << 11 | fd << 6 | fn


def vu(fn, dest, ft, fs, fd):
    return 18 << 26 | 1 << 25 | dest << 21 | ft << 16 | fs << 11 | fd << 6 | fn


def vu2(n, dest, ft, fs):
    return vu(60 | n & 3, dest, ft, fs, n >> 2)


def li(reg, v):
    return [i(15, 0, reg, v >> 16), i(13, reg, reg, v)]


JR, NOP = r(8, RA, 0, 0), 0
MTC1 = lambda rt, fs: 17 << 26 | 4 << 21 | rt << 16 | fs << 11            # noqa: E731
MFC1 = lambda rt, fs: 17 << 26 | rt << 16 | fs << 11                      # noqa: E731
QMTC2 = lambda rt, vd: 18 << 26 | 5 << 21 | rt << 16 | vd << 11           # noqa: E731
QMFC2 = lambda rt, vs: 18 << 26 | 1 << 21 | rt << 16 | vs << 11           # noqa: E731
F = lambda x: struct.unpack("<I", struct.pack("<f", x))[0]                # noqa: E731


def flt(fn, a, b):
    """V0 = bits of (a fn b)."""
    return li(A0, a) + li(A1, b) + [MTC1(A0, 1), MTC1(A1, 2), f(fn, 2, 1, 3), JR, MFC1(V0, 3)]


def load_vectors(offset=0):
    return li(A0, DATA + offset) + [i(54, A0, 1, 0), i(54, A0, 2, 16)]


def vector(ops, lane):
    """V0 = lane of VF3 after `ops`, with VF1 = (1, 2, 3, 4) and VF2 = (5, 6, 7, 8)."""
    return load_vectors() + ops + li(A1, DATA + 0x200) + [i(62, A1, 3, 0), JR, i(35, A1, V0, 4 * lane)]


# name: (words, V0 as 64 bits)
CASES = {
    "addiu sign-extends 32 bits": (li(A0, 0x7FFFFFFF) + [JR, i(9, A0, V0, 1)], 0xFFFFFFFF80000000),
    "daddiu keeps 64 bits": (li(A0, 0x7FFFFFFF) + [JR, i(25, A0, V0, 1)], 0x80000000),
    "delay slot runs after the branch is decided": ([i(9, 0, A0, 1), i(9, 0, V0, 5), i(4, A0, 0, 3), i(9, 0, A0, 0), JR, i(9, A0, V0, 7), JR, i(9, 0, V0, 9)], 7),
    "likely branch not taken skips its delay slot": ([i(9, 0, V0, 5), i(20, V0, 0, 3), i(9, 0, V0, 6), JR, NOP, JR, i(9, 0, V0, 9)], 5),
    "likely branch taken runs it": ([i(9, 0, V0, 5), i(21, V0, 0, 3), i(9, V0, V0, 6), JR, NOP, JR, i(9, V0, V0, 100)], 111),
    "loop": ([i(9, 0, A0, 10), i(9, 0, V0, 0), r(0x21, V0, A0, V0), i(9, A0, A0, -1), i(5, A0, 0, -3), NOP, JR, NOP], 55),
    "mult writes rd and lo": (li(A0, 0xFFFFFFFE) + [i(9, 0, A1, 3), r(24, A0, A1, V0), r(18, 0, 0, V1), JR, r(0x2D, V0, V1, V0)], 0xFFFFFFFFFFFFFFF4),
    "mult high half": (li(A0, 0x40000000) + [i(9, 0, A1, 16), r(24, A0, A1, 0), JR, r(16, 0, 0, V0)], 4),
    "div remainder keeps the dividend's sign": ([i(9, 0, A0, -7), i(9, 0, A1, 2), r(26, A0, A1, 0), JR, r(16, 0, 0, V0)], 0xFFFFFFFFFFFFFFFF),
    "div by zero": ([i(9, 0, A0, 7), r(26, A0, 0, 0), JR, r(18, 0, 0, V0)], 0xFFFFFFFFFFFFFFFF),
    "second multiplier is separate": ([i(9, 0, A0, 6), i(9, 0, A1, 7), r(24, A0, A1, 0), r(24, A1, A1, 0, 0, 28), r(18, 0, 0, V0), r(18, 0, 0, V1, 0, 28), JR,
                                       r(0x2D, V0, V1, V0)], 91),
    "lwl and lwr read an unaligned word": (li(A0, DATA + 0x101) + [i(34, A0, V0, 3), JR, i(38, A0, V0, 0)], 0x05040302),
    "ldl and ldr read an unaligned doubleword": (li(A0, DATA + 0x103) + [i(26, A0, V0, 7), JR, i(27, A0, V0, 0)], 0x0B0A090807060504),
    "swl and swr write one": (li(A0, DATA + 0x211) + li(A1, 0x11223344) + [i(42, A0, A1, 3), i(46, A0, A1, 0), i(34, A0, V0, 3), JR, i(38, A0, V0, 0)], 0x11223344),
    "sq and lq carry 128 bits": (li(A0, DATA + 0x100) + [i(30, A0, A1, 0), i(31, A0, A1, 0x120), JR, i(55, A0, V0, 0x128)], 0x100F0E0D0C0B0A09),
    "sq ignores the low address bits": (li(A0, DATA + 0x100) + [i(30, A0, A1, 5), JR, r(0x2D, A1, 0, V0)], 0x0807060504030201),
    "scratchpad": (li(A0, 0x70000010) + li(A1, 0x1234) + [i(43, A0, A1, 0), JR, i(35, A0, V0, 0)], 0x1234),
    "add.s": (flt(0, F(1.5), F(2.25)), F(3.75)),
    "mul.s truncates": (flt(2, 0x3F800001, 0x3F800001), 0x3F800002),
    "add.s truncates": (flt(0, F(1.0), F(2.0 ** -24 * 1.5)), F(1.0)),
    "overflow gives the largest number": (flt(2, 0x7F000000, 0x7F000000), 0x7FFFFFFF),
    "exponent 255 is a number": (flt(1, 0x7F800000, 0x7F000000), 0x7F000000),
    "denormals are zero": (flt(0, 1, 1), 0),
    "div.s by zero": (flt(3, F(-1.0), 0), 0xFFFFFFFFFFFFFFFF),
    "max.s": (flt(40, F(-3.0), F(-2.0)), 0xFFFFFFFF00000000 | F(-2.0)),
    "madd.s adds the accumulator": (li(A0, F(2.0)) + li(A1, F(3.0)) + [MTC1(A0, 1), MTC1(A1, 2), f(26, 2, 1, 0), f(28, 2, 2, 3), JR, MFC1(V0, 3)], F(15.0)),
    "cvt.w.s truncates": (li(A0, F(-2.75)) + [MTC1(A0, 1), f(36, 0, 1, 2), JR, MFC1(V0, 2)], 0xFFFFFFFFFFFFFFFE),
    "c.lt.s and bc1t": (li(A0, F(1.0)) + li(A1, F(2.0)) + [MTC1(A0, 1), MTC1(A1, 2), f(52, 2, 1, 0), i(17, 8, 1, 3), i(9, 0, V0, 1), JR, i(9, 0, V0, 2), JR, NOP], 1),
    "vadd": (vector([vu(40, 15, 2, 1, 3)], 2), F(10.0)),
    "vmulx broadcasts": (vector([vu(24, 15, 2, 1, 3)], 3), F(20.0)),
    "a masked write keeps the other elements": (vector([vu(40, 15, 2, 1, 3), vu(44, 8, 2, 1, 3)], 1), F(8.0)),
    "vopmula and vopmsub make a cross product": (vector([vu2(46, 14, 2, 1), vu(46, 14, 1, 2, 3)], 1), F(8.0)),
    "vmula, vmadday, vmaddz": (vector([vu2(24, 15, 2, 1), vu2(9, 15, 2, 1), vu(10, 15, 2, 1, 3)], 0), F(18.0)),
    "vf0 is (0, 0, 0, 1)": (vector([vu2(48, 15, 0, 1), vu(43, 15, 0, 1, 3)], 3), F(4.0)),
    "vmr32": (vector([vu2(49, 15, 3, 1)], 3), F(1.0)),
    "vftoi4": (vector([vu2(21, 15, 3, 1)], 1), 32),
    "vdiv and vmulq": (vector([vu2(56, 15, 2, 1), vu2(59, 0, 0, 0), vu(28, 15, 0, 2, 3)], 0), F(2.5)),
    "vdiv truncates": (vector([vu2(56, 1, 2, 1), vu2(59, 0, 0, 0), vu(28, 15, 0, 2, 3)], 0), 0x3FFFFFFF),
    "qmfc2": (load_vectors() + [JR, QMFC2(V0, 1)], F(2.0) << 32 | F(1.0)),
    "paddw": (li(A0, DATA + 0x100) + [i(30, A0, A1, 0), r(8, A1, A1, V0, 0, 28), JR, NOP], 0x100E0C0A08060402),
    "pcpyud": (li(A0, DATA + 0x100) + [i(30, A0, A1, 0), r(41, A1, A1, V0, 14, 28), JR, NOP], 0x100F0E0D0C0B0A09),
    "pextlb": (li(A0, DATA + 0x100) + [i(30, A0, A1, 0), r(8, 0, A1, V0, 26, 28), JR, NOP], 0x0004000300020001),
    "qfsrv": (li(A0, DATA + 0x100) + [i(30, A0, A1, 0), i(1, 0, 24, 4), r(40, A1, A1, V0, 27, 28), JR, NOP], 0x0C0B0A0908070605),
    "movn": ([i(9, 0, A0, 1), i(9, 0, V0, 3), i(9, 0, A1, 8), JR, r(11, A1, A0, V0)], 8),
    "sltu compares 64 bits": (li(A0, 0x80000000) + [i(9, 0, A1, 1), JR, r(43, A1, A0, V0)], 1),
}


def elf(code, data):
    names = b"\0.text\0.data\0.shstrtab\0"
    body = code + data + names
    at = 0x100
    sections = [(0,) * 10, (1, 1, 6, BASE, at, len(code), 0, 0, 16, 0), (7, 1, 3, DATA, at + len(code), len(data), 0, 0, 16, 0),
                (13, 3, 0, 0, at + len(code) + len(data), len(names), 0, 0, 1, 0)]
    head = b"\x7fELF\1\1\1" + bytes(9) + struct.pack("<HHIIIIIHHHHHH", 2, 8, 1, BASE, 0, at + len(body), 0, 52, 32, 0, 40, len(sections), 3)
    return head.ljust(at, b"\0") + body + b"".join(struct.pack("<10I", *s) for s in sections)


def main():
    work = Path(sys.argv[1])
    work.mkdir(parents=True, exist_ok=True)
    clang = sys.argv[2] if len(sys.argv) > 2 else "clang++"
    words, starts = [], []
    # A caller first, so that a call, its delay slot, a jump table and a table of functions are covered too.
    leaf = BASE + 4 * 64
    dispatch = [i(9, SP, SP, -16), i(63, SP, RA, 0), 3 << 26 | leaf >> 2, i(9, 0, A0, 20)] + [i(9, V0, S0, 0)] + li(T0, DATA + 0x300) + \
        [i(9, 0, T1, 8), r(0x21, T0, T1, T0), i(35, T0, T0, 0), r(8, T0, 0, 0), NOP] + \
        [i(9, S0, S0, 1), i(9, S0, S0, 1), i(9, S0, S0, 100)] + li(T0, DATA + 0x310) + [i(35, T0, T0, 0), r(9, T0, 0, RA), r(0x21, S0, 0, A0),
        i(55, SP, RA, 0), JR, i(9, SP, SP, 16)]
    words += dispatch + [NOP] * (64 - len(dispatch)) + [JR, i(9, A0, V0, 1), NOP, NOP]
    case = BASE + 4 * 12                                       # the three additions of the jump table
    for code, _ in CASES.values():
        starts.append(BASE + 4 * len(words))
        words += code + [NOP] * (-len(code) % 4)
    data = bytearray(0x400)
    struct.pack_into("<8f", data, 0, 1, 2, 3, 4, 5, 6, 7, 8)
    data[0x100:0x120] = bytes(range(1, 33))
    struct.pack_into("<3I", data, 0x300, case, case + 4, case + 8)
    struct.pack_into("<I", data, 0x310, leaf)
    struct.pack_into(f"<{len(starts)}I", data, 0x320, *starts) if len(starts) <= 56 else sys.exit("make the data larger")
    (work / "test.elf").write_bytes(elf(struct.pack(f"<{len(words)}I", *words), bytes(data)))
    subprocess.run([sys.executable, str(ROOT / "tools/generate_ps2.py"), str(work / "test.elf"), "--out", str(work / "gen")], check=True)
    checks = "".join(f'{{0x{a:x}u,0x{want:x}ull,"{name}"}},\n' for a, (name, (_, want)) in zip(starts, CASES.items()))
    array = ",".join(map(str, data))
    (work / "main.cpp").write_text(f"""#include "gen/functions.hpp"
using namespace ps2rec;
static const unsigned char data[]={{{array}}};
struct Check{{u32 at;u64 want;const char* name;}};
static const Check checks[]={{{{0x{BASE:x}u,122ull,"call, jump table and call through a pointer"}},
{checks}}};
int main(){{int bad=0,n=0;for(const Check& k:checks){{Cpu c;std::memcpy(c.ram.get()+0x{DATA:x},data,sizeof(data));c.r[29].d[0]=0x1f00000;++n;
    try{{call(c,k.at,nullptr);if(c.r[2].d[0]!=k.want){{++bad;std::printf("FAIL %s: %016llx, expected %016llx\\n",k.name,(unsigned long long)c.r[2].d[0],(unsigned long long)k.want);}}}}
    catch(const Fault& e){{++bad;std::printf("FAIL %s: %s\\n",k.name,e.what());}}}}
    std::printf("%d cases, %d failures\\n",n,bad);return bad!=0;}}
""", encoding="utf-8")
    exe = work / "ps2_tests.exe"
    subprocess.run([clang, "-std=c++20", "-O1", f"-I{ROOT}", str(work / "main.cpp"), *map(str, (work / "gen").glob("*.cpp")), "-o", str(exe)], check=True)
    sys.exit(subprocess.run([str(exe)]).returncode)


if __name__ == "__main__":
    main()
