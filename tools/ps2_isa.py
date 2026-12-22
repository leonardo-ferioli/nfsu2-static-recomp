"""The PlayStation 2's main processor (Emotion Engine, R5900), one 32-bit word at a time: mnemonic, group and operands.

Ghidra has no R5900 language. The nearest one, MIPS64, decodes the common instructions, but it stops at the ones Sony added and reads some of them
as other instructions (SQ has the opcode of MIPS32's SPECIAL3, so stores of 128 bits come out as DSP arithmetic). This table says what each word
of the program really is, so that both can be measured (tools/ps2_coverage.py), functions compared (tools/console_match) and code translated.

Groups:
  base   MIPS I-IV integer instructions, branches, 8 to 64-bit loads and stores
  mul3   multiplications that also write rd, and the second HI/LO pair (MULT1, DIV1, MADD...)
  q128   LQ and SQ: 128-bit loads and stores of general registers
  mmi    128-bit integer SIMD, the funnel shifter
  fpu    single-precision arithmetic that MIPS has too (the numbers are not IEEE: no infinities or NaNs, denormals are zero)
  fpua   single-precision with the accumulator, MAX, MIN, RSQRT
  vuq    128-bit moves and loads/stores of VU0 registers (LQC2, SQC2, QMFC2, QMTC2, CFC2, CTC2)
  vu0    VU0 in macro mode: 4 x float operations written as EE instructions
  micro  VCALLMS, VCALLMSR: start a VU0 microprogram
  sys    COP0, SYSCALL, CACHE, SYNC...
"""
SPECIAL = {
    0: "sll", 2: "srl", 3: "sra", 4: "sllv", 6: "srlv", 7: "srav", 8: "jr", 9: "jalr", 10: "movz", 11: "movn", 12: "syscall", 13: "break", 15: "sync",
    16: "mfhi", 17: "mthi", 18: "mflo", 19: "mtlo", 20: "dsllv", 22: "dsrlv", 23: "dsrav", 24: "mult", 25: "multu", 26: "div", 27: "divu",
    32: "add", 33: "addu", 34: "sub", 35: "subu", 36: "and", 37: "or", 38: "xor", 39: "nor", 40: "mfsa", 41: "mtsa", 42: "slt", 43: "sltu",
    44: "dadd", 45: "daddu", 46: "dsub", 47: "dsubu", 48: "tge", 49: "tgeu", 50: "tlt", 51: "tltu", 52: "teq", 54: "tne",
    56: "dsll", 58: "dsrl", 59: "dsra", 60: "dsll32", 62: "dsrl32", 63: "dsra32"}
REGIMM = {0: "bltz", 1: "bgez", 2: "bltzl", 3: "bgezl", 8: "tgei", 9: "tgeiu", 10: "tlti", 11: "tltiu", 12: "teqi", 14: "tnei",
          16: "bltzal", 17: "bgezal", 18: "bltzall", 19: "bgezall", 24: "mtsab", 25: "mtsah"}
PRIMARY = {
    2: "j", 3: "jal", 4: "beq", 5: "bne", 6: "blez", 7: "bgtz", 8: "addi", 9: "addiu", 10: "slti", 11: "sltiu", 12: "andi", 13: "ori", 14: "xori", 15: "lui",
    20: "beql", 21: "bnel", 22: "blezl", 23: "bgtzl", 24: "daddi", 25: "daddiu", 26: "ldl", 27: "ldr", 30: "lq", 31: "sq",
    32: "lb", 33: "lh", 34: "lwl", 35: "lw", 36: "lbu", 37: "lhu", 38: "lwr", 39: "lwu", 40: "sb", 41: "sh", 42: "swl", 43: "sw", 44: "sdl", 45: "sdr",
    46: "swr", 47: "cache", 49: "lwc1", 51: "pref", 54: "lqc2", 55: "ld", 57: "swc1", 62: "sqc2", 63: "sd"}
