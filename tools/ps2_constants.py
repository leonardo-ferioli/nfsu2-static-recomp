"""Find 32-bit constants built by MIPS code (the PlayStation 2's EE), and name hashes.

MIPS has no instruction that loads a 32-bit immediate: the compiler writes `lui rt, hi` and then `ori rd, rt, lo` or `addiu rd, rt, lo`
(or a load/store with rt as base and lo as offset). `addiu` and the memory offsets sign-extend lo, so when lo >= 0x8000 the high half is
written one more than the constant's. Searching the executable for the hash as one word therefore finds nothing in code; this pairs each
`lui` with the instructions after it that use its register, the way the constant is actually built.

Usage (from raw_recomp):
  python tools/ps2_constants.py <elf> 0x58C5E9CB ...          addresses where each constant is built
  python tools/ps2_constants.py <elf> --name 3RDPERSON_DPAD_PS2 ...   the same, by texture/object name (hashed as the game does)
  python tools/ps2_constants.py <elf> --words 0x58C5E9CB ...  where each constant sits as a whole word in data (tables)

Addresses printed are virtual addresses (the ELF's own), with the file offset alongside.
"""
from __future__ import annotations

import argparse
import struct
import sys
from dataclasses import dataclass

# How many instructions after a lui to look for the one that completes the constant. The compiler often schedules other work between
# them; 16 is generous without pairing unrelated code.
WINDOW = 16

OP_SPECIAL = 0x00
OP_REGIMM = 0x01
OP_J, OP_JAL = 0x02, 0x03
OP_ADDIU, OP_ORI, OP_LUI = 0x09, 0x0D, 0x0F
OP_DADDIU = 0x19
# Loads and stores whose offset is a signed 16-bit immediate added to rs (lb..sd, lwc1/swc1, lq/sq of the EE).
MEMORY_OPS = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2E, 0x31, 0x37, 0x39, 0x3F, 0x1A, 0x1B, 0x1E, 0x1F,
              0x2C, 0x2D, 0x3E}


def name_hash(name: str) -> int:
    """The game's name hash: h = 0xFFFFFFFF; h = h * 33 + c over the upper-cased text."""
    h = 0xFFFFFFFF
    for c in name.upper().encode("latin-1"):
        h = (h * 33 + c) & 0xFFFFFFFF
    return h


@dataclass(frozen=True)
class Segment:
    vaddr: int
    offset: int
    size: int
    executable: bool


@dataclass(frozen=True)
class Hit:
    value: int
    lui_at: int  # virtual address of the lui
    use_at: int  # virtual address of the instruction that completes the constant
    how: str  # "ori", "addiu", "daddiu" or "mem" (offset of a load/store)
    register: int  # the register the full value ends up in (or the base, for "mem")


def elf_segments(data: bytes) -> list[Segment]:
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        raise ValueError("not a 32-bit little-endian ELF")
    phoff, = struct.unpack_from("<I", data, 28)
    phentsize, phnum = struct.unpack_from("<HH", data, 42)
    out = []
    for i in range(phnum):
        ptype, offset, vaddr, _paddr, filesz, _memsz, flags, _align = struct.unpack_from("<8I", data, phoff + i * phentsize)
        if ptype == 1 and filesz:
            out.append(Segment(vaddr, offset, filesz, bool(flags & 1)))
    return out


def elf_text_range(data: bytes) -> tuple[int, int] | None:
    """The .text section's (vaddr, size), if the ELF keeps its section headers; the code segment also holds rodata and data."""
    shoff, = struct.unpack_from("<I", data, 32)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", data, 46)
    if not shoff or shstrndx >= shnum:
        return None
    sections = [struct.unpack_from("<10I", data, shoff + i * shentsize) for i in range(shnum)]
    names = sections[shstrndx][4]
    for s in sections:
        end = data.index(b"\0", names + s[0])
        if data[names + s[0]:end] == b".text":
            return s[3], s[5]
    return None


# I-type ALU ops that write rt (addi, addiu, slti, sltiu, andi, ori, xori, lui, daddi, daddiu) and loads that write a GPR rt.
IMMEDIATE_WRITERS = {0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x18, 0x19}
GPR_LOADS = {0x1A, 0x1B, 0x1E, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x37}


