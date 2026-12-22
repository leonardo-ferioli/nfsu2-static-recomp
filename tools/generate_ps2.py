"""Translate a PlayStation 2 executable to C++, one function per game function, for reading and for running functions on their own.

    python tools/generate_ps2.py <ELF> --out DIR [--entries manifest.json] [--range 0x1f0000-0x260000]

Works straight from the machine words (tools/ps2_isa.py); Ghidra has no language for this processor. The output belongs to the user's disc and stays
outside the repository (docs/CONSOLE_RECOMP.md); it needs ps2/ps2_runtime.hpp.

  * a function starts where a JAL goes, where a word of the data or a constant built in code points after the end of another function, or where the
    list of --entries (a tools/console_export manifest) says; it runs to the next one;
  * a branch goes to a label; the instruction in its delay slot is written before the jump (after the condition is read), or only on the taken path
    for the "likely" ones;
  * JAL and JALR are C++ calls, JR RA is `return`: the return address is written to the register but not used to find the way back;
  * JR of another register is a switch over the jump table that the code before it reads, or a jump to a function found at run time;
  * a branch into the middle of another function enters it through its `switch(c.pc)`.
Each instruction carries its address and assembly text as a comment."""
import argparse
import bisect
import collections
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ps2_isa as isa  # noqa: E402

CHUNK = 0x4000            # bytes of guest code per output file
MMI2 = {"paddw", "psubw", "paddh", "psubh", "paddb", "psubb", "padduw", "pcgtw", "pcgth", "pcgtb", "pceqw", "pceqh", "pceqb", "pmaxw", "pminw", "pmaxh",
        "pminh", "pand", "por", "pxor", "pnor", "pcpyld", "pcpyud", "pcpyh", "pextlw", "pextuw", "pextlh", "pextuh", "pextlb", "pextub", "ppacw", "ppach",
        "ppacb", "pinteh", "pinth", "pexew", "pexcw", "prot3w"}
MMI_SHIFT = {"psllh", "psrlh", "psrah", "psllw", "psrlw", "psraw"}


class Program:
    def __init__(self, elf):
        shoff = struct.unpack_from("<I", elf, 32)[0]
        size, count, names = struct.unpack_from("<HHH", elf, 46)
        rows = [struct.unpack_from("<10I", elf, shoff + i * size) for i in range(count)]
        strings = rows[names][4]
        self.sections = []                                # (name, address, bytes) of what is loaded
        for r in rows:
            if r[1] == 1 and r[2] & 2 and r[5]:
                self.sections.append((elf[strings + r[0]:].split(b"\0", 1)[0].decode(), r[3], elf[r[4]:r[4] + r[5]]))
        _, self.start, code = next(s for s in self.sections if s[0] == ".text")
        self.words = struct.unpack(f"<{len(code) // 4}I", code)
        self.end = self.start + len(code)

    def word(self, a):
        return self.words[(a - self.start) >> 2]

    def is_code(self, a):
        return self.start <= a < self.end and not a & 3

    def data_word(self, a):
        for _, start, data in self.sections:
            if start <= a <= start + len(data) - 4:
                return struct.unpack_from("<I", data, a - start)[0]
        return None

    def data_words(self):
        for name, start, data in self.sections:
            if name != ".text":
                yield from struct.unpack_from(f"<{len(data) // 4}I", data)


def ends_flow(program, a):
    """True when nothing runs into address `a`: an unconditional jump ends two words before it, perhaps with padding in between."""
    i = (a - program.start) >> 2
    while i > 0 and program.words[i - 1] == 0:
        i -= 1
        if i >= 2 and is_exit(program.words[i - 1]):      # the zero was the delay slot
            return True
    return i < 2 or is_exit(program.words[i - 2])


def is_exit(w):
    name = isa.decode(w)[0]
    return name in ("jr", "j", "eret") or name == "beq" and not w >> 16 & 0x3FF


