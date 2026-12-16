#!/usr/bin/env python3
"""Builds the console versions' front end for the PC game: the PC bundles with their screens swapped for the console's.

What the discs show, and why this is enough to see the console hubs as they are (CONTROLS.md and the screen inventory have the details):

  - Every screen of the console versions exists in the PC build under the same name; what makes the console menus and race HUDs look
    like the console's is the screens themselves (the FNG packages: layout, prompts, which pieces of art they use).
  - The art is the PC's: of the front end's 464 textures, 463 are byte for byte the same on the Xbox disc, the race HUD packs are the same
    in full, and every texture a console screen asks for is in the PC build's packs (the 19 it lacks, the PC's own screens ask for too).
  - What is not the screens is platform-built and stays the PC's: the texture packs (whose per-platform records the PC engine reads) and
    the front end's 3D geometry (chunk 0x80134000, "Global\\Pipeline\\PC\\eLabFrontEnd.bin").

So a bundle here is the PC bundle, chunk for chunk, with each screen (chunks 0x00030210 and 0x00030203) replaced by the console screen of the
same name. A screen only the PC has (LAN, PC controller) is kept, since the PC code asks for it; a screen only the console has (Xbox Live)
is left out, since nothing on the PC asks for it. Every other chunk keeps its position modulo 128, which the texture packs' inner padding is
computed against, by padding chunks (id 0, which the game skips; its own bundles are full of them). A .lzc comes out JDLZ-packed, a .bun raw.

    python tools/console_frontend_port.py "<PC game folder>" "assets console/xbox" "console hubs/xbox" --glifos-de "assets console/ps2" ps2

The output is built from the discs' data: it stays out of the repository.
"""

from __future__ import annotations

import argparse
import os
import re
import struct
import sys
from dataclasses import dataclass, field
from typing import Callable

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from ea_huff import decompress as huff_decompress, is_huff  # noqa: E402
from jdlz import compress, decompress, is_jdlz, unpack_if_needed  # noqa: E402

SCREEN_CHUNKS = (0x00030210, 0x00030203)
TEXTURE_PACK = 0xB3300000
PADDING = 0x00000000
ALIGN = 0x80

# Files that are one streamed texture pack each (0x33310003): rebuilt whole by tools/console_tpk_pc.py when it is there.
# DYNTEX holds the pad drawings of the Controls screen; LanguageTextures the art with words in it.
STREAMED = ["GLOBAL/DYNTEX.BIN", "LANGUAGES/LanguageTextures.bin"]

# The PC files that hold screens, as the PC install names them. Both the .bun and the .lzc of a bundle are built: which one the game reads
# is the game's business.
BUNDLES = [
    "FRONTEND/FrontB.lzc",
    "GLOBAL/GLOBALB.BUN",
    "GLOBAL/GlobalB.lzc",
    "GLOBAL/InGameCommon.bun",
    "GLOBAL/InGameCommon.lzc",
    "GLOBAL/InGameRace.bun",
    "GLOBAL/InGameDrag.bun",
    "GLOBAL/InGameDrift.bun",
    "GLOBAL/InGamePerformanceTuning.bun",
]

NAME_RE = re.compile(rb"([A-Za-z0-9_\-\. ]{3,80}\.fng)\x00")


class PortError(Exception):
    pass


@dataclass
class Report:
    bundle: str
    replaced: int = 0
    kept_pc_only: list[str] = field(default_factory=list)
    left_out: list[str] = field(default_factory=list)
    packs_rebuilt: list[str] = field(default_factory=list)   # texture packs with the console's textures in the PC's format
    packs_kept: list[str] = field(default_factory=list)      # PC packs the console has no pack of the same path for
    packs_added: list[str] = field(default_factory=list)     # packs only the console has (its button icons), added in the PC's format
    pc_size: int = 0
    out_size: int = 0


def chunks(data: bytes):
    """Top-level chunks: (id, position of the header, payload)."""
    position = 0
    while position + 8 <= len(data):
        chunk_id, size = struct.unpack_from("<II", data, position)
        if position + 8 + size > len(data):
            raise PortError(f"un chunk en {position:#x} se sale del bundle")
        yield chunk_id, position, data[position + 8 : position + 8 + size]
        position += 8 + size


def screen_name(chunk_id: int, payload: bytes) -> str | None:
    """The .fng name a screen chunk holds, whichever way it is stored: plain, or a hash then JDLZ or HUFF."""
    if chunk_id == 0x00030203:
        package = payload
    elif is_huff(payload, 4):
        package = huff_decompress(payload, 4)
    elif is_jdlz(payload, 4):
        package = decompress(payload, 4)
    else:
        package = payload
    match = NAME_RE.search(package[:512])
    return match.group(1).decode("latin1").upper() if match else None


