"""Register-parameter lowering for the fast backend (generate_fast.py --reg-params).

The default fast backend keeps the guest registers in Cpu::regs and every instruction loads and stores them there. This
lowering instead cuts the program into guest superblocks, one C++ function each, that receive the eight general registers
as arguments (clang preserve_none: all of them in host registers) and pass them on to the next block with a guaranteed tail
call (musttail), so a loop's registers stay in host registers from one iteration to the next:

  * a function is a run of guest instructions that starts at a leader (a static branch target, a call return site, a function
    entry, a jump-table destination, or the first instruction after an unconditional transfer or a gap) and runs to the next
    leader; conditional branches leave the run by a tail call and the fall-through simply continues;
  * the eight general registers (register file offsets 0..31) are the local array G (promoted to SSA values by SROA); the flag
    bytes (0x200..0x21f) are the local array F, loaded from Cpu::regs on entry and stored only where a successor still needs
    them (whole-program liveness from flaglive.py); everything else (x87/SSE/MMX state, FPU control, shadow EIP) stays in
    Cpu::regs, reached through R;
  * dynamic transfers (RETURN, CALLIND, BRANCHIND) store c.pc and tail-call ent_dispatch, which switches on the page and then
    on the address to the block function; an address that is not a leader is a missing instruction (see check_leaders);
  * the executed-instruction count is a down-counter `bud` in a register; it also bounds how long translated code runs before
    control returns to the dispatch loop (checked on backward edges and dynamic transfers, which every cycle contains).
Runtime services (user operations, mod hooks, faults) see the registers through Cpu::regs: SPILL_OUT/SPILL_IN around them.
"""
import bisect
import json
import re
import struct
from pathlib import Path

import flaglive

BUDGET = 1 << 16
TEXT_LO, TEXT_HI = 0x401000, 0x783000
G_SIZE = 32
# Which guest general registers travel as arguments (index k = register file offset 4k: EAX ECX EDX EBX ESP EBP ESI EDI) and in
# which order the arguments are declared; "c" is the processor, "bud" the instruction budget. set_target() chooses them.
PASSED = list(range(8))
ORDER = [0, 1, 2, 3, 4, 5, 6, 7, "c", "bud"]
HOT_ORDER = [4, 0, 1, 6, 7, 2, 3, 5]   # ESP EAX ECX ESI EDI EDX EBX EBP: by static use count in the program
# Speed layer (speed.hpp): predicted return sites tried per RETURN before the dispatch switch (0 = no predictions).
PREDICT_MAX = 4


# Predicted BRANCHIND targets as a perfect-hash table instead of a switch (64-bit hosts only; the 32-bit output stays as it was): from
# HASH_MIN predicted blocks on. perfect_hash() finds the multiplier at generation time, deterministically.
HASH_HOSTS = ("x86_64", "aarch64")
HASH_MIN = 6
# aarch64: a dynamic transfer looks the target up in the recent-transfer cache of ent_dispatch (dispatch.cpp, g_dispatch_cache) at its own site, so
# that every site has its own indirect branch (one shared `br` in ent_dispatch is predicted from the global history alone) and the call into
# ent_dispatch is left for the misses. Set by generate_fast.py (--no-inline-dispatch).
INLINE_DISPATCH = False

# The CRT's __ftol (0x75dd28; truncating float -> int64 with FSTCW/FLDCW around the FISTP) is called from 87 places and costs a call, a predicted-by-chance
# RETURN and fifteen translated instructions each time. With the virtual x87 (--x87 double) a CALL to it is replaced by the same steps in place, and
# control continues at the return site. Every effect of the function stays: the stack words below ESP, EAX, EDX, ESP, the x87 stack and control word, the
# flags of OR AH,0xc, the instruction count. Only if the bytes at the entry are exactly the ones below.
FTOL = 0x75dd28
FTOL_BYTES = bytes.fromhex("558bec83c4f49bd97dfe9b668b45fe80cc0c668945fcd96dfcdf7df4d96dfe8b45f48b55f8c9c3")
FTOL_FLAGS = (0x200, 0x202, 0x206, 0x207, 0x20b)   # CF PF ZF SF OF: what OR AH,0xc writes
INLINE_FTOL = False                                 # set by generate_fast.py (--no-inline-ftol)

# Flags at dynamic transfers (generate_fast.py --entry-flags checked, the 64-bit hosts): a RETURN, CALLIND or BRANCHIND stores only the arithmetic
# flags that the call/return structure says are read afterwards (flaglive.solve_entries), not all of them. The assumption that this rests on (a
# dynamic transfer does not land on a block that reads a flag the transfer did not keep) is checked where it could fail: such blocks (Program.
# flag_entries, under one in a hundred) are entered from the dispatch only after comparing what they read with Cpu::flag_ok, which the
# transfer left; they are never in the transfer cache and a prediction names one only if the transfer keeps its flags.
ENTRY_CHECK = False
# Predicted return sites by measured heat (generate_fast.py --heat, the 64-bit hosts; tools/block_heat.json: share of the game thread's samples per
# block on a phone). The candidates of a RETURN were tried in the order of the call sites' addresses, four at most: weighted by the same profile
# the first one was right for a third of the returns and all four for 61%, and a function with a hundred callers paid four compares for nothing.
# Ordered by the heat of the return-site blocks the first is right for 73% and four for 92%. With the transfer cache at the site (INLINE_DISPATCH)
# a candidate is only worth its compare if it takes a fair share of what is left (HEAT_SHARE), and a RETURN the profile has not seen with more
# candidates than predictions tries none. Predictions only ever cost time, not correctness.
HEAT = {}
HEAT_SHARE = 0.25
SHARP_FLAGS = sum(flaglive.fmask(off, 1) for off in (0x200, 0x202, 0x206, 0x207, 0x20b))   # CF PF ZF SF OF


