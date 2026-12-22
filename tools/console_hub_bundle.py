"""The console hub's own bundles for the menus: the consoles' screens and button icons, for the module to hold, the game's files left as they are.

    python tools/console_hub_bundle.py "<PC game folder>" "console hubs/xbox"

Reads a hub folder as tools/console_frontend_port.py builds it (the PC's bundles with the console's screens in them) and writes into its
CONSOLEHUB folder:

  Screens_<console>.bun   every screen of the hub's GLOBALB and FrontB that differs from the PC's, each as a plain 0x00030203 chunk under
                          its own name. The module keeps them in memory of its own and hands the
                          front end the console's package when it looks one up by name (mods_console_hub.cpp, find_package), so the game
                          loads its own files, at their own sizes, whatever the profile.
  Race_<console>.bun      the same for the race bundles (InGameCommon, InGameRace, InGameDrag, InGameDrift, InGamePerformanceTuning:
                          the HUD, the pause menu, the results). InGameFreeRoam only has HUD_SingleRace again. Apart from the menus'
                          because something else can own a race's HUD (the touch HUD is built on the PC's).
  Glyphs_<console>.bun    the console's button icons (Global\\GlobalTextures<XBOX|PSX2>.tpk out of the hub's GLOBALB), which the PC has not:
                          one texture pack, loaded through the game's chunk loader.

The console is read off the hub's CONSOLEHUB\\Loading_<console>.bun. Nothing here goes into the repository: the output is the user's data."""
from __future__ import annotations

import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from console_frontend_port import ALIGN, PADDING, TEXTURE_PACK, chunks, pack_path, packs_with_another_hash  # noqa: E402
from ea_huff import decompress as huff_decompress, is_huff  # noqa: E402
from jdlz import decompress, is_jdlz, unpack_if_needed  # noqa: E402

PLAIN_SCREEN = 0x00030203
PACKED_SCREEN = 0x00030210
GLYPH_PACKS = {"xbox": "GLOBAL\\GLOBALTEXTURESXBOX.TPK", "ps2": "GLOBAL\\GLOBALTEXTURESPSX2.TPK"}
MENU_BUNDLES = [("GLOBAL", "GlobalB.lzc"), ("FRONTEND", "FrontB.lzc")]
HUD_BUNDLES = [("GLOBAL", "InGameCommon.lzc"), ("GLOBAL", "InGameRace.bun"), ("GLOBAL", "InGameDrag.bun"), ("GLOBAL", "InGameDrift.bun"),
               ("GLOBAL", "InGamePerformanceTuning.bun")]


class BundleError(Exception):
    pass


def package_of(chunk_id: int, payload: bytes) -> bytes | None:
    """A screen chunk's package, unpacked: what a 0x00030203 chunk holds as it is and a 0x00030210 one holds after its hash, packed."""
    if chunk_id == PLAIN_SCREEN:
        return payload
    if chunk_id != PACKED_SCREEN:
        return None
    if is_jdlz(payload, 4):
        return decompress(payload, 4)
    if is_huff(payload, 4):
        return huff_decompress(payload, 4)
    return None


def package_name(package: bytes) -> str | None:
    """The name a package carries (its PkHd, at +0x28), which the game hashes to find it and to pick its class."""
    if len(package) < 0x30 or package[0:4] != b"FEn\xe7" or package[8:12] != b"PkHd":
        return None
    end = package.find(b"\0", 0x28)
    return package[0x28:end].decode("latin-1") if end > 0x28 else None


def packages_of(bundle: bytes) -> dict[str, bytes]:
    out: dict[str, bytes] = {}
    for chunk_id, _position, payload in chunks(bundle):
        package = package_of(chunk_id, payload)
        name = package_name(package) if package else None
        if name:
            out[name.upper()] = package
    return out


