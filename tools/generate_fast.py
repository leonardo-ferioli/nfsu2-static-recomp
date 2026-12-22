"""Lower Ghidra raw instruction P-code to the fast static backend (generated_fast/).

Same input as generate.py (export/instructions.jsonl.gz) and the same P-code semantics, but:
  * each 4 KiB page is one C++ function; the guest register file is Cpu::regs itself, reached through
    a noalias pointer (the optimizer forwards accesses between guest-memory operations; nothing is
    loaded or spilled at page boundaries). A per-page local copy is available with --local-regs but is
    slower on x86-32;
  * P-code temporaries ("unique" space) are per-instruction locals;
  * guest memory is accessed at the identical 32-bit host address;
  * integer, SSE-sized float and x87 operations use native types / dedicated helpers.
The reference backend (generate.py) stays the oracle; this lowering never executes original x86.
"""
from pathlib import Path
import argparse
import gzip
import hashlib
import io
import json
import re
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
CT = {1: "u8", 2: "u16", 4: "u32", 8: "u64"}
SG = {1: "s8", 2: "s16", 4: "s32", 8: "s64"}
SCALAR = (1, 2, 4, 8)
BRANCH_OPS = ("BRANCH", "CBRANCH", "CALL", "CALLIND", "BRANCHIND", "RETURN")
LOOP_LIMIT = 0x40000  # instructions per page invocation before yielding to the dispatcher
MEMORY_REGS = True    # registers live in Cpu::regs behind a noalias pointer (False: local copy per page)
TRACK_PC = False      # store the guest PC in Cpu::pc before every instruction (precise fault reports; costs one store each)


def W(n):
    return "u32" if n <= 4 else "u64"


def vn(node):
    """Parse a JSON varnode into (space, offset, size)."""
    return (node[0], int(node[1], 16), node[2]) if node else None


class Fallback(Exception):
    """The typed lowering does not cover this signature; use the generic eval<> path."""


def literal(value, size):
    return f"{CT[size]}(0x{value & ((1 << (size * 8)) - 1):x}ull)"


def typed(name, D, sizes, a, b, const_b, addr):
    """Return (pre, expr) for an operation over scalar-size values, or raise Fallback.

    `a`/`b` are expressions of the argument types; `const_b` is the integer value of `b`
    when it is a constant (SUBPIECE needs it at generation time).
    """
    A = sizes[0] if sizes else 0
    B = sizes[1] if len(sizes) > 1 else 0
    if D not in SCALAR or any(s not in SCALAR for s in sizes):
        raise Fallback
    cd = CT[D]
    same = A == B == D
    n = name
    if n == "INT_ZEXT" and D > A:
        return "", f"{cd}({a})"
    if n == "INT_SEXT" and D > A:
        return "", f"{cd}({SG[D]}({SG[A]}({a})))"
    if n in ("INT_ADD", "INT_SUB", "INT_MULT", "INT_AND", "INT_OR", "INT_XOR") and same:
        op = {"INT_ADD": "+", "INT_SUB": "-", "INT_MULT": "*", "INT_AND": "&", "INT_OR": "|", "INT_XOR": "^"}[n]
        w = W(D)
        return "", f"{cd}({w}({a}){op}{w}({b}))"
    if n == "INT_NEGATE" and A == D:
        return "", f"{cd}(~{W(D)}({a}))"
    if n == "INT_2COMP" and A == D:
        return "", f"{cd}(0-{W(D)}({a}))"
    if n in ("INT_LEFT", "INT_RIGHT", "INT_SRIGHT") and A == D:
        fn = {"INT_LEFT": "shl", "INT_RIGHT": "shr", "INT_SRIGHT": "sar"}[n]
        return "", f"{fn}<{cd}>({a},u64({b}))"
    if n in ("INT_EQUAL", "INT_NOTEQUAL", "INT_LESS", "INT_LESSEQUAL") and D == 1 and A == B:
        op = {"INT_EQUAL": "==", "INT_NOTEQUAL": "!=", "INT_LESS": "<", "INT_LESSEQUAL": "<="}[n]
        return "", f"u8(({a}){op}({b}))"
    if n in ("INT_SLESS", "INT_SLESSEQUAL") and D == 1 and A == B:
        op = "<" if n == "INT_SLESS" else "<="
        return "", f"u8({SG[A]}({a}){op}{SG[A]}({b}))"
    if n in ("INT_CARRY", "INT_SCARRY", "INT_SBORROW") and D == 1 and A == B:
        fn = {"INT_CARRY": "carry", "INT_SCARRY": "scarry", "INT_SBORROW": "sborrow"}[n]
        return "", f"{fn}<{CT[A]}>({a},{b})"
    if n == "BOOL_NEGATE" and D == 1 and A == 1:
        return "", f"u8(!({a}))"
    if n in ("BOOL_AND", "BOOL_OR", "BOOL_XOR") and D == 1 and A == B == 1:
        op = {"BOOL_AND": "&&", "BOOL_OR": "||", "BOOL_XOR": "!="}[n]
        if n == "BOOL_XOR":
            return "", f"u8((({a})!=0)!=(({b})!=0))"
        return "", f"u8(({a}){op}({b}))"
    if n == "POPCOUNT":
        return "", f"{cd}(__builtin_popcountll(u64({a})))"
    if n == "SUBPIECE" and const_b is not None:
        bits = const_b * 8
        if bits >= A * 8:
            return "", f"{cd}(0)"
        if bits == 0:
            return "", f"{cd}({a})"
        return "", f"{cd}({W(A)}({a})>>{bits})"
    if n in ("INT_DIV", "INT_REM") and A <= 8 and B <= 8:
        op = "/" if n == "INT_DIV" else "%"
        pre = f"u64 d_=u64({b});if(__builtin_expect(!d_,0))NFSU2_FAULT(\"integer division by zero\",0x{addr:x});"
        return pre, f"{cd}(u64({a}){op}d_)"
    if n in ("INT_SDIV", "INT_SREM") and A <= 8 and B <= 8:
        op = "/" if n == "INT_SDIV" else "%"
        pre = (f"s64 x_=s64({SG[A]}({a})),y_=s64({SG[B]}({b}));"
               f"if(__builtin_expect(!y_||(x_==INT64_MIN&&y_==-1),0))NFSU2_FAULT(\"signed integer division fault\",0x{addr:x});")
        return pre, f"{cd}(x_{op}y_)"
    # SSE-sized IEEE arithmetic: native hardware operations.
    if n in ("FLOAT_ADD", "FLOAT_SUB", "FLOAT_MULT", "FLOAT_DIV") and same and D in (4, 8):
        op = {"FLOAT_ADD": "+", "FLOAT_SUB": "-", "FLOAT_MULT": "*", "FLOAT_DIV": "/"}[n]
        f, bk = ("f32", "b32") if D == 4 else ("f64", "b64")
        return "", f"{bk}({f}({a}){op}{f}({b}))"
    if n in ("FLOAT_EQUAL", "FLOAT_NOTEQUAL", "FLOAT_LESS", "FLOAT_LESSEQUAL") and D == 1 and A == B and A in (4, 8):
        op = {"FLOAT_EQUAL": "==", "FLOAT_NOTEQUAL": "!=", "FLOAT_LESS": "<", "FLOAT_LESSEQUAL": "<="}[n]
        f = "f32" if A == 4 else "f64"
        return "", f"u8({f}({a}){op}{f}({b}))"
    if n == "FLOAT_NAN" and D == 1 and A in (4, 8):
        f = "f32" if A == 4 else "f64"
        return "", f"u8(std::isnan({f}({a})))"
    if n == "FLOAT_NEG" and A == D and D in (4, 8):
        return "", f"{cd}({a}^{cd}(0x{1 << (D * 8 - 1):x}ull))"
    if n == "FLOAT_ABS" and A == D and D in (4, 8):
        return "", f"{cd}({a}&{cd}(0x{(1 << (D * 8 - 1)) - 1:x}ull))"
    if n == "FLOAT_SQRT" and A == D and D in (4, 8):
        f, bk, sq = ("f32", "b32", "sqrtf") if D == 4 else ("f64", "b64", "sqrt")
        return "", f"{bk}({sq}({f}({a})))"
    if n == "FLOAT2FLOAT" and {A, D} == {4, 8}:
        if D == 8:
            return "", f"b64(double(f32({a})))"
        return "", f"b32(float(f64({a})))"
    if n == "INT2FLOAT" and D in (4, 8) and A in SCALAR:
        f, bk = ("float", "b32") if D == 4 else ("double", "b64")
        return "", f"{bk}({f}(s64({SG[A]}({a}))))"
    raise Fallback


# --------------------------------------------------------------------------------------
# Per-instruction emission
# --------------------------------------------------------------------------------------
class Insn:
    def __init__(self, raw):
        self.addr = raw["a"]
        self.length = raw["n"]
        self.asm = raw["asm"]
        self.error = raw.get("error")
        self.ops = raw["p"]
        self.flags = 0
        self.mod_addresses = ()
        self.mod_retarget = None


def unique_layout(ops):
    """Compact the sparse P-code unique offsets into one per-instruction scratch array."""
    ranges = set()
    for op in ops:
        for node in op[1:]:
            if node and node[0] == "unique":
                ranges.add((int(node[1], 16), node[2]))
    if not ranges:
        return {}, 0
    merged = []
    for off, size in sorted(ranges):
        if merged and off < merged[-1][1]:
            merged[-1][1] = max(merged[-1][1], off + size)
        else:
            merged.append([off, off + size])
    mapping, base = [], 0
    for start, end in merged:
        mapping.append((start, end, base))
        base += end - start
    return mapping, base


def ucmap(mapping, off):
    for start, end, base in mapping:
        if start <= off < end:
            return base + off - start
    raise KeyError(off)


PURE_USEROPS = {
    "paddsb": "paddsb", "paddsw": "paddsw", "paddusb": "paddusb", "paddusw": "paddusw",
    "psubsb": "psubsb", "psubsw": "psubsw", "psubusb": "psubusb", "psubusw": "psubusw",
    "pmulhw": "pmulhw", "pmaddwd": "pmaddwd", "psllw": "psllw", "psraw": "psraw",
    "packssdw": "packssdw", "packsswb": "packsswb", "movdq2q": "movdq2q",
    "rcpps": "rcpps", "rcpss": "rcpss", "rsqrtss": "rsqrtss",
    "fsin": "fsin", "fcos": "fcos", "f2xm1": "f2xm1", "fptan": "fptan", "fpatan": "fpatan", "fscale": "fscale", "log2": "log2",
    "PackedFloatingADD": "pfadd", "PackedFloatingSUB": "pfsub", "PackedFloatingSUBR": "pfsubr", "PackedFloatingMUL": "pfmul",
    "PackedFloatingMAX": "pfmax", "PackedFloatingMIN": "pfmin", "PackedFloatingCompareEQ": "pfcmpeq",
    "PackedFloatingCompareGE": "pfcmpge", "PackedFloatingCompareGT": "pfcmpgt", "PackedFloatingAccumulate": "pfacc",
    "PackedFloatingNegAccumulate": "pfnacc", "PackedFloatingPosNegAccumulate": "pfpnacc", "PackedSwapDWords": "pswapd",
    "PackedIntToFloatingDwordConv": "pi2fd", "PackedFloatingToIntDwordConv": "pf2id",
}
USEROP_NAMES = {}      # SLEIGH userop id -> name, filled from export/manifest.json
FPU_TAG_WORD = 4260    # register offset of FPUTagWord in the exported register map


