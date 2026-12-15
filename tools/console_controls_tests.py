#!/usr/bin/env python3
"""Checks console_controls.py against a language file and an executable this test writes: the real ones are the user's.

    python tools/console_controls_tests.py
"""

from __future__ import annotations

import struct
import sys

sys.path.insert(0, __file__.rsplit("tools", 1)[0] + "tools")

from console_controls import (  # noqa: E402
    COLUMNS, ROWS, ControlsError, control_hashes, emit_inc, find_tables, language_labels, layout_of,
)

FAILURES: list[str] = []


def check(what: str, got, want) -> None:
    if got != want:
        FAILURES.append(f"{what}: {got!r} != {want!r}")


# Texts as the language file writes them, with its own line breaks (^).
TEXTS = {
    0x1001: "Accelerate", 0x1002: "Brake /^Reverse", 0x1003: "Handbrake", 0x1004: "Nitrous", 0x1005: "Look Back",
    0x1006: "Shift Up", 0x1007: "Shift Down", 0x1008: "Change Camera", 0x1009: "Steer", 0x100A: "World Map",
    0x100B: "Career Statistics", 0x100C: "Display SMS", 0x100D: "Enter Shop /^Challenge Opponent", 0x100E: "Not Used",
    0x100F: "Up: Accelerate^Down: Brake /^Reverse", 0x1010: "Shift Up (Down)^Shift Down (Up)",
    0x2000: "Career",   # a label that is not a control
}


def language_file() -> bytes:
    keys = sorted(TEXTS)
    strings = b""
    pairs = b""
    for key in keys:
        pairs += struct.pack("<II", key, len(strings))
        strings += TEXTS[key].encode("latin1") + b"\x00"
    header_size = 16
    body = struct.pack("<IIII", 0x10, len(keys), header_size, header_size + len(pairs)) + pairs + strings
    return struct.pack("<II", 0x39000, len(body)) + body


def table(constant_row: int, constant_key: int, fill: int) -> bytes:
    """14 x 9 words of control labels, one row constant across every configuration."""
    words = []
    for row in range(ROWS):
        for column in range(COLUMNS):
            words.append(constant_key if row == constant_row else fill + (row + column) % 6)
    return struct.pack(f"<{ROWS * COLUMNS}I", *words)


def main() -> int:
    labels = language_labels(language_file())
    check("saltos de linea a espacios", labels[0x100D], "Enter Shop / Challenge Opponent")
    check("stick", labels[0x100F], "Up: Accelerate Down: Brake / Reverse")
    controls = control_hashes(labels)
    check("solo las etiquetas de control", 0x2000 in controls, False)
    check("todas las de control", len(controls), 16)

    try:
        language_labels(b"\x00" * 16)
        FAILURES.append("un fichero que no es de idioma no dio error")
    except ControlsError:
        pass

    # An executable with noise, a PlayStation table (right stick constant on callout 14), noise, an Xbox one (White = camera on callout 12),
    # and a run of control labels one row too short, which must not count as a table.
    noise = bytes(range(256)) * 4
    playstation = table(13, 0x100F, 0x1001)
    xbox = table(11, 0x1008, 0x1001)
    short = table(0, 0x1001, 0x1001)[: (ROWS - 1) * COLUMNS * 4]
    image = noise + playstation + noise + xbox + noise + short + noise
    found = find_tables(image, controls, base=0x10000)
    check("dos tablas", len(found), 2)
    if len(found) == 2:
        check("direccion de la primera", found[0].address, 0x10000 + len(noise))
        check("dibujo de la primera", layout_of(found[0]), "playstation")
        check("dibujo de la segunda", layout_of(found[1]), "xbox")
        check("una fila de la tabla", found[0].rows[13][0], "Up: Accelerate Down: Brake / Reverse")
        inc = emit_inc(found, "prueba.bin")
        check("el .inc trae las dos tablas", inc.count("CONTROL_TABLE_BEGIN"), 2)
        check("una fila por flecha", inc.count("CONTROL_ROW("), 2 * ROWS)
        check("token del stick", "stick_accelerate_brake" in inc, True)
        check("y las claves de idioma, una fila por flecha", inc.count("CONTROL_HASH_ROW("), 2 * ROWS)
        check("la clave de una fila", found[0].hashes[13][0] in TEXTS and TEXTS[found[0].hashes[13][0]].startswith("Up: Accelerate"), True)

    if FAILURES:
        print("FALLOS:")
        for failure in FAILURES:
            print(f"  - {failure}")
        return 1
    print("console_controls: todas las comprobaciones pasan (idioma, tablas, dibujo, ruido, .inc)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