def writes_register(u: int, reg: int) -> bool:
    op = u >> 26
    if op == OP_SPECIAL:
        return u != 0 and ((u >> 11) & 31) == reg
    if op == OP_JAL:
        return reg == 31
    return (op in IMMEDIATE_WRITERS or op in GPR_LOADS) and ((u >> 16) & 31) == reg


def is_control_transfer(u: int) -> bool:
    op = u >> 26
    if op == OP_SPECIAL:
        return (u & 0x3F) in (0x08, 0x09)  # jr, jalr
    return op in (OP_J, OP_JAL, OP_REGIMM) or 0x04 <= op <= 0x07 or 0x14 <= op <= 0x17  # beq..bgtz and their likely forms


def find_constants(code: bytes, base: int, wanted: set[int] | None = None) -> list[Hit]:
    """Every 32-bit constant built by lui + (ori | addiu | daddiu | load/store offset) in `code` (little-endian words at `base`).

    With `wanted`, only those values are returned. A lui whose register is overwritten, or followed by a jump/branch end of block
    (the instruction after the delay slot), stops being tracked.
    """
    words = struct.unpack_from("<%dI" % (len(code) // 4), code)
    hits = []
    for i, w in enumerate(words):
        if w >> 26 != OP_LUI:
            continue
        rt = (w >> 16) & 31
        if rt == 0:
            continue
        hi = w & 0xFFFF
        for j in range(i + 1, min(len(words), i + 1 + WINDOW)):
            u = words[j]
            op = u >> 26
            rs = (u >> 21) & 31
            urt = (u >> 16) & 31
            imm = u & 0xFFFF
            if rs == rt and op in (OP_ORI, OP_ADDIU, OP_DADDIU) or (op in MEMORY_OPS and rs == rt):
                if op == OP_ORI:
                    value, how = (hi << 16) | imm, "ori"
                else:
                    value = ((hi << 16) + (imm - 0x10000 if imm & 0x8000 else imm)) & 0xFFFFFFFF
                    how = {OP_ADDIU: "addiu", OP_DADDIU: "daddiu"}.get(op, "mem")
                if wanted is None or value in wanted:
                    hits.append(Hit(value, base + 4 * i, base + 4 * j, how, urt if how != "mem" else rt))
            if writes_register(u, rt):
                break
            # A jump or branch ends the block after its delay slot.
            if j > i + 1 and is_control_transfer(words[j - 1]):
                break
    return hits


def find_words(data: bytes, segments: list[Segment], values: set[int]) -> list[tuple[int, int]]:
    """(virtual address, value) of every aligned word in the loaded segments equal to one of `values`."""
    out = []
    for seg in segments:
        blob = data[seg.offset:seg.offset + seg.size]
        for k in range(0, len(blob) - 3, 4):
            v, = struct.unpack_from("<I", blob, k)
            if v in values:
                out.append((seg.vaddr + k, v))
    return out


def file_offset(segments: list[Segment], vaddr: int) -> int | None:
    for seg in segments:
        if seg.vaddr <= vaddr < seg.vaddr + seg.size:
            return seg.offset + vaddr - seg.vaddr
    return None


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("elf")
    ap.add_argument("values", nargs="+", help="hex constants, or names with --name")
    ap.add_argument("--name", action="store_true", help="the values are names to hash")
    ap.add_argument("--words", action="store_true", help="look for whole words in data instead of lui pairs in code")
    args = ap.parse_args(argv)

    data = open(args.elf, "rb").read()
    segments = elf_segments(data)
    labels = {}
    for v in args.values:
        h = name_hash(v) if args.name else int(v, 0) & 0xFFFFFFFF
        labels[h] = v
    wanted = set(labels)
    if args.words:
        for va, v in find_words(data, segments, wanted):
            print(f"{va:#010x} (fichero {file_offset(segments, va):#x}) {v:#010x} {labels[v]}")
        return 0
    text = elf_text_range(data)
    for seg in segments:
        lo, hi = seg.vaddr, seg.vaddr + seg.size
        if text:
            lo, hi = max(lo, text[0]), min(hi, text[0] + text[1])
        if lo >= hi:
            continue
        code = data[seg.offset + lo - seg.vaddr:seg.offset + hi - seg.vaddr]
        for hit in find_constants(code, lo, wanted):
            print(f"{hit.value:#010x} {labels[hit.value]}: lui {hit.lui_at:#010x} + {hit.how} {hit.use_at:#010x} -> r{hit.register}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