def set_userops(manifest):
    USEROP_NAMES.clear()
    USEROP_NAMES.update({int(k): v for k, v in manifest["userops"].items()})
    global FPU_TAG_WORD
    FPU_TAG_WORD = next(r["offset"] for r in manifest["registers"] if r["name"] == "FPUTagWord")


FPU_CONTROL, MXCSR = (0x10a0, 2), (0x1094, 4)   # register-file offset and width


# ---- x87 passed through to the host FPU -----------------------------------------------------------------------------
# The P-code x87 model copies the whole eight-register stack on every push/pop and round-trips each operand through
# memory (about 40 cycles per instruction). Instead, each x87 instruction becomes the same single FPU operation on the
# host FPU, whose stack then holds the guest's stack between instructions (a 4-byte-per-register-slot model is not
# needed: well-formed code has an empty stack at calls, returns and threads). Only the operation (opcode and ModRM
# extension) is emitted: the effective address is evaluated from the guest registers and handed over in EAX.
TEXT = b""
TEXT_BASE = 0x401000
# Speed layer (--x87-operands precise, the default): each passed-through x87 instruction tells the compiler exactly which guest
# memory it reads or writes (an "m"/"=m" operand of that size at the effective address) instead of clobbering all memory, so guest
# registers held in host registers are not stored and reloaded around every FPU instruction; register forms touch no memory.
# Environment, state-save and BCD forms keep the full barrier. (opcode, ModRM reg field) -> ("r" | "w", bytes).
X87_PRECISE = True
X87_OUT_TYPE = {2: "u16", 4: "u32", 8: "u64"}
X87_MEMORY = {}
for _r in range(8):
    X87_MEMORY[(0xD8, _r)] = ("r", 4)    # FADD..FDIVR m32fp, FCOM/FCOMP m32fp
    X87_MEMORY[(0xDA, _r)] = ("r", 4)    # FIADD..FIDIVR m32int, FICOM/FICOMP
    X87_MEMORY[(0xDC, _r)] = ("r", 8)    # m64fp arithmetic and compares
    X87_MEMORY[(0xDE, _r)] = ("r", 2)    # m16int arithmetic and compares
X87_MEMORY.update({
    (0xD9, 0): ("r", 4), (0xD9, 2): ("w", 4), (0xD9, 3): ("w", 4), (0xD9, 5): ("r", 2), (0xD9, 7): ("w", 2),   # FLD/FST/FSTP m32, FLDCW, FNSTCW
    (0xDB, 0): ("r", 4), (0xDB, 1): ("w", 4), (0xDB, 2): ("w", 4), (0xDB, 3): ("w", 4),                        # FILD/FISTTP/FIST/FISTP m32
    (0xDB, 5): ("r", 10), (0xDB, 7): ("w", 10),                                                                # FLD/FSTP m80
    (0xDD, 0): ("r", 8), (0xDD, 1): ("w", 8), (0xDD, 2): ("w", 8), (0xDD, 3): ("w", 8), (0xDD, 7): ("w", 2),   # FLD/FISTTP/FST/FSTP m64, FNSTSW m16
    (0xDF, 0): ("r", 2), (0xDF, 1): ("w", 2), (0xDF, 2): ("w", 2), (0xDF, 3): ("w", 2),                        # FILD/FISTTP/FIST/FISTP m16
    (0xDF, 5): ("r", 8), (0xDF, 7): ("w", 8),                                                                  # FILD/FISTP m64
})
GUEST_REG = {0: 0, 1: 4, 2: 8, 3: 12, 4: 16, 5: 20, 6: 24, 7: 28}   # EAX ECX EDX EBX ESP EBP ESI EDI -> register-file offset
X87_PASSTHROUGH = True
HOST = "x86_32"       # --host
X87_MODE = "host"     # --x87
X87_SHADOW = False     # --x87-shadow: validation build that runs every instruction on the virtual and the host FPU and compares
X87_CHECK = False      # --x87-check: validation builds count the virtual stack depth (x87v.hpp)
X87_EA64 = False      # the effective address of a passed-through x87 instruction is a 64-bit host address (RAX)
# Transfers to other pages are tail calls (clang musttail) straight into the target page's body function instead of a
# return to the dispatch loop: no loop, no platform checks, no dispatch switch for static targets. A chain counter hands
# control back to the loop every CHAIN_LIMIT transfers so threads can still be stopped.
TAIL_CALLS = True
CHAIN_LIMIT = 2048
ALL_PAGES = set()   # pages that exist as generated functions

# ---- mods (tools/mods/*.py write mods/*_spec.json): patch points resolved against the original code --------------------------
# immediates  a 32-bit immediate of an instruction is read from a run-time variable (initial value: the original immediate);
# addresses   the absolute memory operand of an instruction is read through a run-time pointer (initial value: the original);
# nops        an instruction is skipped while a run-time flag is non-zero;
# hooks       a native handler (mod_hook_table[id]) runs instead of an instruction range (mode "replace"), before an
#             instruction (mode "before"), or instead of a whole function (mode "function": the handler does the work of the
#             function and generated code performs its `ret`, popping `pop` bytes of arguments); with no handler installed
#             the original instructions run. A handler that changes c.pc redirects execution there. A function hook is
#             bypassed once when the handler calls the original (mod_bypass_take). The game is unchanged until the platform
#             installs a mod.
# retargets   the destination of a (conditional) jump is replaced while a run-time flag is non-zero;
# force_jumps a conditional jump becomes unconditional while a run-time flag is non-zero.
MODS = None
MOD_VARS = []          # names; index = slot in g_mod_vars
MOD_IMMEDIATES = {}    # instruction -> [(value, slot)]
MOD_ADDRESSES = {}     # instruction -> [(value, slot)]
MOD_NOPS = {}          # instruction -> slot of the flag
MOD_HOOKS = {}         # begin address -> (id, end or None, mode, pop)
MOD_RETARGETS = {}     # jump instruction -> (old target, new target, slot of the flag)
MOD_FORCE_JUMPS = {}   # jump instruction -> (target, slot of the flag)
MOD_HOOK_NAMES = []
MOD_DATA = []


def load_mods(paths):
    global MODS
    MODS = {"vars": [], "immediates": [], "addresses": [], "nops": [], "hooks": [], "data": [], "retargets": [], "force_jumps": []}
    defaults = {}
    for path in paths:
        spec = json.loads(Path(path).read_text())
        for v in spec["vars"]:
            if v["name"] in defaults and defaults[v["name"]] != v["default"]:
                raise ValueError(f"mod variable {v['name']} has two defaults")
            if v["name"] not in defaults:
                MOD_VARS.append(v["name"])
            defaults[v["name"]] = v["default"]
        for key in ("immediates", "addresses", "nops", "hooks", "data", "retargets", "force_jumps"):
            MODS[key] += spec.get(key, [])
    MODS["vars"] = [(n, defaults[n]) for n in MOD_VARS]
    slot = {n: i for i, n in enumerate(MOD_VARS)}
    for e in MODS["immediates"]:
        MOD_IMMEDIATES.setdefault(e["insn"], []).append((e["value"], slot[e["var"]]))
    for e in MODS["addresses"]:
        MOD_ADDRESSES.setdefault(e["insn"], []).append((e["value"], slot[e["var"]]))
    for e in MODS["nops"]:
        MOD_NOPS[e["insn"]] = slot[e["flag"]]
    for i, h in enumerate(MODS["hooks"]):
        if h["begin"] in MOD_HOOKS:
            raise ValueError(f"two hooks at {h['begin']:x}")
        MOD_HOOKS[h["begin"]] = (i, h["end"], h["mode"], h.get("pop", 0))
        MOD_HOOK_NAMES.append(h["name"])
    for e in MODS["retargets"]:
        MOD_RETARGETS[e["insn"]] = (e["old"], e["new"], slot[e["flag"]])
    for e in MODS["force_jumps"]:
        MOD_FORCE_JUMPS[e["insn"]] = (e["target"], slot[e["flag"]])
    MOD_DATA[:] = MODS["data"]


def apply_mod_patches(ins):
    """Rewrite the operands of one instruction that a mod makes variable (see load_mods)."""
    if ins.addr in MOD_IMMEDIATES:
        for value, slot in MOD_IMMEDIATES[ins.addr]:
            replaced = 0
            for op in ins.ops:
                for i in range(2, len(op)):
                    node = op[i]
                    if node and node[0] == "const" and node[2] == 4 and int(node[1], 16) == value:
                        op[i] = ["modvar", format(slot * 4, "x"), 4]
                        replaced += 1
            if not replaced:
                raise ValueError(f"mod immediate {value:#x} not found in the P-code of {ins.addr:x} ({ins.asm})")
    if ins.addr in MOD_RETARGETS:
        ins.mod_retarget = MOD_RETARGETS[ins.addr]
    if ins.addr in MOD_ADDRESSES:
        ins.mod_addresses = MOD_ADDRESSES[ins.addr]
        for value, slot in MOD_ADDRESSES[ins.addr]:
            for op in ins.ops:
                for i in range(1, len(op)):
                    node = op[i]
                    if node and node[0] == "ram" and int(node[1], 16) == value:
                        op[i] = ["modptr", format(slot * 4, "x"), node[2]]


def x87_defines():
    """Lines that select the virtual FPU in a generated file (empty for the host FPU, so the default output is unchanged)."""
    if X87_MODE not in ("double", "soft80"):
        return ""
    return ("#define NFSU2_X87_VIRTUAL 1\n" + ("#define NFSU2_X87_SOFT80 1\n" if X87_MODE == "soft80" else "")
            + ("#define NFSU2_X87_CHECK_STACK 1\n" if X87_CHECK else "") + ("#define NFSU2_X87_SHADOW 1\n" if X87_SHADOW else "") + "#include " + chr(34) + "x87v.hpp" + chr(34) + "\n")


X87_RUN_CACHE = True   # --no-x87-runs: every virtual x87 instruction on the stack in Cpu::regs (x87_cached)


def x87_cacheable(raw):
    """Encodings that touch the x87 stack only through ST(i), push and pop (x87v.hpp CacheStack); the ones that read or write TOP or the whole
    state (FNSTSW, FNSTENV/FLDENV, FNSAVE/FRSTOR, FNINIT, FDECSTP/FINCSTP) run on Cpu::regs between runs."""
    body = raw[1:] if raw[:1] == bytes([0x9b]) else raw
    op, modrm = body[0], body[1]
    if modrm >> 6 != 3:
        reg = (modrm >> 3) & 7
        return not ((op == 0xd9 and reg in (4, 6)) or (op == 0xdd and reg in (4, 6, 7)))
    return not ((op == 0xdf and modrm == 0xe0) or (op == 0xdb and modrm == 0xe3) or (op == 0xd9 and modrm in (0xf6, 0xf7)))