def ftol_call(ins):
    """True for a direct CALL to __ftol that is replaced by the inline sequence."""
    return INLINE_FTOL and ins.asm == "CALL 0x0075dd28"


def perfect_hash(keys, tries=20000):
    """(multiplier, shift, size): slot = (key * multiplier mod 2**32) >> shift is distinct for every key, with size = 2**(32 - shift)
    slots; the smallest size the search finds within `tries` multipliers per size (from the next power of two above the key count up
    to four times that), None if there is none."""
    import random
    n = len(keys)
    bits = max(3, (n - 1).bit_length())
    rng = random.Random(0x5EED0000 + n)
    for b in range(bits, bits + 3):
        for _ in range(tries):
            mult = rng.getrandbits(32) | 1
            if len({(k * mult & 0xFFFFFFFF) >> (32 - b) for k in keys}) == n:
                return mult, 32 - b, 1 << b
    return None


def pred_table_defs(tables):
    """The static tables of the hashed predictions of a page (declared after the block prototypes): {guest address, block function}
    per slot, key 0 for an empty slot (a guest address is never 0 on this path: the caller checked it is in the image)."""
    out = ["using PredFn=decltype(&ent_missing);", "struct PredEnt{u32 key;PredFn fn;};"] if tables else []
    for name, cases, mult, shift, size in tables:
        slots = [None] * size
        for t in cases:
            slots[(t * mult & 0xFFFFFFFF) >> shift] = t
        out.append(f"static const PredEnt {name}[{size}]={{" + ",".join(f"{{0x{t:x}u,blk_{t:x}}}" if t else "{0u,nullptr}" for t in slots) + "};")
    return out


# Arena hosts (generate_fast.py --no-arena-arg to turn off): the base of guest memory is one more argument, "ab", passed on from block to block in a
# register like the guest registers. Read from the global instead (fast_arena.hpp NFSU2_ARENA_LOCAL) it is an adrp and a load at the entry of every
# block function, because nothing lives across the tail calls but the arguments.
ARENA_ARG = False
ARG_DECL = {"c": "Cpu& __restrict c", "bud": "s32 bud", "ab": "u8* ab"}


def set_target(spec, arena_arg=False):
    """'x64' (all eight registers, preserve_none) or 'x86:K' (the K hottest registers; regcall puts c and the first K in registers)."""
    global PASSED, ORDER, ARENA_ARG
    ARENA_ARG = arena_arg
    if spec == "x64":
        PASSED, ORDER = list(range(8)), [0, 1, 2, 3, 4, 5, 6, 7, "c", "bud"]
    elif spec.startswith("x86:"):
        k = int(spec[4:])
        PASSED = sorted(HOT_ORDER[:k])
        ORDER = ["c"] + HOT_ORDER[:k] + ["bud"]
    else:
        raise ValueError(f"unknown register-parameter target {spec}")
    if arena_arg:
        ORDER.insert(ORDER.index("c") + 1, "ab")
    return spec


def arg_decl():
    return ",".join(ARG_DECL[t] if isinstance(t, str) else f"u32 a{t}" for t in ORDER)


def arg_names():
    return ",".join(t if isinstance(t, str) else f"a{t}" for t in ORDER)


def arg_values():
    return ",".join(t if isinstance(t, str) else f"r4(G+{4 * t})" for t in ORDER)
F_LO, F_HI = flaglive.FLAG_LO, flaglive.FLAG_HI

