#!/usr/bin/env python3
"""Checks a built console hub without starting the game: what the PC engine reads must be well formed, file by file.

For every file of the hub folder:
  - a JDLZ stream must end where the game's own reader ends (jdlz.game_reads_cleanly; one that does not crashed the game at boot);
  - every texture pack: image and palette inside the data and at multiples of 128, level 0 as large as its size and format say, a P8
    palette of 256 colours, sizes that are powers of two, and every texture decodes as the PC's.
Then, over the whole hub: every icon the console's help tokens draw (modules/console_hub/console_help_glyphs.inc) is in some pack.

    python tools/console_hub_check.py "console hubs/playstation" ps2
    python tools/console_hub_check.py "console hubs/playstation" ps2 --compare "console hubs/xbox"

`--compare` also lists the screens the two hubs hold under the same name in the same file with different contents. The exit code is 1 when
something is wrong. The hubs are built from the discs' data: they stay out of the repository.
"""

from __future__ import annotations

import argparse
import os
import re
import struct
import sys
from collections import Counter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from console_frontend_port import PortError, screens_of  # noqa: E402
from console_tpk import (DATA_ALIGN, ENTRY_SIZE, PACK_DATA, PACK_ENTRIES, TpkError, _collect, find_packs,  # noqa: E402
                         pack_name, read_pack)
from jdlz import game_reads_cleanly, is_jdlz, unpack_if_needed  # noqa: E402

GLYPHS_INC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "modules", "console_hub", "console_help_glyphs.inc")
GLYPH_ROW = re.compile(r"^HELP_GLYPH(?:_LANGUAGE|_CONTROL)?\((\w+),.*0x([0-9A-F]{8})\)")
P8 = 0x08
FORMATS = {P8: "P8", 0x20: "A8R8G8B8", 0x22: "DXT1", 0x24: "DXT3", 0x26: "DXT5"}