def x87_run_plan(fn, block_info, page_addrs, on_page):
    """{address: (first, last)} for the x87 instructions of a function that run on the cached stack: maximal runs of consecutive cacheable x87
    instructions with no label a goto can reach inside them (a block leader, the end of a mod's replaced range, the next instruction of a mod
    nop) and no mod prologue. Only the double virtual x87 without the validation modes."""
    if not (X87_RUN_CACHE and X87_MODE == "double" and not X87_CHECK and not X87_SHADOW):
        return {}
    entries = set()
    for ins in fn:
        if ins.addr in MOD_HOOKS and MOD_HOOKS[ins.addr][1] is not None:
            entries.add(MOD_HOOKS[ins.addr][1])
        if ins.addr in MOD_NOPS:
            entries.add(ins.addr + ins.length)
    ok = []
    for ins in fn:
        raw = x87_encoding(ins)
        ok.append(raw is not None and x87_cacheable(raw) and ins.addr not in MOD_HOOKS and ins.addr not in MOD_NOPS and ins.addr not in MOD_FORCE_JUMPS)
    plan = {}
    i = 0
    while i < len(fn):
        if not ok[i]:
            i += 1
            continue
        j = i
        while (j + 1 < len(fn) and ok[j + 1] and fn[j + 1].addr == fn[j].addr + fn[j].length and fn[j + 1].addr not in entries
               and not block_info[fn[j + 1].addr][0] and fn[j + 1].addr in page_addrs and on_page(fn[j + 1].addr)):
            j += 1
        for k in range(i, j + 1):
            plan[fn[k].addr] = (k == i, k == j)
        i = j + 1
    return plan


X87_FLOAT_RUNS = False   # set by main(): --no-x87-float-runs, the 32-bit host and --track-pc turn it off


def x87_float_kind(raw):
    """What the single-precision version of a run (x87v.hpp finsn) does with an encoding: 'arith' (+ - * / sqrt: float arithmetic, the gain),
    'stop' (FLDCW: the version ends there), or 'other' (the common semantics)."""
    body = raw[1:] if raw[:1] == bytes([0x9b]) else raw
    op, modrm = body[0], body[1]
    mem, reg = modrm >> 6 != 3, (modrm >> 3) & 7
    if op == 0xd9 and mem and reg == 5:
        return "stop"
    if op == 0xd9 and modrm == 0xfa:
        return "arith"
    if op in (0xd8, 0xdc, 0xda, 0xde) and mem:
        return "other" if reg in (2, 3) else "arith"
    if op == 0xd8 or op == 0xdc:
        return "other" if reg in (2, 3) else "arith"
    if op == 0xde:
        return "other" if reg == 3 else "arith"
    return "other"


def x87_float_text(items):
    """The run at precision control 24 on float slots (x87v.hpp finsn), placed after XB() and before the double version. items: (address, opcode,
    modrm, effective-address expression or None, stop) per instruction. An instruction that cannot be done there (a result outside the float's
    normal range, FLDCW) has changed nothing: the float slots become doubles again (XFL) and control goes to the same instruction of the double
    version (XG<address>), after its head; at the end of the run it goes to XN<last address>, before XE()."""
    first = items[0][0]
    out = ["if(XF24()){XFm=0;"]
    for a, opcode, modrm, expression, stop in items:
        if a != first:
            out.append(f"NFSU2_TR(0x{a:x});")       # what head() does for an instruction that is not a leader
        leave = f"{{XFL();goto XG{a:x};}}"
        if stop:
            out.append(leave[1:-1] + "}")
            return "".join(out)
        if expression is not None:
            out.append(f"{{u32 ea_={expression};if(__builtin_expect(!x87v::finsn<0x{opcode:02x},0x{modrm:02x}>(R,XV,XF,XDp,XDm,XFm,gp(ea_)),0)){leave}}}")
        else:
            out.append(f"if(__builtin_expect(!x87v::finsn<0x{opcode:02x},0x{modrm:02x}>(R,XV,XF,XDp,XDm,XFm,nullptr),0)){leave}")
    out.append(f"XFL();goto XN{items[-1][0]:x};}}")
    return "".join(out)


def x87_float_plan(fn, plan):
    """{first address: the run's instructions} for the runs of x87_run_plan that get a single-precision version in front of the double one:
    two instructions or more, at least one of them arithmetic before the version would end."""
    if not X87_FLOAT_RUNS:
        return {}
    out, run = {}, []
    for ins in fn:
        flags = plan.get(ins.addr)
        if flags is None:
            continue
        if flags[0]:
            run = []
        run.append(ins)
        if flags[1] and len(run) >= 2:
            kinds = [x87_float_kind(x87_encoding(i)) for i in run]
            useful = kinds[:kinds.index("stop")] if "stop" in kinds else kinds
            if "arith" in useful:
                out[run[0].addr] = list(run)
    return out


def x87_encoding(ins):
    """The FPU opcode bytes of an x87 instruction (optionally after FWAIT), or None for anything else."""
    mnemonic = ins.asm.split()[0] if ins.asm else ""
    if not (X87_PASSTHROUGH or X87_MODE in ("double", "soft80")) or not TEXT or not mnemonic.startswith("F") or mnemonic == "FEMMS":
        return None
    start = ins.addr - TEXT_BASE
    if not 0 <= start < len(TEXT):
        return None
    raw = TEXT[start:start + ins.length]
    if len(raw) != ins.length:
        return None
    body = raw[1:] if raw[:1] == bytes([0x9b]) else raw
    if len(body) < 2 or not 0xd8 <= body[0] <= 0xdf:
        raise ValueError(f"x87 instruction {mnemonic} at {ins.addr:x} has an unexpected encoding {raw.hex()}")
    return raw


def x87_address(raw, regptr=lambda off, size: f"R+{off}"):
    """(prefix, opcode, reg field, C++ effective-address expression, consumed length) of a memory-form x87 instruction."""
    prefix = raw[:1] if raw[:1] == bytes([0x9b]) else b""
    body = raw[len(prefix):]
    modrm = body[1]
    mod, reg, rm = modrm >> 6, (modrm >> 3) & 7, modrm & 7
    if mod == 3:
        return None
    pos, terms, disp = 2, [], 0
    def register(n, scale=1):
        base = f"r4({regptr(GUEST_REG[n], 4)})"
        return base if scale == 1 else f"({base}*{scale}u)"
    if rm == 4:
        sib = body[pos]; pos += 1
        scale, index, base = 1 << (sib >> 6), (sib >> 3) & 7, sib & 7
        if index != 4:
            terms.append(register(index, scale))
        if base == 5 and mod == 0:
            disp = int.from_bytes(body[pos:pos + 4], "little", signed=True); pos += 4
        else:
            terms.append(register(base))
    elif mod == 0 and rm == 5:
        disp = int.from_bytes(body[pos:pos + 4], "little", signed=True); pos += 4
    else:
        terms.append(register(rm))
    if mod == 1:
        disp += int.from_bytes(body[pos:pos + 1], "little", signed=True); pos += 1
    elif mod == 2:
        disp += int.from_bytes(body[pos:pos + 4], "little", signed=True); pos += 4
    if pos != len(body):
        raise ValueError(f"unexpected extra bytes in x87 instruction {raw.hex()}")
    expression = "+".join(terms + [f"u32({disp & 0xffffffff}u)"]) if disp or not terms else "+".join(terms)
    return prefix, body[0], reg, f"u32({expression})"


def touches(node, reg):
    return bool(node) and node[0] == "register" and node[1] < reg[0] + reg[1] and reg[0] < node[1] + node[2]


