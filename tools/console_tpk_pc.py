#!/usr/bin/env python3
"""Builds TPK packs in the PC build's format out of the console discs' ones, so the PC game can load the console art.

Nothing is recompressed: each texture is turned into the PC format that holds the same pixels exactly.

  Xbox DXT1/DXT3/DXT5  the bytes as they are, all mip levels (the Xbox keeps DXT blocks in raster order, as the PC does)
  Xbox P8, A8R8G8B8    the Morton swizzle undone level by level; P8 keeps its BGRA palette
  PS2 PSMT8, PSMT4     P8: the GS swizzle undone, the CSM1 palette put in order, RGBA turned into BGRA, alpha 0..0x80
                       scaled to 0..255; a 16-colour palette is padded to 256. One mip level: the discs keep no others
  PS2 PSMCT32          A8R8G8B8 (BGRA bytes), alpha scaled the same way

What the PC needs, read from the PC build's own packs (894 textures checked against the consoles' with the same hash):

  * The 124-byte entry is the same on every platform except bytes 0x30-0x4E: offsets and sizes of image and palette,
    0x40 the size of mip level 0, width, height, log2 of both, 0x4A the format (0x08 P8, 0x20 A8R8G8B8, 0x22/0x24/0x26
    DXT1/3/5), 0x4C always 0, 0x4D 1 for P8 only, 0x4E the number of mip levels. The rest is kept from the console.
  * Each texture has a 32-byte record: +0x08 and +0x10 follow byte 0x56 of the entry (0 -> 0 and 6, 2 -> 1 and 2,
    otherwise 1 and 6, with no exception in the PC data), +0x0C is 5 and +0x14 the FourCC or D3DFORMAT (0x29 P8,
    0x15 A8R8G8B8).
  * Hashes and entries are sorted by hash. In the data, palettes come first and then the images, each at a multiple of
    128 from the data base; the data base is the first multiple of 128 after the start of chunk 0x33320002, whose
    header sits at a multiple of 128 (0x78 bytes of 0x11 between). Its parent 0xB3320000 also starts at a multiple of
    128; zero chunks pad the tables to get there.
  * A streamed pack (DYNTEX.BIN, LANGUAGETEXTURES.BIN) is a whole file: per texture a JDLZ blob, at a multiple of 64 in
    the file, of [pixels][palette][entry][record], listed in 0x33310003 with its offset in the file.

    python tools/console_tpk_pc.py "<PC>/GLOBAL/DYNTEX.BIN" "assets console/ps2/GLOBAL/DYNTEX.BIN" ps2 out/DYNTEX.BIN

Each built pack can be checked with `verify`: it decodes the result as PC and the console original as console and
compares the RGBA of every texture.
"""

from __future__ import annotations

import argparse
import struct
import sys
from dataclasses import dataclass, replace

sys.path.insert(0, __file__.rsplit("tools", 1)[0] + "tools")

from console_tpk import (DATA_ALIGN, ENTRY_SIZE, PACK, PACK_CONSOLE, PACK_DATA, PACK_ENTRIES, PACK_HEADER,  # noqa: E402
                         PACK_STREAMED, PSMCT32, PSMT4, PSMT8, STREAMED_SIZE, TpkError, _collect, chunks, csm1,
                         find_packs, morton_order, ps2_alpha, ps2_unswizzle_order, read_pack)
from ea_huff import decompress as huff_decompress, is_huff  # noqa: E402
from jdlz import compress, decompress as jdlz_decompress, is_jdlz  # noqa: E402

PC_RECORD = 32
TABLES = 0xB3310000
DATA = 0xB3320000
DATA_HEADER = 0x33320001
HASHES = 0x33310002
PAD = 0x11
BLOB_ALIGN = 64
# name -> (entry byte 0x4A, record bytes 0x14..0x18, bytes per pixel or 0 for blocks)
PC_FORMATS = {
    "P8": (0x08, struct.pack("<I", 0x29), 1),
    "A8R8G8B8": (0x20, struct.pack("<I", 0x15), 4),
    "DXT1": (0x22, b"DXT1", 0),
    "DXT3": (0x24, b"DXT3", 0),
    "DXT5": (0x26, b"DXT5", 0),
}
XBOX_TO_PC = {0x0C: "DXT1", 0x0E: "DXT3", 0x0F: "DXT5", 0x0B: "P8", 0x06: "A8R8G8B8", 0x12: "A8R8G8B8"}
XBOX_SWIZZLED = {0x0B, 0x06}


