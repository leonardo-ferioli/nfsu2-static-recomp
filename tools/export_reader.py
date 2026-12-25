"""The exported code (export/instructions.jsonl.gz), with the few places Ghidra read wrong put right (tools/export_fixes.json).

`lines(export)` gives the export's lines in address order, as the file has them, without the instructions the fixes drop and with those they add.
`python tools/export_reader.py` looks for holes: places the code runs into or jumps to where there is no instruction. The translation has nothing
to run there and stops the game ("no statically translated instruction at ..."). It fails on a hole tools/export_fixes.json does not know."""
import gzip
import json
import sys
from pathlib import Path

FIXES = Path(__file__).with_name("export_fixes.json")


def _address(line: str) -> int:
    return int(line[line.index('"a":') + 4:].split(",", 1)[0])


def lines(export):
    fixes = json.loads(FIXES.read_text(encoding="utf-8"))
    drop = {int(a, 16) for a in fixes["drop"]}
    add = sorted(fixes["add"], key=lambda ins: ins["a"])
    at = 0
    with gzip.open(Path(export) / "instructions.jsonl.gz", "rt", encoding="utf-8") as source:
        for line in source:
            address = _address(line)
            while at < len(add) and add[at]["a"] < address:
                yield json.dumps(add[at], separators=(",", ":")) + "\n"
                at += 1
            if address in drop:
                continue
            if at < len(add) and add[at]["a"] == address:
                raise ValueError(f"{address:#x} is in the export and in the fixes")
            yield line
    for ins in add[at:]:
        yield json.dumps(ins, separators=(",", ":")) + "\n"


def holes(export) -> dict[int, list[str]]:
    code = {}
    for line in lines(export):
        ins = json.loads(line)
        code[ins["a"]] = ins
    found: dict[int, list[str]] = {}
    for address, ins in code.items():
        ops = ins.get("p") or []
        last = ops[-1][0] if ops else ""
        if last not in ("BRANCH", "RETURN", "BRANCHIND") and address + ins["n"] not in code:
            found.setdefault(address + ins["n"], []).append(f"{address:#x} {ins['asm']}")
        for op in ops:
            if op[0] in ("BRANCH", "CBRANCH", "CALL") and op[2][0] == "ram" and int(op[2][1], 16) not in code:
                found.setdefault(int(op[2][1], 16), []).append(f"{address:#x} {ins['asm']}")
    return found


if __name__ == "__main__":
    known = {int(a, 16) for a in json.loads(FIXES.read_text(encoding="utf-8"))["not_reached"]}
    found = holes(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).parents[1] / "export")
    for address in sorted(found):
        print(f"{address:#x} {'(known: never reached)' if address in known else 'HOLE'} from {'; '.join(found[address][:3])}")
    raise SystemExit(1 if set(found) - known else 0)