class Emitter:
    def __init__(self, page, page_addrs, targets):
        self.page = page
        self.page_addrs = page_addrs
        self.targets = targets
        self.reg_reads = []
        self.reg_writes = []
        self.userop_sites = 0
        self.block_info = {}   # address -> (starts a block, instructions from here to the end of its block)

    def on_page(self, address):
        """True if `address` is in the function being emitted (one 4 KiB page; the audio modules override this)."""
        return (address >> 12) == self.page

    def dynamic_transfer(self, name, ins):
        """Statement that leaves through the dynamic target t_ (RETURN, CALLIND, BRANCHIND); gen_regs adds predictions."""
        return "TAIL_DYNAMIC(t_);"

    # ---- operand access -------------------------------------------------------
    def reg(self, off, size):
        """C++ pointer expression of `size` bytes of the guest register file at `off` (see gen_regs.RegEmitter)."""
        return f"R+{off}"

    def ptr(self, v, um):
        space, off, size = v
        if space == "register":
            return f"({self.reg(off, size)})"
        if space == "unique":
            return f"(U+{ucmap(um, off)})"
        if space == "ram":
            return f"gp(0x{off:x})"
        if space == "modvar":
            return f"(MODV+{off})"
        if space == "modptr":
            return f"gp(r4(MODV+{off}))"
        raise ValueError("const has no storage")

    def rd(self, v, um):
        space, off, size = v
        if space == "const":
            return literal(off, size)
        if space == "register":
            return f"r{size}({self.reg(off, size)})"
        if space == "unique":
            return f"r{size}(U+{ucmap(um, off)})"
        if space == "modvar":
            return f"r{size}(MODV+{off})"
        if space == "modptr":
            return f"m{size}(r4(MODV+{off}))"
        return f"m{size}(0x{off:x})"

    def wr(self, v, expr, um):
        space, off, size = v
        if space == "register":
            return f"w{size}({self.reg(off, size)},{expr});"
        if space == "unique":
            return f"w{size}(U+{ucmap(um, off)},{expr});"
        if space == "ram":
            return f"{'s8_' if size == 8 else 's' + str(size)}(0x{off:x},{expr});"
        if space == "modptr":
            return f"{'s8_' if size == 8 else 's' + str(size)}(r4(MODV+{off}),{expr});"
        raise ValueError("cannot write a constant")

    def rdv(self, v, um):
        space, off, size = v
        if space == "const":
            return f"V(0x{off & ((1 << (size * 8)) - 1):x}ull)"
        return f"rv<{size}>({self.ptr(v, um)})"

    def wrv(self, v, expr, um):
        return f"wv<{v[2]}>({self.ptr(v, um)},{expr});"

    # ---- control flow ---------------------------------------------------------
    def jump_static(self, target, from_addr):
        if target in self.page_addrs:
            back = f"if(__builtin_expect(++c.chain>={CHAIN_LIMIT},0)){{c.chain=0;EXIT(0x{target:x}u);}}" if target <= from_addr else ""
            return f"{{{back}goto L{target:x};}}"
        return self.exit_static(target)

    def exit_static(self, target):
        if TAIL_CALLS and (target >> 12) in ALL_PAGES and (target >> 12) != self.page:
            return f"TAIL_STATIC(0x{target:x}u,{target >> 12:x});"
        return f"EXIT(0x{target:x}u);"

    def branch(self, node, idx, count, ins):
        space, off, size = vn(node)
        if space == "const":
            offset = off
            if offset & (1 << 63):
                offset -= 1 << 64
            target = idx + offset
            if not 0 <= target <= count:
                raise ValueError(f"invalid P-code branch at {ins.addr:x}: {target}")
            return f"goto L{ins.addr:x}_{target};"
        if space == "ram":
            if ins.mod_retarget and ins.mod_retarget[0] == off:
                old, new, slot = ins.mod_retarget
                return f"if(r4(MODV+{slot * 4})){self.jump_static(new, ins.addr)}else{self.jump_static(old, ins.addr)}"
            return self.jump_static(off, ins.addr)
        raise ValueError("indirect branch handled by caller")

    def mod_prologue(self, a, length):
        """Statements that follow the head of the instruction at `a`: a hook, a forced jump, or the skip of a nopped instruction."""
        out = []
        nxt = a + length
        if a in MOD_HOOKS:
            hook_id, end, mode, pop = MOD_HOOKS[a]
            call = f"SPILL();c.pc=0x{a:x}u;mod_hook_table[{hook_id}](c);SPILL();"
            if mode == "function":
                body = call + f"{{u32 sp_=r4({self.reg(GUEST_REG[4], 4)});u32 ra_=m4(sp_);w4({self.reg(GUEST_REG[4], 4)},sp_+{4 + pop}u);TAIL_DYNAMIC(ra_);}}"
                out.append(f"if(mod_hook_table[{hook_id}]&&!mod_bypass_take({hook_id})){{{body}}}")
            else:
                body = call + f"if(c.pc!=0x{a:x}u){{TAIL_DYNAMIC(c.pc);}}"
                if mode == "replace":
                    if end in self.page_addrs and self.on_page(end):
                        body += f"goto B{end:x};"
                    else:
                        body += self.exit_static(end)
                out.append(f"if(mod_hook_table[{hook_id}]){{{body}}}")
        if a in MOD_NOPS:
            jump = f"goto B{nxt:x};" if nxt in self.page_addrs and self.on_page(nxt) else self.exit_static(nxt)
            out.append(f"if(r4(MODV+{MOD_NOPS[a] * 4})){{{jump}}}")
        if a in MOD_FORCE_JUMPS:
            target, slot = MOD_FORCE_JUMPS[a]
            out.append(f"if(r4(MODV+{slot * 4})){self.jump_static(target, a)}")
        return out

    def head(self, a):
        leader, length = self.block_info[a]
        label = f"B{a:x}:" + (f"L{a:x}:" if leader else "")
        return f"{label}{{" + (f"c.instructions+={length};" if leader else "") + f"NFSU2_TR(0x{a:x});" + (f"c.pc=0x{a:x}u;" if TRACK_PC else "")

    # ---- one instruction ------------------------------------------------------
    def instruction(self, ins):
        out = []
        if ins.error:
            raise ValueError(f"Ghidra could not lift {ins.addr:x}")
        raw = x87_encoding(ins)
        if raw is not None:
            return self.x87(ins, raw)
        ops = ins.ops
        # The temporaries are the scratch array U of this instruction: an operation that reads bytes of it that no operation before it wrote
        # (a producer removed by a pass that left its reader) would compute with whatever the stack held.
        unwritten = flaglive.unwritten_reads(ops)
        if unwritten:
            raise ValueError(f"instruction {ins.addr:x}: operation {unwritten[0][0]} {unwritten[0][1]} reads a temporary that nothing before it writes")
        um, usize = unique_layout(ops)
        labels = set()
        for i, op in enumerate(ops):
            if op[0] in ("BRANCH", "CBRANCH") and op[2][0] == "const":
                off = int(op[2][1], 16)
                if off & (1 << 63):
                    off -= 1 << 64
                labels.add(i + off)
        a = ins.addr
        out.append(self.head(a))
        out.extend(self.mod_prologue(a, ins.length))
        if usize:
            out.append(f"u8 U[{usize}];")
        pc_written = False
        terminal = False
        for i, op in enumerate(ops):
            if i in labels:
                out.append(f"L{a:x}_{i}:;")
            name = op[0]
            dest = vn(op[1])
            args = [vn(x) for x in op[2:]]
            mark = len(out)
            # The reference engine keeps a shadow EIP at register 644 refreshed before each step.
            if not pc_written:
                if any(x and x[0] == "register" and x[1] <= 644 < x[1] + x[2] for x in args):
                    out.append(f"w4({self.reg(644, 4)},0x{a:x}u);")
                if dest and dest[0] == "register" and dest[1] <= 644 < dest[1] + dest[2]:
                    pc_written = True
            terminal = False
            if name == "COPY":
                if args[0][0] == "const" and dest[2] in SCALAR:
                    out.append(self.wr(dest, literal(args[0][1], dest[2]), um))
                elif args[0][0] == "const":
                    out.append(self.wrv(dest, self.rdv(args[0], um), um))
                else:
                    out.append(f"__builtin_memmove({self.ptr(dest, um)},{self.ptr(args[0], um)},{dest[2]});")
            elif name == "LOAD":
                addr = f"u32({self.rd(args[1], um)})"
                out.append(f"__builtin_memmove({self.ptr(dest, um)},gp({addr}),{dest[2]});")
            elif name == "STORE":
                addr = f"u32({self.rd(args[1], um)})"
                val = args[2]
                if val[0] == "const" or val[2] in SCALAR and val[0] != "ram":
                    if val[2] in SCALAR:
                        w = "s8_" if val[2] == 8 else f"s{val[2]}"
                        out.append(f"{w}({addr},{self.rd(val, um)});")
                    else:
                        raise ValueError("wide constant store")
                else:
                    out.append(f"__builtin_memmove(gp({addr}),{self.ptr(val, um)},{val[2]});")
            elif name in ("BRANCH", "CALL"):
                terminal = True
                out.append(self.branch(op[2], i, len(ops), ins))
            elif name == "CBRANCH":
                out.append(f"if({self.rd(args[1], um)}){{{self.branch(op[2], i, len(ops), ins)}}}")
            elif name in ("CALLIND", "BRANCHIND", "RETURN"):
                terminal = True
                out.append(f"{{u32 t_=u32({self.rd(args[0], um)});{self.dynamic_transfer(name, ins) if TAIL_CALLS else 'EXIT(t_);'}}}")
            elif name == "CALLOTHER":
                out.append(self.callother(ins, dest, args, um))
            else:
                out.append(self.arith(name, dest, args, um, ins))
            # Host FPU state follows the guest's x87 control word and MXCSR (see runtime.hpp).
            before, after = [], []
            if any(touches(x, FPU_CONTROL) for x in args):
                before.append(f"w2({self.reg(FPU_CONTROL[0], 2)},x87_store_control());")
            if any(touches(x, MXCSR) for x in args):
                before.append(f"w4({self.reg(MXCSR[0], 4)},mxcsr_store());")
            if touches(dest, FPU_CONTROL):
                if (dest[1], dest[2]) != FPU_CONTROL:
                    raise ValueError(f"partial write of the x87 control word at {ins.addr:x}")
                after.append(f"x87_load_control(r2({self.reg(FPU_CONTROL[0], 2)}));")
            if touches(dest, MXCSR):
                if (dest[1], dest[2]) != MXCSR:
                    raise ValueError(f"partial write of MXCSR at {ins.addr:x}")
                after.append(f"mxcsr_load(r4({self.reg(MXCSR[0], 4)}));")
            out[mark:mark] = before
            out.extend(after)
        if len(ops) in labels:
            out.append(f"L{a:x}_{len(ops)}:;")
            terminal = False
        nxt = a + ins.length
        if not terminal:
            if nxt not in self.page_addrs or not self.on_page(nxt):
                out.append(self.exit_static(nxt))
        out.append("}")
        return "\n".join(out) + "\n"

    def x87_virtual(self, ins, raw):
        """One x87 instruction on the virtual FPU of x87v.hpp (--x87 double | soft80): a template instance per encoding."""
        a = ins.addr
        run = getattr(self, "x87_runs", {}).get(a)
        if run is not None:
            return self.x87_cached(ins, raw, *run)
        out = [self.head(a)]
        out.extend(self.mod_prologue(a, ins.length))
        memory = x87_address(raw, self.reg)
        if memory is not None:
            prefix, opcode, reg, expression = memory
            if ins.mod_addresses:
                expression = f"u32(r4(MODV+{ins.mod_addresses[0][1] * 4}))"
            out.append(f"{{u32 ea_={expression};x87v::insn<0x{opcode:02x},0x{reg << 3:02x}>(R,gp(ea_));}}")
        else:
            body = raw[1:] if raw[:1] == bytes([0x9b]) else raw
            if body[0] == 0xdf and body[1] == 0xe0:     # FNSTSW AX: the status word goes to the guest's AX
                out.append(f"w2({self.reg(0, 2)},u16(x87v::insn<0xdf,0xe0>(R,nullptr)));")
            else:
                out.append(f"x87v::insn<0x{body[0]:02x},0x{body[1]:02x}>(R,nullptr);")
        nxt = a + ins.length
        if nxt not in self.page_addrs or not self.on_page(nxt):
            out.append(self.exit_static(nxt))
        out.append("}")
        return "\n".join(out) + "\n"

    def x87_float_version(self, run):
        """The single-precision version of a run (x87_float_text) from its instructions."""
        items = []
        for ins in run:
            raw = x87_encoding(ins)
            memory = x87_address(raw, self.reg)
            if memory is not None:
                prefix, opcode, reg, expression = memory
                if ins.mod_addresses:
                    expression = f"u32(r4(MODV+{ins.mod_addresses[0][1] * 4}))"
                items.append((ins.addr, opcode, reg << 3, expression, x87_float_kind(raw) == "stop"))
            else:
                body = raw[1:] if raw[:1] == bytes([0x9b]) else raw
                items.append((ins.addr, body[0], body[1], None, False))
        return x87_float_text(items)

    def x87_cached(self, ins, raw, first, last):
        """An x87 instruction inside a run of them (x87_run_plan): the stack is the function's eight doubles XV, rotated by the TOP read when the
        run begins, so every stack slot is a fixed element and the compiler keeps the values in registers; XB() loads the run, XE() writes back
        the slots it changed and TOP (x87v.hpp)."""
        a = ins.addr
        out = [self.head(a)]
        floats = getattr(self, "x87_float", {})
        if first:
            out.append("XB();")
            self.x87_float_run = floats.get(a)
            if self.x87_float_run:
                out.append(self.x87_float_version(self.x87_float_run))
        in_float_run = bool(getattr(self, "x87_float_run", None))
        if in_float_run:
            out.append(f"XG{a:x}:;")       # where the single-precision version hands this instruction over
        memory = x87_address(raw, self.reg)
        if memory is not None:
            prefix, opcode, reg, expression = memory
            if ins.mod_addresses:
                expression = f"u32(r4(MODV+{ins.mod_addresses[0][1] * 4}))"
            out.append(f"{{u32 ea_={expression};x87v::cinsn<0x{opcode:02x},0x{reg << 3:02x}>(R,XV,XDp,XDm,gp(ea_));}}")
        else:
            body = raw[1:] if raw[:1] == bytes([0x9b]) else raw
            out.append(f"x87v::cinsn<0x{body[0]:02x},0x{body[1]:02x}>(R,XV,XDp,XDm,nullptr);")
        if last:
            if in_float_run:
                out.append(f"XN{a:x}:;")   # the single-precision version ends here, with its floats written to XV
            out.append("XE();")
        nxt = a + ins.length
        if nxt not in self.page_addrs or not self.on_page(nxt):
            if not last:
                raise ValueError(f"x87 run at {a:x} leaves the function without its write-back")
            out.append(self.exit_static(nxt))
        out.append("}")
        return "\n".join(out) + "\n"

    def x87(self, ins, raw):
        if X87_MODE in ("double", "soft80"):
            return self.x87_virtual(ins, raw)
        a = ins.addr
        out = [self.head(a)]
        out.extend(self.mod_prologue(a, ins.length))
        memory = x87_address(raw, self.reg)
        if memory is not None:
            prefix, opcode, reg, expression = memory
            if ins.mod_addresses:   # the absolute operand of this instruction is read through a mod pointer
                expression = f"u32(r4(MODV+{ins.mod_addresses[0][1] * 4}))"
            encoded = ",".join(f"0x{x:02x}" for x in prefix + bytes([opcode, (reg << 3)]))  # ModRM mod=00 rm=000: [eax]
            access = X87_MEMORY.get((opcode, reg)) if X87_PRECISE else None
            # On a 64-bit host RAX carries the host address of the operand (the base is added by gp()); the 32-bit host keeps EAX.
            ea = "uintptr_t(gp(ea_))" if X87_EA64 else "ea_"
            if access is not None and access[0] == "w" and access[1] not in X87_OUT_TYPE:
                access = None   # clang takes only scalar asm outputs: 80-bit stores keep the full barrier
            if access is None:
                out.append(f'{{u32 ea_={expression};__asm__ volatile(".byte {encoded}"::"a"({ea}):"memory");}}')
            elif access[0] == "r":   # reads exactly these bytes of guest memory: no barrier for anything else
                out.append(f'{{u32 ea_={expression};const XM<{access[1]}>& m_=*static_cast<const XM<{access[1]}>*>(gp(ea_));'
                           f'__asm__ volatile(".byte {encoded}"::"a"({ea}),"m"(m_));}}')
            else:                    # writes exactly these bytes (a scalar lvalue of that size)
                t = X87_OUT_TYPE[access[1]]
                out.append(f'{{u32 ea_={expression};{t}& m_=*static_cast<{t}*>(gp(ea_));'
                           f'__asm__ volatile(".byte {encoded}":"=m"(m_):"a"({ea}));}}')
        else:
            encoded = ",".join(f"0x{x:02x}" for x in raw)
            barrier = "" if X87_PRECISE else ':"memory"'   # register forms touch no memory
            if raw[-2:] == bytes([0xdf,0xe0]):          # FNSTSW AX: the status word goes to the guest's AX
                out.append(f'{{u32 ax_;__asm__ volatile(".byte {encoded}":"=a"(ax_):{barrier});w2({self.reg(0, 2)},u16(ax_));}}')
            else:
                out.append(f'__asm__ volatile(".byte {encoded}"::{barrier});')
        nxt = a + ins.length
        if nxt not in self.page_addrs or not self.on_page(nxt):
            out.append(self.exit_static(nxt))
        out.append("}")
        return "\n".join(out) + "\n"

    def callother(self, ins, dest, args, um):
        self.userop_sites += 1
        name = USEROP_NAMES.get(args[0][1])
        if name in PURE_USEROPS and dest and len(args) in (2, 3):
            # Pure operations are called directly: no register-file barrier, no string dispatch.
            b = self.rdv(args[2], um) if len(args) == 3 else "V(0)"
            call = f"uo::{PURE_USEROPS[name]}<{dest[2]}>({self.rdv(args[1], um)},{b})"
            return "{" + self.wrv(dest, call, um) + "}"
        if name == "FastExitMediaState":
            return f"w2({self.reg(FPU_TAG_WORD, 2)},0xffffu);"  # FEMMS has the same effect as EMMS in SLEIGH
        if name == "ffree" and dest:
            return "{" + self.wrv(dest, f"V(r2({self.reg(FPU_TAG_WORD, 2)}))", um) + "}"  # tags are not modelled beyond FPUTagWord
        encoded = args[0][1] | ((dest[2] if dest else 0) << 16)
        vals = ",".join(self.rdv(x, um) for x in args[1:])
        call = f"{{SPILL();c.pc=0x{ins.addr:x}u;{'V r_=' if dest else ''}user_op(c,{encoded},{{{vals}}});SPILL();"
        if dest:
            call += self.wrv(dest, "r_", um)
        return call + "}"

    FLOAT10 = {"FLOAT_ADD": "x80_add", "FLOAT_SUB": "x80_sub", "FLOAT_MULT": "x80_mul", "FLOAT_DIV": "x80_div"}

    def arith(self, name, dest, args, um, ins):
        sizes = [x[2] for x in args]
        D = dest[2]
        if any(x[0] == "const" for x in args) and (D == 10 or 10 in sizes):
            return self.generic(name, dest, args, um, ins)
        # x87 80-bit and conversions
        if name in self.FLOAT10 and D == 10 and sizes == [10, 10]:
            return f"{self.FLOAT10[name]}({self.ptr(dest, um)},{self.ptr(args[0], um)},{self.ptr(args[1], um)});"
        if name == "FLOAT_SQRT" and D == 10 and sizes == [10]:
            return f"x80_sqrt({self.ptr(dest, um)},{self.ptr(args[0], um)});"
        if name == "ROUND" and D == 10 and sizes == [10]:
            return f"x80_round({self.ptr(dest, um)},{self.ptr(args[0], um)});"
        if name == "FLOAT_NEG" and D == 10 and sizes == [10]:
            return f"x80_neg({self.ptr(dest, um)},{self.ptr(args[0], um)});"
        if name == "FLOAT_ABS" and D == 10 and sizes == [10]:
            return f"x80_abs({self.ptr(dest, um)},{self.ptr(args[0], um)});"
        if name == "FLOAT_NAN" and D == 1 and sizes == [10]:
            return self.wr(dest, f"x80_nan({self.ptr(args[0], um)})", um)
        if name in ("FLOAT_EQUAL", "FLOAT_NOTEQUAL", "FLOAT_LESS", "FLOAT_LESSEQUAL") and D == 1 and sizes == [10, 10]:
            cond = {"FLOAT_EQUAL": "k.eq&&!k.un", "FLOAT_NOTEQUAL": "!k.eq||k.un",
                    "FLOAT_LESS": "k.lt&&!k.un", "FLOAT_LESSEQUAL": "(k.lt||k.eq)&&!k.un"}[name]
            return "{X80Cmp k=x80_cmp(%s,%s);%s}" % (self.ptr(args[0], um), self.ptr(args[1], um),
                                                     self.wr(dest, f"u8({cond})", um))
        if name == "FLOAT2FLOAT":
            if D == 10 and sizes == [4]:
                return f"x80_from_f32({self.ptr(dest, um)},{self.rd(args[0], um)});"
            if D == 10 and sizes == [8]:
                return f"x80_from_f64({self.ptr(dest, um)},{self.rd(args[0], um)});"
            if D == 4 and sizes == [10]:
                return self.wr(dest, f"x80_to_f32({self.ptr(args[0], um)})", um)
            if D == 8 and sizes == [10]:
                return self.wr(dest, f"x80_to_f64({self.ptr(args[0], um)})", um)
        if name == "INT2FLOAT" and D == 10 and sizes[0] in SCALAR:
            return f"x80_from_i64({self.ptr(dest, um)},s64({SG[sizes[0]]}({self.rd(args[0], um)})));"
        if name == "TRUNC" and sizes == [10] and D in SCALAR:
            return self.wr(dest, f"{CT[D]}(x80_trunc({self.ptr(args[0], um)}))", um)
        # typed integer / SSE-float path
        if dest[2] in SCALAR and all(x[2] in SCALAR for x in args):
            a = self.rd(args[0], um) if args else None
            b = self.rd(args[1], um) if len(args) > 1 else None
            const_b = args[1][1] if len(args) > 1 and args[1][0] == "const" else None
            try:
                pre, expr = typed(name, D, sizes, a, b, const_b, ins.addr)
                return "{" + pre + self.wr(dest, expr, um) + "}" if pre else self.wr(dest, expr, um)
            except Fallback:
                pass
        return self.generic(name, dest, args, um, ins)

    INTEGER = set("COPY INT_ZEXT INT_SEXT INT_ADD INT_SUB INT_MULT INT_DIV INT_REM INT_SDIV INT_SREM INT_AND INT_OR INT_XOR INT_NEGATE INT_2COMP INT_LEFT INT_RIGHT INT_SRIGHT INT_EQUAL INT_NOTEQUAL INT_LESS INT_LESSEQUAL INT_SLESS INT_SLESSEQUAL INT_CARRY INT_SCARRY INT_SBORROW BOOL_NEGATE BOOL_AND BOOL_OR BOOL_XOR POPCOUNT SUBPIECE".split())
    FLOAT = set("FLOAT2FLOAT FLOAT_ABS FLOAT_ADD FLOAT_DIV FLOAT_EQUAL FLOAT_LESS FLOAT_LESSEQUAL FLOAT_MULT FLOAT_NAN FLOAT_NEG FLOAT_NOTEQUAL FLOAT_SQRT FLOAT_SUB INT2FLOAT ROUND TRUNC".split())

    def generic(self, name, dest, args, um, ins):
        """Reference semantics on 128-bit values; used for wide or unusual operand sizes."""
        if name in self.INTEGER:
            ns = [dest[2]] + [x[2] for x in args]
            value = f"eval<Op::{name},{','.join(map(str, ns))}>({','.join(self.rdv(x, um) for x in args)})"
            return self.wrv(dest, value, um)
        if name in self.FLOAT:
            b = args[1] if len(args) > 1 else ("const", 0, 4)
            value = f"float_op(\"{name}\",{self.rdv(args[0], um)},{args[0][2]},{self.rdv(b, um)},{b[2]},{dest[2]})"
            return self.wrv(dest, value, um)
        raise ValueError(f"No lowering for {name} at 0x{ins.addr:x}")


