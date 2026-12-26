#!/usr/bin/env python3
"""Lists the screens a frontend bundle holds: the hubs, the menus, their submenus and the race overlays.

A bundle (FRONTEND\\FRONTB.LZC, GLOBAL\\GLOBALB.BUN, GLOBAL\\INGAME*.BUN) is a stream of chunks, each an id and a size.
The screens are the chunks of id 0x00030210: four bytes of hash and then a JDLZ stream which unpacks to one FNG
package, whose header gives the screen's name (UI_CareerCrib.fng), the path it was built from
(Global\\FEng_Screens\\Stripped\\...) and the textures and fonts it draws with.

    python tools/console_frontend.py "assets console/ps2/FRONTEND/FRONTB.LZC"
    python tools/console_frontend.py --disc "<disc>.iso" --names-from "<PC game folder>" --bundles "GLOBAL\\INGAME*"
    python tools/console_frontend.py --resources "assets console/xbox/GLOBAL/INGAMERACE.BUN"

The header's own layout is not fully mapped, so the name is read as the first path ending in .fng after the package
header; a package whose name cannot be read is reported as unnamed rather than guessed at. The smallest packages are
HUFF instead of JDLZ, read with tools/ea_huff.py.
"""

from __future__ import annotations

import argparse
import fnmatch
import os
import re
import struct
import sys
from dataclasses import dataclass, field

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from ea_huff import HuffError, is_huff  # noqa: E402
from ea_huff import decompress as huff_decompress  # noqa: E402
from jdlz import JdlzError, decompress, is_jdlz  # noqa: E402

SCREEN_CHUNK = 0x00030210          # one FNG package: a screen
TEXTURE_PACK_CHUNK = 0xB3300000    # the bundle's textures
FNG_MAGIC = b"FEn\xe7"
NAME_RE = re.compile(rb"([A-Za-z0-9_\-\\\. ]{3,120}\.fng)\x00")
RESOURCE_RE = re.compile(rb"([A-Za-z0-9_\-\. ]{3,80}\.(?:tga|ffn|dds))\x00", re.IGNORECASE)


@dataclass
class Screen:
    name: str
    path: str
    packed: int
    unpacked: int
    resources: list[str] = field(default_factory=list)


@dataclass
class Bundle:
    source: str
    screens: list[Screen] = field(default_factory=list)
    chunks: dict[int, tuple[int, int]] = field(default_factory=dict)   # id -> (count, total bytes)


def read_screen(body: bytes) -> Screen:
    """One 0x00030210 chunk: a hash, then the packed package."""
    if is_huff(body, 4):
        # The smallest packages are Huffman-coded instead of JDLZ, read with the PC game's own decoder (tools/ea_huff.py).
        try:
            package = huff_decompress(body, 4)
        except HuffError as exc:
            raise JdlzError(f"HUFF: {exc}") from exc
    else:
        inner = body[4:] if is_jdlz(body, 4) else body
        package = decompress(inner) if is_jdlz(inner) else inner
    if not package.startswith(FNG_MAGIC):
        raise JdlzError("el paquete no empieza por FEn")
    names = NAME_RE.findall(package[:4096])
    name = path = ""
    if names:
        # The short name comes first, then the path it was built from; both end in .fng.
        plain = [n.decode("latin1") for n in names]
        name = os.path.basename(plain[0].replace("\\", "/"))
        path = next((p for p in plain if "\\" in p), plain[0])
    seen: dict[str, None] = {}
    for resource in RESOURCE_RE.findall(package):
        seen.setdefault(resource.decode("latin1"), None)
    return Screen(name, path, len(body), len(package), list(seen))


def read_bundle(data: bytes, source: str) -> Bundle:
    """Walks a bundle's chunks and reads every screen in it."""
    data = decompress(data) if is_jdlz(data) else data
    bundle = Bundle(source)
    position = 0
    while position + 8 <= len(data):
        chunk_id, size = struct.unpack_from("<II", data, position)
        if size <= 0 or position + 8 + size > len(data):
            position += 8
            continue
        count, total = bundle.chunks.get(chunk_id, (0, 0))
        bundle.chunks[chunk_id] = (count + 1, total + size)
        if chunk_id == SCREEN_CHUNK:
            try:
                bundle.screens.append(read_screen(data[position + 8 : position + 8 + size]))
            except (JdlzError, IndexError, struct.error) as exc:
                bundle.screens.append(Screen("", f"(ilegible: {exc})", size, 0))
        position += 8 + size
    return bundle


def report(bundle: Bundle, show_resources: bool) -> None:
    named = [s for s in bundle.screens if s.name]
    unread = len(bundle.screens) - len(named)
    print(f"\n=== {bundle.source}")
    print(f"    {len(bundle.screens)} pantallas"
          + (f" ({unread} sin leer)" if unread else "")
          + f", {sum(s.unpacked for s in bundle.screens):,} bytes de paquetes")
    textures = bundle.chunks.get(TEXTURE_PACK_CHUNK)
    if textures:
        print(f"    texturas del paquete: {textures[1]:,} bytes")
    for screen in sorted(bundle.screens, key=lambda s: s.name.upper()):
        if not screen.name:
            print(f"      {screen.path:<44s} {screen.packed:8,} B empaquetados")
            continue
        print(f"      {screen.name:<44s} {screen.unpacked:8,} B  {len(screen.resources):3d} recursos")
        if show_resources:
            for resource in screen.resources:
                print(f"          {resource}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Lista las pantallas de un bundle del frontend.")
    parser.add_argument("bundles", nargs="*", help="ficheros de bundle ya extraidos")
    parser.add_argument("--disc", help="leer los bundles directamente de una imagen de disco")
    parser.add_argument("--names-from", metavar="CARPETA", help="instalacion de PC de la que sacar los nombres del disco")
    parser.add_argument("--only", nargs="*", default=["*.BUN", "*.LZC"], help="con --disc, patrones de nombre")
    parser.add_argument("--resources", action="store_true", help="listar tambien las texturas y fuentes de cada pantalla")
    args = parser.parse_args(argv)

    bundles: list[tuple[str, bytes]] = []
    for path in args.bundles:
        with open(path, "rb") as handle:
            bundles.append((path, handle.read()))
    if args.disc:
        from console_zdir import Zdir   # only needed for this path

        zdir = Zdir.open(args.disc)
        if args.names_from:
            zdir.name_from_install(args.names_from)
        for asset in zdir.assets:
            label = asset.label.upper()
            if any(fnmatch.fnmatch(label, p.upper().replace("/", "\\")) for p in args.only):
                bundles.append((f"{os.path.basename(args.disc)}:{asset.label}", zdir.read(asset)))

    if not bundles:
        parser.error("no hay bundles que leer: pasa ficheros o --disc")

    total = 0
    for source, data in bundles:
        try:
            bundle = read_bundle(data, source)
        except JdlzError as exc:
            print(f"\n=== {source}\n    no se puede leer: {exc}")
            continue
        report(bundle, args.resources)
        total += len(bundle.screens)
    print(f"\ntotal: {total} pantallas en {len(bundles)} bundles")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
