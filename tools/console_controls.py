#!/usr/bin/env python3
"""Reads the console versions' control presets out of their own executables.

The options screen of the console versions ("Controls": configuration type, vibration, a drawing of the pad with an arrow to each button) has
fourteen callouts, CButton_1 to CButton_14, and fills each with the text of the action on that button. The text is not stored as a string but
as the hash of a language key, and the executable keeps the presets as a table of those hashes: fourteen rows, one per callout, by nine
columns, one per configuration. On the Xbox the code that reads it is plain (default.xbe, function 0x1196b0):

    label = table[configuration * 4 + callout * 0x24]

So a preset table is found by looking for fourteen rows of nine words, every one of which is the hash of a control label. The hashes are turned
back into text with the language file (LANGUAGES\\ENGLISH.BIN of the same disc), whose layout is: chunk 0x39000, then (unknown, count, offset of
the hash table, offset of the strings), the hash table being `count` pairs (hash, offset into the strings).

    python tools/console_controls.py "<scratch>/SLES_527.25" "assets console/ps2/LANGUAGES/ENGLISH.BIN"
    python tools/console_controls.py "<scratch>/default.flat" "assets console/xbox/LANGUAGES/ENGLISH.BIN" --base 0x10000

The executable is the disc's: keep it out of the repository. What the tables hold (action names by callout) is what the module needs.
"""

from __future__ import annotations

import argparse
import struct
import sys
from dataclasses import dataclass, field

ROWS = 14        # CButton_1 .. CButton_14
COLUMNS = 9      # configurations per row

# The texts of the control labels, as the English language file writes them. A word of a table must be one of these.
CONTROL_TEXTS = {
    "Accelerate", "Brake / Reverse", "Handbrake", "Nitrous", "Look Back", "Shift Up", "Shift Down", "Change Camera", "Steer",
    "World Map", "Career Statistics", "Display SMS", "Enter Shop / Challenge Opponent", "Not Used",
    "Up: Accelerate Down: Brake / Reverse", "Shift Up (Down) Shift Down (Up)",
}


class ControlsError(Exception):
    pass


def language_labels(data: bytes) -> dict[int, str]:
    """hash -> text, with the language file's own line breaks (^) turned into spaces: some labels already end a line with a slash."""
    chunk, size = struct.unpack_from("<II", data, 0)
    if chunk != 0x39000:
        raise ControlsError(f"no es un fichero de idioma (chunk {chunk:#x})")
    body = data[8 : 8 + size]
    _unknown, count, table, strings = struct.unpack_from("<IIII", body, 0)
    labels: dict[int, str] = {}
    for i in range(count):
        key, offset = struct.unpack_from("<II", body, table + i * 8)
        start = strings + offset
        end = body.index(b"\x00", start)
        labels[key] = " ".join(body[start:end].decode("latin1").replace("^", " ").split())
    return labels


@dataclass
class PresetTable:
    offset: int                     # where it starts in the file given
    address: int                    # the same, as an address (offset + base)
    rows: list[list[str]]           # rows[callout][configuration]
    hashes: list[list[int]] = field(default_factory=list)   # the same, as the language keys the table holds


def control_hashes(labels: dict[int, str]) -> dict[int, str]:
    return {key: text for key, text in labels.items() if text in CONTROL_TEXTS}


def find_tables(image: bytes, controls: dict[int, str], base: int = 0) -> list[PresetTable]:
    """Every run of ROWS x COLUMNS words that are all control labels, not overlapping one another."""
    tables: list[PresetTable] = []
    size = ROWS * COLUMNS * 4
    offset = 0
    while offset + size <= len(image):
        words = struct.unpack_from(f"<{ROWS * COLUMNS}I", image, offset)
        if all(word in controls for word in words):
            rows = [[controls[words[r * COLUMNS + c]] for c in range(COLUMNS)] for r in range(ROWS)]
            hashes = [[words[r * COLUMNS + c] for c in range(COLUMNS)] for r in range(ROWS)]
            tables.append(PresetTable(offset, offset + base, rows, hashes))
            offset += size
        else:
            offset += 4
    return tables


