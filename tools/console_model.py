"""What each function of a version of the game mentions, in one form for the PC, Xbox and PlayStation 2 executables, to compare them.

    python tools/console_model.py pc   export                 OUT/pc.json
    python tools/console_model.py xbox <xbox>/export          OUT/xbox.json
    python tools/console_model.py ps2  <ps2>/SLES_527.25      OUT/ps2.json [<ps2>/export]

A model holds the functions in address order, each with
  seq   what it mentions in code order: ["s", text] string, ["k", n] constant of 0x400 or more or a float's bits, ["c", address] call or tail jump,
        ["p", address] pointer to a function, ["d", address] other data
  off   offsets of the structure fields it reads or writes
  n     instructions;  hash  of the instructions with the addresses blanked (x86 only)
`tables`: arrays of function pointers in the data (virtual tables among them), and `named`: functions that a data record gives a name. The models come from the game: they stay outside the repository."""
import bisect
import gzip
import hashlib
import json
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

NUMBER = re.compile(r"(?<![\w.])-?0x[0-9a-f]+")
FIELD = re.compile(r"\[(E[A-D]X|E[SD]I|EBP)(?: \+ E..\*0x\d)? \+ (-?0x[0-9a-f]+)\]")
JUMP = re.compile(r"^(?:J\w+|LOOP\w*) 0x[0-9a-f]+$")
TEXT = re.compile(rb"[\t\n\r\x20-\x7e\xa0-\xff]{3,400}\0")


class Image:
    """Initialised memory of a program, and which part is code."""

    def __init__(self, blocks):
        self.blocks = sorted(blocks)                          # (start, size, bytes, code)
        self.starts = [b[0] for b in self.blocks]

    def block(self, a):
        i = bisect.bisect_right(self.starts, a) - 1
        return self.blocks[i] if i >= 0 and a < self.blocks[i][0] + self.blocks[i][1] else None

    def is_data(self, a):
        b = self.block(a)
        return b is not None and not b[3]

    def text(self, a):
        b = self.block(a)
        if b is None or b[3]:
            return None
        m = TEXT.match(b[2], a - b[0])
        return m.group()[:-1].decode("latin-1") if m else None

    def word(self, a):
        b = self.block(a)
        return struct.unpack_from("<I", b[2], a - b[0])[0] if b and a + 4 <= b[0] + len(b[2]) else None

    def tables(self, entries, step=4):
        """Runs of two or more words that are function entries, `step` bytes apart."""
        out = []
        for start, _, data, code in self.blocks:
            if code:
                continue
            words = struct.unpack_from(f"<{len(data) // 4}I", data)
            i, jump = 0, step // 4
            while i < len(words):
                j = i
                while j < len(words) and words[j] in entries:
                    j += jump
                if j - i >= 2 * jump:
                    out.append([start + 4 * i, list(words[i:j:jump])])
                    i = j
                else:
                    i += 1
        return out


    def named(self, entries):
        """[text, function] for records in the data that hold a string and, right after it, a function: the game's tables of screens among them."""
        out = []
        for start, _, data, code in self.blocks:
            if not code:
                words = struct.unpack_from(f"<{len(data) // 4}I", data)
                for i in range(len(words) - 1):
                    if words[i + 1] in entries and words[i] not in entries:
                        text = self.text(words[i])
                        if text:
                            out.append([text, words[i + 1]])
        return out


def add(seq, item):
    if not seq or seq[-1] != item:
        seq.append(item)


def value_item(image, entries, v, is_float=False):
    """Item for a data address or constant `v`."""
    if v in entries:
        return ["p", v]
    if image.is_data(v) and v & 0xFFFF:
        text = image.text(v)
        if text is not None and not is_float:
            return ["s", text]
        if is_float:
            w = image.word(v)
            if w is not None and w:
                return ["k", w]
        return ["d", v]
    if 0x400 <= v < 0xFFFFF000 and image.block(v) is None or v >= 0x400 and not v & 0xFFF and v < 0xFFFFF000:
        return ["k", v]
    return None


