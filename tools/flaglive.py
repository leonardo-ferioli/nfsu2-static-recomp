"""Whole-program liveness of the x86 flag bytes (register space 0x200..0x21f) and dead-op pruning.

Semantics are conservative (may-liveness):
  * an indirect jump/call, or a successor outside the exported instruction set, observes every flag;
  * a RETURN observes whatever any call return site (the instruction after a CALL/CALLIND) observes;
  * an instruction with branches inside its own P-code never kills liveness.
The per-instruction transfer function runs the same backward scan that later removes the dead
operations, so reads that only feed removed operations do not keep earlier flags alive.

solve_entries() is the sharper analysis of the 64-bit hosts (generate_fast.py --entry-flags checked): the observers of a dynamic
transfer are the ones the call/return structure gives, and the run time checks the block entries that this leaves exposed
(docs/REGISTER_PARAMS.md, "Flags at dynamic transfers"). FOLD is its companion: operations of a straight-line instruction whose result
is a constant whatever the flags are (SHL r,2 multiplies the old CF by `count == 0`) do not read them.
"""

FLAG_LO, FLAG_HI = 0x200, 0x220
ALL_FLAGS = (1 << (FLAG_HI - FLAG_LO)) - 1
UNKNOWN_SUCCESSOR, SIMPLE, IS_RETURN = 1, 2, 4
SIDE_EFFECT = frozenset(("STORE", "CALLOTHER", "BRANCH", "CBRANCH", "CALL", "CALLIND", "BRANCHIND", "RETURN"))
BRANCHING = frozenset(("BRANCH", "CBRANCH", "CALL", "CALLIND", "BRANCHIND", "RETURN"))


def fmask(off, size):
    lo, hi = max(off, FLAG_LO), min(off + size, FLAG_HI)
    return ((1 << (hi - lo)) - 1) << (lo - FLAG_LO) if lo < hi else 0


def inside_flags(off, size):
    return FLAG_LO <= off and off + size <= FLAG_HI


FOLD = False   # set by generate_fast.py together with solve_entries(); the 32-bit output keeps the plain summaries

_FOLD2 = {
    "INT_AND": lambda a, b: a & b, "INT_OR": lambda a, b: a | b, "INT_XOR": lambda a, b: a ^ b,
    "INT_ADD": lambda a, b: a + b, "INT_SUB": lambda a, b: a - b, "INT_MULT": lambda a, b: a * b,
    "INT_EQUAL": lambda a, b: int(a == b), "INT_NOTEQUAL": lambda a, b: int(a != b),
    "BOOL_AND": lambda a, b: a & b & 1, "BOOL_OR": lambda a, b: (a | b) & 1, "BOOL_XOR": lambda a, b: (a ^ b) & 1,
}
_FOLD1 = {"COPY": lambda a: a, "BOOL_NEGATE": lambda a: int(not a), "INT_ZEXT": lambda a: a}
_ABSORB0 = frozenset(("INT_AND", "INT_MULT", "BOOL_AND"))   # a known zero operand decides the result


def fold(ops):
    """For a straight-line instruction: per operation, True when its result is the same constant for every value of its non-constant inputs
    (those inputs are then not read as far as liveness goes: the lowered C++ still computes `0 * CF`, which is 0 for a stale CF too).
    Constants are followed through the temporaries only, in order (a temporary is reassigned within one instruction)."""
    known, out = {}, []
    for op in ops:
        name, dest = op[0], op[1]
        vals = []
        for node in op[2:]:
            if node and node[0] == "const":
                vals.append(int(node[1], 16) & ((1 << (8 * node[2])) - 1))
            elif node and node[0] == "unique":
                vals.append(known.get((int(node[1], 16), node[2])))
            else:
                vals.append(None)
        value = None
        if dest and name in _FOLD2 and len(vals) == 2:
            if vals[0] is not None and vals[1] is not None:
                value = _FOLD2[name](vals[0], vals[1])
            elif name in _ABSORB0 and (vals[0] == 0 or vals[1] == 0):
                value = 0
        elif dest and name in _FOLD1 and len(vals) == 1 and vals[0] is not None:
            value = _FOLD1[name](vals[0])
        if dest and dest[0] == "unique":
            off, size = int(dest[1], 16), dest[2]
            for key in [k for k in known if k[0] < off + size and off < k[0] + k[1]]:
                del known[key]
            if value is not None:
                known[(off, size)] = value & ((1 << (8 * size)) - 1)
        out.append(value is not None)
    return out


