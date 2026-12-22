"""Code that Ghidra left undecoded in an Xbox export: entry points to seed the next export with (ConsoleExport.java seed=<file>).

    python tools/console_export/find_gaps.py <export folder> <seed file>

The Xbox linker pads functions with 0xCC (and 0x90) to a 16-byte boundary, and many functions are only reached through a virtual table or a
callback, so Ghidra never visits them. A candidate is an undecoded address of a code section that
  * follows padding, or
  * is named by a 32-bit word of the image or by an immediate of decoded code.
It is accepted when a linear decode from it (capstone) meets only instructions a compiler emits, keeps every direct branch in a code section,
and reaches a RET, a JMP or already decoded code without leaving the gap; a run of words that are themselves code addresses is a jump table.
Seeds already in the file are kept. Prints how many bytes stay undecoded and what they are. Exit status 2 when it added seeds (export again)."""
import bisect
import collections
import gzip
import json
import struct
import sys
from pathlib import Path

PADDING = {0xCC, 0x90}
ENDS = {"ret", "jmp"}
FORBIDDEN = {"in", "out", "insb", "insd", "outsb", "outsd", "hlt", "arpl", "bound", "lcall", "ljmp", "into", "iretd", "les", "lds", "salc", "int1",
             "aaa", "aas", "daa", "das", "aam", "aad", "popal", "pushal", "retf", "sysenter", "sysexit", "loopne", "loope", "xlatb", "enter"}


class Image:
    """The code sections of an export, which bytes are decoded, and where instructions start."""

    def __init__(self, sections, instructions):
        self.sections = sorted(sections)                      # (start, bytes) of the code sections
        self.starts = {a for a, _ in instructions}
        self.covered = {start: bytearray(len(data)) for start, data in self.sections}
        bases = [s for s, _ in self.sections]
        for a, n in instructions:
            i = bisect.bisect_right(bases, a) - 1
            if i >= 0:
                start, data = self.sections[i]
                if a - start < len(data):
                    self.covered[start][a - start:a - start + n] = b"\1" * n

    def is_code(self, a):
        return any(s <= a < s + len(d) for s, d in self.sections)

    def gaps(self):
        """(address, bytes) of every undecoded run."""
        for start, data in self.sections:
            covered, i = self.covered[start], 0
            while True:
                i = covered.find(0, i)
                if i < 0:
                    break
                j = covered.find(1, i)
                j = len(covered) if j < 0 else j
                yield start + i, data[i:j]
                i = j


def table_words(image, data, at, address):
    """How many consecutive 32-bit words from `at` are code addresses."""
    n = 0
    while at + 4 * n + 4 <= len(data) and image.is_code(struct.unpack_from("<I", data, at + 4 * n)[0]):
        n += 1
    return n


def accept(image, md, address, data, at):
    """True when the bytes data[at:] of the gap at `address` read as the start of a function."""
    if table_words(image, data, at, address) >= 2:
        return False
    expected, count = address + at, 0
    for ins in md.disasm(data[at:], address + at):
        if ins.mnemonic in FORBIDDEN or ins.bytes[0] in (0x26, 0x2E, 0x36, 0x3E, 0x65):
            return False
        if ins.bytes[:2] == b"\0\0":
            return False
        direct = ins.op_str.startswith("0x")
        if direct and (ins.mnemonic.startswith("j") or ins.mnemonic == "call") and not image.is_code(int(ins.op_str, 16)):
            return False
        expected, count = ins.address + ins.size, count + 1
        if ins.mnemonic in ENDS:
            return True
    return count >= 1 and expected == address + len(data) and expected in image.starts


def candidates(image, words):
    for address, data in image.gaps():
        i = 0
        while i < len(data):
            if data[i] in PADDING:
                while i < len(data) and data[i] in PADDING:
                    i += 1
                if i < len(data):
                    yield address, data, i
            else:
                if address + i in words:
                    yield address, data, i
                i += 1


def summary(image):
    kinds = collections.Counter()
    for address, data in image.gaps():
        i = 0
        while i < len(data):
            n = table_words(image, data, i, address)
            if n >= 2:
                kinds["jump tables"] += 4 * n
                i += 4 * n
            elif data[i] in PADDING or data[i] == 0:
                kinds["padding"] += 1
                i += 1
            else:
                kinds["other"] += 1
                i += 1
    return kinds


def load(folder):
    folder = Path(folder)
    manifest = json.loads((folder / "manifest.json").read_text())
    instructions, words = [], set()
    with gzip.open(folder / "instructions.jsonl.gz", "rt", encoding="utf-8") as stream:
        for line in stream:
            ins = json.loads(line)
            instructions.append((ins["a"], ins["n"]))
            for op in ins["p"]:
                for node in op[2:]:
                    if node and node[0] == "const" and node[2] == 4:
                        words.add(int(node[1], 16))
    sections = []
    for block in manifest["memory"]:
        data = (folder / block["file"]).read_bytes()
        if block["execute"]:
            sections.append((block["start"], data))
        else:
            words.update(struct.unpack_from(f"<{len(data) // 4}I", data))
    return Image(sections, instructions), words


def main():
    import capstone
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
    image, words = load(sys.argv[1])
    path = Path(sys.argv[2])
    seeds = {int(line, 16) for line in path.read_text().split()} if path.exists() else set()
    before = len(seeds)
    seeds |= {address + at for address, data, at in candidates(image, words) if accept(image, md, address, data, at)}
    path.write_text("\n".join(hex(a) for a in sorted(seeds)) + "\n")
    print(f"{len(seeds) - before} new seeds, {len(seeds)} in all; undecoded bytes: {dict(summary(image))}")
    sys.exit(2 if len(seeds) > before else 0)


if __name__ == "__main__":
    main()