def screens_bundle(pc_bundles: list[bytes], hub_bundles: list[bytes]) -> tuple[bytes, list[str], int]:
    """The hub's screens that differ from the PC's, as plain chunks one after another (each padded to four bytes). Returns the bundle,
    the names, and how many of the hub's screens were the PC's own. A name two bundles carry (the game has GenericDialog.fng in GLOBALB
    and in FrontB) goes once, the first bundle's: the module holds one package per name, and the two must then be the same."""
    out = bytearray()
    taken: dict[str, bytes] = {}
    same = 0
    for pc, hub in zip(pc_bundles, hub_bundles):
        mine = packages_of(pc)
        for name, package in packages_of(hub).items():
            if mine.get(name) == package:
                same += 1
                continue
            if name in taken:
                if taken[name] != package:
                    raise BundleError(f"{name} esta en dos bundles con distinto contenido")
                continue
            body = package + bytes(-len(package) % 4)
            out += struct.pack("<II", PLAIN_SCREEN, len(body)) + body
            taken[name] = package
    return bytes(out), list(taken), same


def pack_bundle(bundle: bytes, path: str) -> bytes:
    """One texture pack of a bundle, by its .tpk path, as a bundle of its own: the pack where its data keeps its place modulo 128."""
    for chunk_id, position, payload in chunks(bundle):
        if chunk_id == TEXTURE_PACK and (pack_path(payload) or "").upper() == path:
            want = (position + 8) % ALIGN
            lead = (want - 8) % ALIGN
            if 0 < lead < 8:
                lead += ALIGN
            out = bytearray()
            if lead:
                out += struct.pack("<II", PADDING, lead - 8) + bytes(lead - 8)
            out += struct.pack("<II", TEXTURE_PACK, len(payload)) + payload
            return bytes(out)
    raise BundleError(f"el bundle no tiene el pack {path}")


def read(folder: str, sub: str, name: str) -> bytes | None:
    """A bundle of a game or hub folder, unpacked, whatever the case of its name."""
    directory = next((os.path.join(folder, d) for d in os.listdir(folder) if d.upper() == sub.upper()), None)
    if directory is None:
        return None
    path = next((os.path.join(directory, f) for f in os.listdir(directory) if f.upper() == name.upper()), None)
    if path is None:
        return None
    with open(path, "rb") as handle:
        return unpack_if_needed(handle.read())


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Los bundles propios del hub de consola: pantallas e iconos.")
    parser.add_argument("pc", help="carpeta del juego de PC")
    parser.add_argument("hub", help="carpeta del hub (console hubs/xbox o console hubs/playstation)")
    args = parser.parse_args(argv)
    own = os.path.join(args.hub, "CONSOLEHUB")
    found = [c for c in GLYPH_PACKS if os.path.exists(os.path.join(own, f"Loading_{c}.bun"))]
    if len(found) != 1:
        print(f"{args.hub}: se esperaba un CONSOLEHUB/Loading_<consola>.bun y hay {found}", file=sys.stderr)
        return 2
    console = found[0]
    built = []
    try:
        for label, bundles in ((f"Screens_{console}.bun", MENU_BUNDLES), (f"Race_{console}.bun", HUD_BUNDLES)):
            pcs, hubs = [], []
            for sub, name in bundles:
                pc, hub = read(args.pc, sub, name), read(args.hub, sub, name)
                if pc is None or hub is None:
                    print(f"falta {sub}/{name} en {'el juego' if pc is None else 'el hub'}", file=sys.stderr)
                    return 2
                pcs.append(pc)
                hubs.append(hub)
            screens, names, same = screens_bundle(pcs, hubs)
            built.append((label, screens, f"{len(names)} pantallas ({len(screens):,} B; {same} mas son las del PC y no van)"))
            if bundles is MENU_BUNDLES:
                glyphs = pack_bundle(hubs[0], GLYPH_PACKS[console])
    except BundleError as exc:
        print(f"no se puede construir: {exc}", file=sys.stderr)
        return 2
    if packs_with_another_hash(glyphs):
        print("el pack de iconos lleva otro hash en su cabecera de datos", file=sys.stderr)
        return 2
    built.append((f"Glyphs_{console}.bun", glyphs, f"{len(glyphs):,} B"))
    for name, data, _what in built:
        with open(os.path.join(own, name), "wb") as handle:
            handle.write(data)
    print(f"{own}: " + ", ".join(f"{name} {what}" for name, _data, what in built))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
