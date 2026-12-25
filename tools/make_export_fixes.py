"""Writes tools/export_fixes.json: the instructions Ghidra read wrong, taken from the same bytes read right elsewhere in the export.

Each missing instruction is copied from one of the export's own with the very same bytes; a jump's target is moved with it (a relative jump of the
same bytes goes as far from another address). Nothing is written by hand but where the code is misread and which addresses start an instruction."""
import copy
import gzip
import json
from pathlib import Path

ROOT = Path(__file__).parents[1]
DROP = [0x4B189C, 0x4B189E, 0x4B18A4, 0x4B18A9, 0x5756FB]
# The career's statistics (UI_Status_Career), read one byte late: "jmp" as its second byte. A function whose first byte ended a jump table's data.
# Two returns.
ADD = [(0x4B189B, 2), (0x4B189D, 2), (0x4B189F, 4), (0x4B18A3, 2), (0x4B18A5, 2), (0x4B18A7, 3), (0x4B18AC, 2), (0x575700, 1), (0x603DAE, 3), (0x6E2B76, 3)]
# After a call that never comes back (the program's own endings) or in data read as code.
NOT_REACHED = {0x75D448: "ExitProcess", 0x75F616: "a call that ends the program", 0x75F6BA: "a call that ends the program", 0x76115D: "ExitProcess",
               0x76AE4D: "a call that ends the program", 0x76C3A5: "a call that ends the program", 0x5756FB: "the end of a jump table (0x5756f0), read as code", 0x81CB42: "data", 0x81CB7A: "data"}


def main() -> int:
    text = (ROOT / "export/memory_401000.bin").read_bytes()
    code = lambda a, n: text[a - 0x401000: a - 0x401000 + n]
    wanted = {code(a, n): None for a, n in ADD}
    with gzip.open(ROOT / "export/instructions.jsonl.gz", "rt", encoding="utf-8") as source:
        for line in source:
            ins = json.loads(line)
            key = code(ins["a"], ins["n"])
            if key in wanted and wanted[key] is None and ins["a"] not in DROP:
                wanted[key] = ins
    add = []
    for address, size in ADD:
        model = wanted[code(address, size)]
        if model is None:
            raise SystemExit(f"no instruction like {address:#x} ({code(address, size).hex()}) in the export")
        ins = copy.deepcopy(model)
        ins["a"] = address
        moved = address - model["a"]
        for op in ins["p"]:
            if op[0] in ("BRANCH", "CBRANCH") and op[2][0] == "ram":
                target = int(op[2][1], 16) + moved
                ins["asm"] = ins["asm"].replace(f"0x{int(op[2][1], 16):08x}", f"0x{target:08x}")
                op[2][1] = f"{target:x}"
        extra = [k for k in ins if k not in ("a", "n", "asm", "p")]
        print(f"{address:#x} {code(address, size).hex():8} {ins['asm']:32} as at {model['a']:#x} {extra or ''}")
        add.append(ins)
    out = {"drop": [f"{a:#x}" for a in DROP], "not_reached": {f"{a:#x}": why for a, why in NOT_REACHED.items()}, "add": add}
    (ROOT / "tools/export_fixes.json").write_text(json.dumps(out, indent=1) + "\n", encoding="utf-8", newline="\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