def merge_ranges(ranges, gap=16):
    merged = []
    for start, end in sorted(ranges):
        if merged and start <= merged[-1][1] + gap:
            merged[-1][1] = max(merged[-1][1], end)
        else:
            merged.append([start, end])
    return merged


def page_registers(insns):
    reads, writes = set(), set()
    for ins in insns:
        for op in ins.ops:
            if op[1] and op[1][0] == "register":
                writes.add((int(op[1][1], 16), int(op[1][1], 16) + op[1][2]))
            for node in op[2:]:
                if node and node[0] == "register":
                    o = int(node[1], 16)
                    reads.add((o, o + node[2]))
    loads = merge_ranges(reads | writes)
    spills = merge_ranges(writes)
    # Every spilled byte must also be loaded so untouched paths write back what they read.
    for s, e in spills:
        assert any(l <= s and e <= le for l, le in loads), (s, e)
    return loads, spills



import flaglive  # noqa: E402
SIMPLE = flaglive.SIMPLE


def ends_block(ins):
    """True if control may leave the straight-line sequence after this instruction (branches inside one instruction do not count)."""
    for op in ins.ops:
        if op[0] in ("CALL", "CALLIND", "BRANCHIND", "RETURN"):
            return True
        if op[0] in ("BRANCH", "CBRANCH") and op[2][0] != "const":
            return True
    return False


def analyze_blocks(insns, targets):
    count = len(insns)
    ends = [ends_block(i) for i in insns]
    leader = [idx == 0 or insns[idx].addr in targets or ends[idx - 1] or insns[idx - 1].addr + insns[idx - 1].length != insns[idx].addr
              for idx in range(count)]
    length = [0] * count
    for idx in reversed(range(count)):
        length[idx] = 1 if ends[idx] or idx == count - 1 or leader[idx + 1] else 1 + length[idx + 1]
    return {insns[idx].addr: (leader[idx], length[idx]) for idx in range(count)}


