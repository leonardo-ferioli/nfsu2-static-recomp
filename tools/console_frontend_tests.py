#!/usr/bin/env python3
"""Checks the JDLZ decompressor and the frontend bundle reader against streams this test writes by hand.

There is no JDLZ compressor here, so the streams below are built bit by bit: a run of literals, a near reference and a
far one, which is every shape the format has. The bundle reader is then given a bundle whose package is not packed,
which is a shape it must also accept.

    python tools/console_frontend_tests.py
"""

from __future__ import annotations

import struct
import sys

sys.path.insert(0, __file__.rsplit("tools", 1)[0] + "tools")

from console_frontend import SCREEN_CHUNK, TEXTURE_PACK_CHUNK, read_bundle, read_screen  # noqa: E402
from jdlz import JdlzError, decompress, is_jdlz, unpacked_size  # noqa: E402

FAILURES: list[str] = []


def check(what: str, got, want) -> None:
    if got != want:
        FAILURES.append(f"{what}: {got!r} != {want!r}")


def stream(size: int, body: bytes) -> bytes:
    return b"JDLZ" + struct.pack("<I", 0x1002) + struct.pack("<II", size, len(body)) + body


def main() -> int:
    # Eight literals: one kind byte of zeros is enough, and the shape stream is never touched.
    literals = stream(8, bytes([0x00, 0x00]) + b"ABCDEFGH")
    check("ocho literales", decompress(literals), b"ABCDEFGH")
    check("tamano de la cabecera", unpacked_size(literals), 8)

    # Eight literals then a near reference of three bytes seventeen... no: eight back, which is a near one.
    # The kind stream is refilled right after the eighth literal, so its second byte comes before the reference.
    near = stream(11, bytes([0x00, 0x01]) + b"ABCDEFGH" + bytes([0x01]) + bytes([0x07, 0x00]))
    check("referencia cercana", decompress(near), b"ABCDEFGHABC")

    # Twenty literals then a far reference of three bytes seventeen back.
    far_body = bytes([0x00, 0x00]) + b"ABCDEFGH" + bytes([0x00]) + b"IJKLMNOP" + bytes([0x10]) + b"QRST" + bytes([0x00, 0x00])
    check("referencia lejana", decompress(stream(23, far_body)), b"ABCDEFGHIJKLMNOPQRSTDEF")

    # A reference that looks further back than what has been written is a broken stream, not a wrap-around.
    try:
        decompress(stream(8, bytes([0x01, 0x01]) + bytes([0x07, 0x00])))
        FAILURES.append("una referencia imposible no dio error")
    except JdlzError:
        pass

    # A body that ends before the header's size is reached must say so.
    try:
        decompress(stream(64, bytes([0x00, 0x00]) + b"ABC"))
        FAILURES.append("un cuerpo truncado no dio error")
    except JdlzError:
        pass

    check("is_jdlz dice que no a otra cosa", is_jdlz(b"HUFF\x01\x10\x00\x00"), False)

    # --- the bundle reader ---------------------------------------------------------------------------------------

    def package(name: str, resources: list[str]) -> bytes:
        body = b"FEn\xe7" + struct.pack("<I", 0) + b"PkHd" + bytes(24)
        body += name.encode() + b"\x00"
        body += f"Global\\FEng_Screens\\Stripped\\{name}".encode() + b"\x00"
        for resource in resources:
            body += resource.encode() + b"\x00"
        return body

    def chunk(chunk_id: int, body: bytes) -> bytes:
        return struct.pack("<II", chunk_id, len(body)) + body

    screen = package("UI_CareerCrib.fng", ["U2_Menu_Box.tga", "ConduitMdITC_TT21i.ffn", "U2_Menu_Box.tga"])
    bundle = read_bundle(chunk(SCREEN_CHUNK, screen) + chunk(TEXTURE_PACK_CHUNK, b"texturas"), "prueba")
    check("una pantalla", len(bundle.screens), 1)
    check("nombre de la pantalla", bundle.screens[0].name, "UI_CareerCrib.fng")
    check("ruta de la pantalla", bundle.screens[0].path, "Global\\FEng_Screens\\Stripped\\UI_CareerCrib.fng")
    # The same texture named twice is one resource, and the font counts as one.
    check("recursos sin repetir", bundle.screens[0].resources, ["U2_Menu_Box.tga", "ConduitMdITC_TT21i.ffn"])
    check("texturas del bundle", bundle.chunks[TEXTURE_PACK_CHUNK], (1, 8))

    # A broken Huffman-coded package is an error that names HUFF (the good ones are read, through ea_huff).
    try:
        read_screen(b"\x01\x02\x03\x04" + b"HUFF" + bytes(32))
        FAILURES.append("un paquete HUFF roto no dio error")
    except JdlzError as exc:
        check("el error nombra HUFF", "HUFF" in str(exc), True)

    if FAILURES:
        print("FALLOS:")
        for failure in FAILURES:
            print(f"  - {failure}")
        return 1
    print("console_frontend: todas las comprobaciones pasan (literales, referencias cerca y lejos, errores, bundle, HUFF)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