MMI = {0: "madd", 1: "maddu", 4: "plzcw", 16: "mfhi1", 17: "mthi1", 18: "mflo1", 19: "mtlo1", 24: "mult1", 25: "multu1", 26: "div1", 27: "divu1",
       32: "madd1", 33: "maddu1", 48: "pmfhl", 49: "pmthl", 52: "psllh", 54: "psrlh", 55: "psrah", 60: "psllw", 62: "psrlw", 63: "psraw"}
MMI_SUB = {
    8: {0: "paddw", 1: "psubw", 2: "pcgtw", 3: "pmaxw", 4: "paddh", 5: "psubh", 6: "pcgth", 7: "pmaxh", 8: "paddb", 9: "psubb", 10: "pcgtb",
        16: "paddsw", 17: "psubsw", 18: "pextlw", 19: "ppacw", 20: "paddsh", 21: "psubsh", 22: "pextlh", 23: "ppach", 24: "paddsb", 25: "psubsb",
        26: "pextlb", 27: "ppacb", 30: "pext5", 31: "ppac5"},
    40: {1: "pabsw", 2: "pceqw", 3: "pminw", 4: "padsbh", 5: "pabsh", 6: "pceqh", 7: "pminh", 10: "pceqb", 16: "padduw", 17: "psubuw", 18: "pextuw",
         20: "padduh", 21: "psubuh", 22: "pextuh", 24: "paddub", 25: "psubub", 26: "pextub", 27: "qfsrv"},
    9: {0: "pmaddw", 2: "psllvw", 3: "psrlvw", 4: "pmsubw", 8: "pmfhi", 9: "pmflo", 10: "pinth", 12: "pmultw", 13: "pdivw", 14: "pcpyld", 16: "pmaddh",
        17: "phmadh", 18: "pand", 19: "pxor", 20: "pmsubh", 21: "phmsbh", 26: "pexeh", 27: "prevh", 28: "pmulth", 29: "pdivbw", 30: "pexew", 31: "prot3w"},
    41: {0: "pmadduw", 3: "psravw", 8: "pmthi", 9: "pmtlo", 10: "pinteh", 12: "pmultuw", 13: "pdivuw", 14: "pcpyud", 18: "por", 19: "pnor",
         26: "pexch", 27: "pcpyh", 30: "pexcw"}}
FPU_S = {0: "add.s", 1: "sub.s", 2: "mul.s", 3: "div.s", 4: "sqrt.s", 5: "abs.s", 6: "mov.s", 7: "neg.s", 36: "cvt.w.s", 48: "c.f.s", 50: "c.eq.s",
         52: "c.lt.s", 54: "c.le.s"}
FPU_SA = {22: "rsqrt.s", 24: "adda.s", 25: "suba.s", 26: "mula.s", 28: "madd.s", 29: "msub.s", 30: "madda.s", 31: "msuba.s", 40: "max.s", 41: "min.s"}
VU1 = {}                                              # "special 1" functions 0x00-0x3b
for _base, _name in ((0, "vadd"), (4, "vsub"), (8, "vmadd"), (12, "vmsub"), (16, "vmax"), (20, "vmini"), (24, "vmul")):
    for _i in range(4):
        VU1[_base + _i] = _name + "xyzw"[_i]
VU1.update({28: "vmulq", 29: "vmaxi", 30: "vmuli", 31: "vminii", 32: "vaddq", 33: "vmaddq", 34: "vaddi", 35: "vmaddi", 36: "vsubq", 37: "vmsubq",
            38: "vsubi", 39: "vmsubi", 40: "vadd", 41: "vmadd", 42: "vmul", 43: "vmax", 44: "vsub", 45: "vmsub", 46: "vopmsub", 47: "vmini",
            48: "viadd", 49: "visub", 50: "viaddi", 52: "viand", 53: "vior", 56: "vcallms", 57: "vcallmsr"})
VU2 = {}                                              # "special 2" functions, index = bits 10-6 and 1-0
for _base, _name in ((0, "vadda"), (4, "vsuba"), (8, "vmadda"), (12, "vmsuba"), (24, "vmula")):
    for _i in range(4):
        VU2[_base + _i] = _name + "xyzw"[_i]