def code_constants(program):
    """Code addresses that LUI + ADDIU/ORI pairs build (pointers to functions)."""
    high = {}
    for i, w in enumerate(program.words):
        op, rs, rt = w >> 26, w >> 21 & 31, w >> 16 & 31
        if op == 15:
            high[rt] = (i, (w & 0xFFFF) << 16)
        elif op in (9, 13) and rs in high and i - high[rs][0] < 24:
            v = high[rs][1] + (isa.simm(w) if op == 9 else w & 0xFFFF) & 0xFFFFFFFF
            if program.is_code(v):
                yield v


def find_entries(program, listed=()):
    called = {isa.branch_target(w, program.start + 4 * i) for i, w in enumerate(program.words) if w >> 26 == 3}
    called = {a for a in called if program.is_code(a)}
    named = {a for a in set(program.data_words()) | set(code_constants(program)) | set(listed) if program.is_code(a) and program.word(a)}
    return sorted(called | {a for a in named if ends_flow(program, a)} | {program.start})


def jump_table(program, at, lo):
    """Destinations of `jr reg` at address `at`: the table whose address the code before it (not before `lo`) builds and loads the register from."""
    reg = program.word(at) >> 21 & 31
    a, offset, base, low = at - 4, None, None, False
    while a >= lo and (low or a >= at - 0x60):               # the high half may be in a register set when the function starts
        w = program.word(a)
        op, rs, rt, rd = w >> 26, w >> 21 & 31, w >> 16 & 31, w >> 11 & 31
        if offset is None:
            if op == 35 and rt == reg:
                offset, wanted = isa.simm(w), {rs}
        elif op == 0 and (w & 63) in (0x21, 0x2D) and rd in wanted:
            wanted |= {rs, rt}
        elif op in (9, 13) and rt in wanted and rs:
            offset += isa.simm(w) if op == 9 else w & 0xFFFF
            wanted, low = {rs}, True
        elif op == 15 and rt in wanted:
            base = ((w & 0xFFFF) << 16) + offset & 0xFFFFFFFF
            break
        a -= 4
    out = []
    while base is not None and len(out) < 1024:
        v = program.data_word(base + 4 * len(out))
        if v is None or not program.is_code(v) or abs(v - at) > 0x20000:
            break
        out.append(v)
    return out


def hexa(v):
    return f"0x{v & 0xFFFFFFFF:x}u"


