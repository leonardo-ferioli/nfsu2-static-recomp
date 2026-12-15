#!/usr/bin/env python3
"""Decodes the textures of the TPK packs on the PlayStation 2 and Xbox discs (and the PC build) to PNG.

A pack is the bundle chunk 0xB3300000. Its tables (0xB3310000) hold a header (0x33310001: the pack's name and the path
it was built from), one hash per texture (0x33310002), and then either

  * 0x33310004, one 124-byte entry per texture (name, hash, offsets into the data, size, format), plus 0x33310005, one
    record per texture in the console's own terms (84 bytes on PS2, 60 on Xbox): the pixels sit in 0x33320002, from an
    offset aligned to 128 bytes in the bundle; or
  * 0x33310003, one 24-byte record per texture (hash, offset in the file, packed size, unpacked size, flags) for a pack
    whose textures are each compressed on their own, with JDLZ or HUFF (GLOBAL\\DYNTEX.BIN, LANGUAGETEXTURES.BIN, the
    HUD and magazine packs). Unpacked, a texture is its pixels, its palette,
    its 124-byte entry and its console record, in that order.

What each console does with the pixels, as read from the discs:

  PS2   The record holds the GS pixel format (byte 4: 0x13 PSMT8, 0x14 PSMT4, 0x00 PSMCT32) and whether the pixels are
        swizzled (byte 0x17, bit 0). Swizzled PSMT8 is the layout the GS gives a PSMT8 texture uploaded as PSMCT32 of
        half the width and half the height; swizzled PSMT4 is the same thing done to the indices one per byte (low
        nibble first). The 256-colour palettes are in CSM1 order (entries 8-15 and 16-23 of every 32 swapped). Alpha
        runs from 0 to 0x80 and is scaled to 0-255.
  Xbox  The record holds the D3DFORMAT (byte 0x0C). P8 and the uncompressed formats without LIN_ in the name are
        swizzled (Morton order, x bit first); DXT1/3/5 are not: their blocks are in raster order. Palettes are BGRA.
  PC    The entry's format byte (0x4A) is the one the PC build reads: DXT1/3/5, BGRA, or 8-bit with a BGRA palette.

Only the first mip level is written. Names in the entry are cut at 23 characters, so the full name is taken, when it can
be, from the .tga names the bundles' screens refer to: the TPK hash is the game's string hash of the name in capitals,
without the extension.

    python tools/console_tpk.py "assets console/ps2" --out "assets console/ps2/png"
    python tools/console_tpk.py "assets console/xbox/GLOBAL/DYNTEX.BIN" --out out --only LOADING_CONTROLLER_XBOX

Writes <out>/<bundle>-<pack>/<name>.png and <out>/indice.csv. A texture it cannot decode is listed in the index with the
reason, never written as a guess.
"""

from __future__ import annotations

import argparse
import csv
import hashlib
import os
import re
import struct
import sys
import zlib
from dataclasses import dataclass

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from ea_huff import HuffError, is_huff  # noqa: E402
from ea_huff import decompress as huff_decompress  # noqa: E402
from jdlz import JdlzError, decompress, is_jdlz  # noqa: E402

PACK = 0xB3300000
PACK_HEADER = 0x33310001
PACK_ENTRIES = 0x33310004
PACK_CONSOLE = 0x33310005
PACK_STREAMED = 0x33310003
PACK_DATA = 0x33320002
ENTRY_SIZE = 124
STREAMED_SIZE = 24
CONSOLE_SIZE = {"ps2": 84, "xbox": 60}
DATA_ALIGN = 128
PLATFORMS = ("ps2", "xbox", "pc")