def summarize(ops, simple):
    slots = {}
    folded = fold(ops) if FOLD and simple else None
    return [op_summary(op, slots, bool(folded and folded[i])) for i, op in enumerate(ops)]


def op_summary(op, slots, constant=False):
    """(side_effect, flag_def, unique_def, flag_use, unique_use); unique bytes become dense per-instruction bits. `constant`: the result does not
    depend on the inputs (fold), so nothing is read."""
    dest = op[1]
    fdef = udef = fuse = uuse = 0
    if dest:
        if dest[0] == "register" and inside_flags(int(dest[1], 16), dest[2]):
            fdef = fmask(int(dest[1], 16), dest[2])
        elif dest[0] == "unique":
            off = int(dest[1], 16)
            for b in range(off, off + dest[2]):
                udef |= 1 << slots.setdefault(b, len(slots))
    for node in op[2:]:
        if not node or constant:
            continue
        if node[0] == "register":
            fuse |= fmask(int(node[1], 16), node[2])
        elif node[0] == "unique":
            off = int(node[1], 16)
            for b in range(off, off + node[2]):
                uuse |= 1 << slots.setdefault(b, len(slots))
    return op[0] in SIDE_EFFECT, fdef, udef, fuse, uuse


def scan(summaries, live_flags):
    """Backward scan; returns (flag liveness before the instruction, keep-list)."""
    lf, lu = live_flags, 0
    keep = [True] * len(summaries)
    for i in range(len(summaries) - 1, -1, -1):
        side, fdef, udef, fuse, uuse = summaries[i]
        if not side:
            if fdef:
                if not fdef & lf:
                    keep[i] = False
                    continue
                lf &= ~fdef
            elif udef:
                if not udef & lu:
                    keep[i] = False
                    continue
                lu &= ~udef
        lf |= fuse
        lu |= uuse
    return lf, keep


def analyze(raw):
    """(summaries|None, union of flag uses, successors, flags, return site) for one instruction."""
    ops, a, n = raw["p"], raw["a"], raw["n"]
    labels, intra, mid_branch = set(), False, False
    for i, op in enumerate(ops):
        name = op[0]
        if name in ("BRANCH", "CBRANCH") and op[2][0] == "const":
            intra = True
            off = int(op[2][1], 16)
            if off & (1 << 63):
                off -= 1 << 64
            labels.add(i + off)
        elif name in BRANCHING and i != len(ops) - 1:
            mid_branch = True
    simple = not intra and not mid_branch
    summaries = summarize(ops, simple)
    touches_flags = any(s[1] or s[3] for s in summaries)
    use = 0
    for s in summaries:
        use |= s[3]
    succ, unknown, is_return, call_site = [], False, False, False
    for op in ops:
        name = op[0]
        if name in ("CALL", "CALLIND"):
            call_site = True
        if name in ("BRANCH", "CBRANCH", "CALL") and op[2][0] == "ram":
            succ.append(int(op[2][1], 16))
        elif name in ("CALLIND", "BRANCHIND"):
            unknown = True
        elif name == "RETURN":
            is_return = True
    last = ops[-1][0] if ops else None
    terminal = last in ("BRANCH", "CALL", "CALLIND", "BRANCHIND", "RETURN") and len(ops) not in labels
    if not terminal:
        succ.append(a + n)
    flags = (UNKNOWN_SUCCESSOR if unknown else 0) | (SIMPLE if simple else 0) | (IS_RETURN if is_return else 0)
    return (summaries if touches_flags else None), use, tuple(succ), flags, (a + n if call_site else None)