def x86(folder):
    folder = Path(folder)
    manifest = json.loads((folder / "manifest.json").read_text(encoding="utf-8"))
    blocks = []
    for m in manifest["memory"]:
        if m["start"] < 0xF0000000:
            data = (folder / m["file"]).read_bytes() if m.get("initialized") and m.get("file") and (folder / m["file"]).exists() else b""
            blocks.append((m["start"], m["size"], data, bool(m["execute"])))
    image = Image(blocks)
    rows = []
    with gzip.open(folder / "instructions.jsonl.gz", "rt", encoding="utf-8") as stream:
        for line in stream:
            at = int(line[5:line.index(",")])                 # {"a":ADDRESS,"n":N,"asm":"...","p":[...
            begin = line.index('"asm":"') + 7
            rows.append((at, line[begin:line.index('"', begin)]))
    rows.sort()
    known = {r[0] for r in rows}
    entries = {f["entry"] for f in manifest["functions"]} | {int(t[5:], 16) for _, t in rows if t.startswith("CALL 0x")}
    # methods that only a table of the data points to: Ghidra disassembles them without making them functions
    before = {b[0]: a[1].split()[0] for a, b in zip(rows, rows[1:])}
    for start, _, data, code in image.blocks:
        if not code:
            entries |= {w for w in struct.unpack_from(f"<{len(data) // 4}I", data) if before.get(w) in ("RET", "JMP", "NOP", "INT3")}
    entries = sorted(e for e in entries if e in known)
    entry_set = set(entries)
    functions, k, current = [], -1, None
    for a, t in rows:
        while k + 1 < len(entries) and entries[k + 1] <= a:
            k += 1
            current = {"a": entries[k], "seq": [], "off": [], "n": 0, "asm": []}
            functions.append(current)
        if current is None or t in ("NOP", "INT3"):
            continue
        current["n"] += 1
        seq = current["seq"]
        shape = t
        if t.startswith("CALL 0x"):
            add(seq, ["c", int(t[5:], 16)])
            shape = "CALL"
        elif JUMP.match(t):
            target = int(t.split()[-1], 16)
            if target in entry_set and target != current["a"]:
                add(seq, ["c", target])
            shape = f"{t.split()[0]} {target - current['a'] if 0 <= target - current['a'] < 65536 else '@'}"
        else:
            m = FIELD.search(t)
            if m:
                current["off"].append(int(m.group(2), 16))
            is_float = "float ptr [0x" in t or " SS" in t or "SS XMM" in t or t.startswith(("FLD double", "FMUL double"))
            for text in NUMBER.findall(t):
                v = int(text, 16) & 0xFFFFFFFF
                if v < 0x400 or m and text == m.group(2) and not image.is_data(v):
                    continue
                item = value_item(image, entry_set, v, is_float)
                if item:
                    add(seq, item)
                if image.block(v) is not None and v & 0xFFFF:
                    shape = shape.replace(text, "@")
        current["asm"].append(shape)
    for f in functions:
        f["hash"] = hashlib.sha1("\n".join(f.pop("asm")).encode()).hexdigest()[:16]
        f["off"] = sorted(set(f["off"]))
    return {"functions": functions, "tables": image.tables(entry_set), "named": image.named(entry_set)}


