"""Which button each screen of the consoles shows for what, as a table: screen, label, event, PlayStation 2 icon, Xbox icon, PC.

    python tools/console_button_table.py out.md ps2="assets console/ps2" xbox="assets console/xbox" pc="data game (pc)"
                                         [--language "assets console/ps2/LANGUAGES/ENGLISH.BIN"]

The folders are the ones the discs' bundles were extracted to and the PC's game folder. On every screen a button's icon is a text object
holding `$JOY_EVENT_...$`, which the consoles' text drawing turns into the icon (modules/console_hub/console_help_glyphs.inc, read off the
discs). Its label is another text object about 30 units to its right: it is found by position, so it is a guess where a screen's labels are
placeholders that the code fills. The table is made of the user's own discs' texts and stays out of the repository.
"""
from __future__ import annotations

import argparse
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

from console_controls import language_labels  # noqa: E402
from console_frontend_port import BUNDLES, chunks, find, screen_name  # noqa: E402
from ea_huff import decompress as huff_decompress, is_huff  # noqa: E402
from jdlz import decompress, is_jdlz, unpack_if_needed  # noqa: E402

GLYPHS_INC = os.path.join(HERE, "..", "modules", "console_hub", "console_help_glyphs.inc")
SCREEN, SCREEN_PACKED = 0x00030203, 0x00030210
SHAPES = {"PS2_CROSS": "✕", "PS2_CIRCLE": "○", "PS2_SQUARE": "□", "PS2_TRIANGLE": "△"}


def text_objects(package: bytes) -> list[tuple[str, int, float | None, float | None]]:
    """(default text, language key, x, y) of every text object of an unpacked screen."""
    found = []
    for match in re.finditer(rb"FOb\xea", package):
        size = struct.unpack_from("<I", package, match.start() + 4)[0]
        body = package[match.start() + 8: match.start() + 8 + size]
        at = 8 if body[:4] == b"ObjD" else 0
        fields: dict[bytes, bytes] = {}
        while at + 4 <= len(body):
            if body[at:at + 4] in (b"Scrp", b"ObjD"):
                at += 8 + struct.unpack_from("<I", body, at + 4)[0]
                continue
            length = struct.unpack_from("<H", body, at + 2)[0]
            fields.setdefault(body[at:at + 2], body[at + 4:at + 4 + length])
            at += 4 + length
        if b"St" not in fields:
            continue
        place = fields.get(b"SA", b"")
        x, _, y = struct.unpack_from("<fff", place, 28) if len(place) >= 40 else (None, None, None)
        found.append((fields[b"St"].decode("utf-16-le", "replace").split("\0")[0],
                      struct.unpack_from("<I", fields.get(b"SH", bytes(4)))[0], x, y))
    return found


def screens(root: str) -> dict[str, bytes]:
    out: dict[str, bytes] = {}
    for relative in BUNDLES:
        path = find(root, relative)
        if not path:
            continue
        with open(path, "rb") as file:
            bundle = unpack_if_needed(file.read())
        for kind, _, payload in chunks(bundle):
            if kind not in (SCREEN, SCREEN_PACKED):
                continue
            body = payload[4:] if kind == SCREEN_PACKED else payload
            package = huff_decompress(body) if is_huff(body) else decompress(body) if is_jdlz(body) else body
            out.setdefault(screen_name(kind, payload), package)
    return out


def buttons(package: bytes, language: dict[int, str]) -> list[tuple[list[str], str]]:
    """The events of every button text of a screen, with its label."""
    objects = text_objects(package)
    labels = [(language.get(key, text), x, y) for text, key, x, y in objects
              if "$" not in text and x is not None and text not in ("Event Handler", "DEFAULT STRING")]
    out = []
    for text, _, x, y in objects:
        events = re.findall(r"\$JOY_EVENT_(\w+?)\$", text)
        if not events:
            continue
        own = re.sub(r"\$[A-Z0-9_]+\$", "", text).strip()
        if own or x is None:
            out.append((events, own or "?"))
            continue
        near = [(abs(lx - x - 30) + (0 if abs(ly - y) < 2 else 40), label) for label, lx, ly in labels if 0 < lx - x <= 80]
        out.append((events, min(near, key=lambda item: item[0])[1] if near else "?"))
    return out


def icons() -> dict[str, dict[str, str]]:
    table: dict[str, dict[str, str]] = {"ps2": {}, "xbox": {}}
    with open(GLYPHS_INC, encoding="utf-8") as file:
        for line in file:
            row = re.match(r'HELP_GLYPH\((\w+), "JOY_EVENT_(\w+)", 0x\w+\)  // (\w+)', line)
            if row:
                table[row.group(1)][row.group(2)] = row.group(3)
    return table


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("out")
    parser.add_argument("folders", nargs=3, metavar="ps2=|xbox=|pc=FOLDER")
    parser.add_argument("--language", help="a LANGUAGES file whose texts replace the labels' defaults (default: ENGLISH.BIN of the PS2's)")
    args = parser.parse_args()
    folders = dict(item.split("=", 1) for item in args.folders)
    if set(folders) != {"ps2", "xbox", "pc"}:
        parser.error("the three folders are ps2=, xbox= and pc=")
    language_file = args.language or os.path.join(folders["ps2"], "LANGUAGES", "ENGLISH.BIN")
    with open(language_file, "rb") as file:
        language = language_labels(file.read())
    icon = icons()

    def shown(console: str, event: str) -> str:
        name = icon[console].get(event)
        return "-" if not name else SHAPES.get(name, name.removeprefix("PS2_").removeprefix("XBOX_").removesuffix("_BUTTON"))

    ps2, xbox, pc = (screens(folders[name]) for name in ("ps2", "xbox", "pc"))
    lines = ["# Buttons by screen: PlayStation 2, Xbox and PC", "", "Made by `tools/console_button_table.py` from the user's own discs.", "",
             "| screen | label | event | PS2 | Xbox | PC |", "| --- | --- | --- | --- | --- | --- |"]
    named = set()
    for name in sorted(set(ps2) | set(xbox)):
        only = " (Xbox only)" if name not in ps2 else " (PS2 only)" if name not in xbox else ""
        on_pc = {event for events, _ in buttons(pc[name], language) for event in events} if name in pc else None
        for events, label in buttons(xbox.get(name) or ps2[name], language):
            label = " ".join(label.replace("|", "/").split())[:70]
            for event in events:
                named.add(name)
                state = "no such screen" if on_pc is None else "same token, no icon" if event in on_pc else "no token"
                lines.append(f"| `{name}`{only} | {label} | {event} | {shown('ps2', event)} | {shown('xbox', event)} | {state} |")
    with open(args.out, "w", encoding="utf-8", newline="\n") as file:
        file.write("\n".join(lines) + "\n")
    print(f"{len(lines) - 6} buttons over {len(named)} screens")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