def level0_size(code: int, width: int, height: int) -> int | None:
    blocks = ((width + 3) // 4) * ((height + 3) // 4)
    return {P8: width * height, 0x20: width * height * 4, 0x22: blocks * 8, 0x24: blocks * 16, 0x26: blocks * 16}.get(code)


def entry_issues(entry: bytes, base: int, limit: int) -> list[str]:
    """What is wrong with one 124-byte entry of a resident pack whose data starts at `base` and ends at `limit`."""
    image_at, palette_at, image_size, palette_size = struct.unpack_from("<4I", entry, 0x30)
    level0, = struct.unpack_from("<I", entry, 0x40)
    width, height = struct.unpack_from("<HH", entry, 0x44)
    code = entry[0x4A]
    out = []
    if base + image_at + image_size > limit or base + palette_at + palette_size > limit:
        out.append("se sale de los datos")
    if image_at % DATA_ALIGN or (palette_size and palette_at % DATA_ALIGN):
        out.append(f"no esta a multiplo de {DATA_ALIGN}")
    wanted = level0_size(code, width, height)
    if wanted is None:
        out.append(f"formato 0x{code:02X} desconocido")
    elif wanted != level0:
        out.append(f"el nivel 0 mide {level0} y {width}x{height} {FORMATS[code]} pide {wanted}")
    if code == P8 and palette_size != 1024:
        out.append(f"paleta de {palette_size} bytes")
    if width & (width - 1) or height & (height - 1):
        out.append(f"{width}x{height} no son potencias de dos")
    return out


def check_packs(data: bytes, hashes: set[int]) -> tuple[list[str], list[str]]:
    """The texture packs of one unpacked file: (what they hold, what is wrong). Their textures' hashes go into `hashes`."""
    notes, problems = [], []
    for start, end in find_packs(data):
        name = pack_name(data, start, end)
        parts: dict[int, tuple[int, int]] = {}
        _collect(data, start, end, parts)
        formats: Counter[str] = Counter()
        if PACK_ENTRIES in parts and PACK_DATA in parts:
            entries_at, entries_size = parts[PACK_ENTRIES]
            data_at, data_size = parts[PACK_DATA]
            base = (data_at + DATA_ALIGN - 1) // DATA_ALIGN * DATA_ALIGN
            for at in range(entries_at, entries_at + entries_size // ENTRY_SIZE * ENTRY_SIZE, ENTRY_SIZE):
                entry = data[at: at + ENTRY_SIZE]
                key, = struct.unpack_from("<I", entry, 0x24)
                formats[FORMATS.get(entry[0x4A], f"0x{entry[0x4A]:02X}")] += 1
                problems += [f"{name} 0x{key:08X}: {issue}" for issue in entry_issues(entry, base, data_at + data_size)]
        try:
            textures = read_pack(data, start, end, "pc")[1]
        except TpkError as error:
            problems.append(f"{name}: {error}")
            continue
        hashes.update(t.hash for t in textures)
        problems += [f"{name} 0x{t.hash:08X}: {t.error}" for t in textures if t.error]
        notes.append(f"{name} {len(textures)} texturas" + (f" ({', '.join(f'{n} {f}' for f, n in formats.items())})" if formats else ""))
    return notes, problems


def wanted_icons(platform: str) -> set[int]:
    with open(GLYPHS_INC, encoding="utf-8") as handle:
        rows = [GLYPH_ROW.match(line) for line in handle]
    return {int(row.group(2), 16) for row in rows if row and row.group(1) == platform}


def files_of(hub: str) -> dict[str, str]:
    out = {}
    for root, _dirs, names in os.walk(hub):
        for name in names:
            if name.lower().endswith((".bun", ".lzc", ".bin")):
                path = os.path.join(root, name)
                out[os.path.relpath(path, hub).replace(os.sep, "/")] = path
    return out


def read(path: str) -> bytes:
    with open(path, "rb") as handle:
        return handle.read()


def screens(path: str) -> dict[str, tuple[int, bytes]]:
    try:
        return screens_of(unpack_if_needed(read(path)))
    except PortError:
        return {}   # a streamed pack: no chunks from its first byte on, and no screens


def check_hub(hub: str, platform: str) -> list[str]:
    files = files_of(hub)
    if not files:
        return [f"{hub}: no hay ficheros de hub"]
    problems: list[str] = []
    hashes: set[int] = set()
    for name, path in sorted(files.items()):
        raw = read(path)
        found = [] if not is_jdlz(raw) or game_reads_cleanly(raw) else ["el lector JDLZ del juego no acaba en su final"]
        notes, issues = check_packs(unpack_if_needed(raw), hashes)
        found += issues
        print(f"  {name}: {'; '.join(notes) or 'sin packs de texturas'}")
        problems += [f"{name}: {issue}" for issue in found]
    problems += [f"icono 0x{icon:08X} en ningun pack del hub" for icon in sorted(wanted_icons(platform) - hashes)]
    return problems


def compare(hub: str, other: str) -> None:
    mine, theirs = files_of(hub), files_of(other)
    same = 0
    for name in sorted(mine.keys() & theirs.keys()):
        a, b = screens(mine[name]), screens(theirs[name])
        for screen in sorted(a.keys() & b.keys()):
            if a[screen] == b[screen]:
                same += 1
            else:
                print(f"  distinta: {name} {screen}")
    print(f"  {same} pantallas iguales en los dos hubs")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Comprueba un hub de consola ya construido, sin arrancar el juego.")
    parser.add_argument("hub", help="carpeta del hub (la que monta el launcher)")
    parser.add_argument("platform", choices=("ps2", "xbox"))
    parser.add_argument("--compare", metavar="HUB", help="otro hub: lista las pantallas que cambian entre los dos")
    args = parser.parse_args(argv)
    problems = check_hub(args.hub, args.platform)
    if args.compare:
        compare(args.hub, args.compare)
    for problem in problems:
        print("  MAL " + problem)
    print(f"{args.hub}: " + ("todo bien" if not problems else f"{len(problems)} problemas"))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
