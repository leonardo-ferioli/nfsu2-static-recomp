#!/usr/bin/env python3
"""Dump the PlayStation 2 build's input-to-glyph records (the help bars' button icons) from SLES_527.25.

The PS2 executable keeps, in .data, one 32-byte record per (joystick event, physical input) pair; the front end looks a record up by
event (the function at 0x2e52e8 walks them) and draws the record's glyph next to the help text ("X Install", "[] Test N2O Purge"...).
The layout, read from that function and from the records themselves:

    +0x00  u8[8]  contexts the record applies to; 0xFF = every context, 0 ends the list
    +0x08  u32    joystick event (JOY_EVENT_*; the names are the pairs {id, char*} at 0x518600)
    +0x0C  u32    handler (code address)
    +0x10  u32    physical input: (0x10 + bit of the libpad button word) << 16 | 1 for a digital button; other kinds for analog
    +0x14  u32    flags (0x10000 or 0)
    +0x18  u32    glyph: hash of a PS2_* texture of GLOBALB (Global/GlobalTexturesPSX2.tpk), 0 for none
    +0x1C  u32    0

Table at 0x51e8c0, its count (335) at gp-0x628 = 0x568fc8. These addresses are those of the PAL SLES_527.25 and nothing else.

    python tools/ps2_glyph_table.py "<scratch>/SLES_527.25" [--csv out.csv]
"""

from __future__ import annotations

import argparse
import csv
import struct
import sys

sys.path.insert(0, __file__.rsplit("tools", 1)[0] + "tools")

from ps2_constants import elf_segments, file_offset, name_hash  # noqa: E402

TABLE = 0x51E8C0
COUNT = 0x568FC8
EVENT_NAMES = 0x518600
RECORD = 32

PS2_GLYPHS = ["PS2_CIRCLE", "PS2_CROSS", "PS2_SQUARE", "PS2_TRIANGLE", "PS2_DPADD", "PS2_DPADL", "PS2_DPADR", "PS2_DPADU",
              "PS2_DPADUPDOWN", "PS2_L1", "PS2_L2", "PS2_L3", "PS2_R1", "PS2_R2", "PS2_R3", "PS2_LEFTANALOG", "PS2_RIGHTANALOG",
              "PS2_SELECT", "PS2_START", "PS2_ANALOG_ALL",
              # Named by these records only; no pack of the disc holds a texture by these names (the names were found by their hashes).
              "PS2_LEFTANALOGUP", "PS2_LEFTANALOGUPDOWN", "PS2_LEFTANALOGLEFTRIGHT", "PS2_RIGHTANALOGUP", "PS2_RIGHTANALOGDOWN",
              "PS2_DPADLEFTRIGHT", "PS2_TRIANGLE_L2", "PS2_TRIANGLE_R2",
              "GENERIC_SPACER"]
GLYPH_BY_HASH = {name_hash(n): n for n in PS2_GLYPHS}

# Bits of the PS2 pad's button word (libpad, active low in hardware; the game's own index).
PAD_BITS = ["Select", "L3", "R3", "Start", "Up", "Right", "Down", "Left", "L2", "R2", "L1", "R1", "Triangle", "Circle", "Cross", "Square"]


def physical(value: int) -> str:
    kind, index = value & 0xFFFF, value >> 16
    if kind == 1 and 0x10 <= index < 0x20:
        return PAD_BITS[index - 0x10]
    return f"{value:#010x}"


class Image:
    def __init__(self, data: bytes):
        self.data = data
        self.segments = elf_segments(data)

    def u32(self, va: int) -> int:
        off = file_offset(self.segments, va)
        if off is None:
            raise ValueError(f"{va:#x} is outside the loaded image")
        return struct.unpack_from("<I", self.data, off)[0]

    def cstring(self, va: int) -> str:
        off = file_offset(self.segments, va)
        return self.data[off:self.data.index(b"\0", off)].decode("latin-1")


def event_names(img: Image) -> dict[int, str]:
    names = {}
    va = EVENT_NAMES
    while True:
        ident, ptr = img.u32(va), img.u32(va + 4)
        if file_offset(img.segments, ptr) is None or ident > 0x400:
            break
        names[ident] = img.cstring(ptr)
        va += 8
    return names


def records(img: Image):
    names = event_names(img)
    for i in range(img.u32(COUNT)):
        va = TABLE + i * RECORD
        off = file_offset(img.segments, va)
        contexts = [c for c in img.data[off:off + 8]]
        contexts = contexts[:contexts.index(0)] if 0 in contexts else contexts
        event, handler, phys, flags, glyph = (img.u32(va + k) for k in (8, 12, 16, 20, 24))
        yield {
            "index": i,
            "address": f"{va:#x}",
            "contexts": " ".join("all" if c == 0xFF else str(c) for c in contexts),
            "event": event,
            "event_name": names.get(event, ""),
            "handler": f"{handler:#x}",
            "input": f"{phys:#010x}",
            "button": physical(phys),
            "flags": f"{flags:#x}",
            "glyph": f"{glyph:#010x}" if glyph else "",
            "glyph_name": GLYPH_BY_HASH.get(glyph, "" if not glyph else "?"),
        }


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("elf")
    ap.add_argument("--csv", help="write the records as CSV instead of a table on stdout")
    args = ap.parse_args(argv)
    img = Image(open(args.elf, "rb").read())
    rows = list(records(img))
    if args.csv:
        with open(args.csv, "w", newline="", encoding="utf-8") as fh:
            w = csv.DictWriter(fh, fieldnames=list(rows[0]))
            w.writeheader()
            w.writerows(rows)
        print(f"{len(rows)} registros en {args.csv}")
        return 0
    for r in rows:
        print(f"{r['index']:3} {r['address']} [{r['contexts']:>5}] {r['event']:4} {r['event_name']:<40} {r['button']:<10} {r['flags']:>7} "
              f"{r['glyph_name'] or r['glyph']}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