# GS pixel formats (PS2 record, byte 4).
PSMCT32, PSMT8, PSMT4 = 0x00, 0x13, 0x14
# D3DFORMAT values of the Xbox (record, byte 0x0C): (name, bytes per pixel, swizzled).
XBOX_FORMATS = {
    0x02: ("A1R5G5B5", 2, True), 0x03: ("X1R5G5B5", 2, True), 0x04: ("A4R4G4B4", 2, True),
    0x05: ("R5G6B5", 2, True), 0x06: ("A8R8G8B8", 4, True), 0x07: ("X8R8G8B8", 4, True),
    0x0B: ("P8", 1, True), 0x0C: ("DXT1", 0, False), 0x0E: ("DXT3", 0, False), 0x0F: ("DXT5", 0, False),
    0x10: ("LIN_A1R5G5B5", 2, False), 0x11: ("LIN_R5G6B5", 2, False), 0x12: ("LIN_A8R8G8B8", 4, False),
    0x1D: ("LIN_A4R4G4B4", 2, False), 0x1E: ("LIN_X8R8G8B8", 4, False),
}
PC_FORMATS = {0x08: "P8", 0x20: "A8R8G8B8", 0x22: "DXT1", 0x24: "DXT3", 0x26: "DXT5"}


class TpkError(Exception):
    pass


def name_hash(text: str) -> int:
    """The game's string hash: h = h * 33 + c from 0xFFFFFFFF."""
    value = 0xFFFFFFFF
    for byte in text.encode("latin1"):
        value = (value * 33 + byte) & 0xFFFFFFFF
    return value


# ---------------------------------------------------------------- pixel orders

_ORDERS: dict[tuple, list[int]] = {}


def ps2_unswizzle_order(width: int, height: int) -> list[int]:
    """For each pixel in raster order, the byte of a swizzled PSMT8 image that holds it.

    The image was uploaded to the GS as PSMCT32 of width/2 x height/2 and is read back as PSMT8; this is the closed form
    of the two block and column tables for that case. It needs whole 16x4 columns."""
    key = ("ps2", width, height)
    if key not in _ORDERS:
        if width % 16 or height % 4:
            raise TpkError(f"unswizzle del GS sin definir para {width}x{height} (hace falta multiplo de 16x4)")
        order = []
        for y in range(height):
            block_row = (y & ~0xF) * width
            swap = (((y + 2) >> 2) & 1) * 4
            column_y = ((((y & ~3) >> 1) + (y & 1)) & 7) * width * 2
            byte_y = (y >> 1) & 1
            for x in range(width):
                order.append(block_row + (x & ~0xF) * 2 + column_y + ((x + swap) & 7) * 4 + byte_y + ((x >> 2) & 2))
        _ORDERS[key] = order
    return _ORDERS[key]


def morton_order(width: int, height: int) -> list[int]:
    """For each pixel in raster order, its place in an Xbox swizzled image: the bits of x and y interleaved, x first,
    the larger side's remaining bits on top."""
    key = ("xbox", width, height)
    if key not in _ORDERS:
        if width & (width - 1) or height & (height - 1):
            raise TpkError(f"swizzle Morton sin definir para {width}x{height} (no es potencia de dos)")
        xs = [_spread(x, width, height, True) for x in range(width)]
        ys = [_spread(y, width, height, False) for y in range(height)]
        _ORDERS[key] = [yv | xv for yv in ys for xv in xs]
    return _ORDERS[key]


def _spread(value: int, width: int, height: int, is_x: bool) -> int:
    out = bit = 0
    w, h = width, height
    while w > 1 or h > 1:
        if w > 1:
            if is_x:
                out |= (value & 1) << bit
                value >>= 1
            bit += 1
            w >>= 1
        if h > 1:
            if not is_x:
                out |= (value & 1) << bit
                value >>= 1
            bit += 1
            h >>= 1
    return out


def csm1(index: int) -> int:
    """The palette slot a CSM1 palette keeps colour `index` in (and back: the swap is its own inverse)."""
    group = index & 0x18
    if group == 0x08:
        return index + 8
    if group == 0x10:
        return index - 8
    return index


# ---------------------------------------------------------------- colour decoders

