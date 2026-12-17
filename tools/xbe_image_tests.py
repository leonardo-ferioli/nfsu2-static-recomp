#!/usr/bin/env python3
"""Checks xbe_image.py against an XBE this test writes itself: the real one is the user's and stays off the repository.

    python tools/xbe_image_tests.py
"""

from __future__ import annotations

import struct
import sys

sys.path.insert(0, __file__.rsplit("tools", 1)[0] + "tools")

from xbe_image import XOR_KEYS, XbeError, flat_image, parse  # noqa: E402

FAILURES: list[str] = []


def check(what: str, got, want) -> None:
    if got != want:
        FAILURES.append(f"{what}: {got!r} != {want!r}")


def build(build: str = "retail") -> bytes:
    """Headers in the first 0x1000 bytes; .text at VA 0x11000 (raw 0x1000), .data at VA 0x12000 with more virtual than raw size."""
    base = 0x10000
    data = bytearray(0x2000 + 0x20)
    data[:4] = b"XBEH"
    struct.pack_into("<III", data, 0x104, base, 0x1000, 0x3000)   # base, size of headers, size of image
    cert = 0x400
    struct.pack_into("<III", data, 0x118, base + cert, 2, base + 0x200)   # certificate, two sections, their headers
    entry_key, thunk_key = XOR_KEYS[build]
    struct.pack_into("<I", data, 0x128, 0x11010 ^ entry_key)
    struct.pack_into("<I", data, 0x158, 0x12004 ^ thunk_key)
    data[cert + 12 : cert + 12 + 20] = "NFS Prueba".encode("utf-16-le")
    names = {".text": 0x300, ".data": 0x310}
    for name, offset in names.items():
        data[offset : offset + len(name)] = name.encode()
    # flags, va, vsize, raw, rsize, name
    struct.pack_into("<IIIIII", data, 0x200, 0x16, 0x11000, 0x1000, 0x1000, 0x1000, base + names[".text"])
    struct.pack_into("<IIIIII", data, 0x200 + 56, 0x03, 0x12000, 0x1000, 0x2000, 0x20, base + names[".data"])
    data[0x1000:0x1004] = b"\x55\x8b\xec\xc3"          # push ebp; mov ebp, esp; ret
    data[0x2000:0x2020] = bytes(range(1, 33))
    return bytes(data)


def main() -> int:
    data = build()
    xbe = parse(data)
    check("base", xbe.base, 0x10000)
    check("titulo", xbe.title, "NFS Prueba")
    check("build", xbe.build, "retail")
    check("entrada sin XOR", xbe.entry, 0x11010)
    check("thunks sin XOR", xbe.kernel_thunk, 0x12004)
    check("secciones", [s.name for s in xbe.sections], [".text", ".data"])
    check(".text es codigo", xbe.sections[0].executable, True)
    check(".data no es codigo", xbe.sections[1].executable, False)

    image = flat_image(data, xbe)
    check("tamano de la imagen", len(image), 0x3000)
    check("la cabecera en la base", image[:4], b"XBEH")
    check(".text en su VA", image[0x1000:0x1004], b"\x55\x8b\xec\xc3")
    check(".data en su VA", image[0x2000:0x2020], bytes(range(1, 33)))
    check("lo que pasa de los datos crudos queda a cero", image[0x2020:0x3000], bytes(0x3000 - 0x2020))

    # A debug build uses other keys; the right one is the one that lands the entry in the code.
    check("build de depuracion", parse(build("debug")).build, "debug")
    check("entrada de depuracion", parse(build("debug")).entry, 0x11010)

    for broken, what in ((b"MZ" + data[2:], "no es XBE"),):
        try:
            parse(broken)
            FAILURES.append(f"{what} no dio error")
        except XbeError:
            pass

    if FAILURES:
        print("FALLOS:")
        for failure in FAILURES:
            print(f"  - {failure}")
        return 1
    print("xbe_image: todas las comprobaciones pasan (cabecera, claves retail y debug, secciones en su VA, ceros)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
