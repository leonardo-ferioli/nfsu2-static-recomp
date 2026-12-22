#!/usr/bin/env python3
"""What flaglive.prune() leaves of an instruction computes the same as the instruction (translation validation of fold + dead-op pruning).

Both operation lists run on the same random machine state: every register and memory byte the instruction writes, every STORE, CALLOTHER and
transfer with its operands must come out equal, except the flag bytes the pruning was told are dead. The temporaries start with different
bytes on each side, so an operation left reading a temporary whose producer was removed shows as a difference (the miscompilation of 16e13ef:
SHUFPS with a constant selector, the flags of shifts by a constant). The operations fold() evaluates are computed with their real values;
every other operation is an unknown function of its operands, which is enough to compare a list with a pruned copy of itself.

    python tools/test_flaglive_prune.py                     hand-written instructions (no game data)
    python tools/test_flaglive_prune.py --export export     every straight-line instruction of an export, each distinct shape once
"""
import argparse
import gzip
import hashlib
import json
import random
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import flaglive  # noqa: E402

EXACT = {
    "INT_AND": lambda a, b: a & b, "INT_OR": lambda a, b: a | b, "INT_XOR": lambda a, b: a ^ b,
    "INT_ADD": lambda a, b: a + b, "INT_SUB": lambda a, b: a - b, "INT_MULT": lambda a, b: a * b,
    "INT_EQUAL": lambda a, b: int(a == b), "INT_NOTEQUAL": lambda a, b: int(a != b),
    "BOOL_AND": lambda a, b: int(bool(a) and bool(b)), "BOOL_OR": lambda a, b: int(bool(a) or bool(b)),
    "BOOL_XOR": lambda a, b: int(bool(a) != bool(b)),
    "COPY": lambda a: a, "INT_ZEXT": lambda a: a, "BOOL_NEGATE": lambda a: int(not a),
}
EXACT_SIZES = {   # the operand sizes these values hold for (the typed lowering); other sizes are unknown functions
    **dict.fromkeys(("INT_AND", "INT_OR", "INT_XOR", "INT_ADD", "INT_SUB", "INT_MULT"), lambda d, s: s[0] == s[1] == d),
    **dict.fromkeys(("INT_EQUAL", "INT_NOTEQUAL"), lambda d, s: d == 1 and s[0] == s[1]),
    **dict.fromkeys(("BOOL_AND", "BOOL_OR", "BOOL_XOR"), lambda d, s: d == s[0] == s[1] == 1),
    "COPY": lambda d, s: d == s[0], "INT_ZEXT": lambda d, s: d > s[0], "BOOL_NEGATE": lambda d, s: d == s[0] == 1,
}


def digest(*parts):
    return int.from_bytes(hashlib.blake2b(repr(parts).encode(), digest_size=16).digest(), "little")


def run(ops, seed, side):
    """Evaluate a straight-line list. Returns (bytes written outside the temporaries {(space, address): value}, events)."""
    mem, written, events = {}, {}, []

    def read(node):
        space, off, size = node[0], int(node[1], 16), node[2]
        if space == "const":
            return off & ((1 << (8 * size)) - 1)
        value = 0
        for i in range(size):
            key = (space, off + i)
            if key not in mem:
                # a temporary nobody wrote holds different bytes on each side; the rest of the machine is the same for both
                mem[key] = digest(seed, side if space == "unique" else "", key) & 0xff
            value |= mem[key] << (8 * i)
        return value

    def write(node, value):
        space, off, size = node[0], int(node[1], 16), node[2]
        for i in range(size):
            mem[(space, off + i)] = value >> (8 * i) & 0xff
            if space != "unique":
                written[(space, off + i)] = value >> (8 * i) & 0xff

    for op in ops:
        name, dest = op[0], op[1]
        nodes = [n for n in op[2:] if n]
        vals = [read(n) for n in nodes]
        sizes = [n[2] for n in nodes]
        if name in flaglive.SIDE_EFFECT:
            events.append((name, tuple(vals), tuple(sizes)))
            if dest:
                write(dest, digest(seed, "event", len(events), name, tuple(vals)))
            continue
        if not dest:
            continue
        if name in EXACT and len(vals) in (1, 2) and dest[2] <= 8 and all(s <= 8 for s in sizes) and EXACT_SIZES[name](dest[2], sizes):
            value = EXACT[name](*vals) if len(vals) == EXACT[name].__code__.co_argcount else None
        else:
            value = None
        if value is None:
            # LOAD reads memory the STOREs before it may have written: the count of events is part of what it depends on
            value = digest(seed, name, tuple(vals), tuple(sizes), dest[2], len(events) if name == "LOAD" else 0)
        write(dest, value & ((1 << (8 * dest[2])) - 1))
    return written, events


class Ins:
    def __init__(self, addr, ops):
        self.addr, self.ops, self.flags = addr, ops, flaglive.SIMPLE


def compare(addr, ops, live_out, seeds=(1, 2)):
    """None, or a description of the first difference between the instruction and what prune() leaves of it for `live_out`."""
    ins = Ins(addr, ops)
    flaglive.prune(ins, live_out)
    if ins.ops is ops:
        return None
    for seed in seeds:
        want, want_events = run(ops, seed, "a")
        got, got_events = run(ins.ops, seed, "b")
        if want_events != got_events:
            return f"{addr:x}: STOREs, CALLOTHERs or transfers differ (live_out {live_out:#x})"
        for key in sorted(set(want) | set(got)):
            space, off = key
            if space == "register" and flaglive.FLAG_LO <= off < flaglive.FLAG_HI and not live_out >> (off - flaglive.FLAG_LO) & 1:
                continue
            if want.get(key) != got.get(key):
                return f"{addr:x}: {space} byte {off:#x} is {got.get(key)} and should be {want.get(key)} (live_out {live_out:#x})"
    return None