def plain(w, a):
    """C++ of one instruction that is not a jump."""
    name, group = isa.decode(w)
    rs, rt, rd, sa, im = w >> 21 & 31, w >> 16 & 31, w >> 11 & 31, w >> 6 & 31, isa.simm(w)
    r = lambda n: f"c.r[{n}].d[0]" if n else "u64(0)"                      # noqa: E731
    r4 = lambda n: f"c.r[{n}].w[0]" if n else "0u"                          # noqa: E731
    q = lambda n: f"c.r[{n}]"                                              # noqa: E731
    d8 = lambda n, e: f"c.r[{n}].d[0]={e};" if n else ""                  # noqa: E731
    d4 = lambda n, e: f"c.r[{n}].d[0]=sx({e});" if n else ""              # noqa: E731
    dq = lambda n, e: f"c.r[{n}]={e};" if n else ""                       # noqa: E731
    ea = f"{r4(rs)}+{hexa(im)}" if im else r4(rs)
    if w == 0:
        return ""
    simple = {
        "addiu": lambda: d4(rt, f"{r4(rs)}+{hexa(im)}"), "addi": lambda: d4(rt, f"{r4(rs)}+{hexa(im)}"),
        "daddiu": lambda: d8(rt, f"{r(rs)}+u64(s64({im}))"), "daddi": lambda: d8(rt, f"{r(rs)}+u64(s64({im}))"),
        "slti": lambda: d8(rt, f"s64({r(rs)})<s64({im})"), "sltiu": lambda: d8(rt, f"{r(rs)}<u64(s64({im}))"),
        "andi": lambda: d8(rt, f"{r(rs)}&0x{w & 0xFFFF:x}u"), "ori": lambda: d8(rt, f"{r(rs)}|0x{w & 0xFFFF:x}u"),
        "xori": lambda: d8(rt, f"{r(rs)}^0x{w & 0xFFFF:x}u"), "lui": lambda: d4(rt, hexa((w & 0xFFFF) << 16)),
        "sll": lambda: d4(rd, f"{r4(rt)}<<{sa}"), "srl": lambda: d4(rd, f"{r4(rt)}>>{sa}"), "sra": lambda: d4(rd, f"u32(s32({r4(rt)})>>{sa})"),
        "sllv": lambda: d4(rd, f"{r4(rt)}<<({r4(rs)}&31)"), "srlv": lambda: d4(rd, f"{r4(rt)}>>({r4(rs)}&31)"),
        "srav": lambda: d4(rd, f"u32(s32({r4(rt)})>>({r4(rs)}&31))"),
        "dsll": lambda: d8(rd, f"{r(rt)}<<{sa}"), "dsrl": lambda: d8(rd, f"{r(rt)}>>{sa}"), "dsra": lambda: d8(rd, f"u64(s64({r(rt)})>>{sa})"),
        "dsll32": lambda: d8(rd, f"{r(rt)}<<{sa + 32}"), "dsrl32": lambda: d8(rd, f"{r(rt)}>>{sa + 32}"), "dsra32": lambda: d8(rd, f"u64(s64({r(rt)})>>{sa + 32})"),
        "dsllv": lambda: d8(rd, f"{r(rt)}<<({r4(rs)}&63)"), "dsrlv": lambda: d8(rd, f"{r(rt)}>>({r4(rs)}&63)"),
        "dsrav": lambda: d8(rd, f"u64(s64({r(rt)})>>({r4(rs)}&63))"),
        "addu": lambda: d4(rd, f"{r4(rs)}+{r4(rt)}"), "add": lambda: d4(rd, f"{r4(rs)}+{r4(rt)}"),
        "subu": lambda: d4(rd, f"{r4(rs)}-{r4(rt)}"), "sub": lambda: d4(rd, f"{r4(rs)}-{r4(rt)}"),
        "daddu": lambda: d8(rd, f"{r(rs)}+{r(rt)}" if rs and rt else r(rs or rt)), "dadd": lambda: d8(rd, f"{r(rs)}+{r(rt)}"),
        "dsubu": lambda: d8(rd, f"{r(rs)}-{r(rt)}"), "dsub": lambda: d8(rd, f"{r(rs)}-{r(rt)}"),
        "and": lambda: d8(rd, f"{r(rs)}&{r(rt)}"), "or": lambda: d8(rd, f"{r(rs)}|{r(rt)}"), "xor": lambda: d8(rd, f"{r(rs)}^{r(rt)}"),
        "nor": lambda: d8(rd, f"~({r(rs)}|{r(rt)})"), "slt": lambda: d8(rd, f"s64({r(rs)})<s64({r(rt)})"), "sltu": lambda: d8(rd, f"{r(rs)}<{r(rt)}"),
        "movz": lambda: rd and f"if(!{r(rt)}){d8(rd, r(rs))}" or "", "movn": lambda: rd and f"if({r(rt)}){d8(rd, r(rs))}" or "",
        "mfhi": lambda: d8(rd, "c.hi"), "mflo": lambda: d8(rd, "c.lo"), "mthi": lambda: f"c.hi={r(rs)};", "mtlo": lambda: f"c.lo={r(rs)};",
        "mfhi1": lambda: d8(rd, "c.hi1"), "mflo1": lambda: d8(rd, "c.lo1"), "mthi1": lambda: f"c.hi1={r(rs)};", "mtlo1": lambda: f"c.lo1={r(rs)};",
        "div": lambda: f"div_s(c.hi,c.lo,{r4(rs)},{r4(rt)});", "divu": lambda: f"div_u(c.hi,c.lo,{r4(rs)},{r4(rt)});",
        "div1": lambda: f"div_s(c.hi1,c.lo1,{r4(rs)},{r4(rt)});", "divu1": lambda: f"div_u(c.hi1,c.lo1,{r4(rs)},{r4(rt)});",
        "lb": lambda: d8(rt, f"u64(s64(ld<s8>(c,{ea})))"), "lbu": lambda: d8(rt, f"ld<u8>(c,{ea})"), "lh": lambda: d8(rt, f"u64(s64(ld<s16>(c,{ea})))"),
        "lhu": lambda: d8(rt, f"ld<u16>(c,{ea})"), "lw": lambda: d4(rt, f"ld<u32>(c,{ea})"), "lwu": lambda: d8(rt, f"ld<u32>(c,{ea})"),
        "ld": lambda: d8(rt, f"ld<u64>(c,{ea})"), "lq": lambda: dq(rt, f"ldq(c,{ea})"),
        "sb": lambda: f"st<u8>(c,{ea},u8({r4(rt)}));", "sh": lambda: f"st<u16>(c,{ea},u16({r4(rt)}));", "sw": lambda: f"st<u32>(c,{ea},{r4(rt)});",
        "sd": lambda: f"st<u64>(c,{ea},{r(rt)});", "sq": lambda: f"stq(c,{ea},{q(rt)});",
        "lwc1": lambda: f"c.f[{rt}]=ld<u32>(c,{ea});", "swc1": lambda: f"st<u32>(c,{ea},c.f[{rt}]);",
        "lqc2": lambda: f"{{const Q t=ldq(c,{ea});std::memcpy(c.vf[{rt}],&t,16);}}" if rt else "",
        "sqc2": lambda: f"{{Q t;std::memcpy(&t,c.vf[{rt}],16);stq(c,{ea},t);}}",
        "sync": lambda: "", "cache": lambda: "", "pref": lambda: "", "ei": lambda: "", "di": lambda: "",
        "mfsa": lambda: d8(rd, "c.sa"), "mtsa": lambda: f"c.sa={r4(rs)};", "mtsab": lambda: f"c.sa=(({r4(rs)}^{hexa(im)})&15)*8;",
        "mtsah": lambda: f"c.sa=(({r4(rs)}^{hexa(im)})&7)*16;",
        "qfsrv": lambda: dq(rd, f"mmi::qfsrv({q(rs)},{q(rt)},c.sa)"), "plzcw": lambda: dq(rd, f"mmi::plzcw({q(rd)},{q(rs)})"),
        "pmfhi": lambda: dq(rd, "mmi::dd(c.hi,c.hi1)"), "pmflo": lambda: dq(rd, "mmi::dd(c.lo,c.lo1)"),
        "pmthi": lambda: f"c.hi=c.r[{rs}].d[0];c.hi1=c.r[{rs}].d[1];", "pmtlo": lambda: f"c.lo=c.r[{rs}].d[0];c.lo1=c.r[{rs}].d[1];",
    }
    if name in simple:
        return simple[name]()
    if name in ("lwl", "lwr", "ldl", "ldr"):
        return d8(rt, f"{name}(c,{ea},{r(rt)})")
    if name in ("swl", "swr"):
        return f"{name}(c,{ea},{r4(rt)});"
    if name in ("sdl", "sdr"):
        return f"{name}(c,{ea},{r(rt)});"
    if name in ("mult", "multu", "mult1", "multu1", "madd", "maddu", "madd1", "maddu1"):
        k, unsigned, add = "1" if name[-1] == "1" else "", "u" in name[3:], name.startswith("madd")
        product = f"u64({r4(rs)})*{r4(rt)}" if unsigned else f"u64(s64(s32({r4(rs)}))*s32({r4(rt)}))"
        return f"set_hilo(c.hi{k},c.lo{k},{f'get_hilo(c.hi{k},c.lo{k})+' if add else ''}{product});" + d8(rd, f"c.lo{k}")
    if name in MMI2:
        return dq(rd, f"mmi::{name}({q(rs)},{q(rt)})")
    if name in MMI_SHIFT:
        return dq(rd, f"mmi::{name}({q(rt)},{sa})")
    if group in ("fpu", "fpua"):
        return fpu(name, w)
    if group in ("vu0", "vuq"):
        return vu0(name, w)
    return f"fault({json.dumps(name or 'unknown word')},{hexa(a)});"


