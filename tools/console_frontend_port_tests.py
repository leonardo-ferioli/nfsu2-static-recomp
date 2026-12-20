#!/usr/bin/env python3
"""Checks console_frontend_port.py and jdlz.compress_stored against bundles this test writes: the real ones are the user's.

    python tools/console_frontend_port_tests.py
"""

from __future__ import annotations

import struct
import sys

sys.path.insert(0, __file__.rsplit("tools", 1)[0] + "tools")

from console_frontend_port import ALIGN, build_hybrid, chunks, pack_path, packs_with_another_hash, screens_of  # noqa: E402
from jdlz import compress_stored, decompress  # noqa: E402

FAILURES: list[str] = []


def check(what: str, got, want) -> None:
    if got != want:
        FAILURES.append(f"{what}: {got!r} != {want!r}")


def chunk(chunk_id: int, payload: bytes) -> bytes:
    return struct.pack("<II", chunk_id, len(payload)) + payload


def screen(name: str, body: bytes) -> bytes:
    """A screen chunk stored plain (no JDLZ), which the port must read as well: four bytes of hash, then the package."""
    package = b"FEn\xe7" + bytes(4) + b"PkHd" + bytes(24) + name.encode() + b"\x00" + body
    return chunk(0x00030210, b"\x11\x22\x33\x44" + package)


def pad_to(data: bytes, alignment: int) -> bytes:
    """A padding chunk so that the next chunk's payload starts aligned."""
    gap = (-(len(data) + 8)) % alignment
    if gap and gap < 8:
        gap += alignment
    return data + (chunk(0, bytes(gap - 8)) if gap else b"")