# ---- whole-program facts (filled by Program.finish) ------------------------------------------------------------------
class Program:
    def __init__(self):
        self.addrs = []            # every instruction address in file order
        self.lengths = {}
        self.static_targets = set()
        self.return_sites = set()
        self.terminal_next = set() # first instruction after an unconditional transfer
        self.address_taken = set() # 32-bit constants of instructions that lie in the code range (function pointers, pushed addresses)
        self.leaders = set()
        self.live_in = {}
        self.blocks = set()        # leaders that exist as generated functions
        self.calls = []            # (call instruction, return site, static target) of every direct CALL
        self.jumps = []            # (instruction, static target) of every direct unconditional BRANCH (tail calls among them)
        self.returns = set()       # RETURN instructions
        self.ret_candidates = {}   # RETURN instruction -> likely return sites (speed layer: predicted returns)
        self.tight = False         # --leaders tight: the constants of x87 instructions that equal their own address are not code pointers
        self.call_target = {}      # direct CALL instruction -> target
        self.callind = set()       # instructions with a CALLIND
        self.branchind = set()     # instructions with a BRANCHIND
        self.flag_entries = {}     # block entry -> arithmetic flags it reads before writing them (ENTRY_CHECK)
        self.hook_points = {}      # hooked instruction -> the hook's mode (add_external)
        self.hook_candidates = {}  # hooked function entry -> the return sites of its callers, as ret_candidates
        self.hook_sites = {}       # hooked instruction that is called -> every return site of its callers (hook_flag_report)

    def note(self, raw):
        a, n = raw["a"], raw["n"]
        self.addrs.append(a)
        self.lengths[a] = n
        ops = raw["p"]
        x87 = self.tight and (raw["asm"] or " ").split()[0].startswith("F")
        for op in ops:
            if op[0] == "CALL" and op[2][0] == "ram":
                self.calls.append((a, a + n, int(op[2][1], 16)))
                self.call_target[a] = int(op[2][1], 16)
            elif op[0] == "CALLIND":
                self.callind.add(a)
            elif op[0] == "BRANCHIND":
                self.branchind.add(a)
            elif op[0] == "BRANCH" and op[2][0] == "ram":
                self.jumps.append((a, int(op[2][1], 16)))
            elif op[0] == "RETURN":
                self.returns.add(a)
        for op in ops:
            name = op[0]
            for node in op[2:]:
                if node and node[0] == "const" and node[2] == 4:
                    v = int(node[1], 16)
                    if TEXT_LO <= v < TEXT_HI and not (x87 and v == a):   # the SLEIGH x87 model stores each instruction's own address in FIP
                        self.address_taken.add(v)
            if name in ("BRANCH", "CBRANCH", "CALL") and op[2][0] == "ram":
                self.static_targets.add(int(op[2][1], 16))
            if name in ("CALL", "CALLIND"):
                self.return_sites.add(a + n)
        last = ops[-1][0] if ops else None
        if last in ("BRANCH", "BRANCHIND", "RETURN"):
            self.terminal_next.add(a + n)

    def add_external(self, root, spec_paths, mods):
        """Entry points that code outside the translation names: the mod patch points (a hook range ends, a retarget or a forced
        jump lands, a skipped instruction continues, a hook handler redirects c.pc) and every code address written as a literal
        in the native sources (call_guest targets, callbacks, tables) or as a number in the mod specifications."""
        ext = set()
        for h in mods.get("hooks", []):
            ext.add(h["begin"])
            if h.get("end") is not None:
                ext.add(h["end"])
        for e in mods.get("retargets", []):
            ext |= {e["old"], e["new"]}
        for e in mods.get("force_jumps", []):
            ext.add(e["target"])
        for e in mods.get("nops", []):
            ext.add(e["insn"])
        self.mod_points = set(ext)
        self.hook_points = {h["begin"]: h.get("mode") for h in mods.get("hooks", [])}
        self.nop_insns = {e["insn"] for e in mods.get("nops", [])}

        def numbers(node):
            if isinstance(node, bool):
                return
            if isinstance(node, int):
                yield node
            elif isinstance(node, str):
                if re.fullmatch(r"0x[0-9a-fA-F]+", node):
                    yield int(node, 16)
            elif isinstance(node, dict):
                for v in node.values():
                    yield from numbers(v)
            elif isinstance(node, list):
                for v in node:
                    yield from numbers(v)
        for path in spec_paths:
            ext |= {v for v in numbers(json.loads(Path(path).read_text())) if TEXT_LO <= v < TEXT_HI}
        for pattern in ("mods*.cpp", "mods*.inc", "mods*.hpp", "launcher.cpp", "native32.cpp", "dynamic_code.cpp", "userops.cpp"):
            for f in Path(root).glob(pattern):
                for m in re.finditer(r"0x([0-9a-fA-F]{6,8})", f.read_text(errors="replace")):
                    v = int(m.group(1), 16)
                    if TEXT_LO <= v < TEXT_HI:
                        ext.add(v)
        self.external = ext

    def dynamic_entries(self, manifest, jump_tables, export_dir):
        """The leaders that a dynamic transfer may name: code addresses written as constants (pushed return addresses among them), named from
        outside the translation, stored in the image, function entries, jump-table destinations."""
        leaders = set(self.address_taken) | self.external
        # a skipped (nopped) instruction continues at the next one
        leaders |= {a + self.lengths[a] for a in self.nop_insns if a in self.lengths}
        # Every aligned 32-bit word of the program image that points into the code (vtables, callback tables, SEH and
        # switch tables): a dynamic transfer can only enter a function body at a leader.
        self.image = []   # (base, bytes) of the program image, for the jump tables of BRANCHIND (table_targets)
        for block in manifest["memory"]:
            data = (Path(export_dir) / block["file"]).read_bytes()
            self.image.append((block["start"], data))
            words = struct.unpack_from(f"<{len(data) // 4}I", data)
            leaders |= {w for w in words if TEXT_LO <= w < TEXT_HI}
        leaders |= {f["entry"] for f in manifest["functions"] if not f.get("external")}
        for table in jump_tables:
            leaders |= {int(d, 16) for d in table["destinations"]}
        return leaders

    def finish(self, manifest, jump_tables, info, live_out, pages, export_dir):
        have = set(self.addrs)
        leaders = set(self.static_targets) | self.return_sites | self.terminal_next | self.dynamic_entries(manifest, jump_tables, export_dir)
        prev = None
        for a in sorted(have):
            if prev is None or prev + self.lengths[prev] != a or (prev >> 12) != (a >> 12):
                leaders.add(a)
            prev = a
        self.leaders = leaders & have
        self.live_in = {a: flaglive.transfer(info[a], live_out[a]) for a in self.addrs}
        self.blocks = {a for a in self.leaders if (a >> 12) in pages}
        missing = sorted(a for a in self.mod_points if (a >> 12) in pages and a in have and a not in self.blocks)
        if missing:
            raise ValueError("mod patch points without a block entry: " + ", ".join(hex(a) for a in missing))
        if ENTRY_CHECK:
            self.flag_entries = {a: self.live_in[a] & SHARP_FLAGS for a in self.blocks if self.live_in[a] & SHARP_FLAGS}
        self.predict_returns(manifest)
        self.block_list = sorted(self.blocks)

    def predicted_returns(self, ret, hook=False):
        """The return sites a RETURN (or the return of a function hook at `ret`) tries before the dispatch, most likely first."""
        cands = (self.hook_candidates if hook else self.ret_candidates).get(ret, [])
        if not HEAT or not cands:
            return cands[:PREDICT_MAX]
        ranked = sorted(range(len(cands)), key=lambda i: (-HEAT.get(cands[i], 0), i))
        if not INLINE_DISPATCH:
            return [cands[i] for i in ranked[:PREDICT_MAX]]
        at = bisect.bisect_right(self.block_list, ret) - 1
        if at < 0 or not HEAT.get(self.block_list[at], 0):       # a RETURN the profile has not seen
            return cands if len(cands) <= PREDICT_MAX else []
        left, out = sum(HEAT.get(s, 0) for s in cands), []
        for i in ranked[:PREDICT_MAX]:
            h = HEAT.get(cands[i], 0)
            if h <= 0 or h < HEAT_SHARE * left:
                break
            out.append(cands[i])
            left -= h
        return out

    def flag_need(self, target):
        """The arithmetic flags a block reads before it writes them (ENTRY_CHECK): what a transfer into it must have kept."""
        return self.live_in.get(target, flaglive.ALL_FLAGS) & SHARP_FLAGS

    def table_targets(self, ins, limit=256):
        """Blocks named by a jump table that an indirect JMP reads (JMP [base+reg*4]): the code addresses stored from each image
        constant of the instruction onwards, until the first word that is not one. Only a prediction (the dispatch switch stays the
        fallback), so a table read too far or too short costs time, not correctness."""
        out = []
        for op in ins.ops:
            for node in op[2:]:
                if not (node and node[0] == "const" and node[2] == 4):
                    continue
                base = int(node[1], 16)
                for start, data in self.image:
                    if start <= base < start + len(data) - 3:
                        at = base - start
                        while at + 4 <= len(data) and len(out) < limit:
                            w = struct.unpack_from("<I", data, at)[0]
                            if not TEXT_LO <= w < TEXT_HI:
                                break
                            if w in self.blocks and w not in out:
                                out.append(w)
                            at += 4
        return out

    def predict_returns(self, manifest):
        """Likely targets of each RETURN: the return sites of the direct calls to the function that holds it, plus those of the
        callers of functions that reach it by a tail jump. A prediction is only ever an exact comparison of the dynamic target
        followed by a direct tail call to the block the dispatch switch would select, so a wrong or missing one costs time, not
        correctness."""
        ranges = sorted((lo, hi, f["entry"]) for f in manifest["functions"] if not f.get("external") for lo, hi in f["ranges"])
        starts = [r[0] for r in ranges]

        def owner(a):
            i = bisect.bisect_right(starts, a) - 1
            while i >= 0 and ranges[i][0] <= a:
                if a <= ranges[i][1]:
                    return ranges[i][2]
                i -= 1
            return None
        entries = {r[2] for r in ranges}
        sites = {}
        for a, ret, target in self.calls:
            if target in entries and ret in self.blocks:
                sites.setdefault(target, []).append(ret)
        tails = {}
        for a, target in self.jumps:
            if target in entries:
                src = owner(a)
                if src is not None and src != target:
                    tails.setdefault(target, set()).add(src)
        def candidates(f):
            return list(dict.fromkeys(sites.get(f, []) + [s for g in sorted(tails.get(f, ())) for s in sites.get(g, [])]))
        for r in self.returns:
            f = owner(r)
            if f is None:
                continue
            cands = candidates(f)
            if cands:
                self.ret_candidates[r] = cands
        # A mod hook at a function entry may return to the function's callers itself (mod_prologue: mode "function", or a handler that sets
        # c.pc to the return address).
        self.hook_candidates = {a: candidates(a) for a in self.hook_points if a in entries}
        # For hook_flag_report: every return site of a direct call to a hooked instruction (or to a function that tail-jumps to it), whatever
        # pages are being generated.
        callers = {}
        for a, ret, target in self.calls:
            callers.setdefault(target, []).append(ret)
        self.hook_sites = {a: list(dict.fromkeys(callers.get(a, []) + [s for g in sorted(tails.get(a, ())) for s in callers.get(g, [])]))
                           for a in self.hook_points if a in callers or a in tails}

    def hook_flag_report(self):
        """(hooked entry, mode, return site, flags the site reads, flags the hook's return keeps) for every return site of a direct caller of a
        hooked function that reads an arithmetic flag the hook's own return does not keep: a handler that returns for the function there would
        stop at the entry check (ENTRY_CHECK) at run time. Indirect callers need no look: no return site of an indirect call reads one
        (generate_fast.py refuses that)."""
        out = []
        for a, sites in sorted(self.hook_sites.items()):
            kept = self.flag_need(a)
            for site in sites:
                need = self.flag_need(site) if site in self.live_in else 0
                if need & ~kept:
                    out.append((a, self.hook_points[a], site, need, kept))
        return out


