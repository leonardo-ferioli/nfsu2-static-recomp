#!/usr/bin/env python3
"""Checks console_tpk.py and ea_huff.py on data this test makes itself; no texture of the game is in the repository.

  * PS2 unswizzle: an image is put through a model of the GS's local memory built from the block and column tables
    (written to as PSMT8, read back as PSMCT32 of half the width and height), and must come back out unchanged. The
    PSMT4 case swizzles the indices one per byte, as the discs do.
  * CSM1 palettes and the PS2 alpha scale; Xbox Morton order, against the order written out by hand for 4x4.
  * DXT1, DXT3 and DXT5 blocks whose pixels are worked out by hand.
  * A whole PS2 pack with its tables, and a streamed Xbox pack whose texture is packed with JDLZ (all literals).
  * A HUFF stream written bit by bit: literals, a run, an escaped literal and the end code, plain and delta.
  * File names when several textures share a name cut at 23 characters.

    python tools/console_tpk_tests.py
"""

from __future__ import annotations

import random
import struct
import sys

sys.path.insert(0, __file__.rsplit("tools", 1)[0] + "tools")

import ea_huff  # noqa: E402
from console_tpk import (PACK, Texture, TpkError, csm1, file_names, decode_dxt, decode_ps2, decode_xbox, morton_order,  # noqa: E402
                         name_hash, ps2_alpha, read_pack)

FAILURES: list[str] = []


def check(what: str, got, want) -> None:
    if got != want:
        shown_got = got if not isinstance(got, (bytes, bytearray, list)) or len(got) < 40 else f"<{len(got)}>"
        shown_want = want if not isinstance(want, (bytes, bytearray, list)) or len(want) < 40 else f"<{len(want)}>"
        FAILURES.append(f"{what}: {shown_got!r} != {shown_want!r}")


# ---------------------------------------------------------------- a model of the GS's memory

BLOCK32 = [[0, 1, 4, 5, 16, 17, 20, 21], [2, 3, 6, 7, 18, 19, 22, 23],
           [8, 9, 12, 13, 24, 25, 28, 29], [10, 11, 14, 15, 26, 27, 30, 31]]
COLUMN32 = [[0, 1, 4, 5, 8, 9, 12, 13], [2, 3, 6, 7, 10, 11, 14, 15],
            [16, 17, 20, 21, 24, 25, 28, 29], [18, 19, 22, 23, 26, 27, 30, 31],
            [32, 33, 36, 37, 40, 41, 44, 45], [34, 35, 38, 39, 42, 43, 46, 47],
            [48, 49, 52, 53, 56, 57, 60, 61], [50, 51, 54, 55, 58, 59, 62, 63]]
COLUMN8 = [[0, 4, 16, 20, 32, 36, 48, 52, 2, 6, 18, 22, 34, 38, 50, 54],
           [8, 12, 24, 28, 40, 44, 56, 60, 10, 14, 26, 30, 42, 46, 58, 62],
           [33, 37, 49, 53, 1, 5, 17, 21, 35, 39, 51, 55, 3, 7, 19, 23],
           [41, 45, 57, 61, 9, 13, 25, 29, 43, 47, 59, 63, 11, 15, 27, 31],
           [96, 100, 112, 116, 64, 68, 80, 84, 98, 102, 114, 118, 66, 70, 82, 86],
           [104, 108, 120, 124, 72, 76, 88, 92, 106, 110, 122, 126, 74, 78, 90, 94],
           [65, 69, 81, 85, 97, 101, 113, 117, 67, 71, 83, 87, 99, 103, 115, 119],
           [73, 77, 89, 93, 105, 109, 121, 125, 75, 79, 91, 95, 107, 111, 123, 127]]
COLUMN8 += [[v + 128 for v in row] for row in COLUMN8]


