#!/usr/bin/env python3
"""flaglive.solve_entries and flaglive.fold on small hand-written programs (no game data): what each kind of dynamic transfer keeps of the
arithmetic flags, and which block entries are left reading one (the entries the run time checks, tools/gen_regs.py ENTRY_CHECK).

    python tools/test_flaglive_entries.py
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import flaglive  # noqa: E402

CF, PF, ZF, SF, DF, OF = (flaglive.fmask(off, 1) for off in (0x200, 0x202, 0x206, 0x207, 0x20a, 0x20b))
SHARP = CF | PF | ZF | SF | OF
EAX = ["register", "0", 4]


def reg(off):
    return ["register", format(off, "x"), 1]


def const(v, size=4):
    return ["const", format(v, "x"), size]


def ram(a):
    return ["ram", format(a, "x"), 4]


def uniq(off, size=1):
    return ["unique", format(off, "x"), size]


def cmp_():      # writes CF and ZF from EAX
    return [["INT_LESS", reg(0x200), EAX, const(1)], ["INT_EQUAL", reg(0x206), EAX, const(0)]]


def jz(target):
    return [["CBRANCH", None, ram(target), reg(0x206)]]


RET = [["RETURN", None, uniq(0x100, 4)]]
MOV = [["COPY", EAX, const(7)]]


def program(listing):
    """{address: (length, ops)} -> the inputs of solve_entries."""
    infos, shape = {}, {"call_target": {}, "callind": set(), "branchind": set(), "tables": {}, "dynamic": set(), "sharp": SHARP}
    for a, (n, ops) in listing.items():
        infos[a] = flaglive.analyze({"a": a, "n": n, "p": ops})
        for op in ops:
            if op[0] == "CALL":
                shape["call_target"][a] = int(op[2][1], 16)
            elif op[0] == "CALLIND":
                shape["callind"].add(a)
            elif op[0] == "BRANCHIND":
                shape["branchind"].add(a)
    return infos, shape


def check(what, got, want):
    if got != want:
        raise SystemExit(f"FAIL {what}: got {got:#x}, expected {want:#x}")


def main():
    flaglive.FOLD = True
    loose = flaglive.ALL_FLAGS & ~SHARP

    def solve(listing, dynamic, tables=None, **mods):
        infos, shape = program(listing)
        shape["dynamic"], shape["tables"] = set(dynamic), tables or {}
        shape.update(mods)
        out, live_in, _rounds, _indirect = flaglive.solve_entries(infos, shape, report=lambda *a, **k: None)
        return infos, out, live_in

    # direct calls: one caller reads the ZF its callee returns, the other writes the flags first
    infos, out, live_in = solve({
        0x1000: (5, [["CALL", None, ram(0x2000)]]),
        0x1005: (2, jz(0x1010)),
        0x1007: (1, RET),
        0x1010: (1, RET),
        0x2000: (2, cmp_()),
        0x2002: (1, RET),
        0x3000: (5, [["CALL", None, ram(0x4000)]]),
        0x3005: (2, cmp_()),
        0x3007: (1, RET),
        0x4000: (2, cmp_()),
        0x4002: (1, RET),
        0x4100: (1, RET),      # reached from no entry: keeps everything
    }, {0x1000, 0x3000})
    check("RETURN to a site that reads ZF", out[0x2002], ZF | loose)
    check("RETURN to a site that writes the flags first", out[0x4002], loose)
    check("RETURN of a function that only the outside calls", out[0x1007], loose)
    check("RETURN that no entry reaches", out[0x4100], flaglive.ALL_FLAGS)
    check("entry that reads ZF", live_in[0x1005] & SHARP, ZF)
    check("function entry", live_in[0x4000] & SHARP, 0)
    check("DF at a RETURN", out[0x4002] & DF, DF)   # every other flag byte is kept by every dynamic transfer

    class Ins:
        def __init__(self, ops):
            self.ops, self.flags = [list(op) for op in ops], flaglive.SIMPLE
    dead, half = Ins(cmp_()), Ins(cmp_())
    flaglive.prune(dead, flaglive.transfer(infos[0x4002], out[0x4002]))
    flaglive.prune(half, flaglive.transfer(infos[0x2002], out[0x2002]))
    check("operations left of the compare nobody reads", len(dead.ops), 0)
    check("operations left of the compare whose ZF is returned", len(half.ops), 1)

    # indirect calls: a CALLIND keeps what its own return site reads (a native callee leaves the flags alone), and a function that the image
    # names may be called from any CALLIND, so its RETURN keeps what any of their return sites reads
    infos, out, live_in = solve({
        0x5000: (2, cmp_()),
        0x5002: (2, [["CALLIND", None, EAX]]),
        0x5004: (2, jz(0x5008)),
        0x5006: (1, RET),
        0x5008: (2, cmp_()),
        0x500a: (2, [["CALLIND", None, EAX]]),
        0x500c: (2, cmp_()),
        0x500e: (1, RET),
        0x4000: (2, cmp_()),
        0x4002: (1, RET),
        0x3000: (5, [["CALL", None, ram(0x2000)]]),
        0x3005: (2, cmp_()),
        0x3007: (1, RET),
        0x2000: (2, cmp_()),
        0x2002: (1, RET),
    }, {0x5000, 0x4000, 0x3000})
    check("CALLIND whose return site reads ZF", out[0x5002], ZF | loose)
    check("CALLIND whose return site writes the flags first", out[0x500a], loose)
    check("RETURN of a function the image names", out[0x4002], ZF | loose)
    check("RETURN of a function only called directly", out[0x2002], loose)

    # a switch observes its destinations: one reads CF, the other writes the flags first
    infos, out, live_in = solve({
        0x6000: (2, cmp_()),
        0x6002: (2, [["BRANCHIND", None, EAX]]),
        0x6004: (2, [["CBRANCH", None, ram(0x6008), reg(0x200)]]),
        0x6006: (1, RET),
        0x6008: (2, cmp_()),
        0x600a: (1, RET),
    }, {0x6000}, {0x6002: [0x6004, 0x6008]})
    check("BRANCHIND with a table", out[0x6002], CF | loose)
    check("entry that reads CF", live_in[0x6004] & SHARP, CF)

    # a BRANCHIND without a table is a tail call through a pointer: it keeps what a RETURN there would
    infos, out, live_in = solve({
        0x7000: (5, [["CALL", None, ram(0x7100)]]),
        0x7005: (2, jz(0x7009)),
        0x7007: (1, RET),
        0x7009: (1, RET),
        0x7100: (2, cmp_()),
        0x7102: (2, [["BRANCHIND", None, EAX]]),
    }, {0x7000})
    check("BRANCHIND without a table, in a function whose caller reads ZF", out[0x7102], ZF | loose)

    # what a mod may do at run time: a skipped compare lets the flags before it through, a retargeted call may return from the other function
    infos, out, live_in = solve({
        0x9000: (2, cmp_()),
        0x9002: (2, cmp_()),
        0x9004: (2, jz(0x9008)),
        0x9006: (1, RET),
        0x9008: (1, RET),
    }, {0x9000}, skips={0x9002: 0x9004})
    check("flags live before a compare that a mod may skip", live_in[0x9002] & SHARP, ZF)
    infos, out, live_in = solve({
        0xa000: (5, [["CALL", None, ram(0xa100)]]),
        0xa005: (2, jz(0xa009)),
        0xa007: (1, RET),
        0xa009: (1, RET),
        0xa100: (2, cmp_()),
        0xa102: (1, RET),
        0xa200: (2, cmp_()),
        0xa202: (1, RET),
    }, {0xa000}, retargets={0xa000: 0xa200})
    check("RETURN of the function a retargeted call may reach", out[0xa202], ZF | loose)
    check("RETURN of the original function", out[0xa102], ZF | loose)

    # fold: SHL r,2 (the shape of Ghidra's P-code: CF = (count == 0) * CF | (count != 0) * new) reads no arithmetic flag but OF, which a count
    # other than 1 leaves as it was
    shl = [
        ["INT_AND", uniq(0x9c000, 4), const(2), const(0x1f)],
        ["INT_EQUAL", uniq(0x4c600), uniq(0x9c000, 4), const(0)],
        ["COPY", uniq(0x0), uniq(0x4c600)],
        ["INT_MULT", uniq(0x100), uniq(0x0), reg(0x200)],
        ["BOOL_NEGATE", uniq(0x200), uniq(0x4c600)],
        ["INT_SLESS", uniq(0x4c900), EAX, const(0)],
        ["INT_MULT", uniq(0x400), uniq(0x200), uniq(0x4c900)],
        ["INT_OR", reg(0x200), uniq(0x100), uniq(0x400)],
        ["INT_EQUAL", uniq(0x4ca00), uniq(0x9c000, 4), const(1)],
        ["BOOL_NEGATE", uniq(0x200), uniq(0x4ca00)],
        ["INT_MULT", uniq(0x400), uniq(0x200), reg(0x20b)],
        ["INT_OR", reg(0x20b), const(0, 1), uniq(0x400)],
        ["INT_NOTEQUAL", uniq(0x49d00), uniq(0x9c000, 4), const(0)],
        ["BOOL_NEGATE", uniq(0x4a600), uniq(0x49d00)],
        ["INT_AND", uniq(0x4a700), uniq(0x4a600), reg(0x206)],
        ["INT_EQUAL", uniq(0x4a500), EAX, const(0)],
        ["INT_AND", uniq(0x4a800), uniq(0x49d00), uniq(0x4a500)],
        ["INT_OR", reg(0x206), uniq(0x4a700), uniq(0x4a800)],
    ]
    info = flaglive.analyze({"a": 0x8000, "n": 3, "p": shl})
    check("flags SHL r,2 reads (folded)", flaglive.transfer(info, CF | ZF | OF), OF)
    flaglive.FOLD = False
    info = flaglive.analyze({"a": 0x8000, "n": 3, "p": shl})
    check("flags SHL r,2 reads (plain summaries)", flaglive.transfer(info, CF | ZF | OF), CF | ZF | OF)
    # a count that is not a constant folds nothing
    flaglive.FOLD = True
    shl[0] = ["INT_AND", uniq(0x9c000, 4), ["register", "4", 4], const(0x1f)]
    info = flaglive.analyze({"a": 0x8000, "n": 3, "p": shl})
    check("flags SHL r,CL reads", flaglive.transfer(info, CF | ZF | OF), CF | ZF | OF)
    print("flaglive entries: all checks passed")


if __name__ == "__main__":
    main()