@dataclass
class Raw:
    """A texture as stored: its entry, its platform record, its image (all mip levels) and its palette."""
    key: int
    entry: bytes
    record: bytes
    image: bytes
    palette: bytes


# ---------------------------------------------------------------- reading the raw textures

def _parts(data: bytes, start: int, end: int) -> dict[int, tuple[int, int]]:
    parts: dict[int, tuple[int, int]] = {}
    _collect(data, start, end, parts)
    return parts


def payload_origin(payload: bytes) -> int:
    """Where (mod 128) a pack's payload sat in its bundle, from the one thing every pack on the three platforms
    shares: its 0xB3320000 chunk starts at a multiple of 128."""
    for chunk_id, at, _size in chunks(payload, 0, len(payload)):
        if chunk_id == DATA:
            return (-(at - 8)) % DATA_ALIGN
    raise TpkError("el pack no tiene chunk 0xB3320000")


def raw_textures(data: bytes, start: int, end: int, origin: int = 0) -> list[Raw]:
    """Every texture of a pack (plain or streamed) with its bytes as stored. `origin` is where (mod 128) data[0] sat in
    the bundle: 0 for a whole bundle, payload_origin() for a pack's payload on its own."""
    parts = _parts(data, start, end)
    out = []
    if PACK_ENTRIES in parts:
        entries_at, entries_size = parts[PACK_ENTRIES]
        count = entries_size // ENTRY_SIZE
        record_at, record_size = parts[PACK_CONSOLE]
        stride = record_size // count
        data_at, data_size = parts[PACK_DATA]
        base = (data_at + origin + DATA_ALIGN - 1) // DATA_ALIGN * DATA_ALIGN - origin
        if any(b != PAD for b in data[data_at:base]):
            raise TpkError("la base de datos no cae tras el relleno 0x11: posicion del pack mal deducida")
        for i in range(count):
            entry = data[entries_at + i * ENTRY_SIZE : entries_at + (i + 1) * ENTRY_SIZE]
            image_at, palette_at, image_size, palette_size = struct.unpack_from("<4I", entry, 0x30)
            out.append(Raw(struct.unpack_from("<I", entry, 0x24)[0], entry,
                           data[record_at + i * stride : record_at + (i + 1) * stride],
                           data[base + image_at : base + image_at + image_size],
                           data[base + palette_at : base + palette_at + palette_size]))
        return out
    if PACK_STREAMED in parts:
        table_at, table_size = parts[PACK_STREAMED]
        for i in range(table_size // STREAMED_SIZE):
            key, offset, packed, unpacked, _, _ = struct.unpack_from("<6I", data, table_at + i * STREAMED_SIZE)
            blob = data[offset : offset + packed]
            body = huff_decompress(blob) if is_huff(blob) else jdlz_decompress(blob) if is_jdlz(blob) else None
            if body is None or len(body) != unpacked:
                raise TpkError(f"blob 0x{key:08X} ilegible")
            at = body.rfind(struct.pack("<I", key)) - 0x24
            entry = body[at : at + ENTRY_SIZE]
            image_at, palette_at, image_size, palette_size = struct.unpack_from("<4I", entry, 0x30)
            out.append(Raw(key, entry, body[at + ENTRY_SIZE :], body[:image_size],
                           body[palette_at - image_at : palette_at - image_at + palette_size]))
        return out
    raise TpkError("el pack no tiene ni 0x33310004 ni 0x33310003")


# ---------------------------------------------------------------- converting one texture

def _level_sizes(width: int, height: int, fmt: str, levels: int) -> list[tuple[int, int, int]]:
    out = []
    for level in range(levels):
        w, h = max(1, width >> level), max(1, height >> level)
        _, _, bpp = PC_FORMATS[fmt]
        size = w * h * bpp if bpp else max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * (8 if fmt == "DXT1" else 16)
        out.append((w, h, size))
    return out


def _unmorton(image: bytes, width: int, height: int, fmt: str, levels: int) -> bytes:
    out = bytearray()
    at = 0
    unit = PC_FORMATS[fmt][2]
    for w, h, size in _level_sizes(width, height, fmt, levels):
        level = image[at : at + size]
        order = morton_order(w, h)
        out += b"".join(level[i * unit : (i + 1) * unit] for i in order)
        at += size
    return bytes(out)


def _ps2_bgra(raw: bytes, colours: int) -> bytes:
    """A PS2 palette (CSM1 for 256 colours, RGBA, alpha to 0x80) as the PC's BGRA, padded to 256 colours."""
    out = bytearray(1024)
    for index in range(colours):
        slot = csm1(index) if colours == 256 else index
        r, g, b, a = raw[slot * 4 : slot * 4 + 4]
        out[index * 4 : index * 4 + 4] = bytes((b, g, r, ps2_alpha(a)))
    return bytes(out)


def pc_record(entry: bytes, fmt: str) -> bytes:
    usage = entry[0x56]
    record = bytearray(PC_RECORD)
    struct.pack_into("<III", record, 0x08, 1 if usage else 0, 5, 2 if usage == 2 else 6)
    record[0x14:0x18] = PC_FORMATS[fmt][1]
    return bytes(record)


def pc_entry(entry: bytes, fmt: str, image_size: int, level0: int, palette_size: int, levels: int) -> bytes:
    """The entry with the PC's own bytes 0x30-0x4E; offsets are filled in when the pack is laid out."""
    out = bytearray(entry)
    struct.pack_into("<5I", out, 0x30, 0, 0, image_size, palette_size, level0)
    out[0x4A] = PC_FORMATS[fmt][0]
    out[0x4B] = 0
    out[0x4C] = 0
    out[0x4D] = 1 if fmt == "P8" else 0
    out[0x4E] = levels
    return bytes(out)


def to_pc(tex: Raw, platform: str) -> Raw:
    """One texture of `platform` in the PC's format, same pixels."""
    if platform == "pc":
        return tex
    width, height = struct.unpack_from("<HH", tex.entry, 0x44)
    if platform == "xbox":
        code = tex.record[0x0C]
        if code not in XBOX_TO_PC:
            raise TpkError(f"D3DFORMAT 0x{code:02X} sin equivalente de PC")
        fmt = XBOX_TO_PC[code]
        levels = max(1, tex.entry[0x4E])
        sizes = _level_sizes(width, height, fmt, levels)
        if sum(s for _, _, s in sizes) != len(tex.image):
            raise TpkError(f"{len(tex.image)} bytes de imagen no cuadran con {levels} niveles {fmt} de {width}x{height}")
        image = _unmorton(tex.image, width, height, fmt, levels) if code in XBOX_SWIZZLED else tex.image
        palette = tex.palette[:1024] if fmt == "P8" else b""
        if fmt == "P8" and len(palette) != 1024:
            raise TpkError("P8 sin paleta de 256 colores")
        entry = pc_entry(tex.entry, fmt, len(image), sizes[0][2], len(palette), levels)
        return Raw(tex.key, entry, pc_record(entry, fmt), image, palette)
    if platform == "ps2":
        psm, swizzled = tex.record[4], tex.record[0x17] & 1
        count = width * height
        if psm in (PSMT8, PSMT4):
            if psm == PSMT8:
                indices = tex.image[:count]
                palette = _ps2_bgra(tex.palette, 256)
            else:
                indices = bytearray(count)
                indices[0::2] = bytes(b & 15 for b in tex.image[: count // 2])
                indices[1::2] = bytes(b >> 4 for b in tex.image[: count // 2])
                palette = _ps2_bgra(tex.palette, 16)
            if len(indices) != count:
                raise TpkError(f"{len(tex.image)} bytes para {width}x{height}")
            if swizzled:
                indices = bytes(indices[i] for i in ps2_unswizzle_order(width, height))
            image = bytes(indices)
            fmt = "P8"
        elif psm == PSMCT32 and not swizzled:
            raw = tex.image[: count * 4]
            out = bytearray(len(raw))
            out[0::4], out[1::4], out[2::4] = raw[2::4], raw[1::4], raw[0::4]
            out[3::4] = bytes(ps2_alpha(a) for a in raw[3::4])
            image, palette, fmt = bytes(out), b"", "A8R8G8B8"
        else:
            raise TpkError(f"formato del GS 0x{psm:02X} sin equivalente de PC")
        entry = pc_entry(tex.entry, fmt, len(image), len(image), len(palette), 1)
        return Raw(tex.key, entry, pc_record(entry, fmt), image, palette)
    raise TpkError(f"plataforma desconocida: {platform}")


def merge(pc: list[Raw], console: list[Raw], platform: str) -> tuple[list[Raw], list[str]]:
    """PC textures, replaced by the console's of the same hash, plus the console's the PC lacks; sorted by hash.
    A console texture that cannot be converted leaves the PC's in place (or is left out) and is reported."""
    textures = {t.key: t for t in pc}
    problems = []
    for tex in console:
        try:
            textures[tex.key] = to_pc(tex, platform)
        except TpkError as exc:
            name = tex.entry[0x0C:0x24].split(b"\0")[0].decode("latin1")
            problems.append(f"{name} 0x{tex.key:08X}: {exc}")
    return [textures[k] for k in sorted(textures)], problems


# ---------------------------------------------------------------- writing packs

def _chunk(chunk_id: int, body: bytes) -> bytes:
    return struct.pack("<II", chunk_id, len(body)) + body


def _first(data: bytes, start: int, end: int, chunk_id: int) -> bytes | None:
    for cid, at, size in chunks(data, start, end):
        if cid == chunk_id:
            return data[at : at + size]
    return None


def _pad_to(position: int, target: int) -> bytes:
    """A zero chunk that, written at `position`, makes the next chunk start at `target` mod 128."""
    size = (target - (position + 8)) % DATA_ALIGN
    return _chunk(0, bytes(size))


def _shell(pc_pack: bytes) -> tuple[bytes, bytes, bytes]:
    """A pack's leading zero chunk, its header (0x33310001) and its data header (0x33320001). The three are laid out
    alike on every platform, so a console pack's serve when the PC has no pack of that name."""
    lead = _first(pc_pack, 0, len(pc_pack), 0)
    tables = _first(pc_pack, 0, len(pc_pack), TABLES)
    data = _first(pc_pack, 0, len(pc_pack), DATA)
    if tables is None or data is None:
        raise TpkError("el pack de PC no tiene tablas o datos")
    header = _first(tables, 0, len(tables), PACK_HEADER)
    data_header = _first(data, 0, len(data), DATA_HEADER)
    if header is None or data_header is None:
        raise TpkError("el pack de PC no tiene 0x33310001 o 0x33320001")
    return (lead if lead is not None else bytes(0x30)), header, data_header


def _layout(textures: list[Raw]) -> tuple[list[Raw], bytes]:
    """Palettes first, then images, each at a multiple of 128 from the data base."""
    blob = bytearray()
    palette_at: dict[int, int] = {}
    image_at: dict[int, int] = {}
    for tex in textures:
        if tex.palette:
            blob += bytes(-len(blob) % DATA_ALIGN)
            palette_at[tex.key] = len(blob)
            blob += tex.palette
    for tex in textures:
        blob += bytes(-len(blob) % DATA_ALIGN)
        image_at[tex.key] = len(blob)
        blob += tex.image
    placed = []
    for tex in textures:
        entry = bytearray(tex.entry)
        struct.pack_into("<II", entry, 0x30, image_at[tex.key], palette_at.get(tex.key, 0))
        placed.append(replace(tex, entry=bytes(entry)))
    return placed, bytes(blob)


def build_pack(pc_pack: bytes, textures: list[Raw], base_mod: int) -> bytes:
    """The payload of a 0xB3300000 chunk in the PC format, to be written where (position % 128) == base_mod."""
    lead, header, data_header = _shell(pc_pack)
    placed, data = _layout(textures)
    tables = _chunk(TABLES, _chunk(PACK_HEADER, header)
                    + _chunk(HASHES, b"".join(struct.pack("<II", t.key, 0) for t in placed))
                    + _chunk(PACK_ENTRIES, b"".join(t.entry for t in placed))
                    + _chunk(PACK_CONSOLE, b"".join(t.record for t in placed)))
    out = bytearray(_chunk(0, lead) + tables)
    out += _pad_to(base_mod + len(out), 0)
    data_part = bytearray(_chunk(DATA_HEADER, data_header))
    data_part += _pad_to(base_mod + len(out) + 8 + len(data_part), 0)
    data_part += _chunk(PACK_DATA, bytes([PAD]) * (DATA_ALIGN - 8) + data)
    out += _chunk(DATA, bytes(data_part))
    return bytes(out)


def pc_pack_from_console(pc_pack: bytes | None, console_pack: bytes, platform: str, base_mod: int,
                         pc_origin: int | None = None, console_origin: int | None = None) -> bytes:
    """The PC pack's payload rebuilt with the console's textures (see merge). The inputs are payloads of 0xB3300000
    chunks; where each sat in its bundle (mod 128) is worked out with payload_origin() unless given.

    With pc_pack None (a pack only the console has, such as GlobalTexturesXBOX.tpk or GlobalTexturesPSX2.tpk with the
    button glyphs) the pack is built from the console's alone: its header (name, path, hash), everything else in the
    PC's format. Raises if a console texture cannot be converted, so nothing is half done; use merge and build_pack to
    accept a partial result."""
    console_origin = payload_origin(console_pack) if console_origin is None else console_origin
    pc_textures: list[Raw] = []
    if pc_pack is not None:
        pc_origin = payload_origin(pc_pack) if pc_origin is None else pc_origin
        pc_textures = raw_textures(pc_pack, 0, len(pc_pack), pc_origin)
    textures, problems = merge(pc_textures, raw_textures(console_pack, 0, len(console_pack), console_origin), platform)
    if problems:
        raise TpkError("texturas sin convertir: " + "; ".join(problems))
    return build_pack(pc_pack if pc_pack is not None else console_pack, textures, base_mod % DATA_ALIGN)


def pc_streamed_from_console(pc_file: bytes, console_file: bytes, platform: str) -> bytes:
    """A whole streamed-pack file (DYNTEX.BIN, LANGUAGETEXTURES.BIN) in the PC's format with the console's textures."""
    pc_packs, console_packs = find_packs(pc_file), find_packs(console_file)
    if len(pc_packs) != 1 or len(console_packs) != 1:
        raise TpkError("se espera un pack por fichero")
    (ps, pe), (cs, ce) = pc_packs[0], console_packs[0]
    textures, problems = merge(raw_textures(pc_file, ps, pe), raw_textures(console_file, cs, ce), platform)
    if problems:
        raise TpkError("texturas sin convertir: " + "; ".join(problems))
    lead, header, data_header = _shell(pc_file[ps:pe])

    blobs = []
    for tex in textures:
        entry = bytearray(tex.entry)
        image_at = struct.unpack_from("<I", entry, 0x30)[0]
        struct.pack_into("<I", entry, 0x34, image_at + len(tex.image) if tex.palette else 0)
        # Packed for real, so the stream is smaller than the data, as the PC's own blobs are (at most 54% of theirs): the game unpacks a
        # .lzc in place and a stream bigger than its data overran it; a streamed texture may be unpacked the same way. Only noise does not
        # shrink, and JDLZ is the only form a blob takes, so such a blob goes as it comes out.
        blobs.append(compress(tex.image + tex.palette + bytes(entry) + tex.record))
    unpacked = [len(t.image) + len(t.palette) + ENTRY_SIZE + len(t.record) for t in textures]

    def assemble(offsets: list[int] | None) -> bytes:
        """The file, with the blobs at `offsets`; None for a dry run without blobs (the tables keep their size)."""
        placed = offsets if offsets is not None else [0] * len(blobs)
        records = b"".join(struct.pack("<6I", t.key, o, len(b), u, 0x100, 0)
                           for t, o, b, u in zip(textures, placed, blobs, unpacked))
        tables = _chunk(TABLES, _chunk(PACK_HEADER, header)
                        + _chunk(HASHES, b"".join(struct.pack("<II", t.key, 0) for t in textures))
                        + _chunk(PACK_STREAMED, records))
        body = bytearray(_chunk(0, lead) + tables)
        body += _pad_to(8 + len(body), 0)
        data_part = bytearray(_chunk(DATA_HEADER, data_header))
        data_part += _pad_to(8 + len(body) + 8 + len(data_part), 0)
        start = 8 + len(body) + 8 + len(data_part) + 8          # where 0x33320002's payload begins in the file
        payload = bytearray(bytes([PAD]) * (-start % DATA_ALIGN))
        for blob, offset in zip(blobs, offsets or []):
            payload += bytes(offset - start - len(payload))
            payload += blob
        payload += bytes(-(start + len(payload)) % BLOB_ALIGN)
        data_part += _chunk(PACK_DATA, bytes(payload))
        body += _chunk(DATA, bytes(data_part))
        return _chunk(PACK, bytes(body))

    # The tables' size does not depend on the offsets, so one dry run fixes where the blobs go.
    probe = assemble(None)
    start = _streamed_payload_start(probe)
    offsets, at = [], (start + DATA_ALIGN - 1) // DATA_ALIGN * DATA_ALIGN
    for blob in blobs:
        offsets.append(at)
        at = (at + len(blob) + BLOB_ALIGN - 1) // BLOB_ALIGN * BLOB_ALIGN
    return assemble(offsets)


def _streamed_payload_start(file: bytes) -> int:
    for start, end in find_packs(file):
        parts = _parts(file, start, end)
        return parts[PACK_DATA][0]
    raise TpkError("sin pack")


# ---------------------------------------------------------------- checking

def verify(built: bytes, built_start: int, built_end: int, console: bytes, console_start: int, console_end: int,
           platform: str, pc_original: tuple[bytes, int, int] | None = None) -> list[str]:
    """Decodes the built pack as PC and compares every texture's RGBA with the console's (or, for a texture only the
    PC has, with the PC original's). Returns the differences."""
    _, got = read_pack(built, built_start, built_end, "pc")
    _, want = read_pack(console, console_start, console_end, platform)
    reference = {t.hash: t for t in want}
    if pc_original is not None:
        for t in read_pack(*pc_original, "pc")[1]:
            reference.setdefault(t.hash, t)
    problems = []
    for tex in got:
        ref = reference.get(tex.hash)
        if tex.error:
            problems.append(f"0x{tex.hash:08X}: {tex.error}")
        elif ref is None:
            problems.append(f"0x{tex.hash:08X}: no esta en ningun original")
        elif ref.rgba is not None and (tex.rgba != ref.rgba or (tex.width, tex.height) != (ref.width, ref.height)):
            problems.append(f"0x{tex.hash:08X} {tex.tpk_name}: los pixeles no coinciden")
    return problems


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Reconstruye un pack TPK streamed en formato PC con las texturas de consola.")
    parser.add_argument("pc_file", help="DYNTEX.BIN o LANGUAGETEXTURES.BIN del PC")
    parser.add_argument("console_file", help="el mismo fichero del disco de consola")
    parser.add_argument("platform", choices=("ps2", "xbox"))
    parser.add_argument("out", help="fichero de salida")
    args = parser.parse_args(argv)
    with open(args.pc_file, "rb") as handle:
        pc = handle.read()
    with open(args.console_file, "rb") as handle:
        console = handle.read()
    built = pc_streamed_from_console(pc, console, args.platform)
    (bs, be), (cs, ce) = find_packs(built)[0], find_packs(console)[0]
    problems = verify(built, bs, be, console, cs, ce, args.platform, (pc, *find_packs(pc)[0]))
    for problem in problems:
        print("  " + problem)
    if problems:
        print(f"{len(problems)} texturas no coinciden; no se escribe nada")
        return 1
    with open(args.out, "wb") as handle:
        handle.write(built)
    print(f"{args.out}: {len(read_pack(built, bs, be, 'pc')[1])} texturas, todas iguales a las originales")
    return 0


if __name__ == "__main__":
    sys.exit(main())