def ps2_alpha(value: int) -> int:
    return min(255, (value * 255 + 64) // 128)


def ps2_palette(raw: bytes, colours: int) -> list[bytes]:
    if len(raw) < colours * 4:
        raise TpkError(f"paleta corta: {len(raw)} bytes para {colours} colores")
    swap = colours == 256
    out = []
    for index in range(colours):
        slot = csm1(index) if swap else index
        r, g, b, a = raw[slot * 4 : slot * 4 + 4]
        out.append(bytes((r, g, b, ps2_alpha(a))))
    return out


def bgra_palette(raw: bytes, colours: int) -> list[bytes]:
    if len(raw) < colours * 4:
        raise TpkError(f"paleta corta: {len(raw)} bytes para {colours} colores")
    return [bytes((raw[i * 4 + 2], raw[i * 4 + 1], raw[i * 4], raw[i * 4 + 3])) for i in range(colours)]


def _565(c: int) -> tuple[int, int, int]:
    r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
    return (r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)


def decode_dxt(data: bytes, width: int, height: int, kind: int) -> bytes:
    """DXT1 (kind 1), DXT3 (3) or DXT5 (5), blocks in raster order. Returns RGBA."""
    block_size = 8 if kind == 1 else 16
    bw, bh = (width + 3) // 4, (height + 3) // 4
    if len(data) < bw * bh * block_size:
        raise TpkError(f"DXT{kind}: {len(data)} bytes para {bw * bh} bloques")
    out = bytearray(width * height * 4)
    offset = 0
    for by in range(bh):
        for bx in range(bw):
            alpha = None
            colour_at = offset
            if kind == 3:
                bits = int.from_bytes(data[offset : offset + 8], "little")
                alpha = [((bits >> (4 * i)) & 15) * 17 for i in range(16)]
                colour_at += 8
            elif kind == 5:
                a0, a1 = data[offset], data[offset + 1]
                bits = int.from_bytes(data[offset + 2 : offset + 8], "little")
                table = [a0, a1]
                if a0 > a1:
                    table += [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)]
                else:
                    table += [((5 - i) * a0 + i * a1) // 5 for i in range(1, 5)] + [0, 255]
                alpha = [table[(bits >> (3 * i)) & 7] for i in range(16)]
                colour_at += 8
            c0, c1, indices = struct.unpack_from("<HHI", data, colour_at)
            p0, p1 = _565(c0), _565(c1)
            if c0 > c1 or kind != 1:
                colours = [p0, p1, tuple((2 * a + b) // 3 for a, b in zip(p0, p1)),
                           tuple((a + 2 * b) // 3 for a, b in zip(p0, p1))]
                opaque = (255, 255, 255, 255)
            else:
                colours = [p0, p1, tuple((a + b) // 2 for a, b in zip(p0, p1)), (0, 0, 0)]
                opaque = (255, 255, 255, 0)
            for i in range(16):
                x, y = bx * 4 + (i & 3), by * 4 + (i >> 2)
                if x < width and y < height:
                    k = (indices >> (2 * i)) & 3
                    r, g, b = colours[k]
                    a = alpha[i] if alpha is not None else opaque[k]
                    q = (y * width + x) * 4
                    out[q : q + 4] = bytes((r, g, b, a))
            offset += block_size
    return bytes(out)


def _pixels16(value: int, layout: str) -> bytes:
    if layout.endswith("A1R5G5B5") or layout.endswith("X1R5G5B5"):
        r, g, b = (value >> 10) & 31, (value >> 5) & 31, value & 31
        a = 255 if layout.endswith("X1R5G5B5") or value & 0x8000 else 0
        return bytes(((r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2), a))
    if layout.endswith("A4R4G4B4"):
        return bytes((((value >> 8) & 15) * 17, ((value >> 4) & 15) * 17, (value & 15) * 17, (value >> 12) * 17))
    r, g, b = _565(value)
    return bytes((r, g, b, 255))


# ---------------------------------------------------------------- per-console decoding

def decode_ps2(entry: bytes, record: bytes, pixels: bytes, palette: bytes) -> tuple[str, bytes]:
    width, height = struct.unpack_from("<HH", entry, 0x44)
    psm = record[4]
    swizzled = record[0x17] & 1
    count = width * height
    if psm == PSMT8:
        fmt = "PSMT8" + (" swz" if swizzled else "")
        if len(pixels) < count:
            raise TpkError(f"{fmt}: {len(pixels)} bytes para {count} pixeles")
        indices = pixels[:count]
        if swizzled:
            indices = [indices[i] for i in ps2_unswizzle_order(width, height)]
        colours = ps2_palette(palette, 256)
        return fmt, b"".join(colours[i] for i in indices)
    if psm == PSMT4:
        fmt = "PSMT4" + (" swz" if swizzled else "")
        if len(pixels) * 2 < count:
            raise TpkError(f"{fmt}: {len(pixels)} bytes para {count} pixeles")
        nibbles = bytearray(count)
        nibbles[0::2] = bytes(b & 15 for b in pixels[: count // 2])
        nibbles[1::2] = bytes(b >> 4 for b in pixels[: count // 2])
        indices = nibbles
        if swizzled:
            indices = [nibbles[i] for i in ps2_unswizzle_order(width, height)]
        colours = ps2_palette(palette, 16)
        return fmt, b"".join(colours[i] for i in indices)
    if psm == PSMCT32:
        fmt = "PSMCT32" + (" swz" if swizzled else "")
        if swizzled:
            raise TpkError("PSMCT32 marcado swizzled: no visto en los discos, sin decodificar")
        if len(pixels) < count * 4:
            raise TpkError(f"{fmt}: {len(pixels)} bytes para {count} pixeles")
        out = bytearray(pixels[: count * 4])
        out[3::4] = bytes(ps2_alpha(a) for a in out[3::4])
        return fmt, bytes(out)
    raise TpkError(f"formato del GS 0x{psm:02X} sin decodificar")


def decode_xbox(entry: bytes, record: bytes, pixels: bytes, palette: bytes) -> tuple[str, bytes]:
    width, height = struct.unpack_from("<HH", entry, 0x44)
    code = record[0x0C]
    if code not in XBOX_FORMATS:
        raise TpkError(f"D3DFORMAT 0x{code:02X} sin decodificar")
    name, size, swizzled = XBOX_FORMATS[code]
    if name.startswith("DXT"):
        return name, decode_dxt(pixels, width, height, int(name[3]))
    count = width * height
    if len(pixels) < count * size:
        raise TpkError(f"{name}: {len(pixels)} bytes para {count} pixeles")
    order = morton_order(width, height) if swizzled else range(count)
    if name == "P8":
        colours = bgra_palette(palette, 256)
        return name, b"".join(colours[pixels[i]] for i in order)
    if size == 4:
        opaque = "X8" in name
        return name, b"".join(bytes((pixels[i * 4 + 2], pixels[i * 4 + 1], pixels[i * 4],
                                     255 if opaque else pixels[i * 4 + 3])) for i in order)
    values = struct.unpack_from(f"<{count}H", pixels)
    return name, b"".join(_pixels16(values[i], name) for i in order)


def decode_pc(entry: bytes, record: bytes, pixels: bytes, palette: bytes) -> tuple[str, bytes]:
    width, height = struct.unpack_from("<HH", entry, 0x44)
    code = entry[0x4A]
    if code not in PC_FORMATS:
        raise TpkError(f"formato de PC 0x{code:02X} sin decodificar")
    name = PC_FORMATS[code]
    count = width * height
    if name.startswith("DXT"):
        return name, decode_dxt(pixels, width, height, int(name[3]))
    if name == "P8":
        colours = bgra_palette(palette, 256)
        return name, b"".join(colours[i] for i in pixels[:count])
    if len(pixels) < count * 4:
        raise TpkError(f"{name}: {len(pixels)} bytes para {count} pixeles")
    out = bytearray(pixels[: count * 4])
    out[0::4], out[2::4] = out[2::4], out[0::4]
    return name, bytes(out)


DECODERS = {"ps2": decode_ps2, "xbox": decode_xbox, "pc": decode_pc}


# ---------------------------------------------------------------- packs

@dataclass
class Texture:
    pack: str
    tpk_name: str
    hash: int
    width: int = 0
    height: int = 0
    fmt: str = ""
    rgba: bytes | None = None
    error: str = ""


def chunks(data: bytes, start: int, end: int):
    position = start
    while position + 8 <= end:
        chunk_id, size = struct.unpack_from("<II", data, position)
        if position + 8 + size > end:
            return
        yield chunk_id, position + 8, size
        position += 8 + size


def find_packs(data: bytes, start: int = 0, end: int | None = None, depth: int = 0) -> list[tuple[int, int]]:
    """Every 0xB3300000 chunk, at any depth of nested chunks (id with the top bit set)."""
    end = len(data) if end is None else end
    found = []
    for chunk_id, at, size in chunks(data, start, end):
        if chunk_id == PACK:
            found.append((at, at + size))
        elif chunk_id & 0x80000000 and depth < 8:
            found.extend(find_packs(data, at, at + size, depth + 1))
    return found


def _collect(data: bytes, start: int, end: int, out: dict[int, tuple[int, int]], depth: int = 0) -> None:
    for chunk_id, at, size in chunks(data, start, end):
        if chunk_id & 0x80000000 and depth < 4:
            _collect(data, at, at + size, out, depth + 1)
        else:
            out.setdefault(chunk_id, (at, size))


def pack_name(data: bytes, start: int, end: int) -> str:
    parts: dict[int, tuple[int, int]] = {}
    _collect(data, start, end, parts)
    if PACK_HEADER not in parts:
        return "TPK"
    at, _ = parts[PACK_HEADER]
    return data[at + 4 : at + 0x20].split(b"\0")[0].decode("latin1") or "TPK"


def _texture(platform: str, pack: str, entry: bytes, record: bytes, pixels: bytes, palette: bytes) -> Texture:
    name = entry[0x0C:0x24].split(b"\0")[0].decode("latin1")
    tex = Texture(pack, name, struct.unpack_from("<I", entry, 0x24)[0])
    tex.width, tex.height = struct.unpack_from("<HH", entry, 0x44)
    try:
        tex.fmt, tex.rgba = DECODERS[platform](entry, record, pixels, palette)
        if len(tex.rgba) != tex.width * tex.height * 4:
            raise TpkError(f"salieron {len(tex.rgba)} bytes RGBA para {tex.width}x{tex.height}")
    except (TpkError, struct.error, IndexError) as exc:
        tex.rgba = None
        tex.error = str(exc)
    return tex


def read_pack(data: bytes, start: int, end: int, platform: str, only: set[int] | None = None) -> tuple[str, list[Texture]]:
    """Decodes every texture of one pack. `only`, if given, is the set of hashes to decode."""
    if platform not in PLATFORMS:
        raise TpkError(f"plataforma desconocida: {platform}")
    parts: dict[int, tuple[int, int]] = {}
    _collect(data, start, end, parts)
    name = pack_name(data, start, end)
    textures: list[Texture] = []

    if PACK_ENTRIES in parts:
        entries_at, entries_size = parts[PACK_ENTRIES]
        count = entries_size // ENTRY_SIZE
        record_at, record_size = parts.get(PACK_CONSOLE, (0, 0))
        stride = record_size // count if count else 0
        if platform in CONSOLE_SIZE and stride != CONSOLE_SIZE[platform]:
            raise TpkError(f"registros de consola de {stride} bytes; {platform} usa {CONSOLE_SIZE[platform]}")
        if PACK_DATA not in parts:
            raise TpkError("el pack no tiene bloque de datos 0x33320002")
        data_at, data_size = parts[PACK_DATA]
        base = (data_at + DATA_ALIGN - 1) // DATA_ALIGN * DATA_ALIGN
        if any(b != 0x11 for b in data[data_at:base]):
            raise TpkError("los datos no empiezan con el relleno 0x11 hasta la alineacion de 128")
        limit = data_at + data_size
        for index in range(count):
            entry = data[entries_at + index * ENTRY_SIZE : entries_at + (index + 1) * ENTRY_SIZE]
            if only is not None and struct.unpack_from("<I", entry, 0x24)[0] not in only:
                continue
            record = data[record_at + index * stride : record_at + (index + 1) * stride] if stride else b""
            image_at, palette_at, image_size, palette_size = struct.unpack_from("<4I", entry, 0x30)
            pixels = data[base + image_at : min(limit, base + image_at + image_size)]
            palette = data[base + palette_at : min(limit, base + palette_at + palette_size)]
            textures.append(_texture(platform, name, entry, record, pixels, palette))
        return name, textures

    if PACK_STREAMED in parts:
        table_at, table_size = parts[PACK_STREAMED]
        for index in range(table_size // STREAMED_SIZE):
            key, offset, packed, unpacked, _flags, _zero = struct.unpack_from("<6I", data, table_at + index * STREAMED_SIZE)
            if only is not None and key not in only:
                continue
            blob = data[offset : offset + packed]
            tex = Texture(name, "", key)
            try:
                if is_huff(blob):
                    body = huff_decompress(blob)
                elif is_jdlz(blob):
                    body = decompress(blob)
                else:
                    raise TpkError(f"compresion desconocida {blob[:4]!r}")
                if len(body) != unpacked:
                    raise TpkError(f"descomprimida mide {len(body)} y la tabla dice {unpacked}")
                at = body.rfind(struct.pack("<I", key))
                if at < 0x24:
                    raise TpkError("la entrada de 124 bytes no esta en el bloque descomprimido")
                entry = body[at - 0x24 : at - 0x24 + ENTRY_SIZE]
                record = body[at - 0x24 + ENTRY_SIZE :]
                image_at, palette_at, image_size, palette_size = struct.unpack_from("<4I", entry, 0x30)
                pixels = body[:image_size]
                palette = body[palette_at - image_at : palette_at - image_at + palette_size]
                tex = _texture(platform, name, entry, record, pixels, palette)
            except (TpkError, JdlzError, HuffError, struct.error) as exc:
                tex.error = str(exc)
            textures.append(tex)
        return name, textures

    raise TpkError("el pack no tiene ni 0x33310004 ni 0x33310003")


# ---------------------------------------------------------------- names, PNG, CLI

TGA_RE = re.compile(rb"([A-Za-z0-9_\-\. ]{1,80})\.tga\x00", re.IGNORECASE)


def names_from(data: bytes, into: dict[int, str]) -> None:
    """The .tga names a bundle's screens refer to, by the hash the TPK keeps them under."""
    for match in TGA_RE.finditer(data):
        stem = match.group(1).decode("latin1")
        into.setdefault(name_hash(stem.upper()), stem)


def write_png(path: str, width: int, height: int, rgba: bytes) -> None:
    raw = b"".join(b"\0" + rgba[y * width * 4 : (y + 1) * width * 4] for y in range(height))

    def chunk(kind: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    with open(path, "wb") as handle:
        handle.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def guess_platform(path: str) -> str | None:
    parts = [p.lower() for p in re.split(r"[\\/]", os.path.abspath(path))]
    for platform in ("ps2", "xbox"):
        if platform in parts:
            return platform
    return None


def bundle_files(inputs: list[str], out: str) -> list[str]:
    files = []
    out_abs = os.path.abspath(out)
    for item in inputs:
        if os.path.isdir(item):
            for root, dirs, names in os.walk(item):
                dirs[:] = sorted(d for d in dirs if not os.path.abspath(os.path.join(root, d)).startswith(out_abs))
                files.extend(os.path.join(root, n) for n in sorted(names) if n.upper().endswith((".BIN", ".BUN", ".LZC")))
        else:
            files.append(item)
    return files


def safe(text: str) -> str:
    return re.sub(r"[^\w.\-]", "_", text) or "_"


def file_names(textures: list[Texture], names: dict[int, str]) -> list[tuple[str, str]]:
    """(full name, file name) for each texture of a pack.

    Names cut at 23 characters repeat (LOADING_CONTROLLER_XBOX and its seven localized variants). The plain file name
    goes to the texture whose hash is that of the name itself, which is the one the game asks for by that name; the
    others, or all but the first when none matches, get their hash appended."""
    full = [names.get(t.hash, t.tpk_name or f"{t.hash:08X}") for t in textures]
    groups: dict[str, list[int]] = {}
    for index, name in enumerate(full):
        groups.setdefault(safe(name).upper(), []).append(index)
    out = [(name, safe(name)) for name in full]
    for members in groups.values():
        if len(members) < 2:
            continue
        exact = [i for i in members if textures[i].hash == name_hash(full[i].upper())]
        keep = exact[0] if exact else members[0]
        for i in members:
            if i != keep:
                out[i] = (full[i], f"{safe(full[i])}_{textures[i].hash:08X}")
    return out


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Decodifica a PNG las texturas de los packs TPK.")
    parser.add_argument("inputs", nargs="+", help="bundles (.BIN/.BUN/.LZC) o carpetas que los contienen")
    parser.add_argument("--out", required=True, help="carpeta de salida (PNG por pack e indice.csv)")
    parser.add_argument("--platform", choices=PLATFORMS, help="por defecto, la carpeta ps2 o xbox de la ruta")
    parser.add_argument("--only", nargs="*", help="solo estas texturas (nombre o hash 0x...)")
    args = parser.parse_args(argv)

    only = None
    if args.only:
        only = {int(n, 16) if n.lower().startswith("0x") else name_hash(n.upper()) for n in args.only}

    files = bundle_files(args.inputs, args.out)
    loaded: list[tuple[str, str, bytes]] = []
    names: dict[int, str] = {}
    for path in files:
        platform = args.platform or guess_platform(path)
        if platform is None:
            parser.error(f"no se sabe de que plataforma es {path}: usa --platform")
        with open(path, "rb") as handle:
            data = handle.read()
        try:
            data = decompress(data) if is_jdlz(data) else data
        except JdlzError as exc:
            print(f"{path}: no se puede descomprimir: {exc}")
            continue
        names_from(data, names)
        loaded.append((path, platform, data))

    os.makedirs(args.out, exist_ok=True)
    seen_packs: dict[str, str] = {}
    totals: dict[str, list[int]] = {}
    rows = []
    for path, platform, data in loaded:
        stem = os.path.splitext(os.path.basename(path))[0]
        for start, end in find_packs(data):
            digest = hashlib.sha1(data[start:end]).hexdigest()
            name = pack_name(data, start, end)
            folder = f"{safe(stem)}-{safe(name)}"
            if digest in seen_packs:
                print(f"{path}: pack {name} igual que {seen_packs[digest]}, no se repite")
                continue
            seen_packs[digest] = folder
            try:
                _, textures = read_pack(data, start, end, platform, only)
            except TpkError as exc:
                print(f"{path}: pack {name} ilegible: {exc}")
                continue
            for tex, (full, file_name) in zip(textures, file_names(textures, names)):
                png = ""
                if tex.rgba is not None:
                    os.makedirs(os.path.join(args.out, folder), exist_ok=True)
                    png = os.path.join(folder, file_name + ".png")
                    write_png(os.path.join(args.out, png), tex.width, tex.height, tex.rgba)
                count = totals.setdefault(platform, [0, 0])
                count[0 if tex.rgba is not None else 1] += 1
                rows.append([platform, folder, os.path.basename(path), full, tex.tpk_name, f"0x{tex.hash:08X}",
                             tex.width, tex.height, tex.fmt, "ok" if tex.rgba is not None else "error", tex.error, png])

    index = os.path.join(args.out, "indice.csv")
    with open(index, "w", newline="", encoding="utf-8") as handle:
        writer = csv.writer(handle)
        writer.writerow(["plataforma", "pack", "origen", "nombre", "nombre_tpk", "hash", "ancho", "alto",
                         "formato", "estado", "motivo", "png"])
        writer.writerows(rows)
    for platform, (good, bad) in sorted(totals.items()):
        print(f"{platform}: {good} texturas decodificadas, {bad} sin decodificar")
    for row in rows:
        if row[9] != "ok":
            print(f"  sin decodificar: {row[1]}/{row[3]} ({row[5]}): {row[10]}")
    print(f"indice: {index}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