def emit_page(page, insns, live_out=None):
    if live_out is not None:
        for ins in insns:
            flaglive.prune(ins, live_out[ins.addr])
    addrs = {i.addr for i in insns}
    targets = set()
    for ins in insns:
        for op in ins.ops:
            if op[0] in ("BRANCH", "CBRANCH", "CALL") and op[2][0] == "ram":
                t = int(op[2][1], 16)
                if t in addrs:
                    targets.add(t)
    loads, spills = page_registers(insns)
    span = max([e for _, e in loads] + [8]) if loads else 8
    if span > 0x4000:
        raise ValueError("register file outside Cpu::regs")
    em = Emitter(page, addrs, targets)
    em.block_info = analyze_blocks(insns, targets)
    body = [em.instruction(i) for i in insns]
    entries = "".join(
        (f"case 0x{i.addr:x}:goto L{i.addr:x};\n" if em.block_info[i.addr][0] else f"case 0x{i.addr:x}:c.instructions+={em.block_info[i.addr][1]};goto B{i.addr:x};\n")
        for i in insns)
    load = "".join(f"__builtin_memcpy(R+{s},c.regs.data()+{s},{e - s});" for s, e in loads)
    spill = "".join(f"__builtin_memcpy(c.regs.data()+{s},R+{s},{e - s});" for s, e in spills)
    head = io.StringIO()
    head.write(x87_defines() + '#include "fast.hpp"\nnamespace nfsu2raw {\n')
    head.write("#define EXIT(T) do{nx=u32(T);goto XIT;}while(0)\n")
    if TAIL_CALLS and MEMORY_REGS:
        referenced = sorted({int(m, 16) for m in re.findall(r"TAIL_STATIC\(0x[0-9a-f]+u,([0-9a-f]+)\)", "".join(body))})
        for pg in referenced:
            head.write(f"u32 body_{pg:x}(u8* __restrict R,Cpu& c);\n")
        head.write("u32 body_dispatch(u8* __restrict R,Cpu& c);\n")
        head.write(f"#define TAIL_STATIC(T,PG) do{{if(__builtin_expect(++c.chain<{CHAIN_LIMIT},1)){{c.pc=u32(T);NFSU2_TR_EXIT(0x{page:x},u32(T));[[clang::musttail]] return body_##PG(R,c);}}c.chain=0;EXIT(T);}}while(0)\n")
        lo, hi = min(ALL_PAGES), max(ALL_PAGES)
        head.write(f"#define TAIL_DYNAMIC(T) do{{u32 t__=u32(T);if(__builtin_expect(u32((t__>>12)-0x{lo:x}u)<=0x{hi - lo:x}u && ++c.chain<{CHAIN_LIMIT},1)){{c.pc=t__;NFSU2_TR_EXIT(0x{page:x},t__);[[clang::musttail]] return body_dispatch(R,c);}}c.chain=0;EXIT(t__);}}while(0)\n")
    else:
        head.write("#define TAIL_STATIC(T,PG) EXIT(T)\n#define TAIL_DYNAMIC(T) EXIT(T)\n")
    head.write("#define NFSU2_FAULT(msg,pc) do{fm=(msg);fpc=(pc);goto FLT;}while(0)\n")
    if MEMORY_REGS:
        # The register file is Cpu::regs itself, reached through a noalias pointer: the optimizer may
        # forward and merge register accesses between guest-memory operations, but nothing is loaded on
        # entry or spilled on exit. Runtime services see the registers through NFSU2_BARRIER.
        head.write("#define SPILL() NFSU2_BARRIER(R)\n")
        head.write(f"u32 body_{page:x}(u8* __restrict R,Cpu& c);\n")
        head.write(f"u32 page_{page:x}(Cpu& c){{return body_{page:x}(c.regs.data(),c);}}\n")
        head.write(f"__attribute__((noinline)) u32 body_{page:x}(u8* __restrict R,Cpu& c){{\n")
        head.write("u32 nx=0,fpc=0;const char* fm=nullptr;\nswitch(c.pc){\n" + entries + "default:missing_instruction(c.pc);}\n")
        tail = (f"XIT:NFSU2_TR_EXIT(0x{page:x},nx);return nx;\n"
                "FLT:fast_fault(c,fm,fpc);\n"
                "#undef SPILL\n#undef EXIT\n#undef NFSU2_FAULT\n#undef TAIL_STATIC\n#undef TAIL_DYNAMIC\n}\n}\n")
    else:
        head.write(f"#define SPILL() do{{{spill}}}while(0)\n")
        head.write(f"u32 page_{page:x}(Cpu& c){{\n")
        head.write(f"alignas(16) u8 R[{(span + 15) & ~15}];\n{load}\nu32 nx=0,fpc=0;const char* fm=nullptr;\nswitch(c.pc){{\n" + entries + "default:missing_instruction(c.pc);}\n")
        tail = (f"XIT:SPILL();NFSU2_TR_EXIT(0x{page:x},nx);return nx;\n"
                "FLT:SPILL();fast_fault(c,fm,fpc);\n"
                "#undef SPILL\n#undef EXIT\n#undef NFSU2_FAULT\n#undef TAIL_STATIC\n#undef TAIL_DYNAMIC\n}\n}\n")
    return head.getvalue() + "".join(body) + tail


def write_if_changed(path, text):
    if not path.exists() or path.read_text(encoding="utf-8") != text:
        # Windows sometimes refuses to reopen a file for a moment (a scanner or indexer holding it): EINVAL / permission errors.
        for attempt in range(20):
            try:
                path.write_text(text, encoding="utf-8", newline="\n")
                return
            except OSError:
                if attempt == 19:
                    raise
                time.sleep(0.25 * (attempt + 1))