def fpu(name, w):
    rt, ft, fs, fd = w >> 16 & 31, w >> 16 & 31, w >> 11 & 31, w >> 6 & 31
    s, t = f"c.f[{fs}]", f"c.f[{ft}]"
    if name == "mfc1":
        return f"c.r[{rt}].d[0]=sx({s});" if rt else ""
    if name == "mtc1":
        return f"{s}={f'c.r[{rt}].w[0]' if rt else '0u'};"
    if name == "cfc1":
        return f"c.r[{rt}].d[0]=sx({'c.fcr31|u32(c.fc)<<23' if fs == 31 else '0x2e00u'});" if rt else ""
    if name == "ctc1":
        return f"c.fcr31={f'c.r[{rt}].w[0]' if rt else '0u'};c.fc=c.fcr31>>23&1;"
    two = {"add.s": "fadd", "sub.s": "fsub", "mul.s": "fmul", "div.s": "fdiv", "max.s": "fmax", "min.s": "fmin", "rsqrt.s": "frsqrt"}
    if name in two:
        return f"c.f[{fd}]={two[name]}({s},{t});"
    if name in ("adda.s", "suba.s", "mula.s"):
        return f"c.acc=f{name[:3]}({s},{t});"
    if name in ("madd.s", "msub.s", "madda.s", "msuba.s"):
        dest = "c.acc" if name.endswith("a.s") else f"c.f[{fd}]"
        return f"{dest}={'fadd' if name.startswith('madd') else 'fsub'}(c.acc,fmul({s},{t}));"
    compare = {"c.eq.s": "==", "c.lt.s": "<", "c.le.s": "<="}
    if name in compare:
        return f"c.fc=num({s}){compare[name]}num({t});"
    return {"c.f.s": "c.fc=false;", "sqrt.s": f"c.f[{fd}]=fsqrt({t});", "abs.s": f"c.f[{fd}]={s}&0x7fffffffu;", "mov.s": f"c.f[{fd}]={s};",
            "neg.s": f"c.f[{fd}]={s}^0x80000000u;", "cvt.w.s": f"c.f[{fd}]=to_int({s});", "cvt.s.w": f"c.f[{fd}]=from_int({s});"}[name]


