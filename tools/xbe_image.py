#!/usr/bin/env python3
"""Lays an Xbox executable (XBE) out as the memory image the console would load, for a disassembler that has no XBE loader.

Ghidra ships no XBE loader, so the executable is turned into a flat image of its virtual range: the headers at the base address, each section at
its virtual address, the part of a section past its raw data left as zeros, as the loader does. Ghidra then imports the image as a raw binary
with that base address and an x86 language, and every address in it is the address the code itself uses.

    python tools/xbe_image.py "<scratch>/default.xbe" "<scratch>/default.flat" --map "<scratch>/default.json"

The entry point and the kernel thunk table are stored XOR-ed with a key that differs between retail and debug builds; the right key is the one
that lands the entry point inside .text, and the tool says which it used. The image is the disc's data: keep it out of the repository.
"""

from __future__ import annotations

import argparse
import json
import struct
import sys
from dataclasses import asdict, dataclass

MAGIC = b"XBEH"
SECTION_HEADER = 56

# (entry key, kernel thunk key) for each kind of build.
XOR_KEYS = {
    "retail": (0xA8FC57AB, 0x5B6D40B6),
    "debug": (0x94859D4B, 0xEFB1F152),
}


class XbeError(Exception):
    pass


@dataclass
class Section:
    name: str
    va: int
    vsize: int
    raw: int
    rsize: int
    flags: int

    @property
    def executable(self) -> bool:
        return bool(self.flags & 0x4)


@dataclass
class Xbe:
    base: int
    size_of_headers: int
    size_of_image: int
    title: str
    build: str
    entry: int
    kernel_thunk: int
    sections: list[Section]


def parse(data: bytes) -> Xbe:
    if data[:4] != MAGIC:
        raise XbeError("no empieza por XBEH: no es un ejecutable de Xbox")
    base, size_of_headers, size_of_image = struct.unpack_from("<III", data, 0x104)
    cert_address, section_count, section_headers = struct.unpack_from("<III", data, 0x118)
    entry_xored = struct.unpack_from("<I", data, 0x128)[0]
    thunk_xored = struct.unpack_from("<I", data, 0x158)[0]

    def at(va: int) -> int:
        offset = va - base
        if not 0 <= offset < len(data):
            raise XbeError(f"la cabecera apunta fuera del fichero: {va:#x}")
        return offset

    sections: list[Section] = []
    for i in range(section_count):
        p = at(section_headers) + i * SECTION_HEADER
        flags, va, vsize, raw, rsize, name_address = struct.unpack_from("<IIIIII", data, p)
        name = data[at(name_address) : at(name_address) + 32].split(b"\x00")[0].decode("latin1")
        sections.append(Section(name, va, vsize, raw, rsize, flags))

    title = ""
    if cert_address:
        cert = at(cert_address)
        title = data[cert + 12 : cert + 12 + 80].decode("utf-16-le", "replace").split("\x00")[0]

    code = [s for s in sections if s.executable] or sections
    for build, (entry_key, thunk_key) in XOR_KEYS.items():
        entry = entry_xored ^ entry_key
        if any(s.va <= entry < s.va + s.vsize for s in code):
            return Xbe(base, size_of_headers, size_of_image, title, build, entry, thunk_xored ^ thunk_key, sections)
    raise XbeError("ninguna clave XOR deja el punto de entrada dentro del codigo")


def flat_image(data: bytes, xbe: Xbe) -> bytes:
    """The image the console would load: headers at the base, sections at their addresses, zeros past their raw data."""
    image = bytearray(xbe.size_of_image)
    image[: xbe.size_of_headers] = data[: xbe.size_of_headers]
    for section in xbe.sections:
        start = section.va - xbe.base
        if start < 0 or start + section.vsize > len(image):
            raise XbeError(f"la seccion {section.name} cae fuera de la imagen")
        length = min(section.rsize, section.vsize)
        image[start : start + length] = data[section.raw : section.raw + length]
    return bytes(image)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Convierte un XBE en la imagen de memoria que cargaria la consola.")
    parser.add_argument("xbe")
    parser.add_argument("out")
    parser.add_argument("--map", help="escribe tambien la base, la entrada y las secciones en JSON")
    args = parser.parse_args(argv)

    with open(args.xbe, "rb") as handle:
        data = handle.read()
    try:
        xbe = parse(data)
        image = flat_image(data, xbe)
    except XbeError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2
    with open(args.out, "wb") as handle:
        handle.write(image)
    if args.map:
        with open(args.map, "w", encoding="utf-8") as handle:
            json.dump(asdict(xbe), handle, indent=2)

    print(f"{xbe.title or '(sin titulo)'}: base {xbe.base:#x}, {len(image):,} bytes, build {xbe.build}, "
          f"entrada {xbe.entry:#x}, thunks del kernel {xbe.kernel_thunk:#x}")
    for s in xbe.sections:
        print(f"  {s.name:<10} {s.va:#010x}..{s.va + s.vsize:#010x}  {'codigo' if s.executable else ''}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
