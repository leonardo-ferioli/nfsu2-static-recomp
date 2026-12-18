#!/usr/bin/env python3
"""Reads, out of each console's own executable, which button icon stands for each front-end input event.

The help bars and many texts of the game carry inline tokens: "$JOY_EVENT_FENG_SELECT$ Select Car  $JOY_EVENT_FENG_HELP$ Help". The text
renderer turns each token into the icon of the button bound to that event (Xbox FUN_001183e0, PC FUN_0050bb10, the same code):

    name between the dollars -> ICON_SPACER gives a blank (0xBCA80379); else the event's record -> the icon's texture hash at +0x18

The records are 32 bytes: +0x00 u8[8] contexts (0xFF = any, 0 ends the list), +0x08 JOY_EVENT id, +0x0C handler, +0x10 physical input,
+0x14 flags, +0x18 the icon's texture hash, +0x1C. The lookup (Xbox FUN_0017bbc0, PC FUN_00572120) takes the first record of the event
whose contexts hold 0xFF or the context in force. The PC has the same table (83 records at 0x7fdd10) with every icon 0: on the PC the
tokens draw nothing, on the consoles they draw the pad's buttons. The language files of all three carry the same tokens.

The Xbox then swaps four icons by language (FUN_0017bc40, on the language id of FUN_00110560): the triggers and the sticks have French
(1), Italian (3) and Swedish (6) versions, named after the base icon ("XBOX_LEFT_TRIGGER" -> "XBOX_LEFT_TRIGGER_FRENCH"). Their names are
strings of the executable; the tool reads them there and hashes them as the game does.

    python tools/console_help_glyphs.py --xbox "<scratch>/default.flat" 0x10000 0x3a5f90 213 --ps2 "<scratch>/SLES_527.25" 0x51e8c0 335
        --tokens JOY_EVENT_FENG_SELECT ... --emit-inc modules/console_hub/console_help_glyphs.inc

The tables' places: Xbox 0x3a5f90 (its count, 213, is stored right after it and checked), PlayStation 2 0x51e8c0 (335 records; looked
up at 0x2e52e8).

The PlayStation 2 looks its records up in the context of the pad in hand (0x2e53b0): with a DualShock 2 (kind 0x79, its list at
0x5212a0 holds contexts 30-38) that is 30 + the Control Type the player picked (0-8, `0x2e51b0`). So for the PlayStation 2 the base icon
of each event is context 30's (Control Type 0) and HELP_GLYPH_CONTROL rows give the Control Types whose context draws another icon (in the
PAL disc only one: FENG_PAD_RIGHT_ALTERNATE is the left stick in context 34). The Xbox's contexts are not followed here.

The executables are the discs': keep them out of the repository. What goes in is the event -> icon hash table.
"""

from __future__ import annotations

import argparse
import struct
import sys
from dataclasses import dataclass, field

RECORD = 32
ANY_CONTEXT = 0xFF
LANGUAGES = {1: "FRENCH", 3: "ITALIAN", 6: "SWEDISH"}            # the Xbox's language ids (the PC's are the same: 0x7f7020)
LANGUAGE_ICONS = ("XBOX_LEFT_TRIGGER", "XBOX_RIGHT_TRIGGER", "XBOX_LEFTANALOG", "XBOX_RIGHTANALOG")   # FUN_0017bc40, in its order
FRONT_END = "JOY_EVENT_FENG_"
CONTROL_TYPES = 9                                                  # the game's 0..8 (stick half 0-3, shared 4, d-pad half 5-8)
DUALSHOCK2_CONTEXT = 30                                            # PS2: context = 30 + Control Type with a DualShock 2 (0x5212a0)


class GlyphError(Exception):
    pass


def name_hash(name: str) -> int:
    """The game's name hash (textures, objects): h = h * 33 + c over the upper-case name, from 0xFFFFFFFF."""
    h = 0xFFFFFFFF
    for c in name.upper().encode("latin-1"):
        h = (h * 33 + c) & 0xFFFFFFFF
    return h