def vu0(name, w):
    ft, fs, fd = w >> 16 & 31, w >> 11 & 31, w >> 6 & 31
    if name == "qmfc2":
        return f"std::memcpy(&c.r[{ft}],c.vf[{fs}],16);" if ft else ""
    if name == "qmtc2":
        return f"std::memcpy(c.vf[{fs}],&c.r[{ft}],16);" if fs else ""
    if name == "cfc2":
        return f"c.r[{ft}].d[0]=sx(c.vi[{fs}]);" if ft else ""
    if name == "ctc2":
        return f"c.vi[{fs}]={f'c.r[{ft}].w[0]' if ft else '0u'};" if fs else ""
    if name in ("vnop", "vwaitq"):
        return ""
    mask = sum(1 << i for i, bit in enumerate((24, 23, 22, 21)) if w >> bit & 1)
    fsf, ftf = w >> 21 & 3, w >> 23 & 3
    S, T = f"c.vf[{fs}][i]", f"c.vf[{ft}][i]"
    if name == "vdiv":
        return f"c.vi[22]=fdiv(c.vf[{fs}][{fsf}],c.vf[{ft}][{ftf}]);"
    if name == "vsqrt":
        return f"c.vi[22]=fsqrt(c.vf[{ft}][{ftf}]);"
    if name == "vrsqrt":
        return f"c.vi[22]=frsqrt(c.vf[{fs}][{fsf}],c.vf[{ft}][{ftf}]);"
    if name == "vclipw":
        return f"vclip(c,{fs},{ft});"
    if name == "vopmula":
        return f"aset(c,7,[&](unsigned i){{return fmul(c.vf[{fs}][(i+1)%3],c.vf[{ft}][(i+2)%3]);}});"
    if name == "vopmsub":
        return f"vset(c,{fd},7,[&](unsigned i){{return fsub(c.vacc[i],fmul(c.vf[{fs}][(i+1)%3],c.vf[{ft}][(i+2)%3]));}});"
    one = {"vmove": S, "vabs": f"{S}&0x7fffffffu", "vmr32": f"c.vf[{fs}][(i+1)&3]", "vmfir": f"u32(s32(s16(c.vi[{fs}])))"}
    for k, scale in (("0", 1), ("4", 16), ("12", 4096), ("15", 32768)):
        one["vitof" + k] = f"from_int({S},1.0/{scale}.0)"
        one["vftoi" + k] = f"to_int({S},{scale}.0)"
    if name in one:
        return f"vset(c,{ft},{mask},[&](unsigned i){{return {one[name]};}});"
    for base in ("vadd", "vsub", "vmul", "vmadd", "vmsub", "vmax", "vmini"):
        rest = name[len(base):]
        if not name.startswith(base) or rest not in ("", "x", "y", "z", "w", "q", "i", "a", "ax", "ay", "az", "aw", "aq", "ai"):
            continue
        to_acc = rest.startswith("a")
        rest = rest[1:] if to_acc else rest
        other = T if not rest else f"c.vf[{ft}][{'xyzw'.index(rest)}]" if rest in "xyzw" else "c.vi[22]" if rest == "q" else "c.vi[21]"
        if base in ("vmadd", "vmsub"):
            value = f"{'fadd' if base == 'vmadd' else 'fsub'}(c.vacc[i],fmul({S},{other}))"
        else:
            value = {"vadd": "fadd", "vsub": "fsub", "vmul": "fmul", "vmax": "fmax", "vmini": "fmin"}[base] + f"({S},{other})"
        return f"aset(c,{mask},[&](unsigned i){{return {value};}});" if to_acc else f"vset(c,{fd},{mask},[&](unsigned i){{return {value};}});"
    return f"fault({json.dumps(name)},0);"