# The token each label text becomes in the module's table (console_controls.inc), one per ControlLabel of control_scheme.hpp.
LABEL_TOKENS = {
    "Accelerate": "accelerate", "Brake / Reverse": "brake_reverse", "Handbrake": "handbrake", "Nitrous": "nitrous",
    "Look Back": "look_back", "Shift Up": "shift_up", "Shift Down": "shift_down", "Change Camera": "camera", "Steer": "steer",
    "World Map": "world_map", "Career Statistics": "race_stats", "Display SMS": "sms", "Enter Shop / Challenge Opponent": "engage",
    "Not Used": "not_used", "Up: Accelerate Down: Brake / Reverse": "stick_accelerate_brake",
    "Shift Up (Down) Shift Down (Up)": "stick_shift",
}


def layout_of(table: PresetTable) -> str | None:
    """Which pad drawing a table is written for, told by the callout every configuration keeps the same.

    On the PlayStation drawing the fourteenth callout is the right stick, which accelerates and brakes in every configuration; on the Xbox drawing
    (the Controller S) the twelfth is the White button, which changes camera in every configuration.
    """
    if all(text == "Up: Accelerate Down: Brake / Reverse" for text in table.rows[13]):
        return "playstation"
    if all(text == "Change Camera" for text in table.rows[11]):
        return "xbox"
    return None


def emit_inc(tables: list[PresetTable], source: str) -> str:
    lines = [
        "// Generated by tools/console_controls.py from the user's own console executable. Do not edit by hand.",
        f"// Read from: {source}. Both console executables hold the same two tables, byte for byte.",
        "// One table per pad drawing; one row per callout of the Controls screen (CButton_1..CButton_14); one column per control type",
        "// (0-8: 0-3 steer with the stick, 5-8 with the d-pad, 4 is shared). Each table comes twice: as labels (CONTROL_ROW) and as the",
        "// language keys the game sets on the callouts (CONTROL_HASH_ROW).",
        "",
        "// clang-format off",
    ]
    for table in tables:
        layout = layout_of(table)
        if layout is None:
            continue
        lines.append(f"CONTROL_TABLE_BEGIN({layout}, {table.address:#x})")
        for callout, row in enumerate(table.rows, start=1):
            lines.append(f"CONTROL_ROW({callout}, " + ", ".join(LABEL_TOKENS[text] for text in row) + ")")
        lines.append("CONTROL_TABLE_END")
        lines.append(f"CONTROL_HASHES_BEGIN({layout})")
        for callout, row in enumerate(table.hashes, start=1):
            lines.append(f"CONTROL_HASH_ROW({callout}, " + ", ".join(f"0x{h:08X}" for h in row) + ")")
        lines.append("CONTROL_HASHES_END")
    lines.append("// clang-format on")
    lines.append("")
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Saca las tablas de presets de control de un ejecutable de consola.")
    parser.add_argument("executable", help="el ELF de PS2, o la imagen plana del XBE (tools/xbe_image.py)")
    parser.add_argument("language", help="LANGUAGES/ENGLISH.BIN del mismo disco")
    parser.add_argument("--base", type=lambda s: int(s, 0), default=0, help="direccion del primer byte del fichero (0x10000 para la imagen del XBE)")
    parser.add_argument("--emit-inc", metavar="FICHERO", help="escribe las tablas para el modulo (modules/console_hub/console_controls.inc)")
    args = parser.parse_args(argv)

    with open(args.language, "rb") as handle:
        controls = control_hashes(language_labels(handle.read()))
    with open(args.executable, "rb") as handle:
        image = handle.read()
    tables = find_tables(image, controls, args.base)
    if not tables:
        print("ninguna tabla de presets encontrada", file=sys.stderr)
        return 1
    if args.emit_inc:
        layouts = {layout_of(t) for t in tables}
        if not {"playstation", "xbox"} <= layouts:
            print(f"faltan tablas: solo se reconocen {sorted(l for l in layouts if l)}", file=sys.stderr)
            return 1
        with open(args.emit_inc, "w", encoding="utf-8") as handle:
            handle.write(emit_inc(tables, args.executable.replace("\\", "/").rsplit("/", 1)[-1]))
        print(f"tablas escritas en {args.emit_inc}")
    for table in tables:
        print(f"tabla en {table.address:#x} (offset {table.offset:#x}, dibujo {layout_of(table) or '?'}): "
              f"{ROWS} flechas x {COLUMNS} configuraciones")
        for callout, row in enumerate(table.rows, start=1):
            print(f"  CButton_{callout:<2} " + " | ".join(f"{text[:14]:<14}" for text in row))
        print()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