def screens_of(data: bytes) -> dict[str, tuple[int, bytes]]:
    out: dict[str, tuple[int, bytes]] = {}
    for chunk_id, _position, payload in chunks(data):
        if chunk_id in SCREEN_CHUNKS:
            name = screen_name(chunk_id, payload)
            if name:
                out[name] = (chunk_id, payload)
    return out


def pack_path(payload: bytes) -> str | None:
    """A texture pack's identity: the .tpk path in its header (0x33310001, inside 0xB3310000), from byte 0x20.

    Not its name (from byte 4): one bundle holds several packs with the same name, e.g. GLOBALB's "GLOBAL" is both
    Global\\GlobalTextures.tpk, which every platform has, and the platform's own Global\\GlobalTexturesPC.tpk,
    ...XBOX.tpk or ...PSX2.tpk, where the button icons are.
    """
    try:
        for chunk_id, _position, inner in chunks(payload):
            if chunk_id != 0xB3310000:
                continue
            for sub_id, _sub_position, header in chunks(inner):
                if sub_id == 0x33310001:
                    return header[0x20:0x60].split(b"\x00")[0].decode("latin1").upper() or None
    except PortError:
        pass   # not a pack this reader understands: it has no path, and is copied as it is
    return None


def packs_of(data: bytes) -> dict[str, bytes]:
    out: dict[str, bytes] = {}
    for chunk_id, _position, payload in chunks(data):
        if chunk_id == TEXTURE_PACK:
            path = pack_path(payload)
            if path:
                out[path] = payload
    return out


# Builds a texture pack in the PC's format (tools/console_tpk_pc.py): (pc_pack, console_pack, platform, base_mod) -> pack, where
# base_mod is where the new pack's payload will sit, modulo 128. pc_pack is None for a pack only the console has (its button icons).
PackBuilder = Callable[[bytes | None, bytes, str, int], bytes]


PADS_PATH = "Global\\ConsolePads.tpk"           # the hub's own resident pack: the consoles' pad drawings, out of DYNTEX
PAD_DRAWING_PREFIXES = ("LOADING_CONTROLLER", "01_WHEEL", "02_WHEEL", "03_WHEEL", "04_WHEEL", "05_WHEEL", "06_GTFORCE_WHEEL")


def pad_drawings_pack(console_dyntex: bytes, platform: str, shell: bytes, base_mod: int) -> bytes:
    """A pack in the PC's format with the pad drawings of a console's DYNTEX (the loading screen's and the Controls screen's: each
    console's pad, by language and with the alternate guide lines, and the wheels), to be resident in GLOBALB. The game streams DYNTEX
    only for what its own code asks; the PC asks for none of these, so the hub keeps them in a pack of its own, named and hashed
    (by its path, as every pack is) so it is no other. `shell` is any PC pack payload: its header is copied and renamed."""
    from console_tpk import PACK_HEADER, find_packs, name_hash, read_pack
    from console_tpk_pc import build_pack, raw_textures, to_pc
    start, end = find_packs(console_dyntex)[0]
    names = {t.hash: t.tpk_name.upper() for t in read_pack(console_dyntex, start, end, platform)[1]}
    wanted = [raw for raw in raw_textures(console_dyntex, start, end)
              if names.get(raw.key, "").startswith(PAD_DRAWING_PREFIXES)]
    if not wanted:
        raise PortError("el DYNTEX de consola no tiene dibujos de mando")
    renamed = bytearray(shell)
    at = renamed.find(struct.pack("<I", PACK_HEADER))
    if at < 0:
        raise PortError("el pack de muestra no tiene cabecera")
    header = at + 8
    path = PADS_PATH.encode()
    renamed[header + 0x20: header + 0x60] = path.ljust(0x40, b"\0")
    struct.pack_into("<I", renamed, header + 0x60, name_hash(PADS_PATH))
    return build_pack(bytes(renamed), [to_pc(raw, platform) for raw in wanted], base_mod)


