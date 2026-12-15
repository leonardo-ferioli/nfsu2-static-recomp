#!/usr/bin/env python3
"""Checks console_tpk_pc.py on packs this test builds itself; no data of the game is in the repository.

Every conversion is checked the same way the tool checks itself: the built pack, read back as PC by console_tpk.py,
must give the same RGBA as the console original read as console. On top of that, the layout rules the PC build's
packs follow (hashes in order, data chunk at a multiple of 128, blobs at multiples of 64, the 32-byte record).

    python tools/console_tpk_pc_tests.py
"""

from __future__ import annotations

import random
import struct
import sys

sys.path.insert(0, __file__.rsplit("tools", 1)[0] + "tools")

import console_tpk_pc as pc  # noqa: E402
from console_tpk import PACK, find_packs, morton_order, name_hash, read_pack  # noqa: E402
from console_tpk_tests import chunk, gs_swizzle8, header, jdlz_literals, ps2_entry, ps2_palette_bytes  # noqa: E402

FAILURES: list[str] = []


def check(what: str, got, want) -> None:
    if got != want:
        FAILURES.append(f"{what}: {got!r} != {want!r}" if len(repr(got)) < 120 else f"{what}: distinto")


# ---------------------------------------------------------------- building synthetic packs

def entry(name: str, w: int, h: int, code: int, image_size: int, palette_size: int, levels: int = 1,
          usage: int = 0) -> bytes:
    e = bytearray(ps2_entry(name, name_hash(name), w, h, code, 0, 0, image_size, palette_size))
    e[0x4E] = levels
    e[0x56] = usage
    return bytes(e)


def plain_pack(textures: list[tuple[bytes, bytes, bytes, bytes]], record_size: int) -> bytes:
    """A whole bundle holding one plain pack: (entry, record, image, palette) per texture, data at 128-byte steps."""
    data = bytearray()
    entries = []
    for e, _, image, palette in textures:
        e = bytearray(e)
        palette_at = 0
        if palette:
            data += bytes(-len(data) % 128)
            palette_at = len(data)
            data += palette
        data += bytes(-len(data) % 128)
        struct.pack_into("<II", e, 0x30, len(data), palette_at)
        data += image
        entries.append(bytes(e))
    order = sorted(range(len(textures)), key=lambda i: struct.unpack_from("<I", entries[i], 0x24)[0])
    tables = chunk(0xB3310000, header("SYNTH")
                   + chunk(0x33310002, b"".join(entries[i][0x24:0x28] + bytes(4) for i in order))
                   + chunk(0x33310004, b"".join(entries[i] for i in order))
                   + chunk(0x33310005, b"".join(textures[i][1].ljust(record_size, b"\0") for i in order)))
    body = bytearray(chunk(0, bytes(0x30)) + tables)
    body += pc._pad_to(8 + len(body), 0)
    part = bytearray(chunk(0x33320001, bytes(0x18)))
    part += pc._pad_to(8 + len(body) + 8 + len(part), 0)
    part += chunk(0x33320002, b"\x11" * 120 + bytes(data))
    body += chunk(0xB3320000, bytes(part))
    return chunk(PACK, bytes(body))


def streamed_file(textures: list[tuple[bytes, bytes, bytes, bytes]]) -> bytes:
    """A whole streamed-pack file, each texture a JDLZ blob (all literals) of pixels, palette, entry and record."""
    blobs = []
    for e, record, image, palette in textures:
        e = bytearray(e)
        struct.pack_into("<II", e, 0x30, 0x1000, 0x1000 + len(image))
        blobs.append((struct.unpack_from("<I", e, 0x24)[0], jdlz_literals(image + palette + bytes(e) + record),
                      len(image) + len(palette) + 124 + len(record)))
    blobs.sort()
    table = b"".join(struct.pack("<6I", k, 0, len(b), u, 0x100, 0) for k, b, u in blobs)
    tables = chunk(0xB3310000, header("DYNAMIC") + chunk(0x33310002, b"".join(struct.pack("<II", k, 0) for k, _, _ in blobs))
                   + chunk(0x33310003, table))
    body = chunk(0, bytes(0x30)) + tables + chunk(0xB3320000, chunk(0x33320001, bytes(0x18)))
    out = bytearray(chunk(PACK, body))
    at = out.find(struct.pack("<I", 0x33310003)) + 8
    for index, (_, blob, _) in enumerate(blobs):
        out += bytes(-len(out) % 64)
        struct.pack_into("<I", out, at + index * 24 + 4, len(out))
        out += blob
    return bytes(out)