class Image:
    """An executable as the console maps it: a PS2 ELF by its loadable segments, anything else flat from `base`."""

    def __init__(self, data: bytes, base: int = 0):
        self.data = data
        if data[:4] == b"\x7fELF":
            phoff, = struct.unpack_from("<I", data, 0x1C)
            size, count = struct.unpack_from("<HH", data, 0x2A)
            self.segments = []
            for i in range(count):
                kind, offset, va, _, filesz, _ = struct.unpack_from("<IIIIII", data, phoff + i * size)
                if kind == 1:
                    self.segments.append((va, offset, filesz))
        else:
            self.segments = [(base, 0, len(data))]

    def offset(self, va: int) -> int:
        for start, offset, size in self.segments:
            if start <= va < start + size:
                return offset + va - start
        raise GlyphError(f"{va:#x} no esta en la imagen")

    def address(self, offset: int) -> int | None:
        for start, file_offset, size in self.segments:
            if file_offset <= offset < file_offset + size:
                return start + offset - file_offset
        return None

    def u32(self, va: int) -> int:
        return struct.unpack_from("<I", self.data, self.offset(va))[0]

    def string(self, va: int) -> str | None:
        try:
            start = self.offset(va)
        except GlyphError:
            return None
        end = self.data.find(b"\0", start, start + 128)
        return self.data[start:end].decode("latin-1") if end > start else None


def event_names(image: Image) -> dict[int, str]:
    """The {id, char*} pairs that name the input events, found from the first one, JOY_EVENT_NULL."""
    text = image.data.find(b"JOY_EVENT_NULL\0")
    va = image.address(text) if text >= 0 else None
    if va is None:
        raise GlyphError("no hay nombres de eventos (JOY_EVENT_NULL)")
    pointer = image.data.find(struct.pack("<I", va))
    first = image.address(pointer) if pointer >= 0 else None
    if first is None:
        raise GlyphError("nadie apunta a JOY_EVENT_NULL")
    names, at = {}, first - 4
    while True:
        name = image.string(image.u32(at + 4))
        if not name or not name.startswith("JOY_EVENT"):
            return names
        names[image.u32(at)] = name
        at += 8


@dataclass
class Record:
    address: int
    contexts: bytes
    event: int
    icon: int


def records(image: Image, table: int, count: int) -> list[Record]:
    out = []
    for i in range(count):
        at = table + i * RECORD
        start = image.offset(at)
        event, icon = struct.unpack_from("<I", image.data, start + 8)[0], struct.unpack_from("<I", image.data, start + 0x18)[0]
        out.append(Record(at, image.data[start:start + 8], event, icon))
    return out


def matches(record: Record, context: int) -> bool:
    """What the PS2's lookup (0x2e52e8) asks of a record: its list holds 0xFF or the context, before the 0 that ends it."""
    for c in record.contexts:
        if c == 0:
            return False
        if c == ANY_CONTEXT or c == context:
            return True
    return False


def any_context(record: Record) -> bool:
    for c in record.contexts:
        if c == 0:
            return False
        if c == ANY_CONTEXT:
            return True
    return False


@dataclass
class Glyphs:
    icons: dict[str, int] = field(default_factory=dict)          # event name -> icon hash
    context_bound: list[str] = field(default_factory=list)       # events with no any-context record: the first record's icon is taken
    languages: list[tuple[int, int, int, str]] = field(default_factory=list)   # (base icon, language id, icon, name)
    by_control: list[tuple[str, int, int]] = field(default_factory=list)       # (event, Control Type, icon) where it differs from icons


def front_end_glyphs(image: Image, table: int, count: int, context_base: int | None = None) -> Glyphs:
    """The icon of every front-end event, as the lookup would find it outside any particular context. With `context_base`, the icon is
    the one of that context (Control Type 0), and by_control lists the Control Types whose context (context_base + type) differs."""
    names = event_names(image)
    out = Glyphs()
    first: dict[str, Record] = {}
    table_records = records(image, table, count)
    for record in table_records:
        name = names.get(record.event)
        if not name or not name.startswith(FRONT_END):
            continue
        first.setdefault(name, record)
        if name not in out.icons and any_context(record):
            out.icons[name] = record.icon
    for name, record in first.items():
        if name not in out.icons:
            out.icons[name] = record.icon
            out.context_bound.append(name)
    if context_base is not None:
        def lookup(event: int, context: int) -> int | None:
            return next((r.icon for r in table_records if r.event == event and matches(r, context)), None)
        for event, name in sorted(names.items()):
            if name not in out.icons:
                continue
            per_type = [lookup(event, context_base + t) for t in range(CONTROL_TYPES)]
            if per_type[0] is not None:
                out.icons[name] = per_type[0]
            for control_type, icon in enumerate(per_type):
                if icon is not None and icon != out.icons[name]:
                    out.by_control.append((name, control_type, icon))
    for base in LANGUAGE_ICONS:
        for language, suffix in LANGUAGES.items():
            name = f"{base}_{suffix}"
            if image.data.find(name.encode() + b"\0") >= 0:
                out.languages.append((name_hash(base), language, name_hash(name), name))
    return out