def build_hybrid(pc: bytes, console: bytes, bundle: str = "", pack_builder: PackBuilder | None = None,
                 platform: str = "", guest_packs: dict[str, tuple[bytes, str]] | None = None,
                 resident_packs: dict[str, Callable[[bytes, int], bytes]] | None = None) -> tuple[bytes, Report]:
    """The PC bundle with its screens replaced by the console's and, given a pack builder, its texture packs by the console's
    textures in the PC's format. Both bundles are taken unpacked. `guest_packs` are packs of another console's same bundle, by path,
    each with its platform: added like the console's own platform packs (the other console's button icons, for a pad of that console
    on this console's screens), unless the PC or this console has a pack of that path. `resident_packs` are packs the hub makes, by
    path: each is built from a PC pack (its header copied) and the position it goes to, and goes after the console's own."""
    report = Report(bundle, pc_size=len(pc))
    console_screens = screens_of(console)
    console_packs = packs_of(console) if pack_builder else {}
    pc_chunks = list(chunks(pc))
    pc_paths = [pack_path(p) for cid, _, p in pc_chunks if cid == TEXTURE_PACK]
    # Packs only the console has (its own Global\GlobalTextures<PLATFORM>.tpk, the button icons) go in whole, after the PC's own platform
    # pack (...PC.tpk), which stays for the PC-only screens; with no such pack, after the PC's last pack.
    console_only = [(path, console_packs[path], platform) for path in console_packs if path not in pc_paths]
    if pack_builder is not None:
        console_only += [(path, payload, guest) for path, (payload, guest) in (guest_packs or {}).items()
                         if path not in pc_paths and path not in console_packs]
    insert_after = next((p for p in pc_paths if p and p.endswith("PC.TPK")), pc_paths[-1] if pc_paths else None)
    used: set[str] = set()
    out = bytearray()

    def append(chunk_id: int, payload: bytes, want: int) -> None:
        pad = (want - (len(out) + 8)) % ALIGN
        if pad:
            if pad < 8:
                pad += ALIGN
            out.extend(struct.pack("<II", PADDING, pad - 8) + bytes(pad - 8))
        out.extend(struct.pack("<II", chunk_id, len(payload)) + payload)

    for chunk_id, position, payload in pc_chunks:
        if chunk_id == PADDING:
            continue   # padding is recomputed below
        if chunk_id in SCREEN_CHUNKS:
            name = screen_name(chunk_id, payload)
            if name and name in console_screens:
                chunk_id, payload = console_screens[name]
                used.add(name)
                report.replaced += 1
            else:
                report.kept_pc_only.append(name or "?")
        # Keep the chunk's payload where it was modulo ALIGN: the texture packs' inner padding counts on it.
        want = (position + 8) % ALIGN
        path = pack_path(payload) if chunk_id == TEXTURE_PACK else None
        if chunk_id == TEXTURE_PACK and pack_builder is not None:
            if path and path in console_packs:
                payload = pack_builder(payload, console_packs[path], platform, want)
                report.packs_rebuilt.append(path)
            else:
                report.packs_kept.append(path or "?")
        append(chunk_id, payload, want)
        if chunk_id == TEXTURE_PACK and pack_builder is not None and path == insert_after:
            pc_own = payload
            for only, its_payload, its_platform in console_only:
                append(TEXTURE_PACK, pack_builder(None, its_payload, its_platform, 0), 0)   # a new chunk: its payload starts 128-aligned
                report.packs_added.append(only if its_platform == platform else f"{only} ({its_platform})")
            for path_made, make in (resident_packs or {}).items():
                append(TEXTURE_PACK, make(pc_own, 0), 0)
                report.packs_added.append(f"{path_made.upper()} (del hub)")
    report.left_out = sorted(set(console_screens) - used)
    report.out_size = len(out)
    return bytes(out), report