def write_hash_dispatch(f, regs, blocks, flag_entries):
    """ent_dispatch of the aarch64 host: a hash table from guest address to block function, grouped by page. The switch on the page and then on the
    address that the other hosts use becomes, on arm64, a binary search of eight to ten compares per dynamic transfer (sparse cases get no jump
    table there): 9% of the game thread on a phone (simpleperf, ent_<page> and ent_dispatch). A global table spread the hot targets over 6 MB and
    missed the cache; here each page has its own open-addressing region (a power of two of at least twice its blocks, linear probing, key 0 = empty)
    and an entry is 8 bytes, the guest address and the block function as an offset from the entry (`.word blk - .`, resolved by the linker: libmain.so
    is linked -Bsymbolic, so the functions are not preemptible). A transfer to an address that is not a block entry still ends in ent_missing."""
    if regs.ORDER[0] != "c":
        raise ValueError("the dispatch table spells the block functions' mangled names for (Cpu&, [u8*,] u32..., s32)")
    suffix = "E" + "".join({"c": "RNS_3CpuE", "ab": "Ph", "bud": "i"}[t] if isinstance(t, str) else "j" for t in regs.ORDER)
    by_page = {}
    for a in blocks:
        if a == 0:
            raise ValueError("a block at guest address 0 would be the empty key of the dispatch table")
        by_page.setdefault(a >> 12, []).append(a)
    lo, hi = min(by_page), max(by_page)
    pages, lines, base, longest, flag_rows = [], [], 0, 0, []
    for page in range(lo, hi + 1):
        own = by_page.get(page, [])
        bits = 3
        while (1 << bits) < 2 * len(own):
            bits += 1
        size = 1 << bits
        slots = [0] * size
        for a in own:
            h = (((a & 0xFFF) * 0x9E3779B1) & 0xFFFFFFFF) >> (32 - bits)
            probes = 1
            while slots[h]:
                h = (h + 1) & (size - 1)
                probes += 1
            slots[h] = a
            longest = max(longest, probes)
        checked = sorted(a for a in own if a in flag_entries)
        if len(checked) > 255 or len(flag_rows) >= 1 << 24:
            raise ValueError("too many flag-reading block entries for the dispatch page record")
        pages.append(f"{{{base}u,{size - 1}u,{32 - bits}u,{(len(flag_rows) << 8) | len(checked)}u}}")
        flag_rows += [f"{{0x{a:x}u,0x{flag_entries[a]:x}u}}" for a in checked]
        empty = 0
        for a in slots:
            if not a:
                empty += 1
                continue
            if empty:
                lines.append(f".zero {8 * empty}")
                empty = 0
            name = f"blk_{a:x}"
            lines.append(f".word 0x{a:x}, _ZN8nfsu2raw{len(name)}{name}{suffix} - .")
        if empty:
            lines.append(f".zero {8 * empty}")
        base += size
    f.write(f"// {len(blocks)} block entries in {base} slots over {hi - lo + 1} pages, longest probe sequence {longest}\n")
    chunk = 4000
    for i in range(0, len(lines), chunk):
        head = '.section .rodata.nfsu2_dispatch,"a"\n' + (".p2align 6\n.globl nfsu2_dispatch_table\n.hidden nfsu2_dispatch_table\nnfsu2_dispatch_table:\n" if i == 0 else "")
        f.write('asm(R"NFSU2(\n' + head + "\n".join(lines[i:i + chunk]) + '\n.text\n)NFSU2");\n')
    f.write('extern "C" const s32 nfsu2_dispatch_table[];\n')
    # flags: the page's block entries that read a flag before writing it (gen_regs.ENTRY_CHECK), first row << 8 | count in kFlagEntries; 0 in almost
    # every page. Such an entry is checked against Cpu::flag_ok on every dispatch and is never put in the cache.
    f.write(f"struct DispatchPage{{u32 base;u32 mask;u32 shift;u32 flags;}};\nalignas(64) static const DispatchPage kDispatchPages[{hi - lo + 1}]={{" + ",".join(pages) + "};\n")
    f.write(f"struct FlagEntry{{u32 pc;u32 need;}};\nstatic const FlagEntry kFlagEntries[{len(flag_rows) + 1}]={{" + ",".join(flag_rows + ["{0u,0u}"]) + "};\n")
    f.write("using BlockFn=decltype(&ent_missing);\n")
    # In front of the table, 1024 recent transfers in 8 KB (the hot targets of a frame stay in the L1 cache; the table itself missed it on most
    # lookups): an entry is one 64-bit word, the guest address and the block function as an offset from ent_missing, written and read whole so
    # that another guest thread never sees half of one. An empty entry (0) is pc 0 -> ent_missing, which is right.
    f.write('alignas(64) u64 g_dispatch_cache[1024] __attribute__((visibility("hidden")));   // the dynamic transfers of the pages read it too (gen_regs.INLINE_DISPATCH)\n')
    f.write(f"PN u32 ent_dispatch({regs.declare_args()}){{const u32 pc=c.pc;const uintptr_t anchor=reinterpret_cast<uintptr_t>(&ent_missing);\n"
            f"u64* const slot=&g_dispatch_cache[u32(pc*0x9E3779B1u)>>22];const u64 hit=__atomic_load_n(slot,__ATOMIC_RELAXED);\n"
            f"if(__builtin_expect(u32(hit>>32)==pc,1)){{const BlockFn fn=reinterpret_cast<BlockFn>(anchor+intptr_t(s32(u32(hit))));"
            f"[[clang::musttail]] return fn({regs.arg_names()});}}\n"
            f"const u32 pi=(pc>>12)-0x{lo:x}u;\n"
            f"if(__builtin_expect(pi<{hi - lo + 1}u,1)){{const DispatchPage pg=kDispatchPages[pi];u32 h=u32((pc&0xfffu)*0x9E3779B1u)>>pg.shift;\n"
            f"for(;;){{const s32* e=nfsu2_dispatch_table+2*(pg.base+h);const u32 k=u32(e[0]);"
            f"if(__builtin_expect(k==pc,1)){{const BlockFn fn=reinterpret_cast<BlockFn>(reinterpret_cast<uintptr_t>(e+1)+intptr_t(e[1]));"
            f"if(__builtin_expect(pg.flags&0xffu,0)){{const FlagEntry* q=kFlagEntries+(pg.flags>>8);for(u32 n_=pg.flags&0xffu;n_;--n_,++q)if(q->pc==pc){{"
            f"if(q->need&~c.flag_ok)[[clang::musttail]] return ent_flag_entry({regs.arg_names()});[[clang::musttail]] return fn({regs.arg_names()});}}}}"
            f"__atomic_store_n(slot,(u64(pc)<<32)|u32(reinterpret_cast<uintptr_t>(fn)-anchor),__ATOMIC_RELAXED);"
            f"[[clang::musttail]] return fn({regs.arg_names()});}}"
            f"if(!k)break;h=(h+1)&pg.mask;}}}}\n"
            f"[[clang::musttail]] return ent_missing({regs.arg_names()});}}\n")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--pages", help="comma-separated hex pages (e.g. 573,574) for development builds")
    parser.add_argument("--out", default="generated_fast")
    parser.add_argument("--local-regs", action="store_true", help="register file as a per-page local copy")
    parser.add_argument("--track-pc", action="store_true", help="store the guest PC before every instruction so faults report it exactly")
    parser.add_argument("--mods", action="append", help="mod patch specification (default: mods/*_spec.json)")
    parser.add_argument("--no-mods", dest="use_mods", action="store_false", help="generate the unmodified game")
    parser.add_argument("--no-arena-arg", dest="arena_arg", action="store_false",
                        help="register-parameter shape on a 64-bit host: every block reads the base of guest memory from the global instead of receiving it as an argument")
    parser.add_argument("--heat", default=None, metavar="FILE",
                        help="register-parameter shape on a 64-bit host: block heat from a profile, to order the predicted return sites "
                             "(default tools/block_heat.json; 'none' for the order of the call sites)")
    parser.add_argument("--hook-flags", choices=("warn", "error"), default="warn",
                        help="--entry-flags checked: what to do when a caller of a hooked function reads an arithmetic flag right after the call, which a "
                             "native handler that returns for the function cannot supply (the run-time entry check would stop there): list them, or fail")
    parser.add_argument("--entry-flags", choices=("all", "checked"),
                        help="register-parameter shape: what a dynamic transfer keeps of the arithmetic flags. all: every one (the 32-bit output, always); "
                             "checked (default on the 64-bit hosts): the ones read afterwards by the call/return structure, with the block entries that read "
                             "a flag checked at run time (tools/gen_regs.py ENTRY_CHECK)")
    parser.add_argument("--reg-params", nargs="?", const="x64", metavar="TARGET",
                        help="code shape: guest registers as function arguments. Default x86:3 (the three hottest, regcall; the shape of the product). "
                             "x64 (all eight, clang preserve_none) is for the benchmark harness; 'off' gives one function per 4 KiB page (reference "
                             "shape of the differential trace build). See tools/gen_regs.py and docs/REGISTER_PARAMS.md")
    parser.add_argument("--no-tail-calls", dest="tail_calls", action="store_false",
                        help="return to the dispatch loop on every page transfer")
    parser.add_argument("--no-inline-dispatch", dest="inline_dispatch", action="store_false",
                        help="aarch64: dynamic transfers call ent_dispatch for the recent-transfer cache lookup instead of doing it in place (one indirect branch per site)")
    parser.add_argument("--no-inline-ftol", dest="inline_ftol", action="store_false",
                        help="virtual x87 on a 64-bit host: keep the CALLs to the CRT's __ftol (0x75dd28) instead of replacing them with the same steps in place")
    parser.add_argument("--no-x87-float-runs", dest="x87_float_runs", action="store_false",
                        help="virtual x87 (double) on a 64-bit host: no single-precision version of the x87 runs for precision control 24")
    parser.add_argument("--no-x87-runs", dest="x87_runs", action="store_false",
                        help="virtual x87 (double): every instruction on the stack in Cpu::regs instead of runs of them on a cached stack in locals")
    parser.add_argument("--no-x87-passthrough", dest="x87_passthrough", action="store_false",
                        help="alias of --x87 pcode")
    parser.add_argument("--leaders", choices=("conservative", "tight"), default=None,
                        help="conservative (default on x86_32): every 4-byte constant that is a code address makes a block entry, including the address each "
                             "x87 instruction stores in the FPU instruction pointer (which splits every run of x87 instructions into one block per instruction). "
                             "tight (default for the virtual x87 and the 64-bit hosts) leaves those out")
    parser.add_argument("--x87-shadow", action="store_true", help="virtual x87 on an x86 host: run every instruction on the virtual and the host FPU in lock step, compare, and continue with the host's results (validation builds)")
    parser.add_argument("--x87-check", action="store_true", help="virtual x87 only: count the stack depth and set the sticky stack-fault flag like the hardware (validation builds)")
    parser.add_argument("--host", choices=("x86_32", "x86_64", "aarch64"), default="x86_32",
                        help="processor the generated code is compiled for. x86_32 (default) is the product: guest address = host address, "
                             "x87 on the host FPU. x86_64 and aarch64 use the 64-bit guest memory model (every access through gp(), see "
                             "docs/MEMORY_MODEL_64.md), all eight guest registers as arguments, and (aarch64) a software x87")
    parser.add_argument("--x87", choices=("host", "double", "soft80", "pcode"), default=None,
                        help="host: each x87 instruction is the same instruction on the host FPU (x86 hosts only). double / soft80: a virtual x87 "
                             "stack in Cpu::regs (x87v.hpp), arithmetic in double (fast; exact for 24- and 53-bit precision control except for "
                             "extended-only values) or in exact 80-bit software floating point. pcode: the SLEIGH stack model (slow, any host; "
                             "the reference). Default: host on x86 hosts, double on aarch64")
    parser.add_argument("--export-only", action="store_true",
                        help="check the exported image blocks against generated/platform_image.inc instead of against binaries/SPEED2.EXE and data/text.bin "
                             "(CI and machines without the game)")
    parser.add_argument("--source-root", default=None,
                        help="folder holding binaries/SPEED2.EXE and data/text.bin (default: the parent of raw_recomp; a git worktree passes the main one)")
    parser.add_argument("--predict", type=int, default=None, metavar="N",
                        help="speed layer: predicted return sites per RETURN (default gen_regs.PREDICT_MAX, 0 = none)")
    parser.add_argument("--x87-operands", choices=("precise", "clobber"), default="precise",
                        help="speed layer: passed-through x87 instructions name the guest memory they access (precise) or clobber all memory")
    parser.add_argument("--no-liveness", dest="liveness", action="store_false",
                        help="keep every flag computation (full-fidelity register hashes)")
    parser.add_argument("--audio-modules", default=None, metavar="DECODER",
                        help="also translate the x86 code of the audio banks (docs/AUDIO_MODULES_TRANSLATION.md) with tools/gen_audio_modules.py, using this "
                             "decode_modules.exe (tools/build_decode_modules.sh), into --audio-out. Host independent: the same files serve every --host")
    parser.add_argument("--audio-out", default="generated_audio", help="output folder of --audio-modules")
    args = parser.parse_args()
    if args.reg_params is None:
        # The product shape unless an option that only exists in the page shape was asked for.
        page_only = args.local_regs or args.track_pc or not args.liveness or not args.tail_calls or args.pages
        args.reg_params = "off" if page_only else "x86:3"
    global HOST, X87_MODE, X87_EA64, X87_CHECK, X87_SHADOW, X87_RUN_CACHE, X87_FLOAT_RUNS
    HOST = args.host
    X87_RUN_CACHE = args.x87_runs
    X87_FLOAT_RUNS = args.x87_float_runs and HOST != "x86_32" and not args.track_pc
    X87_SHADOW = args.x87_shadow
    X87_CHECK = args.x87_check
    X87_MODE = args.x87 or ("double" if HOST == "aarch64" else "host")
    if not args.x87_passthrough:
        X87_MODE = "pcode"
    if X87_MODE == "host" and HOST == "aarch64":
        raise ValueError("--x87 host needs an x86 host")
    X87_EA64 = HOST != "x86_32"
    if args.reg_params == "off" and HOST != "x86_32" and not args.pages:
        raise ValueError("the 64-bit hosts use the register-parameter shape")
    if HOST != "x86_32" and args.reg_params is None and not args.pages:
        args.reg_params = "x64"
    global MEMORY_REGS, TRACK_PC
    MEMORY_REGS = not args.local_regs
    TRACK_PC = args.track_pc
    only = {int(x, 16) for x in args.pages.split(",")} if args.pages else None
    export = ROOT / "export"
    out = ROOT / args.out
    out.mkdir(exist_ok=True)
    manifest = json.loads((export / "manifest.json").read_text())
    set_userops(manifest)
    # runtime.hpp guest_register_span: a new processor clears only this much of its register file.
    span = max(r["offset"] + r["size"] for r in manifest["registers"])
    if span > 0x2400:
        raise ValueError(f"guest registers end at {span:#x}, beyond guest_register_span (runtime.hpp)")
    if args.export_only:
        # CI and machines without the game: the exported image blocks are checked against the SHA-256 the platform verifies at run time
        # (generated/platform_image.inc, written from the original SPEED2.EXE by tools/platform_metadata.py) instead of against SPEED2.EXE itself.
        table = re.findall(r'\{0x([0-9a-f]+),\s*(\d+),\s*"([^"]+)",\s*"([0-9a-f]{64})"\}', (ROOT / "generated/platform_image.inc").read_text())
        if not table:
            raise ValueError("no image blocks in generated/platform_image.inc")
        for _, size, name, digest in table:
            data = (export / name).read_bytes()
            if len(data) != int(size) or hashlib.sha256(data).hexdigest() != digest:
                raise ValueError(f"export/{name} is not the image block the platform expects (size or SHA-256)")
        actual = manifest["input_sha256"].lower()   # the build the export was made from (the same value SPEED2.EXE's check would give)
    else:
        source_root = Path(args.source_root) if args.source_root else ROOT.parent
        original = source_root / "binaries/SPEED2.EXE"
        actual = hashlib.sha256(original.read_bytes()).hexdigest()
        if actual.lower() != manifest["input_sha256"].lower():
            raise ValueError("Ghidra program SHA-256 does not match the source binary")
        if (export / "memory_401000.bin").read_bytes() != (source_root / "data/text.bin").read_bytes():
            raise ValueError("Ghidra .text has been patched: export the original instruction stream")
    global TEXT, X87_PASSTHROUGH, TAIL_CALLS
    TEXT = (export / "memory_401000.bin").read_bytes()
    X87_PASSTHROUGH = X87_MODE == "host"
    global X87_PRECISE
    X87_PRECISE = args.x87_operands == "precise"
    TAIL_CALLS = args.tail_calls and MEMORY_REGS
    regs = None
    if args.reg_params != "off":
        if not args.liveness:
            raise ValueError("--reg-params needs the flag liveness analysis")
        import gen_regs
        regs = gen_regs
        gen_regs.set_target(args.reg_params, args.arena_arg and HOST != "x86_32")
        gen_regs.INLINE_DISPATCH = args.inline_dispatch and HOST == "aarch64"
        gen_regs.INLINE_FTOL = args.inline_ftol and HOST != "x86_32" and X87_MODE == "double" and not X87_CHECK and not X87_SHADOW and TEXT[gen_regs.FTOL - TEXT_BASE:][:len(gen_regs.FTOL_BYTES)] == gen_regs.FTOL_BYTES
        if args.entry_flags == "checked" and HOST == "x86_32":
            raise ValueError("--entry-flags checked is for the 64-bit hosts")
        gen_regs.ENTRY_CHECK = flaglive.FOLD = (args.entry_flags or ("all" if HOST == "x86_32" else "checked")) == "checked"
        if args.predict is not None:
            gen_regs.PREDICT_MAX = args.predict
        if HOST != "x86_32" and args.heat != "none":
            heat_file = Path(args.heat) if args.heat else ROOT / "tools/block_heat.json"
            gen_regs.HEAT = {int(a, 16): n for a, n in json.loads(heat_file.read_text())["blocks"].items()}
        TAIL_CALLS = True
        program = gen_regs.Program()
        program.tight = (args.leaders or ("tight" if (HOST != "x86_32" or X87_MODE in ("double", "soft80")) else "conservative")) == "tight"
    specs = []
    if args.use_mods:
        specs = args.mods or sorted(str(f) for f in (ROOT / "mods").glob("*_spec.json"))
        if specs:
            load_mods(specs)
    with gzip.open(export / "instructions.jsonl.gz", "rt", encoding="utf-8") as source:
        for line in source:
            ALL_PAGES.add(int(line[line.index('"a":') + 4:].split(",", 1)[0]) >> 12)
    if only is not None:
        ALL_PAGES.intersection_update(only)
    pages = []
    current, batch, count = None, [], 0
    live_out = None
    info = {}
    if args.liveness:
        with gzip.open(export / "instructions.jsonl.gz", "rt", encoding="utf-8") as source:
            for line in source:
                raw = json.loads(line)
                info[raw["a"]] = flaglive.analyze(raw)
                if regs:
                    program.note(raw)
        if regs:
            tables = json.loads((ROOT / "tools/static_jump_tables.json").read_text())
            program.add_external(ROOT, specs, MODS or {})
        if regs and regs.ENTRY_CHECK:
            shape = {"call_target": program.call_target, "callind": program.callind, "branchind": program.branchind, "sharp": regs.SHARP_FLAGS,
                     "tables": {int(t["instruction"], 16): [int(d, 16) for d in t["destinations"]] for t in tables},
                     "dynamic": program.dynamic_entries(manifest, tables, export),
                     "retargets": {a: new for a, (_old, new, _slot) in MOD_RETARGETS.items()},
                     "skips": {**{a: end for a, (_id, end, mode, _pop) in MOD_HOOKS.items() if mode == "replace" and end is not None},
                               **{a: a + program.lengths[a] for a in MOD_NOPS if a in program.lengths}}}
            live_out, _live_in, rounds, indirect = flaglive.solve_entries(info, shape)
            if indirect & regs.SHARP_FLAGS:
                # Every function the image names would then be entered with that flag live (through to its RETURN) and be a checked entry, which the
                # indirect calls that keep nothing could not enter: stops at run time for a program that is right. Not the case of this program.
                raise ValueError(f"the return site of an indirect call reads an arithmetic flag (mask {indirect & regs.SHARP_FLAGS:#x}): generate with --entry-flags all")
        else:
            live_out, rounds = flaglive.solve(info)
        print(f"Flag liveness solved over {len(info)} instructions in {rounds} rounds", flush=True)
        if regs:
            program.finish(manifest, tables, info, live_out, ALL_PAGES, export)
            program.live_out, program.hook_addrs = live_out, set(MOD_HOOKS)
            reg_emitter = regs.make(sys.modules[__name__])
            print(f"Register-parameter lowering: {len(program.leaders)} leaders, {len(program.blocks)} block functions", flush=True)
            if regs.ENTRY_CHECK:
                kept = [bin(live_out[a] & regs.SHARP_FLAGS).count("1") for a in info if a in program.returns or a in program.callind or a in program.branchind]
                print(f"Flags at dynamic transfers: {len(kept)} transfers keep {sum(kept)} arithmetic flags ({sum(1 for k in kept if not k)} keep none); "
                      f"{len(program.flag_entries)} block entries are checked", flush=True)
                # A hooked function whose caller reads a flag right after the call: native code that returns for the function cannot supply it.
                report = program.hook_flag_report()
                for a, mode, site, need, held in report:
                    print(f"WARNING: hook at 0x{a:x} (mode {mode}): the return site 0x{site:x} of a caller reads flags 0x{need:x} and the hook's return "
                          f"keeps 0x{held:x}; a handler that returns there stops the program (flag_entry_violation)", flush=True)
                print(f"Hooks at called instructions: {len(program.hook_sites)} with {sum(len(v) for v in program.hook_sites.values())} return sites of their callers, "
                      f"{len(report)} of them read a flag the hook does not keep", flush=True)
                if report and args.hook_flags == "error":
                    raise ValueError(f"{len(report)} return sites of hooked functions read a flag the hook's return does not keep (--hook-flags warn to go on)")
    stats = {"ops": 0, "kept": 0}

    def flush():
        nonlocal batch
        if current is not None and (only is None or current in only):
            stats["ops"] += sum(len(i.ops) for i in batch)
            text = regs.emit_page_regs(sys.modules[__name__], reg_emitter, program, current, batch, live_out) if regs else emit_page(current, batch, live_out)
            stats["kept"] += sum(len(i.ops) for i in batch)
            write_if_changed(out / f"page_{current:05x}.cpp", text)
            pages.append(current)
        batch = []

    with gzip.open(export / "instructions.jsonl.gz", "rt", encoding="utf-8") as source:
        for line in source:
            ins = Insn(json.loads(line))
            if MODS:
                apply_mod_patches(ins)
            if info:
                ins.flags = info[ins.addr][3]
            page = ins.addr >> 12
            if page != current:
                flush()
                if page in pages:
                    raise ValueError("Instruction stream is not monotonically ordered")
                current = page
            batch.append(ins)
            count += 1
            if count % 100000 == 0:
                print(f"Lowered {count} instructions", flush=True)
    flush()
    with (out / "dispatch.cpp").open("w", encoding="utf-8", newline="\n") as f:
        f.write('#include "fast_regs.hpp"\nnamespace nfsu2raw {\n' if regs else '#include "fast.hpp"\nnamespace nfsu2raw {\n')
        for p in sorted(pages):
            f.write(f"u32 page_{p:x}(Cpu&);\n")
        if regs:
            for p in sorted(pages):
                f.write(f"PN u32 ent_{p:x}({regs.declare_args()});\n")
            # The default of every dispatch switch is a tail call too: a plain call there (missing_instruction is cdecl) made each
            # switch save and restore XMM4-7 (regcall callee-saved) on every dynamic transfer.
            f.write(f"__attribute__((noinline)) PN u32 ent_missing({regs.declare_args()}){{missing_instruction(c.pc);}}\n")
            if regs.ENTRY_CHECK:
                f.write(f"__attribute__((noinline)) PN u32 ent_flag_entry({regs.declare_args()}){{flag_entry_violation(c.pc,c.flag_ok);}}\n")
            if HOST == "aarch64":
                write_hash_dispatch(f, regs, sorted(a for a in program.blocks if (a >> 12) in pages), program.flag_entries)
            else:
                f.write(f"PN u32 ent_dispatch({regs.declare_args()}){{switch(c.pc>>12){{\n")
                for p in sorted(pages):
                    f.write(f"case 0x{p:x}:[[clang::musttail]] return ent_{p:x}({regs.arg_names()});\n")
                f.write(f"default:[[clang::musttail]] return ent_missing({regs.arg_names()});}}}}\n")
            # Speed layer (speed.hpp): a dynamic transfer outside the image, made from translated code through g_native_hook; when the
            # hook declines (or after a call that returns outside the image) this returns to the dispatch loop like XIT does.
            lo, hi = min(pages), max(pages)
            store = "".join(f"w4(R+{4 * t},a{t});" for t in regs.ORDER if not isinstance(t, str))
            load = ",".join(t if isinstance(t, str) else f"r4(R+{4 * t})" for t in regs.ORDER)
            f.write(f"PN u32 ent_native({regs.declare_args()}){{u8* const R=c.regs.data();{store}c.instructions+=REG_BUDGET-bud;\n"
                    f"if(!g_native_hook(c))return c.pc;\n"
                    f"const u32 t=c.pc;if(__builtin_expect(u32((t>>12)-0x{lo:x}u)<=0x{hi - lo:x}u,1)){{c.instructions-=REG_BUDGET-bud;"
                    f"[[clang::musttail]] return ent_dispatch({load});}}\n"
                    f"return t;}}\n")
        elif TAIL_CALLS:
            for p in sorted(pages):
                f.write(f"u32 body_{p:x}(u8* __restrict R,Cpu& c);\n")
            f.write("u32 body_dispatch(u8* __restrict R,Cpu& c){switch(c.pc>>12){\n")
            for p in sorted(pages):
                f.write(f"case 0x{p:x}:[[clang::musttail]] return body_{p:x}(R,c);\n")
            f.write("default:missing_instruction(c.pc);}}\n")
        f.write("u32 dispatch(Cpu& c){switch(c.pc>>12){\n")
        for p in sorted(pages):
            f.write(f"case 0x{p:x}:return page_{p:x}(c);\n")
        f.write("default:missing_instruction(c.pc);}}\n")
        f.write(f"const uint64_t instruction_count={count};\nconst uint64_t pcode_count={manifest['pcode_count']};\n")
        f.write(f"const uint64_t function_count={len(manifest['functions'])};\n")
        f.write(f'const char input_sha256[]="{actual}";\n')
        f.write("const char* user_name(unsigned id){switch(id){\n")
        for n, name in manifest["userops"].items():
            f.write(f"case {n}:return {json.dumps(name)};\n")
        f.write('default:return "unknown";}}\n}\n')
    with (out / "mods_tables.cpp").open("w", encoding="utf-8", newline="\n") as f:
        f.write('#include "mods.hpp"\nnamespace nfsu2raw {\n')
        variables = MODS["vars"] if MODS else []
        f.write(f"uint32_t g_mod_vars[{max(len(variables), 1)}]={{{','.join(str(v) for _, v in variables) or '0'}}};\n")
        f.write(f"const char* const mod_var_names[{max(len(variables), 1)}]={{{','.join(json.dumps(n) for n, _ in variables) or 'nullptr'}}};\n")
        f.write(f"const unsigned mod_var_count={len(variables)};\n")
        f.write(f"void (*mod_hook_table[{max(len(MOD_HOOK_NAMES), 1)}])(Cpu&)={{}};\n")
        f.write(f"const char* const mod_hook_names[{max(len(MOD_HOOK_NAMES), 1)}]={{{','.join(json.dumps(n) for n in MOD_HOOK_NAMES) or 'nullptr'}}};\n")
        f.write(f"const unsigned mod_hook_count={len(MOD_HOOK_NAMES)};\n")
        f.write(f"thread_local uint8_t g_mod_bypass[{max(len(MOD_HOOK_NAMES), 1)}]={{}};\n")
        f.write(f"const ModDataAddress mod_data_addresses[{max(len(MOD_DATA), 1)}]={{{','.join('{' + json.dumps(d['name']) + ',' + hex(d['address']) + 'u}' for d in MOD_DATA) or '{nullptr,0}'}}};\n")
        f.write(f"const unsigned mod_data_count={len(MOD_DATA)};\n}}\n")
    if args.audio_modules:
        import subprocess
        subprocess.run([sys.executable, str(ROOT / "tools/gen_audio_modules.py"), "--decoder", args.audio_modules, "--out", args.audio_out], check=True)
    print(json.dumps({"instructions": count, "pages": len(pages), "ops_before": stats["ops"], "ops_after": stats["kept"]}))


if __name__ == "__main__":
    main()