def transfer(info, out):
    summaries, use, _succ, flags, _site = info
    if summaries is None:
        return out
    if not flags & SIMPLE:
        return out | use
    return scan(summaries, out)[0]


def solve(infos):
    order = sorted(infos)
    live_in = dict.fromkeys(order, 0)
    sites = [infos[a][4] for a in order if infos[a][4] is not None]
    changed, rounds, ret_live = True, 0, 0
    import time
    while changed:
        started = time.time()
        changed, rounds, updates = False, rounds + 1, 0
        new_ret = 0
        for s in sites:
            v = live_in.get(s)
            new_ret |= ALL_FLAGS if v is None else v
        if new_ret != ret_live:
            ret_live, changed = new_ret, True
        for a in reversed(order):
            info = infos[a]
            out = _out(info, live_in, ret_live)
            new = transfer(info, out)
            if new != live_in[a]:
                live_in[a] = new
                changed = True
                updates += 1
        print(f'  liveness round {rounds}: {updates} updates, {time.time() - started:.1f}s', flush=True)
    return {a: _out(infos[a], live_in, ret_live) for a in order}, rounds


def _out(info, live_in, ret_live):
    flags = info[3]
    out = ALL_FLAGS if flags & UNKNOWN_SUCCESSOR else (ret_live if flags & IS_RETURN else 0)
    for s in info[2]:
        v = live_in.get(s)
        out |= ALL_FLAGS if v is None else v
    return out