def reg(off, size=1):
    return ["register", format(off, "x"), size]


def const(v, size=4):
    return ["const", format(v, "x"), size]


def uniq(off, size=1):
    return ["unique", format(off, "x"), size]


def shufps(selector):
    """One element of Ghidra's SHUFPS: dest = sum over k of zext(selector == k) * source[k]."""
    ops = [["COPY", uniq(0x9000 + 0x100 * k, 4), reg(0x1300 + 4 * k, 4)] for k in range(4)]
    acc = None
    for k in range(4):
        ops += [["INT_EQUAL", uniq(0x100), const(selector, 1), const(k, 1)],
                ["INT_ZEXT", uniq(0x200, 4), uniq(0x100)],
                ["INT_MULT", uniq(0x300 + 0x100 * k, 4), uniq(0x200, 4), uniq(0x9000 + 0x100 * k, 4)]]
        if acc is not None:
            ops.append(["INT_ADD", uniq(0x800 + 0x100 * k, 4), acc, uniq(0x300 + 0x100 * k, 4)])
        acc = uniq(0x300, 4) if acc is None else uniq(0x800 + 0x100 * k, 4)
    ops.append(["COPY", reg(0x1304, 4), acc])
    return ops


def shift(count):
    """The flag part of Ghidra's SHL r,imm: each flag is (count == 0) * old | (count != 0) * new."""
    eax = reg(0, 4)
    return [
        ["INT_AND", uniq(0x9c000, 4), const(count), const(0x1f)],
        ["INT_LEFT", uniq(0x9c100, 4), eax, uniq(0x9c000, 4)],
        ["INT_EQUAL", uniq(0x100), uniq(0x9c000, 4), const(0)],
        ["INT_MULT", uniq(0x200), uniq(0x100), reg(0x200)],
        ["BOOL_NEGATE", uniq(0x300), uniq(0x100)],
        ["INT_SLESS", uniq(0x400), eax, const(0)],
        ["INT_MULT", uniq(0x500), uniq(0x300), uniq(0x400)],
        ["INT_OR", reg(0x200), uniq(0x200), uniq(0x500)],
        ["INT_NOTEQUAL", uniq(0x600), uniq(0x9c000, 4), const(0)],
        ["BOOL_NEGATE", uniq(0x700), uniq(0x600)],
        ["INT_AND", uniq(0x800), uniq(0x700), reg(0x206)],
        ["INT_EQUAL", uniq(0x900), uniq(0x9c100, 4), const(0)],
        ["INT_AND", uniq(0xa00), uniq(0x600), uniq(0x900)],
        ["INT_OR", reg(0x206), uniq(0x800), uniq(0xa00)],
        ["COPY", eax, uniq(0x9c100, 4)],
    ]


def hand_written():
    failures = []
    cases = [("SHUFPS selector %d" % s, shufps(s)) for s in range(4)] + [("SHL r,%d" % n, shift(n)) for n in (0, 1, 2, 31)]
    masks = [0, flaglive.ALL_FLAGS, flaglive.fmask(0x200, 1), flaglive.fmask(0x206, 1)]
    for fold in (True, False):
        flaglive.FOLD = fold
        for name, ops in cases:
            for mask in masks:
                bad = compare(0x1000, ops, mask)
                if bad:
                    failures.append(f"{name} (fold {fold}): {bad}")
    # the test itself: a list whose producer was removed with the reader left in place must be seen, both by the comparison and by the
    # check prune() makes
    ops = shufps(2)
    broken = [op for op in ops if not (op[0] == "INT_EQUAL")]
    want, _ = run(ops, 1, "a")
    got, _ = run(broken, 1, "b")
    if want == got:
        failures.append("a reader of an unwritten temporary went unseen by the comparison")
    if not flaglive.unwritten_reads(broken) or flaglive.unwritten_reads(ops):
        failures.append("unwritten_reads() does not tell the broken list from the whole one")
    return failures


def whole_export(export, limit):
    flaglive.FOLD = True
    rng = random.Random(1)
    seen, failures, checked, changed, total = set(), [], 0, 0, 0
    with gzip.open(Path(export) / "instructions.jsonl.gz", "rt", encoding="utf-8") as source:
        for line in source:
            raw = json.loads(line)
            ops = raw["p"]
            if not ops or not flaglive.analyze(raw)[3] & flaglive.SIMPLE:
                continue
            total += 1
            shape = hashlib.blake2b(json.dumps(ops).encode(), digest_size=12).digest()
            if shape in seen:
                continue
            seen.add(shape)
            for mask in (0, flaglive.ALL_FLAGS, rng.getrandbits(32), rng.getrandbits(32)):
                ins = Ins(raw["a"], ops)
                try:
                    bad = compare(raw["a"], ops, mask)
                except ValueError as error:
                    bad = str(error)
                checked += 1
                if bad:
                    failures.append(bad + "  " + raw.get("asm", ""))
                    break
            if limit and len(seen) >= limit:
                break
    print(f"{total} straight-line instructions, {len(seen)} distinct, {checked} comparisons, {len(failures)} differences", flush=True)
    return failures


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--export")
    parser.add_argument("--limit", type=int, default=0, help="stop after this many distinct instructions")
    args = parser.parse_args()
    failures = whole_export(args.export, args.limit) if args.export else hand_written()
    for line in failures[:40]:
        print("FAIL " + line)
    if failures:
        sys.exit(1)
    print("flaglive prune: all comparisons equal")


if __name__ == "__main__":
    main()