def pack_span(data: bytes) -> tuple[int, int]:
    return find_packs(data)[0]


def compare(what: str, built: bytes, built_span, console: bytes, console_span, platform: str, pc_original=None) -> None:
    problems = pc.verify(built, *built_span, console, *console_span, platform, pc_original)
    check(f"{what}: pixeles iguales", problems, [])


# ---------------------------------------------------------------- textures

rng = random.Random(11)


def ps2_textures() -> list[tuple[bytes, bytes, bytes, bytes]]:
    out = []
    colours = [(rng.randrange(256), rng.randrange(256), rng.randrange(256), rng.randrange(0x81)) for _ in range(256)]
    image = bytes(rng.randrange(256) for _ in range(32 * 16))
    record = bytearray(84)
    record[4], record[0x17] = 0x13, 1
    out.append((entry("PS2_EIGHT", 32, 16, 8, len(image), 1024, usage=2), bytes(record), gs_swizzle8(image, 32, 16),
                ps2_palette_bytes(colours)))
    nibbles = bytes(rng.randrange(16) for _ in range(32 * 8))
    swizzled = gs_swizzle8(nibbles, 32, 8)
    packed = bytes(swizzled[i] | (swizzled[i + 1] << 4) for i in range(0, len(swizzled), 2))
    record = bytearray(84)
    record[4], record[0x17] = 0x14, 1
    out.append((entry("PS2_FOUR", 32, 8, 4, len(packed), 64, usage=1), bytes(record), packed,
                ps2_palette_bytes(colours[:16])))
    raw = bytes(rng.randrange(256) if i % 4 != 3 else rng.randrange(0x81) for i in range(8 * 8 * 4))
    record = bytearray(84)
    record[4] = 0x00
    out.append((entry("PS2_TRUE", 8, 8, 32, len(raw), 0), bytes(record), raw, b""))
    return out


def xbox_textures() -> list[tuple[bytes, bytes, bytes, bytes]]:
    out = []
    # P8 8x8 with 4 levels, each Morton-swizzled on its own.
    levels = [bytes(rng.randrange(256) for _ in range((8 >> l) ** 2)) for l in range(4)]
    stored = b""
    for level, data in enumerate(levels):
        size = 8 >> level
        swz = bytearray(len(data))
        for raster, place in enumerate(morton_order(size, size)):
            swz[place] = data[raster]
        stored += bytes(swz)
    record = bytearray(60)
    record[0x0C] = 0x0B
    out.append((entry("XB_PALETTED", 8, 8, 8, len(stored), 1024, levels=4, usage=1), bytes(record), stored,
                bytes(rng.randrange(256) for _ in range(1024))))
    # DXT3 16x8 with 2 levels, as stored.
    dxt = bytes(rng.randrange(256) for _ in range(4 * 2 * 16 + 2 * 1 * 16))   # 16x8 and 8x4 DXT3 blocks
    record = bytearray(60)
    record[0x0C] = 0x0E
    out.append((entry("XB_DXT", 16, 8, 0x24, len(dxt), 0, levels=2, usage=2), bytes(record), dxt, b""))
    # A8R8G8B8 4x4, swizzled.
    argb = bytes(rng.randrange(256) for _ in range(4 * 4 * 4))
    record = bytearray(60)
    record[0x0C] = 0x06
    out.append((entry("XB_TRUE", 4, 4, 0x20, len(argb), 0), bytes(record), argb, b""))
    return out


def pc_textures() -> list[tuple[bytes, bytes, bytes, bytes]]:
    """What a PC pack holds already: one texture the consoles replace (same name as XB_DXT) and one they lack."""
    out = []
    for name in ("XB_DXT", "PC_ONLY"):
        image = bytes(rng.randrange(256) for _ in range(16 * 8))
        e = entry(name, 16, 8, 0x24, len(image), 0, usage=2)
        out.append((e, pc.pc_record(e, "DXT3"), image, b""))
    return out