def condition(w):
    """C++ condition of a conditional branch, or None when it is always taken."""
    name = isa.decode(w)[0]
    rs, rt = w >> 21 & 31, w >> 16 & 31
    a, b = (f"c.r[{n}].d[0]" if n else "u64(0)" for n in (rs, rt))
    base = name[:-1] if name.endswith("l") and name not in ("bltzal", "bgezal") else name
    if base in ("beq", "bne"):
        return ("true" if base == "beq" else "false") if rs == rt else f"{a}{'==' if base == 'beq' else '!='}{b}"
    if base in ("bc1t", "bc1f"):
        return "c.fc" if base == "bc1t" else "!c.fc"
    sign = {"blez": "<=0", "bgtz": ">0", "bltz": "<0", "bgez": ">=0", "bltzal": "<0", "bgezal": ">=0"}.get(base)
    if sign is None:
        return None                                       # BC0/BC2: waits on hardware
    return "true" if not rs and "=" in sign else f"s64({a}){sign}"


class Emitter:
    def __init__(self, program, entries):
        self.p, self.entries = program, entries
        self.entry_set = set(entries)
        self.inner = collections.defaultdict(set)         # function -> addresses inside it that others jump to
        self.tables = {}
        self.stats = collections.Counter()
        for k, lo in enumerate(entries):
            hi = self.bound(k)
            for a in range(lo, hi, 4):
                w = program.word(a)
                name = isa.decode(w)[0]
                if name == "jr" and w >> 21 & 31 != 31:
                    self.tables[a] = targets = jump_table(program, a, lo)
                    self.stats["jump tables" if targets else "jr without a table"] += 1
                else:
                    t = isa.branch_target(w, a)
                    targets = [t] if t is not None and w >> 26 != 3 else []
                for t in targets:
                    if program.is_code(t) and not lo <= t < hi and t not in self.entry_set:
                        self.inner[self.owner(t)].add(t)

    def bound(self, k):
        return self.entries[k + 1] if k + 1 < len(self.entries) else self.p.end

    def owner(self, a):
        return self.entries[bisect.bisect_right(self.entries, a) - 1]

    def go(self, target, lo, hi):
        if lo <= target < hi:
            return f"goto L{target:x};"
        return f"{{jump(c,{hexa(target)});return;}}"

    def function(self, k):
        p, lo, hi = self.p, self.entries[k], self.bound(k)
        while hi - 4 > lo and p.word(hi - 4) == 0 and hi - 8 >= lo and p.word(hi - 8) == 0:
            hi -= 4                                       # padding after the function
        labels, out = set(self.inner.get(lo, ())), []
        for a in range(lo, hi, 4):
            w = p.word(a)
            t = isa.branch_target(w, a)
            for t in self.tables.get(a, ()) if a in self.tables else [t] if t is not None and w >> 26 != 3 else ():
                if lo <= t < hi:
                    labels.add(t)
        skipped = {a + 8 for a in range(lo, hi, 4) if a + 4 in labels and self.is_jump(p.word(a))}
        labels |= {a for a in skipped if a < hi}
        a, falls = lo, True
        while a < hi:
            w = p.word(a)
            line = f"// {a:x}: {isa.text(w, a)}"
            if a in labels:
                out.append(f"L{a:x}:;")
            if not self.is_jump(w):
                out.append(f"    {plain(w, a)} {line}")
                a, falls = a + 4, True
                continue
            slot = p.word(a + 4) if a + 4 < p.end else 0
            delay = f"fault(\"jump in a delay slot\",{hexa(a)});" if self.is_jump(slot) else plain(slot, a + 4)
            note = "" if slot == 0 else f"        // {a + 4:x}: {isa.text(slot, a + 4)}"
            out.append(f"    {line}")
            falls = self.jump_code(out, w, a, delay, note, lo, hi)
            a += 8
            if a - 4 in labels and a - 4 < hi:            # the delay slot is also reached on its own
                if falls:
                    out.append(self.go(a, lo, hi))
                a, falls = a - 4, True
        if falls:
            out.append(f"    jump(c,{hexa(hi)});" if hi < p.end else f"    fault(\"end of the code\",{hexa(hi)});")
        head = f"void f_{lo:x}(Cpu& c){{\n"
        inner = sorted(t for t in self.inner.get(lo, ()) if t < hi)
        if inner:
            head += "    switch(c.pc){" + "".join(f"case {hexa(t)}:goto L{t:x};" for t in inner) + "default:break;}\n"
        self.stats["functions"] += 1
        return head + "\n".join(out) + "\n}\n"

    @staticmethod
    def is_jump(w):
        return isa.branch_target(w, 0) is not None or isa.decode(w)[0] in ("jr", "jalr", "bc0")

    def call(self, target):
        return f"call(c,{hexa(target)},f_{target:x});" if target in self.entry_set else f"call(c,{hexa(target)},nullptr);"

    def jump_code(self, out, w, a, delay, note, lo, hi):
        """Write a jump and its delay slot; returns whether the code after it can be reached from it."""
        name = isa.decode(w)[0]
        rs = w >> 21 & 31
        target = isa.branch_target(w, a)
        if name == "jal":
            out.append(f"    c.r[31].d[0]={hexa(a + 8)};{delay}{note}\n    {self.call(target)}")
            return True
        if name == "jalr":
            rd = w >> 11 & 31
            out.append(f"    {{const u32 t=c.r[{rs}].w[0];" + (f"c.r[{rd}].d[0]={hexa(a + 8)};" if rd else "") + f"{delay}{note}\n    call(c,t,nullptr);}}")
            return True
        if name == "jr":
            if rs == 31:
                out.append(f"    {delay}{note}\n    return;")
                return False
            cases = "".join(f"case {hexa(t)}:{self.go(t, lo, hi)}" for t in dict.fromkeys(self.tables.get(a, ())))
            out.append(f"    {{const u32 t=c.r[{rs}].w[0];{delay}{note}\n    switch(t){{{cases}default:jump(c,t);return;}}}}")
            return False
        if name == "j":
            out.append(f"    {delay}{note}\n    {self.go(target, lo, hi)}")
            return False
        test = condition(w)
        if test is None:
            out.append(f"    fault({json.dumps(name)},{hexa(a)});")
            return True
        link = f"c.r[31].d[0]={hexa(a + 8)};" if name in ("bltzal", "bgezal") else ""
        go = self.call(target) if link else self.go(target, lo, hi)
        likely = name.endswith("l") and name not in ("bltzal", "bgezal")
        if test == "true":
            out.append(f"    {link}{delay}{note}\n    {go}")
            return bool(link)
        if likely:
            out.append(f"    if({test}){{{delay}{note}\n    {go}}}")
        else:
            out.append(f"    {{const bool t={test};{link}{delay}{note}\n    if(t){go}}}")
        return True


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("elf")
    parser.add_argument("--out", required=True)
    parser.add_argument("--entries", help="manifest.json of an export: its functions are entries too, where nothing runs into them")
    parser.add_argument("--range", help="only write the functions in LO-HI; the others are still known to the calls (link everything, or see find_function)")
    args = parser.parse_args()
    program = Program(Path(args.elf).read_bytes())
    listed = [f["entry"] for f in json.loads(Path(args.entries).read_text())["functions"]] if args.entries else []
    entries = find_entries(program, listed)
    emitter = Emitter(program, entries)
    lo, hi = (int(x, 0) for x in args.range.split("-")) if args.range else (program.start, program.end)
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    chunks = collections.defaultdict(list)
    for k, a in enumerate(entries):
        if lo <= a < hi:
            chunks[a // CHUNK * CHUNK].append(k)
    declarations = "".join(f"void f_{a:x}(Cpu&);\n" for a in entries)
    (out / "functions.hpp").write_text('#pragma once\n#include "ps2/ps2_runtime.hpp"\nnamespace ps2rec{\n' + declarations + "}\n", newline="\n")
    written = {"functions.hpp", "functions.cpp"}
    for base, members in sorted(chunks.items()):
        name = f"code_{base:06x}.cpp"
        written.add(name)
        (out / name).write_text('#include "functions.hpp"\nnamespace ps2rec{\n' + "".join(emitter.function(k) for k in members) + "}\n", newline="\n")
    rows = sorted([(entries[k], entries[k]) for ks in chunks.values() for k in ks] + [(t, f) for f, ts in emitter.inner.items() if lo <= f < hi for t in ts])
    table = "".join(f"{{{hexa(a)},f_{f:x}}},\n" for a, f in rows)
    (out / "functions.cpp").write_text(f"""#include "functions.hpp"
#include <algorithm>
namespace ps2rec{{
struct Row{{u32 address;Fn fn;}};
static const Row rows[]={{
{table}}};
Fn find_function(u32 a){{const Row* e=rows+{len(rows)};const Row* p=std::lower_bound(rows,e,a,[](const Row& r,u32 v){{return r.address<v;}});return p!=e&&p->address==a?p->fn:nullptr;}}
}}
""", newline="\n")
    for old in out.glob("code_*.cpp"):
        if old.name not in written:
            old.unlink()
    print(json.dumps({"words": len(program.words), "entries": len(entries), "files": len(chunks), "inner entries": sum(map(len, emitter.inner.values())), **emitter.stats}))


if __name__ == "__main__":
    main()