def check(glyphs: Glyphs, platform: str, wanted: list[str]) -> list[str]:
    """What is wrong with a table: a token of the texts with no icon."""
    return [f"{platform}: {name} sin icono" for name in wanted if not glyphs.icons.get(name)]


def emit_inc(per_platform: dict[str, Glyphs], icon_names: dict[int, str]) -> str:
    lines = ["// Generated by tools/console_help_glyphs.py from the consoles' own executables. Do not edit.",
             "// HELP_GLYPH(platform, event, icon hash): the icon each console draws for a $event$ token of the texts.",
             "// HELP_GLYPH_LANGUAGE(platform, base icon, language id, icon): the Xbox's per-language swaps (FUN_0017bc40).",
             "// HELP_GLYPH_CONTROL(platform, event, control type, icon): where the Control Type's context draws another icon (PS2: 30 + type)."]
    for platform, glyphs in per_platform.items():
        for name in sorted(glyphs.icons):
            icon = glyphs.icons[name]
            note = icon_names.get(icon, "")
            bound = " (a context's: no record for any context)" if name in glyphs.context_bound else ""
            lines.append(f'HELP_GLYPH({platform}, "{name}", 0x{icon:08X})  // {note}{bound}')
        for base, language, icon, name in glyphs.languages:
            lines.append(f"HELP_GLYPH_LANGUAGE({platform}, 0x{base:08X}, {language}, 0x{icon:08X})  // {name}")
        for name, control_type, icon in glyphs.by_control:
            context = f"context {DUALSHOCK2_CONTEXT + control_type}" if platform == "ps2" else f"control type {control_type}"
            lines.append(f'HELP_GLYPH_CONTROL({platform}, "{name}", {control_type}, 0x{icon:08X})  // {icon_names.get(icon, "")} ({context})')
    return "\n".join(lines) + "\n"


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Saca de los ejecutables de consola el icono de cada evento del frontend.")
    parser.add_argument("--xbox", nargs=4, metavar=("IMAGEN", "BASE", "TABLA", "CUENTA"),
                        help="imagen plana del XBE (tools/xbe_image.py), su base, la tabla de registros y cuantos son")
    parser.add_argument("--ps2", nargs=3, metavar=("ELF", "TABLA", "CUENTA"), help="el ELF de PS2, la tabla de registros y cuantos son")
    parser.add_argument("--tokens", nargs="*", default=[], help="los eventos que salen en los textos: deben tener icono")
    parser.add_argument("--icon-names", nargs="*", default=[], help="nombres de texturas, solo para comentar el .inc")
    parser.add_argument("--emit-inc", metavar="FICHERO", help="escribe la tabla para el modulo (modules/console_hub/console_help_glyphs.inc)")
    args = parser.parse_args(argv)

    per_platform: dict[str, Glyphs] = {}
    if args.xbox:
        path, base, table, count = args.xbox
        image = Image(open(path, "rb").read(), int(base, 0))
        table, count = int(table, 0), int(count, 0)
        stored = image.u32(table + count * RECORD)
        if stored != count:
            raise GlyphError(f"xbox: detras de la tabla pone {stored} registros, no {count}")
        per_platform["xbox"] = front_end_glyphs(image, table, count)
    if args.ps2:
        path, table, count = args.ps2
        per_platform["ps2"] = front_end_glyphs(Image(open(path, "rb").read()), int(table, 0), int(count, 0), DUALSHOCK2_CONTEXT)
    if not per_platform:
        parser.error("hace falta --xbox, --ps2 o los dos")

    icon_names = {name_hash(n): n for n in args.icon_names}
    problems = []
    for platform, glyphs in per_platform.items():
        problems += check(glyphs, platform, args.tokens)
        print(f"{platform}: {len(glyphs.icons)} eventos del frontend, {len(glyphs.languages)} cambios por idioma, "
              f"{len(glyphs.by_control)} por tipo de control")
        for name in sorted(glyphs.icons):
            print(f"  {name:40s} 0x{glyphs.icons[name]:08X} {icon_names.get(glyphs.icons[name], '')}")
    for problem in problems:
        print("  " + problem)
    if problems:
        return 1
    if args.emit_inc:
        with open(args.emit_inc, "w", encoding="utf-8", newline="\n") as handle:
            handle.write(emit_inc(per_platform, icon_names))
        print(f"escrito {args.emit_inc}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except GlyphError as error:
        print(f"error: {error}")
        sys.exit(2)
