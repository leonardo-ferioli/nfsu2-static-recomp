#!/usr/bin/env python3
"""Checks console_frontend_port.py and jdlz.compress_stored against bundles this test writes: the real ones are the user's.

    python tools/console_frontend_port_tests.py
"""

from __future__ import annotations

import struct
import sys

sys.path.insert(0, __file__.rsplit("tools", 1)[0] + "tools")

from console_frontend_port import ALIGN, build_hybrid, chunks, screens_of  # noqa: E402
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

    if FAILURES:
        print("FALLOS:")
        for failure in FAILURES:
            print(f"  - {failure}")
        return 1
    print("console_frontend_port: todas las comprobaciones pasan (jdlz guardado, sustitucion, solo PC, solo consola, alineacion)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