VU2.update({16: "vitof0", 17: "vitof4", 18: "vitof12", 19: "vitof15", 20: "vftoi0", 21: "vftoi4", 22: "vftoi12", 23: "vftoi15", 28: "vmulaq", 29: "vabs",
            30: "vmulai", 31: "vclipw", 32: "vaddaq", 33: "vmaddaq", 34: "vaddai", 35: "vmaddai", 36: "vsubaq", 37: "vmsubaq", 38: "vsubai", 39: "vmsubai",
            40: "vadda", 41: "vmadda", 42: "vmula", 44: "vsuba", 45: "vmsuba", 46: "vopmula", 47: "vnop", 48: "vmove", 49: "vmr32", 52: "vlqi", 53: "vsqi",
            54: "vlqd", 55: "vsqd", 56: "vdiv", 57: "vsqrt", 58: "vrsqrt", 59: "vwaitq", 60: "vmtir", 61: "vmfir", 62: "vilwr", 63: "viswr", 64: "vrnext",
            65: "vrget", 66: "vrinit", 67: "vrxor"})
COP0_CO = {1: "tlbr", 2: "tlbwi", 6: "tlbwr", 8: "tlbp", 24: "eret", 56: "ei", 57: "di"}
MUL3 = {"madd", "maddu", "mfhi1", "mthi1", "mflo1", "mtlo1", "mult1", "multu1", "div1", "divu1", "madd1", "maddu1"}
GPR = ("zero at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp fp ra").split()


def decode(w):
    """(mnemonic, group) of a word, or (None, None) when no R5900 instruction has that encoding."""
    op, rs, rt, rd, sa, fn = w >> 26, w >> 21 & 31, w >> 16 & 31, w >> 11 & 31, w >> 6 & 31, w & 63
    if op == 0:
        name = SPECIAL.get(fn)
        if name is None:
            return None, None
        if name in ("mult", "multu") and rd:
            return name, "mul3"
        if name in ("mfsa", "mtsa"):
            return name, "mmi"
        return name, "sys" if name in ("syscall", "break", "sync") or name[0] == "t" else "base"
    if op == 1:
        name = REGIMM.get(rt)
        if name is None:
            return None, None
        return name, "mmi" if name.startswith("mtsa") else "sys" if name[0] == "t" else "base"
    if op == 28:
        name = MMI_SUB[fn].get(sa) if fn in MMI_SUB else MMI.get(fn)
        return (None, None) if name is None else (name, "mul3" if name in MUL3 else "mmi")
    if op == 17:
        if rs == 16:
            return (FPU_S[fn], "fpu") if fn in FPU_S else (FPU_SA[fn], "fpua") if fn in FPU_SA else (None, None)
        if rs == 20:
            return ("cvt.s.w", "fpu") if fn == 32 else (None, None)
        name = {0: "bc1f", 1: "bc1t", 2: "bc1fl", 3: "bc1tl"}.get(rt) if rs == 8 else {0: "mfc1", 2: "cfc1", 4: "mtc1", 6: "ctc1"}.get(rs)
        return (name, "fpu") if name else (None, None)
    if op == 18:
        if rs & 16:
            name = VU2.get((w >> 6 & 31) << 2 | w & 3) if fn >= 60 else VU1.get(fn)
            return (None, None) if name is None else (name, "micro" if name.startswith("vcall") else "vu0")
        name = {0: "bc2f", 1: "bc2t", 2: "bc2fl", 3: "bc2tl"}.get(rt) if rs == 8 else {1: "qmfc2", 2: "cfc2", 5: "qmtc2", 6: "ctc2"}.get(rs)
        return (name, "vuq") if name else (None, None)
    if op == 16:
        name = COP0_CO.get(fn) if rs & 16 else {0: "mfc0", 4: "mtc0", 8: "bc0"}.get(rs)
        return (name, "sys") if name else (None, None)
    name = PRIMARY.get(op)
    if name is None:
        return None, None
    return name, {"lq": "q128", "sq": "q128", "lqc2": "vuq", "sqc2": "vuq", "lwc1": "fpu", "swc1": "fpu", "cache": "sys", "pref": "sys"}.get(name, "base")