# ---------------------------------------------------------------- tests

def test_records() -> None:
    e = bytearray(124)
    for usage, want in ((0, (0, 6)), (1, (1, 6)), (2, (1, 2)), (3, (1, 6))):
        e[0x56] = usage
        record = pc.pc_record(bytes(e), "P8")
        check(f"registro, uso {usage}", (struct.unpack_from("<I", record, 8)[0], struct.unpack_from("<I", record, 0x10)[0]),
              want)
        check(f"registro, uso {usage}: +0x0C", struct.unpack_from("<I", record, 0x0C)[0], 5)
    check("registro P8: D3DFMT 0x29", pc.pc_record(bytes(e), "P8")[0x14:0x18], b"\x29\0\0\0")
    check("registro DXT1: FourCC", pc.pc_record(bytes(e), "DXT1")[0x14:0x18], b"DXT1")


def test_plain(platform: str, textures) -> None:
    console = plain_pack(textures, 84 if platform == "ps2" else 60)
    pc_bundle = plain_pack(pc_textures(), 32)
    cs, ce = pack_span(console)
    ps, pe = pack_span(pc_bundle)
    for base_mod in (0, 8, 77):
        payload = pc.pc_pack_from_console(pc_bundle[ps:pe], console[cs:ce], platform, base_mod)
        built = bytes(base_mod) + payload
        span = (base_mod, len(built))
        compare(f"{platform} con PC, base_mod {base_mod}", built, span, console, (cs, ce), platform, (pc_bundle, ps, pe))
        _, got = read_pack(built, *span, "pc")
        keys = [t.hash for t in got]
        check(f"{platform}: ordenado por hash", keys, sorted(keys))
        check(f"{platform}: PC + consola sin repetir", len(keys), len(set(keys)))
        check(f"{platform}: conserva la del PC que la consola no tiene", name_hash("PC_ONLY") in keys, True)
        parts = pc._parts(built, *span)
        data_at = parts[pc.PACK_DATA][0]
        check(f"{platform}: 0x33320002 a 8 de un multiplo de 128", data_at % 128, 8)
        for raw in pc.raw_textures(built, *span):
            check(f"{platform}: imagen alineada a 128", struct.unpack_from("<I", raw.entry, 0x30)[0] % 128, 0)
    payload = pc.pc_pack_from_console(None, console[cs:ce], platform, 8)
    built = bytes(8) + payload
    compare(f"{platform} sin pack de PC", built, (8, len(built)), console, (cs, ce), platform)
    check(f"{platform} sin pack de PC: todas", len(read_pack(built, 8, len(built), "pc")[1]), len(textures))


def test_streamed(platform: str, textures) -> None:
    console = streamed_file(textures)
    pc_file = streamed_file(pc_textures())
    built = pc.pc_streamed_from_console(pc_file, console, platform)
    compare(f"{platform} streamed", built, pack_span(built), console, pack_span(console), platform,
            (pc_file, *pack_span(pc_file)))
    parts = pc._parts(built, *pack_span(built))
    table_at, table_size = parts[pc.PACK_STREAMED]
    offsets = [struct.unpack_from("<6I", built, table_at + i * 24)[1] for i in range(table_size // 24)]
    check(f"{platform} streamed: blobs a multiplos de 64", [o % 64 for o in offsets], [0] * len(offsets))
    keys = {struct.unpack_from("<I", t[0], 0x24)[0] for t in textures + pc_textures()}
    check(f"{platform} streamed: PC + consola, sin repetir", len(offsets), len(keys))


def test_origin() -> None:
    console = plain_pack(ps2_textures(), 84)
    cs, ce = pack_span(console)
    check("origen del payload deducido", pc.payload_origin(console[cs:ce]), cs % 128)


def main() -> int:
    test_records()
    test_origin()
    test_plain("ps2", ps2_textures())
    test_plain("xbox", xbox_textures())
    test_streamed("ps2", ps2_textures())
    test_streamed("xbox", xbox_textures())
    if FAILURES:
        print(f"{len(FAILURES)} fallos:")
        for failure in FAILURES:
            print("  " + failure)
        return 1
    print("console_tpk_pc: todas las pruebas pasan")
    return 0


if __name__ == "__main__":
    sys.exit(main())
