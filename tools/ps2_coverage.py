"""What of a PlayStation 2 executable Ghidra's MIPS64 language turns into the right P-code, counted word by word.

    python tools/ps2_coverage.py <ELF> [<export folder of tools/console_export>]

Each word of .text is decoded with tools/ps2_isa.py. With the export, each is also compared with what Ghidra made of it: right, misread (decoded
as another instruction, or losing part of the result), P-code that only names the operation (CALLOTHER), or not decoded."""
import collections
import gzip
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ps2_isa  # noqa: E402

# Ghidra's name -> the instructions it may stand for.
ALIASES = {"li": {"addiu", "ori", "daddiu"}, "clear": {"daddu", "addu", "or"}, "move": {"daddu", "addu", "or"}, "b": {"beq", "bgez"}, "bal": {"bgezal"},
           "nop": {"sll"}, "neg": {"sub"}, "negu": {"subu"}, "not": {"nor"}, "c.olt.s": {"c.lt.s"}, "c.ole.s": {"c.le.s"}, "cvt.s.w": {"cvt.s.w"},
           "trap": {"break"}}


def sections(elf):
    """{name: section header} of a 32-bit little-endian ELF."""
    shoff = struct.unpack_from("<I", elf, 32)[0]
    size, count, names = struct.unpack_from("<HHH", elf, 46)
    rows = [struct.unpack_from("<10I", elf, shoff + i * size) for i in range(count)]
    base = rows[names][4]
    return {elf[base + r[0]:].split(b"\0", 1)[0].decode(): r for r in rows}


def verdict(name, group, got):
    """How Ghidra's (mnemonic, has CALLOTHER, has UNIMPLEMENTED) stands for the real instruction."""
    if got is None:
        return "not decoded"
    if got[0] != name and name not in ALIASES.get(got[0], ()):
        return "misread"
    if group in ("mul3", "vuq", "q128") or got[2]:
        return "misread"                  # the right name, but rd or the upper 64 bits are lost
    return "only named" if got[1] and group not in ("sys", "base") else "right"


def main():
    elf = Path(sys.argv[1]).read_bytes()
    start, offset, size = sections(elf)[".text"][3:6]
    words = struct.unpack_from(f"<{size // 4}I", elf, offset)
    ghidra = {}
    if len(sys.argv) > 2:
        with gzip.open(Path(sys.argv[2]) / "instructions.jsonl.gz", "rt", encoding="utf-8") as stream:
            for line in stream:
                ins = json.loads(line)
                ops = {op[0] for op in ins["p"]}
                ghidra[ins["a"]] = (ins["asm"].split()[0].lower().lstrip("_"), "CALLOTHER" in ops, "UNIMPLEMENTED" in ops)
    groups, names, states = collections.Counter(), collections.defaultdict(collections.Counter), collections.defaultdict(collections.Counter)
    misread = collections.Counter()
    for i, w in enumerate(words):
        name, group = ps2_isa.decode(w)
        group = "none" if name is None else "nop" if w == 0 else group
        groups[group] += 1
        names[group][name] += 1
        if ghidra:
            got = ghidra.get(start + 4 * i)
            state = verdict(name, group, got)
            states[group][state] += 1
            if state == "misread":
                misread[(name, got[0])] += 1
    print(f".text: {len(words)} words")
    for group, n in groups.most_common():
        detail = ", ".join(f"{k} {v}" for k, v in states[group].most_common())
        print(f"{group:6} {n:8} {100 * n / len(words):6.2f} %  {detail}")
    for group in ("mul3", "q128", "mmi", "fpua", "vuq", "vu0", "micro", "sys", "none"):
        print(f"{group}: " + ", ".join(f"{k} {v}" for k, v in names[group].most_common(60)))
    if ghidra:
        total = sum(states.values(), collections.Counter())
        print("all:", dict(total))
        print("most common misreadings:", ", ".join(f"{a} as {b} {n}" for (a, b), n in misread.most_common(20)))


if __name__ == "__main__":
    main()