def solve_entries(infos, shape, report=print):
    """Liveness with the observers of a dynamic transfer taken from the call/return structure instead of "every flag":

      * a RETURN observes what the return sites of the callers of the functions it belongs to observe (a function is what an entry reaches without
        following calls; an entry is a direct CALL target or a `dynamic` leader, and the callers of a dynamic leader include every CALLIND);
      * a CALLIND observes what its own return site observes (a native callee leaves the flags as they are); what the callee's entry observes is
        not assumed: the block entries that do read a flag are the ones the run time checks;
      * a BRANCHIND with a known jump table observes its destinations; without one it is a tail call through a pointer (an import thunk): it
        observes what a RETURN at that place would.
    A return site that is not an instruction observes nothing (a return to it stops at the missing instruction). This holds for the flags in
    shape["sharp"] (the arithmetic flags); every other flag byte (DF, AF, the system flags: written rarely, read by many entries) is observed
    by every dynamic transfer as in solve().

    shape: call_target {instruction: direct CALL target}, callind / branchind (sets of instructions), tables {BRANCHIND: destinations},
    dynamic (leaders a dynamic transfer may name), sharp (flag mask), and what the mods do to the control flow at run time: retargets
    {CALL or jump: other target it may take}, skips {instruction: where control may continue without executing it (a nopped instruction, the
    range a hook replaces)}. Returns (live_out, live_in, rounds, indirect): indirect is what the return sites of the indirect calls (and
    the callers of the functions that end in a tail call through a pointer) observe, which every function the image names must keep at its RETURNs."""
    import time
    order = sorted(infos)
    index = {a: i for i, a in enumerate(order)}
    n = len(order)
    call_target, callind, branchind = shape["call_target"], shape["callind"], shape["branchind"]
    tables, dynamic = shape["tables"], shape["dynamic"]
    loose = ALL_FLAGS & ~shape["sharp"]
    retargets, skips = shape.get("retargets", {}), shape.get("skips", {})
    succ, outside, fwd, site, kind, dests = [None] * n, [0] * n, [None] * n, [-1] * n, [0] * n, [()] * n
    skip_to = {}
    RET, CIND, BIND_TABLE, BIND_FREE = 1, 2, 4, 8
    calls_to = {}
    for i, a in enumerate(order):
        _summaries, _use, static, flags, ret_site = infos[a]
        succ[i] = tuple(index[s] for s in static if s in index)
        if len(succ[i]) != len(static):
            outside[i] = ALL_FLAGS
        target = call_target.get(a)
        forward = [index[s] for s in static if s in index and s != target]
        if ret_site is not None and ret_site in index:
            site[i] = index[ret_site]
            forward.append(site[i])
        if target is not None and target in index and site[i] >= 0:
            calls_to.setdefault(index[target], []).append(site[i])
        other = retargets.get(a)
        if other is not None and other in index:
            succ[i] += (index[other],)
            if target is not None and site[i] >= 0:
                calls_to.setdefault(index[other], []).append(site[i])
            else:
                forward.append(index[other])
        if a in skips and skips[a] in index:
            skip_to[i] = index[skips[a]]
            forward.append(skip_to[i])
        if flags & IS_RETURN:
            kind[i] |= RET
        if a in callind:
            kind[i] |= CIND
        if a in branchind:
            if a in tables:
                kind[i] |= BIND_TABLE
                dests[i] = tuple(index[d] for d in tables[a] if d in index)
                forward.extend(dests[i])
            else:
                kind[i] |= BIND_FREE
        fwd[i] = tuple(forward)
    entries = (set(calls_to) | {index[a] for a in dynamic if a in index} | {index[t] for t in call_target.values() if t in index}
               | {index[t] for a, t in retargets.items() if a in call_target and t in index})
    dyn_idx = {index[a] for a in dynamic if a in index}
    reached = bytearray(n)
    stack = list(entries)
    while stack:
        i = stack.pop()
        if not reached[i]:
            reached[i] = 1
            stack.extend(j for j in fwd[i] if not reached[j])
    cind_sites = [site[i] for i in range(n) if kind[i] & CIND and site[i] >= 0]
    free_jumps = [i for i in range(n) if kind[i] & BIND_FREE]
    live, ctx = [0] * n, [0] * n
    info_list = [infos[a] for a in order]

    def out_of(i):
        out = outside[i]
        for j in succ[i]:
            out |= live[j]
        k = kind[i]
        if k:
            out |= loose
            if k & CIND and site[i] >= 0:
                out |= live[site[i]]
            if k & BIND_TABLE:
                for j in dests[i]:
                    out |= live[j]
            if k & (RET | BIND_FREE):
                out |= ctx[i] if reached[i] else ALL_FLAGS
        return out
    changed, rounds = True, 0
    while changed:
        started = time.time()
        changed, rounds, updates = False, rounds + 1, 0
        indirect = 0
        for j in cind_sites:
            indirect |= live[j]
        for i in free_jumps:
            indirect |= ctx[i]
        grown = False
        for e in entries:
            v = indirect if e in dyn_idx else 0
            for j in calls_to.get(e, ()):
                v |= live[j]
            if v & ~ctx[e]:
                ctx[e] |= v
                grown = True
        if grown:
            changed = True
        while grown:            # contexts flow along the edges inside functions (mostly forward in address order)
            grown = False
            for sweep in (range(n), range(n - 1, -1, -1)):
                for i in sweep:
                    c = ctx[i]
                    if c:
                        for j in fwd[i]:
                            if c & ~ctx[j]:
                                ctx[j] |= c
                                grown = True
        for i in range(n - 1, -1, -1):
            new = transfer(info_list[i], out_of(i))
            if i in skip_to:
                new |= live[skip_to[i]]
            if new != live[i]:
                live[i] = new
                changed = True
                updates += 1
        report(f'  liveness round {rounds}: {updates} updates, {time.time() - started:.1f}s', flush=True)
    return {a: out_of(i) for i, a in enumerate(order)}, {a: live[i] for i, a in enumerate(order)}, rounds, indirect


def prune(ins, live_out):
    """Drop pure operations whose flag or temporary results are never observed."""
    if not ins.ops or not (ins.flags & SIMPLE):
        return
    summaries = summarize(ins.ops, True)
    _lf, keep = scan(summaries, live_out)
    if not all(keep):
        ins.ops = [op for op, k in zip(ins.ops, keep) if k]