def written_flags(insns):
    mask = 0
    for ins in insns:
        if ftol_call(ins):
            for off in FTOL_FLAGS:
                mask |= flaglive.fmask(off, 1)
        for op in ins.ops:
            d = op[1]
            if d and d[0] == "register":
                off = int(d[1], 16)
                mask |= flaglive.fmask(off, d[2])
    return mask


def make(GF):
    class RegEmitter(GF.Emitter):
        def __init__(self, page, page_addrs, targets, program, start, written, dyn_mask):
            super().__init__(page, page_addrs, targets)
            self.prog, self.start, self.written, self.dyn_mask = program, start, written, dyn_mask
            self.cur = None
            self.referenced = set()
            self.pred_tables = []     # (name, targets, multiplier, shift, size) of the hashed BRANCHIND predictions (perfect_hash)

        # ---- register file split: G (general registers), F (flags), R (everything else) ----------------------------
        def reg(self, off, size):
            if off + size <= G_SIZE:
                slots = {k for k in range(off // 4, (off + size - 1) // 4 + 1)}
                if slots <= set(PASSED):
                    return f"G+{off}"
                if not slots & set(PASSED):
                    return f"R+{off}"
                raise ValueError(f"register access {off:#x}+{size} straddles a register passed as an argument and one that is not")
            if F_LO <= off and off + size <= F_HI:
                return f"F+{off - F_LO}"
            if off < G_SIZE or (off < F_HI and off + size > F_LO):
                raise ValueError(f"register access {off:#x}+{size} straddles the general/flag/other register groups")
            return f"R+{off}"

        def instruction(self, ins):
            self.cur = ins
            text = super().instruction(ins)
            if ENTRY_CHECK and "TAIL_DYNAMIC(" in text:
                # A mod hook's own transfers (mod_prologue: the return of a hook that stands for the function, a handler's redirection). The handler
                # is native code and leaves the flag bytes alone, so what was live at the hooked instruction is still what the register file
                # holds: that is what the transfer keeps. At a function entry the transfer tries the function's return sites like a RETURN would
                # (a hook of mode "function" returns there; so does a handler that does the function's work and sets c.pc to the return address).
                kept = self.prog.flag_need(ins.addr)
                pred = ""
                if PREDICT_MAX:
                    for t in [t for t in self.prog.predicted_returns(ins.addr, hook=True) if not self.prog.flag_need(t) & ~kept]:
                        self.referenced.add(t)
                        pred += f"if(t__==0x{t:x}u)[[clang::musttail]] return blk_{t:x}(ARGS);"
                text = text.replace("TAIL_DYNAMIC(ra_);", f"TAIL_PRED(ra_,{pred},0x{kept:x}u);").replace("TAIL_DYNAMIC(c.pc);", f"TAIL_PRED(c.pc,{pred},0x{kept:x}u);")
            parts = text.split("SPILL();")
            if len(parts) > 1:
                text = parts[0] + "".join(("SPILL_OUT();" if i % 2 == 0 else "SPILL_IN();") + p for i, p in enumerate(parts[1:]))
            return text

        def head(self, a):
            leader, length = self.block_info[a]
            label = f"B{a:x}:" + (f"L{a:x}:" if leader else "")
            return f"{label}{{" + (f"bud-={length};" if leader else "") + f"NFSU2_TR(0x{a:x});" + (f"c.pc=0x{a:x}u;" if GF.TRACK_PC else "")

        # ---- control transfers -----------------------------------------------------------------------------------
        def flush_flags(self, mask):
            mask &= self.written
            out, bit = [], 0
            while bit < F_HI - F_LO:
                if mask >> bit & 1:
                    end = bit
                    while end < F_HI - F_LO and mask >> end & 1:
                        end += 1
                    out.append(f"__builtin_memcpy(R+{F_LO + bit},F+{bit},{end - bit});")
                    bit = end
                else:
                    bit += 1
            return "".join(out)

        def branch(self, node, idx, count, ins):
            if ftol_call(ins):
                return self.ftol_inline(ins)
            return super().branch(node, idx, count, ins)

        def ftol_inline(self, ins):
            """__ftol of 0x75dd28 in place of the CALL (the return address is already pushed). Same instruction sequence as the function, with its x87
            operations (FSTCW, FLDCW, FISTP, FLDCW) on the virtual x87; the registers go through the guest register file as the translation of the
            function would do."""
            esp, ebp, eax, edx = (self.reg(off, 4) for off in (16, 20, 0, 8))
            cf, pf, zf, sf, of = (self.reg(off, 1) for off in FTOL_FLAGS)
            return ("{u32 sp_=r4(%s);u32 b_=sp_-4u;bud-=15;" % esp
                    + "s4(b_,r4(%s));" % ebp                                                # PUSH EBP
                    + "x87v::insn<0xd9,0x38>(R,gp(b_-2u));"                                 # FSTCW [EBP-2]
                    + "const u16 cw_=u16(m2(b_-2u));const u8 ah_=u8((cw_>>8)|0x0cu);"       # MOV AX,[EBP-2]; OR AH,0xc
                    + "s2(b_-4u,u16(cw_|0x0c00u));"                    # MOV [EBP-4],AX
                    + "x87v::insn<0xd9,0x28>(R,gp(b_-4u));"                                 # FLDCW [EBP-4]
                    + "x87v::insn<0xdf,0x38>(R,gp(b_-12u));"                                # FISTP qword [EBP-12]
                    + "x87v::insn<0xd9,0x28>(R,gp(b_-2u));"                                 # FLDCW [EBP-2]
                    + "w4(%s,u32(m4(b_-12u)));w4(%s,u32(m4(b_-8u)));" % (eax, edx)          # MOV EAX,[EBP-12]; MOV EDX,[EBP-8]
                    + "w4(%s,sp_+4u);" % esp                                                # LEAVE; RET (EBP is the value PUSHed)
                    + "w1(%s,0);w1(%s,0);w1(%s,u8((__builtin_popcount(ah_)&1)==0));w1(%s,u8(ah_==0));w1(%s,u8(ah_>>7));" % (cf, of, pf, zf, sf)
                    + self.jump_static(ins.addr + ins.length, ins.addr) + "}")

        def dynamic_transfer(self, name, ins):
            """TAIL_PRED(target, predicted blocks): see emit_function. A RETURN tries the return sites of the callers of its
            function; an indirect JMP through a jump table of the image switches on the table's blocks."""
            pred = ""
            # ENTRY_CHECK: the transfer stores the flags that are live after it (not the function's whole set), leaves their mask for the entry
            # check on the paths that reach the dispatch, and predicts only blocks whose flags it keeps.
            kept = self.prog.live_out[ins.addr] & SHARP_FLAGS if ENTRY_CHECK else 0
            allowed = (lambda t: not self.prog.flag_need(t) & ~kept) if ENTRY_CHECK else (lambda t: True)
            flush = self.flush_flags(self.prog.live_out[ins.addr]) if ENTRY_CHECK else ""
            tail = f",0x{kept:x}u" if ENTRY_CHECK else ""
            if name == "RETURN" and PREDICT_MAX:
                for t in [t for t in self.prog.predicted_returns(ins.addr) if allowed(t)]:
                    self.referenced.add(t)
                    pred += f"if(t__==0x{t:x}u)[[clang::musttail]] return blk_{t:x}(ARGS);"
            elif name == "BRANCHIND" and PREDICT_MAX:
                cases = [t for t in self.prog.table_targets(ins) if allowed(t)]
                if cases:
                    self.referenced.update(cases)
                    ph = perfect_hash(cases) if GF.HOST in HASH_HOSTS and len(cases) >= HASH_MIN else None
                    if ph:
                        # On a 64-bit host a switch over this many sparse addresses is a binary search of several compares, each
                        # one a data-dependent branch (jump tables of interpreter-like code). One multiply, one load, one compare
                        # and one indirect tail call to the same block instead; a target that is not in the table still falls
                        # through to the dispatch.
                        mult, shift, size = ph
                        name_t = f"kP{self.start:x}_{len(self.pred_tables)}"
                        self.pred_tables.append((name_t, cases, mult, shift, size))
                        # A hit leaves like a static transfer to one of the table's blocks, so it stores only the flags those blocks
                        # observe (the union of their live-in); a miss stores what any unknown target may observe (TAIL_PRED). The
                        # computation of the other flags is then needed only on the miss path, which the compiler can move there.
                        live = 0
                        for t in cases:
                            live |= self.prog.live_in.get(t, flaglive.ALL_FLAGS)
                        return (f"{flush}if(__builtin_expect(g_speed_predict&&bud>0,1)){{const PredEnt&e_={name_t}[u32(t_*0x{mult:x}u)>>{shift}];"
                                f"if(e_.key==t_){{{'' if ENTRY_CHECK else self.flush_flags(live)}c.pc=t_;[[clang::musttail]] return e_.fn(ARGS);}}}}TAIL_PRED(t_,{tail});")
                    else:
                        pred = "switch(t__){" + "".join(f"case 0x{t:x}u:[[clang::musttail]] return blk_{t:x}(ARGS);" for t in cases) + "default:break;}"
            return f"{flush}TAIL_PRED(t_,{pred}{tail});"

        def exit_mark(self, target):
            """ENTRY_CHECK: a static transfer that returns to the dispatch loop (budget) has kept exactly what its target reads."""
            return f"c.flag_ok=0x{self.prog.flag_need(target):x}u;" if ENTRY_CHECK else ""

        def exit_code(self, target):
            return self.flush_flags(self.prog.live_in.get(target, flaglive.ALL_FLAGS)) + self.exit_mark(target) + f"EXIT(0x{target:x}u);"

        def jump_static(self, target, from_addr):
            if target == self.start:
                return f"{{if(__builtin_expect(bud<=0,0)){{{self.exit_code(target)}}}goto L{target:x};}}"
            return self.exit_static(target)

        def exit_static(self, target):
            if target in self.prog.blocks:
                self.referenced.add(target)
                flush = self.flush_flags(self.prog.live_in.get(target, flaglive.ALL_FLAGS))
                check = f"if(__builtin_expect(bud<=0,0)){{{self.exit_mark(target)}EXIT(0x{target:x}u);}}" if self.cur is not None and target <= self.cur.addr else ""
                return "{" + flush + check + f"[[clang::musttail]] return blk_{target:x}(ARGS);" + "}"
            return "{" + self.exit_code(target) + "}"

    return RegEmitter


def dyn_mask_of(insns, prog):
    """Flags that may be live where a dynamic transfer (RETURN, CALLIND, BRANCHIND, a function hook) leaves the function."""
    mask = 0
    for ins in insns:
        names = {op[0] for op in ins.ops}
        if names & {"CALLIND", "BRANCHIND", "RETURN"}:
            mask |= prog.live_out[ins.addr]
        if ins.addr in prog.hook_addrs:
            mask |= flaglive.ALL_FLAGS
    return mask


def declare_args():
    return arg_decl()


def emit_page_regs(GF, RegEmitter, prog, page, insns, live_out):
    for ins in insns:
        flaglive.prune(ins, live_out[ins.addr])
    # split into functions at leaders
    functions, current = [], []
    for i, ins in enumerate(insns):
        gap = i > 0 and insns[i - 1].addr + insns[i - 1].length != ins.addr
        if current and (ins.addr in prog.leaders or gap):
            functions.append(current)
            current = []
        current.append(ins)
    if current:
        functions.append(current)
    pieces, referenced, pred_tables = [], set(), []
    for fn in functions:
        start = fn[0].addr
        addrs = {i.addr for i in fn}
        written = written_flags(fn)
        dyn = dyn_mask_of(fn, prog)
        em = RegEmitter(page, addrs, {start}, prog, start, written, dyn)
        em.block_info = GF.analyze_blocks(fn, {start})
        em.x87_runs = GF.x87_run_plan(fn, em.block_info, addrs, em.on_page)
        em.x87_float = GF.x87_float_plan(fn, em.x87_runs)
        body = "".join(em.instruction(i) for i in fn)
        referenced |= em.referenced
        pred_tables += em.pred_tables
        pieces.append(emit_function(GF, prog, start, fn, written, dyn, body))
    head = [(GF.x87_defines() + '#include "fast_regs.hpp"' + ('\n#include "fast_arena.hpp"' if GF.HOST != "x86_32" else "")).strip(), "namespace nfsu2raw {","#define EXIT(T) do{nx=u32(T);goto XIT;}while(0)"]
    head.append("PN u32 ent_dispatch(%s);" % declare_args())
    head.append("PN u32 ent_native(%s);" % declare_args())
    head.append("PN u32 ent_missing(%s);" % declare_args())   # the switch default, a tail call (see dispatch.cpp)
    if ENTRY_CHECK:
        head.append("PN u32 ent_flag_entry(%s);" % declare_args())   # a block entered without the flags it reads (dispatch.cpp)
    if INLINE_DISPATCH:
        head.append('PN u32 ent_missing(%s) __attribute__((visibility("hidden")));   // its address is the anchor of the cache entries: adrp+add, not a GOT load' % declare_args())
        head.append("using DispFn=decltype(&ent_missing);")
        head.append('extern u64 g_dispatch_cache[1024] __attribute__((visibility("hidden")));')
    for t in sorted(referenced):
        head.append("PN u32 blk_%x(%s);" % (t, declare_args()))
    own = sorted(i.addr for i in insns if i.addr in prog.blocks)
    for a in own:
        if a not in referenced:
            head.append("PN u32 blk_%x(%s);" % (a, declare_args()))
    head += pred_table_defs(pred_tables)
    lo, hi = min(GF.ALL_PAGES), max(GF.ALL_PAGES)
    ent = ["PN u32 ent_%x(%s){switch(c.pc){" % (page, declare_args())]
    for a in own:
        need = prog.flag_entries.get(a)
        guard = f"if(__builtin_expect(0x{need:x}u&~c.flag_ok,0))[[clang::musttail]] return ent_flag_entry({arg_names()});" if need else ""
        ent.append(f"case 0x{a:x}:{guard}[[clang::musttail]] return blk_{a:x}({arg_names()});")
    ent.append(f"default:[[clang::musttail]] return ent_missing({arg_names()});}}}}")
    wrapper = (f"u32 page_{page:x}(Cpu& c){{u8* R=c.regs.data();return ent_{page:x}("
               + ",".join({"c": "c", "bud": "REG_BUDGET", "ab": "::nfsu2::guest::g_arena_base"}[t] if isinstance(t, str) else f"r4(R+{4 * t})" for t in ORDER) + ");}")
    return "\n".join(head) + "\n" + "".join(pieces) + "\n".join(ent) + "\n" + wrapper + "\n#undef EXIT\n}\n"


def emit_function(GF, prog, start, fn, written, dyn, body):
    out = [f"PN u32 blk_{start:x}({declare_args()}){{"]
    # Arena hosts: the base of guest memory is read once per function (fast_arena.hpp).
    out.append(("NFSU2_ARENA_ARG(ab) " if ARENA_ARG else "NFSU2_ARENA_LOCAL " if GF.HOST != "x86_32" else "") + "u8* const R=c.regs.data();u32 nx=0,fpc=0;const char* fm=nullptr;"
               + ("X87_RUN_VARS" if "XB();" in body else ""))
    out.append("alignas(4) u8 G[32];alignas(16) u8 F[32];")
    out.append("".join(f"w4(G+{4 * k},a{k});" for k in PASSED) + f"__builtin_memcpy(F,R+{F_LO},{F_HI - F_LO});")
    spill_flags = ""
    bit = 0
    mask = written
    while bit < F_HI - F_LO:
        if mask >> bit & 1:
            end = bit
            while end < F_HI - F_LO and mask >> end & 1:
                end += 1
            spill_flags += f"__builtin_memcpy(R+{F_LO + bit},F+{bit},{end - bit});"
            bit = end
        else:
            bit += 1
    store_g = "".join(f"w4(R+{4 * k},r4(G+{4 * k}));" for k in PASSED)
    out.append("#define ARGS " + arg_values())
    out.append(f"#define SPILL_OUT() do{{{store_g}{spill_flags}c.instructions+=REG_BUDGET-bud;bud=REG_BUDGET;}}while(0)")
    out.append(f"#define SPILL_IN() do{{" + "".join(f"w4(G+{4 * k},r4(R+{4 * k}));" for k in PASSED) + f"__builtin_memcpy(F,R+{F_LO},{F_HI - F_LO});}}while(0)")
    dflush = ""
    bit, m = 0, dyn & written
    while bit < F_HI - F_LO:
        if m >> bit & 1:
            end = bit
            while end < F_HI - F_LO and m >> end & 1:
                end += 1
            dflush += f"__builtin_memcpy(R+{F_LO + bit},F+{bit},{end - bit});"
            bit = end
        else:
            bit += 1
    lo, hi = min(GF.ALL_PAGES), max(GF.ALL_PAGES)
    # A dynamic transfer: into the translated image through the dispatch switch, after the predicted blocks P when the speed
    # layer allows them (g_speed_predict); outside it (Windows, Direct3D, COM methods, the run-time interpreter) through the speed
    # layer's native-call hook without leaving translated code (ent_native, a tail call: a call made here would make every block
    # with a dynamic transfer save registers on entry). Without the hook control returns to the dispatch loop as before.
    inimg = f"u32((t__>>12)-0x{lo:x}u)<=0x{hi - lo:x}u"
    inline = ""
    if INLINE_DISPATCH:
        inline = ("{const u64 h_=__atomic_load_n(&g_dispatch_cache[u32(t__*0x9E3779B1u)>>22],__ATOMIC_RELAXED);"
                  "if(__builtin_expect(u32(h_>>32)==t__,1)){[[clang::musttail]] return DispFn(reinterpret_cast<uintptr_t>(&ent_missing)+intptr_t(s32(u32(h_))))(ARGS);}}")
    if ENTRY_CHECK:
        # K: the arithmetic flags the transfer kept (its own stores come before the macro). Written only where the dispatch can be reached: a
        # predicted block and a cache hit are never blocks that read a flag the transfer did not keep. A transfer the emitter does not describe
        # (a mod hook's return or redirection) keeps none.
        out.append(f"#define TAIL_PRED(T,P,K) do{{u32 t__=u32(T);c.pc=t__;"
                   f"if(__builtin_expect(bud>0&&{inimg},1)){{if(g_speed_predict){{P}}{inline}c.flag_ok=(K);[[clang::musttail]] return ent_dispatch(ARGS);}}"
                   f"c.flag_ok=(K);if(bud>0&&g_native_hook){{[[clang::musttail]] return ent_native(ARGS);}}"
                   f"nx=t__;goto XIT;}}while(0)")
        out.append("#define TAIL_DYNAMIC(T) TAIL_PRED(T,,0u)")
    else:
        out.append(f"#define TAIL_PRED(T,P) do{{u32 t__=u32(T);{dflush}c.pc=t__;"
                   f"if(__builtin_expect(bud>0&&{inimg},1)){{if(g_speed_predict){{P}}{inline}[[clang::musttail]] return ent_dispatch(ARGS);}}"
                   f"if(bud>0&&g_native_hook){{[[clang::musttail]] return ent_native(ARGS);}}"
                   f"nx=t__;goto XIT;}}while(0)")
        out.append("#define TAIL_DYNAMIC(T) TAIL_PRED(T,)")
    out.append("#define NFSU2_FAULT(msg,pc) do{fm=(msg);fpc=(pc);goto FLT;}while(0)")
    out.append(body)
    out.append(f"XIT:{store_g}c.instructions+=REG_BUDGET-bud;return nx;")
    out.append("FLT:SPILL_OUT();fast_fault(c,fm,fpc);")
    out.append("#undef ARGS\n#undef SPILL_OUT\n#undef SPILL_IN\n#undef TAIL_DYNAMIC\n#undef TAIL_PRED\n#undef NFSU2_FAULT\n}\n")
    return "\n".join(out)