def ps2(elf_path, export=None):
    import generate_ps2
    import ps2_isa as isa
    elf = Path(elf_path).read_bytes()
    program = generate_ps2.Program(elf)
    listed = [f["entry"] for f in json.loads((Path(export) / "manifest.json").read_text())["functions"]] if export else []
    entries = generate_ps2.find_entries(program, listed)
    entry_set = set(entries)
    shoff = struct.unpack_from("<I", elf, 32)[0]
    size, count, _ = struct.unpack_from("<HHH", elf, 46)
    headers = [struct.unpack_from("<10I", elf, shoff + i * size) for i in range(count)]
    blocks = [(r[3], r[5], b"" if r[1] == 8 else elf[r[4]:r[4] + r[5]], bool(r[2] & 4)) for r in headers if r[2] & 2 and r[5]]
    image = Image(blocks)
    gp = next(struct.unpack_from("<I", elf, r[4] + 20)[0] for r in headers if r[1] == 0x70000006)     # .reginfo
    functions = []
    for k, lo in enumerate(entries):
        hi = entries[k + 1] if k + 1 < len(entries) else program.end
        f = {"a": lo, "seq": [], "off": set(), "n": 0, "hash": ""}
        seq, reg = f["seq"], {28: gp}
        order, at = [], lo                                    # a call's delay slot runs before it, and often completes an argument
        while at < hi:
            called = program.word(at) >> 26 == 3 or isa.decode(program.word(at))[0] == "jalr"
            order += [at + 4, at] if called and at + 4 < hi else [at]
            at += 8 if called else 4
        for a in order:
            w = program.word(a)
            if not w:
                continue
            f["n"] += 1
            op, rs, rt = w >> 26, w >> 21 & 31, w >> 16 & 31
            name = isa.decode(w)[0]
            target = isa.branch_target(w, a)
            if target is not None:
                if target in entry_set and target != lo and (op in (2, 3)):
                    add(seq, ["c", target])
                if op == 3:                                    # the callee may change these registers
                    reg = {r: v for r, v in reg.items() if r in range(16, 24) or r >= 28}
                continue
            if op == 15:
                reg[rt] = v = (w & 0xFFFF) << 16
                nxt = [program.word(b) for b in range(a + 4, min(a + 28, hi), 4)]
                if v >= 0x10000 and not any(x >> 26 in (9, 13) and x >> 21 & 31 == rt or x >> 26 >= 32 and x >> 21 & 31 == rt for x in nxt):
                    item = value_item(image, entry_set, v)
                    if item:
                        add(seq, item)
                continue
            base = reg.get(rs)
            if op in (9, 13):
                if base is not None:
                    v = (base + isa.simm(w) if op == 9 else base | w & 0xFFFF) & 0xFFFFFFFF
                elif rs == 0:
                    v = (isa.simm(w) if op == 9 else w & 0xFFFF) & 0xFFFFFFFF
                else:
                    v = None
                if v is None:
                    reg.pop(rt, None)
                else:
                    reg[rt] = v
                    item = value_item(image, entry_set, v) if v >= 0x400 else None
                    if item:
                        add(seq, item)
                continue
            if op >= 32 or op in (26, 27, 30, 31):
                if base is not None and base >= 0x10000:
                    item = value_item(image, entry_set, base + isa.simm(w) & 0xFFFFFFFF, name == "lwc1")
                    if item and item[0] != "s":
                        add(seq, item)
                elif rs not in (29, 28):
                    f["off"].add(isa.simm(w))
                if op in (32, 33, 34, 35, 36, 37, 38, 39, 55, 26, 27, 30):
                    reg.pop(rt, None)
                continue
            if op == 0 and w & 63 in (0x21, 0x2D, 0x25) and rs in reg and rt == 0:
                reg[w >> 11 & 31] = reg[rs]
            elif op in (0, 28):
                reg.pop(w >> 11 & 31, None)
            elif op == 17 and rs in (0, 2) or op == 18 and rs in (1, 2) or 8 <= op < 32:
                reg.pop(rt, None)
        f["off"] = sorted(f["off"])
        functions.append(f)
    return {"functions": functions, "tables": image.tables(entry_set, 8) + image.tables(entry_set, 4), "named": image.named(entry_set)}


def main():
    kind, source, out = sys.argv[1:4]
    model = ps2(source, sys.argv[4] if len(sys.argv) > 4 else None) if kind == "ps2" else x86(source)
    Path(out).parent.mkdir(parents=True, exist_ok=True)
    Path(out).write_text(json.dumps(model), encoding="utf-8")
    items = [i for f in model["functions"] for i in f["seq"]]
    print(kind, len(model["functions"]), "functions,", len(model["tables"]), "tables,", {k: sum(i[0] == k for i in items) for k in "skcpd"})


if __name__ == "__main__":
    main()