def simm(w):
    """The signed 16-bit immediate."""
    return (w & 0xFFFF) - ((w & 0x8000) << 1)


def branch_target(w, at):
    """Destination of a direct jump, call or branch, or None."""
    op, rs, rt = w >> 26, w >> 21 & 31, w >> 16 & 31
    if op in (2, 3):
        return (at + 4) & 0xF0000000 | (w & 0x3FFFFFF) << 2
    if op in (4, 5, 6, 7, 20, 21, 22, 23) or op == 1 and rt in (0, 1, 2, 3, 16, 17, 18, 19) or op in (17, 18) and rs == 8:
        return (at + 4 + (simm(w) << 2)) & 0xFFFFFFFF
    return None


def text(w, at=0):
    """One line of assembly for a reader (not meant to be assembled again)."""
    name, group = decode(w)
    if name is None:
        return f".word 0x{w:08x}"
    if w == 0:
        return "nop"
    op, rs, rt, rd, sa = w >> 26, GPR[w >> 21 & 31], GPR[w >> 16 & 31], GPR[w >> 11 & 31], w >> 6 & 31
    target = branch_target(w, at)
    if target is not None:
        regs = f"{rs},{rt}," if op in (4, 5, 20, 21) else "" if op in (2, 3, 17, 18) else f"{rs},"
        return f"{name} {regs}0x{target:x}"
    if op in (30, 31, 26, 27, 55, 63, 51) or 32 <= op < 48:
        return f"{name} {rt},{simm(w)}({rs})"
    if op in (49, 57):
        return f"{name} f{w >> 16 & 31},{simm(w)}({rs})"
    if op in (54, 62):
        return f"{name} vf{w >> 16 & 31},{simm(w)}({rs})"
    if op == 15:
        return f"lui {rt},0x{w & 0xFFFF:x}"
    if op in (12, 13, 14):
        return f"{name} {rt},{rs},0x{w & 0xFFFF:x}"
    if op in (8, 9, 10, 11, 24, 25):
        return f"{name} {rt},{rs},{simm(w)}"
    if op == 17:
        ft, fs, fd = w >> 16 & 31, w >> 11 & 31, w >> 6 & 31
        if (w >> 21 & 31) < 8:
            return f"{name} {rt},f{fs}"
        if name == "sqrt.s":
            return f"{name} f{fd},f{ft}"
        if name in ("abs.s", "mov.s", "neg.s", "cvt.w.s", "cvt.s.w"):
            return f"{name} f{fd},f{fs}"
        return f"{name} f{fs},f{ft}" if name.startswith("c.") or name.endswith("a.s") else f"{name} f{fd},f{fs},f{ft}"
    if op == 18:
        if group == "vuq":
            return f"{name} {rt},vf{w >> 11 & 31}"
        dest = "".join(c for c, bit in zip("xyzw", (24, 23, 22, 21)) if w >> bit & 1)
        if (w & 63) >= 60:
            return f"{name}.{dest} vf{w >> 16 & 31},vf{w >> 11 & 31}"
        return f"{name}.{dest} vf{w >> 6 & 31},vf{w >> 11 & 31},vf{w >> 16 & 31}"
    if name in ("sll", "srl", "sra", "dsll", "dsrl", "dsra", "dsll32", "dsrl32", "dsra32"):
        return f"{name} {rd},{rt},{sa}"
    if name in ("jr", "jalr", "mthi", "mtlo", "mthi1", "mtlo1", "mtsa"):
        return f"{name} {rs}"
    if name in ("mfhi", "mflo", "mfhi1", "mflo1", "mfsa", "pmfhi", "pmflo"):
        return f"{name} {rd}"
    return name if group == "sys" else f"{name} {rd},{rs},{rt}"