def main() -> int:
    # ---- JDLZ, stored: every length a reader could stumble on
    for size in (0, 1, 7, 8, 9, 16, 17, 1000):
        data = bytes((i * 37) & 0xFF for i in range(size))
        check(f"jdlz guardado de {size} bytes", decompress(compress_stored(data)), data)
    packed = compress_stored(b"x" * 100)
    check("tamano empaquetado en la cabecera", struct.unpack_from("<I", packed, 12)[0], len(packed))

    # ---- a PC bundle: two screens (one only the PC has), geometry and a texture pack aligned to 128 inside
    pc = b""
    pc += screen("UI_Main.fng", b"layout de PC")
    pc += screen("UI_PC_LAN.fng", b"solo PC")
    pc = pad_to(pc, ALIGN)
    geometry_at = len(pc) + 8
    pc += chunk(0x80134000, b"geometria de PC" * 3)
    pc = pad_to(pc, ALIGN)
    textures_at = len(pc) + 8
    pc += chunk(0xB3300000, b"texturas de PC" * 10)

    # ---- a console bundle: its own UI_Main, a screen only it has, and its own geometry and textures
    console = screen("UI_Main.fng", b"layout de consola, mas largo que el del PC") + screen("UI_OLX_MAIN.fng", b"Xbox Live")
    console += chunk(0x80134000, b"geometria de consola") + chunk(0xB3300000, b"texturas de consola")

    hybrid, report = build_hybrid(pc, console, "prueba")
    screens = screens_of(hybrid)
    check("UI_Main es la de consola", b"layout de consola" in screens["UI_MAIN.FNG"][1], True)
    check("la pantalla solo de PC se conserva", "UI_PC_LAN.FNG" in screens, True)
    check("la pantalla solo de consola se queda fuera", "UI_OLX_MAIN.FNG" in screens, False)
    check("informe: sustituidas", report.replaced, 1)
    check("informe: solo PC", report.kept_pc_only, ["UI_PC_LAN.FNG"])
    check("informe: fuera", report.left_out, ["UI_OLX_MAIN.FNG"])

    others = [(cid, pos, payload) for cid, pos, payload in chunks(hybrid) if cid not in (0, 0x00030210, 0x00030203)]
    check("geometria y texturas son las del PC", [payload for _, _, payload in others],
          [b"geometria de PC" * 3, b"texturas de PC" * 10])
    # The console screen is longer than the PC's, so everything after it moved: it must have moved by whole 128-byte steps.
    check("la geometria conserva su posicion modulo 128", (others[0][1] + 8) % ALIGN, geometry_at % ALIGN)
    check("las texturas conservan su posicion modulo 128", (others[1][1] + 8) % ALIGN, textures_at % ALIGN)

    # ---- texture packs: matched by their .tpk path, the console's own pack added after the PC's own
    def pack(name: str, path: str, body: bytes) -> bytes:
        header = struct.pack("<I", 0) + name.encode().ljust(0x1C, b"\x00") + path.encode().ljust(0x40, b"\x00") + bytes(4)
        return chunk(0xB3310000, chunk(0x33310001, header)) + body

    pc_bundle = b""
    pc_bundle += screen("UI_Main.fng", b"PC")
    pc_bundle = pad_to(pc_bundle, ALIGN)
    pc_bundle += chunk(0xB3300000, pack("GLOBAL", "Global\\GlobalTextures.tpk", b"comun PC"))
    pc_bundle = pad_to(pc_bundle, ALIGN)
    pc_bundle += chunk(0xB3300000, pack("GLOBAL", "Global\\GlobalTexturesPC.tpk", b"teclas PC"))
    pc_bundle += screen("UI_Other.fng", b"PC")
    console_bundle = screen("UI_Main.fng", b"consola")
    console_bundle += chunk(0xB3300000, pack("GLOBAL", "Global\\GlobalTextures.tpk", b"comun consola"))
    console_bundle += chunk(0xB3300000, pack("GLOBAL", "Global\\GlobalTexturesXBOX.tpk", b"glifos Xbox"))

    calls = []

    def fake_builder(pc_pack, console_pack, platform, base_mod):
        calls.append((pc_pack is not None, console_pack.endswith(b"glifos Xbox"), platform, base_mod))
        return (b"convertido:" + console_pack[-14:]).ljust(64, b"\x00")

    original_common = next(pos for cid, pos, pl in chunks(pc_bundle) if cid == 0xB3300000 and b"comun PC" in pl)
    hybrid, report = build_hybrid(pc_bundle, console_bundle, "packs", fake_builder, "xbox")
    check("el comun se reconstruye y el de consola se anade", (report.packs_rebuilt, report.packs_added),
          (["GLOBAL\\GLOBALTEXTURES.TPK"], ["GLOBAL\\GLOBALTEXTURESXBOX.TPK"]))
    check("el pack propio del PC se conserva", report.packs_kept, ["GLOBAL\\GLOBALTEXTURESPC.TPK"])
    check("el constructor recibe la plataforma", {c[2] for c in calls}, {"xbox"})
    check("el comun recibe su base_mod original", calls[0], (True, False, "xbox", (original_common + 8) % ALIGN))
    check("el anadido no tiene pareja de PC y va alineado a 128", calls[1], (False, True, "xbox", 0))
    packs_out = [(pos, pl) for cid, pos, pl in chunks(hybrid) if cid == 0xB3300000]
    check("tres packs: comun, el del PC y el de consola, en ese orden",
          [pl.startswith(b"convertido") or b"teclas PC" in pl for _, pl in packs_out], [True, True, True])
    check("el anadido va justo detras del del PC", b"teclas PC" in packs_out[1][1] and packs_out[2][1].startswith(b"convertido"), True)
    check("el anadido empieza alineado a 128", (packs_out[2][0] + 8) % ALIGN, 0)
    check("las pantallas siguen despues", "UI_OTHER.FNG" in screens_of(hybrid), True)

    # ---- the other console's own packs (its button icons), for a pad of that console: added with their own platform; a pack the PC or
    # this console has (the common one) is not taken from it
    ps2_bundle = chunk(0xB3300000, pack("GLOBAL", "Global\\GlobalTextures.tpk", b"comun PS2"))
    ps2_bundle += chunk(0xB3300000, pack("GLOBAL", "Global\\GlobalTexturesPSX2.tpk", b"glifos PS2"))
    guest = {pack_path(pl): (pl, "ps2") for cid, _, pl in chunks(ps2_bundle) if cid == 0xB3300000}
    calls.clear()
    hybrid, report = build_hybrid(pc_bundle, console_bundle, "packs", fake_builder, "xbox", guest)
    check("se anaden los glifos de las dos consolas", report.packs_added,
          ["GLOBAL\\GLOBALTEXTURESXBOX.TPK", "GLOBAL\\GLOBALTEXTURESPSX2.TPK (ps2)"])
    check("cada pack anadido con su plataforma", [c[2] for c in calls if not c[0]], ["xbox", "ps2"])
    check("el comun de la otra consola no entra", sum(1 for c in calls if c[0]), 1)
    packs_out = [(pos, pl) for cid, pos, pl in chunks(hybrid) if cid == 0xB3300000]
    check("cuatro packs", len(packs_out), 4)
    check("el de la otra consola tambien alineado a 128", (packs_out[3][0] + 8) % ALIGN, 0)
    _, report = build_hybrid(pc_bundle, console_bundle, "packs", None, "xbox", guest)
    check("sin constructor de texturas no se anade nada", report.packs_added, [])

    # ---- a pack the hub makes (the pad drawings): built from the PC's own pack (its header copied) and placed after the console's
    shells = []

    def made(shell, base_mod):
        shells.append((b"teclas PC" in shell, base_mod))
        return b"mandos".ljust(64, b"\x00")

    hybrid, report = build_hybrid(pc_bundle, console_bundle, "packs", fake_builder, "xbox", None, {"Global\\ConsolePads.tpk": made})
    check("el pack del hub se anade", report.packs_added[-1], "GLOBAL\\CONSOLEPADS.TPK (del hub)")
    check("parte del pack propio del PC y va alineado", shells, [(True, 0)])
    packs_out = [(pos, pl) for cid, pos, pl in chunks(hybrid) if cid == 0xB3300000]
    check("va el ultimo de los anadidos, alineado a 128", (packs_out[-1][1][:6], (packs_out[-1][0] + 8) % ALIGN), (b"mandos", 0))

    # ---- a pack's data header names the pack (its hash again): one left with another pack's hash is reported
    def whole_pack(path: str, header_hash: int, data_hash: int | None) -> bytes:
        header = bytes(0x20) + path.encode().ljust(0x40, b"\x00") + struct.pack("<I", header_hash) + bytes(0x18)
        data = b"" if data_hash is None else chunk(0x33320001, bytes(0x0C) + struct.pack("<I", data_hash) + bytes(8))
        return chunk(0xB3300000, chunk(0xB3310000, chunk(0x33310001, header)) + chunk(0xB3320000, data))

    good = whole_pack("Global\\Own.tpk", 0x11111111, 0x11111111)
    check("un pack con su hash en los datos esta bien", packs_with_another_hash(chunk(0, bytes(8)) + good), [])
    check("uno con el hash de otro se senala", packs_with_another_hash(good + whole_pack("Global\\Pads.tpk", 0x22222222, 0x11111111)),
          ["Global\\Pads.tpk"])
    check("uno sin cabecera de datos se senala", packs_with_another_hash(whole_pack("Global\\Bare.tpk", 0x33333333, None)), ["Global\\Bare.tpk"])

    if FAILURES:
        print("FALLOS:")
        for failure in FAILURES:
            print(f"  - {failure}")
        return 1
    print("console_frontend_port: todas las comprobaciones pasan (jdlz guardado, sustitucion, solo PC, solo consola, alineacion)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