def find(root: str, relative: str) -> str | None:
    """A file under `root`, whatever case its folders and name are in."""
    current = root
    for part in relative.split("/"):
        if not os.path.isdir(current):
            return None
        match = next((e for e in os.listdir(current) if e.upper() == part.upper()), None)
        if match is None:
            return None
        current = os.path.join(current, match)
    return current if os.path.isfile(current) else None


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Construye el frontend de consola para el juego de PC.")
    parser.add_argument("pc", help="carpeta del juego de PC")
    parser.add_argument("console", help="carpeta con los ficheros extraidos del disco de consola (assets console/<plataforma>)")
    parser.add_argument("out", help="carpeta de salida, que el launcher monta delante de la del juego")
    parser.add_argument("--platform", choices=("ps2", "xbox"), help="la consola del disco (por defecto, se deduce del nombre de la carpeta)")
    parser.add_argument("--solo-pantallas", action="store_true", help="no convertir texturas aunque tools/console_tpk_pc.py este disponible")
    parser.add_argument("--glifos-de", nargs=2, metavar=("CARPETA", "PLATAFORMA"),
                        help="la otra consola extraida y su plataforma: sus packs propios (los iconos de sus botones) se anaden tambien, para"
                             " que un mando de esa consola muestre los suyos en estas pantallas")
    args = parser.parse_args(argv)

    platform = args.platform or next((p for p in ("ps2", "xbox") if p in os.path.basename(os.path.normpath(args.console)).lower()), "")
    pack_builder = streamed_builder = None
    if not args.solo_pantallas:
        try:
            from console_tpk_pc import pc_pack_from_console, pc_streamed_from_console   # the textures in the PC's format
            pack_builder, streamed_builder = pc_pack_from_console, pc_streamed_from_console
        except ImportError:
            print("  tools/console_tpk_pc.py no esta: solo las pantallas, con las texturas del PC")
    if pack_builder is not None and not platform:
        parser.error("hace falta --platform ps2 o xbox para convertir las texturas")
    if args.glifos_de and args.glifos_de[1] not in ("ps2", "xbox"):
        parser.error("--glifos-de: la plataforma es ps2 o xbox")

    written = 0
    if streamed_builder is not None:
        for relative in STREAMED:
            pc_path, console_path = find(args.pc, relative), find(args.console, relative)
            if pc_path is None or console_path is None:
                print(f"  {relative}: falta en {'el PC' if pc_path is None else 'la consola'}, se omite")
                continue
            with open(pc_path, "rb") as handle:
                pc_file = handle.read()
            with open(console_path, "rb") as handle:
                console_file = handle.read()
            rebuilt = streamed_builder(pc_file, console_file, platform)
            target = os.path.join(args.out, *os.path.relpath(pc_path, args.pc).split(os.sep))
            os.makedirs(os.path.dirname(target), exist_ok=True)
            with open(target, "wb") as handle:
                handle.write(rebuilt)
            written += 1
            print(f"  {relative}: texturas de consola en formato PC, {len(rebuilt):,} B ({len(rebuilt) - len(pc_file):+,} frente al PC)")

    for relative in BUNDLES:
        pc_path = find(args.pc, relative)
        console_path = find(args.console, relative)
        if pc_path is None or console_path is None:
            print(f"  {relative}: falta en {'el PC' if pc_path is None else 'la consola'}, se omite")
            continue
        with open(pc_path, "rb") as handle:
            pc_packed = handle.read()
        with open(console_path, "rb") as handle:
            console_packed = handle.read()
        guest_packs = {}
        if args.glifos_de:
            guest_path = find(args.glifos_de[0], relative)
            if guest_path is not None:
                with open(guest_path, "rb") as handle:
                    guest_packs = {path: (payload, args.glifos_de[1]) for path, payload in packs_of(unpack_if_needed(handle.read())).items()}
        resident = {}
        if pack_builder is not None and relative.upper().startswith("GLOBAL/GLOBALB."):
            dyntex_path = find(args.console, "GLOBAL/DYNTEX.BIN")
            if dyntex_path is not None:
                with open(dyntex_path, "rb") as handle:
                    dyntex = handle.read()
                resident[PADS_PATH] = lambda shell, base_mod: pad_drawings_pack(dyntex, platform, shell, base_mod)
        try:
            hybrid, report = build_hybrid(unpack_if_needed(pc_packed), unpack_if_needed(console_packed), relative, pack_builder, platform,
                                          guest_packs, resident)
        except PortError as exc:
            print(f"  {relative}: no se puede construir: {exc}", file=sys.stderr)
            return 2
        # The game unpacks a .lzc in place, its packed stream at the end of the buffer the data fills from the front: the stream must be
        # smaller than the data, or the output overruns the input (a literals-only stream did, and the game crashed in its JDLZ reader).
        packed = compress(hybrid) if is_jdlz(pc_packed) else hybrid
        if is_jdlz(pc_packed) and len(packed) >= len(hybrid):
            print(f"  {relative}: empaquetado ({len(packed):,} B) no menor que los datos ({len(hybrid):,} B)", file=sys.stderr)
            return 2
        # Check what was written reads back as what was meant before trusting it.
        if unpack_if_needed(packed) != hybrid:
            print(f"  {relative}: lo escrito no se lee igual", file=sys.stderr)
            return 2
        target = os.path.join(args.out, *os.path.relpath(pc_path, args.pc).split(os.sep))
        os.makedirs(os.path.dirname(target), exist_ok=True)
        with open(target, "wb") as handle:
            handle.write(packed)
        written += 1
        growth = report.out_size - report.pc_size
        print(f"  {relative}: {report.replaced} pantallas de consola, {len(report.kept_pc_only)} solo de PC conservadas"
              f" ({', '.join(report.kept_pc_only[:4])}{'...' if len(report.kept_pc_only) > 4 else ''}),"
              f" {len(report.left_out)} solo de consola fuera"
              + (f"; packs de texturas de consola: {', '.join(report.packs_rebuilt) or 'ninguno'}" if pack_builder else "")
              + (f", anadidos: {', '.join(report.packs_added)}" if report.packs_added else "")
              + (f", del PC sin pareja: {', '.join(report.packs_kept)}" if report.packs_kept else "")
              + f"; {report.out_size:,} B ({growth:+,} frente al PC)")
    print(f"{written} bundles escritos en {args.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