def address32(x: int, y: int, width: int) -> int:
    """Word address of a PSMCT32 pixel; `width` in 64-pixel units."""
    page = (y >> 5) * width + (x >> 6)
    return page * 2048 + BLOCK32[(y >> 3) & 3][(x >> 3) & 7] * 64 + COLUMN32[y & 7][x & 7]


def address8(x: int, y: int, width: int) -> int:
    """Byte address of a PSMT8 pixel; `width` in 64-pixel units (pages are 128 wide)."""
    page = (y >> 6) * (width >> 1) + (x >> 7)
    return page * 8192 + BLOCK32[(y >> 4) & 3][(x >> 4) & 7] * 256 + COLUMN8[y & 15][x & 15]


def gs_swizzle8(image: bytes, w: int, h: int) -> bytes:
    """The bytes a PSMT8 image becomes when it is written as PSMT8 and read back as PSMCT32 of w/2 x h/2."""
    buffer_width = max(2, (w + 127) // 128 * 2)
    memory: dict[int, int] = {}
    for y in range(h):
        for x in range(w):
            memory[address8(x, y, buffer_width)] = image[y * w + x]
    out = bytearray()
    for y in range(h // 2):
        for x in range(w // 2):
            word = address32(x, y, buffer_width >> 1)
            out += bytes(memory[word * 4 + k] for k in range(4))
    return bytes(out)


# ---------------------------------------------------------------- PS2

def ps2_record(psm: int, swizzled: bool) -> bytes:
    record = bytearray(84)
    record[4] = psm
    record[0x17] = 1 if swizzled else 0
    return bytes(record)


def ps2_entry(name: str, key: int, w: int, h: int, bpp: int, image_at=0, palette_at=0, image_size=0,
              palette_size=0) -> bytes:
    entry = bytearray(124)
    entry[0x0C : 0x0C + len(name)] = name.encode()
    struct.pack_into("<I", entry, 0x24, key)
    struct.pack_into("<4I", entry, 0x30, image_at, palette_at, image_size, palette_size)
    struct.pack_into("<HH", entry, 0x44, w, h)
    entry[0x4A] = bpp
    return bytes(entry)


def ps2_palette_bytes(colours: list[tuple[int, int, int, int]]) -> bytes:
    """Stores `colours` (alpha 0..0x80) the way the discs do: CSM1 order for 256 colours."""
    out = bytearray(len(colours) * 4)
    for index, colour in enumerate(colours):
        slot = csm1(index) if len(colours) == 256 else index
        out[slot * 4 : slot * 4 + 4] = bytes(colour)
    return bytes(out)


def want_rgba(indices, colours) -> bytes:
    return b"".join(bytes((*colours[i][:3], ps2_alpha(colours[i][3]))) for i in indices)


def test_ps2() -> None:
    rng = random.Random(7)
    check("csm1 es su propia inversa", [csm1(csm1(i)) for i in range(256)], list(range(256)))
    check("csm1 cambia 8-15 por 16-23", [csm1(i) for i in (7, 8, 15, 16, 23, 24, 40, 48)], [7, 16, 23, 8, 15, 24, 48, 40])
    check("alfa 0x80 -> 255", ps2_alpha(0x80), 255)
    check("alfa 0x40 -> 128", ps2_alpha(0x40), 128)
    check("alfa 0 -> 0", ps2_alpha(0), 0)

    colours256 = [(rng.randrange(256), rng.randrange(256), rng.randrange(256), rng.randrange(0x81)) for _ in range(256)]
    colours16 = colours256[:16]
    for w, h in [(16, 16), (32, 64), (64, 64), (128, 64), (256, 64), (256, 256), (32, 8)]:
        image = bytes(rng.randrange(256) for _ in range(w * h))
        entry = ps2_entry("T", 1, w, h, 8)
        fmt, rgba = decode_ps2(entry, ps2_record(0x13, True), gs_swizzle8(image, w, h), ps2_palette_bytes(colours256))
        check(f"PSMT8 swizzled {w}x{h}: formato", fmt, "PSMT8 swz")
        check(f"PSMT8 swizzled {w}x{h}: pixeles", rgba, want_rgba(image, colours256))

        nibbles = bytes(rng.randrange(16) for _ in range(w * h))
        swizzled = gs_swizzle8(nibbles, w, h)
        packed = bytes(swizzled[i] | (swizzled[i + 1] << 4) for i in range(0, len(swizzled), 2))
        entry = ps2_entry("T", 1, w, h, 4)
        fmt, rgba = decode_ps2(entry, ps2_record(0x14, True), packed, ps2_palette_bytes(colours16))
        check(f"PSMT4 swizzled {w}x{h}: pixeles", rgba, want_rgba(nibbles, colours16))

    # Linear PSMT4 (the 16-wide icons): low nibble first.
    nibbles = bytes(rng.randrange(16) for _ in range(16 * 8))
    packed = bytes(nibbles[i] | (nibbles[i + 1] << 4) for i in range(0, len(nibbles), 2))
    _, rgba = decode_ps2(ps2_entry("T", 1, 16, 8, 4), ps2_record(0x14, False), packed, ps2_palette_bytes(colours16))
    check("PSMT4 lineal", rgba, want_rgba(nibbles, colours16))

    raw = bytes((10, 20, 30, 0x80, 1, 2, 3, 0x40))
    _, rgba = decode_ps2(ps2_entry("T", 1, 2, 1, 32), ps2_record(0x00, False), raw, b"")
    check("PSMCT32 con alfa escalado", rgba, bytes((10, 20, 30, 255, 1, 2, 3, 128)))

    try:
        decode_ps2(ps2_entry("T", 1, 8, 8, 8), ps2_record(0x13, True), bytes(64), bytes(1024))
        FAILURES.append("8x8 swizzled deberia rechazarse, el unswizzle necesita columnas de 16x4")
    except TpkError:
        pass


# ---------------------------------------------------------------- Xbox

def test_xbox() -> None:
    check("Morton 4x4", morton_order(4, 4), [0, 1, 4, 5, 2, 3, 6, 7, 8, 9, 12, 13, 10, 11, 14, 15])
    check("Morton 4x2", morton_order(4, 2), [0, 1, 4, 5, 2, 3, 6, 7])
    check("Morton 2x4", morton_order(2, 4), [0, 1, 2, 3, 4, 5, 6, 7])
    check("Morton 8x8 es permutacion", sorted(morton_order(8, 8)), list(range(64)))

    record = bytearray(60)
    record[0x0C] = 0x0B          # P8
    entry = ps2_entry("T", 1, 4, 4, 8)
    order = morton_order(4, 4)
    image = list(range(16))
    stored = bytearray(16)
    for raster, place in enumerate(order):
        stored[place] = image[raster]
    palette = b"".join(bytes((i, (2 * i) & 255, (3 * i) & 255, 255 - i)) for i in range(256))   # B, G, R, A
    fmt, rgba = decode_xbox(entry, bytes(record), bytes(stored), palette)
    check("P8 formato", fmt, "P8")
    check("P8 Morton + paleta BGRA", rgba, b"".join(bytes(((3 * i) & 255, (2 * i) & 255, i, 255 - i)) for i in image))

    record[0x0C] = 0x12          # LIN_A8R8G8B8
    fmt, rgba = decode_xbox(ps2_entry("T", 1, 2, 1, 32), bytes(record), bytes((1, 2, 3, 4, 5, 6, 7, 8)), b"")
    check("LIN_A8R8G8B8", rgba, bytes((3, 2, 1, 4, 7, 6, 5, 8)))

    record[0x0C] = 0x2A
    try:
        decode_xbox(entry, bytes(record), bytes(16), b"")
        FAILURES.append("un D3DFORMAT desconocido deberia rechazarse")
    except TpkError:
        pass


def test_dxt() -> None:
    red, blue = 0xF800, 0x001F
    # DXT1, four colours: row 0 = c0, row 1 = c1, row 2 = 2/3 c0 + 1/3 c1, row 3 = 1/3 c0 + 2/3 c1.
    indices = sum(k << (2 * (y * 4 + x)) for y, k in enumerate((0, 1, 2, 3)) for x in range(4))
    block = struct.pack("<HHI", red, blue, indices)
    rgba = decode_dxt(block, 4, 4, 1)
    check("DXT1 c0", rgba[0:4], bytes((255, 0, 0, 255)))
    check("DXT1 c1", rgba[16:20], bytes((0, 0, 255, 255)))
    check("DXT1 2/3", rgba[32:36], bytes((170, 0, 85, 255)))
    check("DXT1 1/3", rgba[48:52], bytes((85, 0, 170, 255)))
    # DXT1, three colours and transparent when c0 <= c1.
    block = struct.pack("<HHI", blue, red, 3 | (2 << 2))
    rgba = decode_dxt(block, 4, 4, 1)
    check("DXT1 transparente", rgba[0:4], bytes((0, 0, 0, 0)))
    check("DXT1 mitad", rgba[4:8], bytes((127, 0, 127, 255)))

    alpha = sum((i & 15) << (4 * i) for i in range(16))
    block = struct.pack("<Q", alpha) + struct.pack("<HHI", red, red, 0)
    rgba = decode_dxt(block, 4, 4, 3)
    check("DXT3 alfa explicito", [rgba[i * 4 + 3] for i in range(16)], [(i & 15) * 17 for i in range(16)])

    codes = [0, 1, 2, 7, 6, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]
    bits = sum(c << (3 * i) for i, c in enumerate(codes))
    block = bytes((200, 60)) + bits.to_bytes(6, "little") + struct.pack("<HHI", red, red, 0)
    rgba = decode_dxt(block, 4, 4, 5)
    check("DXT5 alfa interpolado", [rgba[i * 4 + 3] for i in range(5)],
          [200, 60, (6 * 200 + 60) // 7, (200 + 6 * 60) // 7, (2 * 200 + 5 * 60) // 7])
    block = bytes((60, 200)) + (6 | (7 << 3)).to_bytes(6, "little") + struct.pack("<HHI", red, red, 0)
    rgba = decode_dxt(block, 4, 4, 5)
    check("DXT5 modo de 6 valores: 0 y 255", [rgba[3], rgba[7]], [0, 255])

    try:
        decode_dxt(bytes(8), 8, 8, 1)
        FAILURES.append("DXT corto deberia rechazarse")
    except TpkError:
        pass


# ---------------------------------------------------------------- packs

def chunk(chunk_id: int, body: bytes) -> bytes:
    return struct.pack("<II", chunk_id, len(body)) + body


def jdlz_literals(data: bytes) -> bytes:
    """A JDLZ stream with every byte a literal: flag bytes of 0 every eight bytes."""
    body = bytearray((0, 0))
    for index, byte in enumerate(data):
        body.append(byte)
        if index % 8 == 7 and index + 1 < len(data):
            body.append(0)
    return b"JDLZ\x02\x10\x00\x00" + struct.pack("<II", len(data), 16 + len(body)) + bytes(body)


def header(name: str) -> bytes:
    body = bytearray(0x7C)
    body[4 : 4 + len(name)] = name.encode()
    return chunk(0x33310001, bytes(body))


def test_packs() -> None:
    rng = random.Random(3)
    # A PS2 pack: one 32x8 PSMT4 texture, swizzled; palette first in the data, then the pixels.
    nibbles = bytes(rng.randrange(16) for _ in range(32 * 8))
    swizzled = gs_swizzle8(nibbles, 32, 8)
    pixels = bytes(swizzled[i] | (swizzled[i + 1] << 4) for i in range(0, len(swizzled), 2))
    colours = [(i * 16, 255 - i * 16, i, 0x80) for i in range(16)]
    palette = ps2_palette_bytes(colours)
    key = name_hash("SYNTH_ICON")
    entry = ps2_entry("SYNTH_ICON", key, 32, 8, 4, image_at=64, palette_at=0, image_size=len(pixels), palette_size=64)
    tables = chunk(0xB3310000, header("SYNTH") + chunk(0x33310002, struct.pack("<II", key, 0))
                   + chunk(0x33310004, entry) + chunk(0x33310005, ps2_record(0x14, True)))
    prefix = chunk(0x80134000, bytes(16)) + struct.pack("<II", PACK, 0) + tables + struct.pack("<II", 0xB3320000, 0)
    data_at = len(prefix) + 8
    pad = (-data_at) % 128
    data = bytes([0x11]) * pad + palette + pixels
    bundle = bytearray(prefix + chunk(0x33320002, data))
    pack_at = len(chunk(0x80134000, bytes(16)))
    struct.pack_into("<I", bundle, pack_at + 4, len(bundle) - pack_at - 8)
    struct.pack_into("<I", bundle, prefix.rfind(struct.pack("<I", 0xB3320000)) + 4, len(chunk(0x33320002, data)))
    name, textures = read_pack(bytes(bundle), pack_at + 8, len(bundle), "ps2")
    check("pack PS2: nombre", name, "SYNTH")
    check("pack PS2: una textura", len(textures), 1)
    check("pack PS2: sin error", textures[0].error, "")
    check("pack PS2: pixeles", textures[0].rgba, want_rgba(nibbles, colours))
    check("pack PS2: hash", textures[0].hash, key)

    # A streamed Xbox pack: one 4x4 DXT1 texture, JDLZ-packed, entry and 60-byte record after the pixels.
    key = name_hash("SYNTH_STREAMED")
    block = struct.pack("<HHI", 0xF800, 0x001F, 0)
    entry = ps2_entry("SYNTH_STREAMED", key, 4, 4, 0x22, image_at=0x1000, palette_at=0x1008, image_size=8)
    record = bytearray(60)
    record[0x0C] = 0x0C
    blob = jdlz_literals(block + entry + bytes(record))
    table_at_placeholder = struct.pack("<6I", key, 0, len(blob), len(block) + 124 + 60, 0x100, 0)
    tables = chunk(0xB3310000, header("DYNAMIC") + chunk(0x33310002, struct.pack("<II", key, 0))
                   + chunk(0x33310003, table_at_placeholder))
    body = tables + chunk(0xB3320000, b"")
    bundle = bytearray(struct.pack("<II", PACK, len(body)) + body)
    blob_at = len(bundle)
    bundle += blob
    table = bundle.find(struct.pack("<I", 0x33310003)) + 8
    struct.pack_into("<I", bundle, table + 4, blob_at)
    _, textures = read_pack(bytes(bundle), 8, 8 + len(body), "xbox")
    check("pack Xbox: sin error", textures[0].error, "")
    check("pack Xbox: nombre", textures[0].tpk_name, "SYNTH_STREAMED")
    check("pack Xbox: DXT1 rojo", textures[0].rgba[:4], bytes((255, 0, 0, 255)))


# ---------------------------------------------------------------- HUFF

class BitWriter:
    def __init__(self) -> None:
        self.bits: list[int] = []

    def put(self, value: int, count: int) -> None:
        self.bits += [(value >> (count - 1 - i)) & 1 for i in range(count)]

    def number(self, value: int) -> None:
        """The inverse of the decoder's variable-length number."""
        if value < 4:
            self.put(value + 4, 3)
            return
        length = (value + 4).bit_length() - 1
        self.put(0, length - 2)
        self.put(1, 1)
        self.put(value + 4 - (1 << length), length)

    def bytes(self) -> bytes:
        bits = self.bits + [0] * (-len(self.bits) % 8 + 32)
        return bytes(sum(bits[i + k] << (7 - k) for k in range(8)) for i in range(0, len(bits), 8))


def huff_stream(kind: int, size: int, codes: list[tuple[str, int]]) -> bytes:
    """Symbols: escape 0x07 has code 0, 'A' (0x41) 10, 'B' (0x42) 11."""
    w = BitWriter()
    w.put(kind, 16)
    w.put(size, 24)
    w.put(0x07, 8)
    w.number(1)               # one code of length 1
    w.number(2)               # two of length 2: the code space is full
    w.number(7)               # 0xFF -> 0x07: eight unused symbols
    w.number(57)              # 0x07 -> 0x41
    w.number(0)               # 0x41 -> 0x42
    for what, value in codes:
        if what == "A":
            w.put(0b10, 2)
        elif what == "B":
            w.put(0b11, 2)
        elif what == "run":
            w.put(0, 1)
            w.number(value)
        elif what == "literal":
            w.put(0, 1)
            w.number(0)
            w.put(0, 1)
            w.put(value, 8)
        elif what == "end":
            w.put(0, 1)
            w.number(0)
            w.put(1, 1)
    body = w.bytes()
    return b"HUFF\x01\x10\x00\x00" + struct.pack("<II", size, 16 + len(body)) + body


def test_huff() -> None:
    for value in (0, 1, 3, 4, 5, 11, 12, 100, 1000, 70000):
        w = BitWriter()
        w.number(value)
        check(f"numero {value}", ea_huff._number(ea_huff._Bits(w.bytes(), 0)), value)

    codes = [("A", 0), ("A", 0), ("B", 0), ("run", 3), ("literal", 0x99), ("end", 0)]
    check("HUFF 0x30FB", ea_huff.decompress(huff_stream(0x30FB, 7, codes)), bytes((0x41, 0x41, 0x42, 0x42, 0x42, 0x42, 0x99)))
    check("HUFF 0x32FB (delta)", ea_huff.decompress(huff_stream(0x32FB, 7, codes)),
          bytes((0x41, 0x82, 0xC4, 0x06, 0x48, 0x8A, 0x23)))
    try:
        ea_huff.decompress(huff_stream(0x30FB, 8, codes))
        FAILURES.append("HUFF con tamano equivocado deberia rechazarse")
    except ea_huff.HuffError:
        pass


def test_file_names() -> None:
    # Three textures share a cut name; the middle one is the one whose hash is the name's own.
    exact = name_hash("SYNTH_PAD")
    textures = [Texture("P", "SYNTH_PAD", 0x11111111), Texture("P", "SYNTH_PAD", exact),
                Texture("P", "SYNTH_PAD", 0x22222222), Texture("P", "OTHER", 0x33333333)]
    check("nombre exacto sin sufijo", [n for _, n in file_names(textures, {})],
          ["SYNTH_PAD_11111111", "SYNTH_PAD", "SYNTH_PAD_22222222", "OTHER"])
    textures[1] = Texture("P", "SYNTH_PAD", 0x44444444)
    check("sin nombre exacto, el primero sin sufijo", [n for _, n in file_names(textures, {})][:3],
          ["SYNTH_PAD", "SYNTH_PAD_44444444", "SYNTH_PAD_22222222"])
    check("nombre completo del diccionario", file_names([Texture("P", "CUT", 5)], {5: "Full_name"}),
          [("Full_name", "Full_name")])


def main() -> int:
    check("hash del juego", name_hash("LANG_SPANISH"), 0x0016E856)
    test_file_names()
    test_ps2()
    test_xbox()
    test_dxt()
    test_packs()
    test_huff()
    if FAILURES:
        print(f"{len(FAILURES)} fallos:")
        for failure in FAILURES:
            print("  " + failure)
        return 1
    print("console_tpk: todas las pruebas pasan")
    return 0


if __name__ == "__main__":
    sys.exit(main())
