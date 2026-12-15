#!/usr/bin/env python3
"""Reads the asset index of the PlayStation 2 disc: ZDIR.BIN over the four ZZDATA*.BIN blobs.

The PS2 disc holds almost nothing as a real file: NFSUNDER/ZZDATA0..3.BIN are four one-gigabyte blobs and
NFSUNDER/ZDIR.BIN is their index. Each of its 1500 records is 24 bytes:

    0  hash of the file's name, the records sorted by it (so the game can look one up by halving)
    4  which blob, 0..3
    8  first sector inside that blob
    12 first sector counting the four blobs as one stream (the blob's own start plus the field above)
    16 size in bytes
    20 a second word, not needed to read a file (kept as `extra`)

The index stores no names, only `hash = 0xFFFFFFFF` then `hash = hash * 33 + c` over the path in capitals with
backslashes (GLOBAL\\GLOBALB.BUN). Names come back by hashing candidates: the paths of the user's PC install name 1207
of the 1500 records, the disc and the PC build sharing their asset names.

    python tools/console_zdir.py list    "<disc>.iso" --names-from "<PC game folder>"
    python tools/console_zdir.py extract "<disc>.iso" out/ps2 --only "FRONTEND\\*" "LANGUAGES\\*" --names-from "<PC game folder>"
"""

from __future__ import annotations

import argparse
import fnmatch
import os
import struct
import sys
from dataclasses import dataclass
from typing import Iterable, Iterator

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from console_iso import SECTOR, ImageError, open_image  # noqa: E402

RECORD = 24
ZDIR_PATH = "NFSUNDER/ZDIR.BIN"
BLOB_PREFIX = "NFSUNDER/ZZDATA"   # how many blobs there are is the disc's business: PS2 has 4, Xbox 10


def name_hash(path: str) -> int:
    """The index's hash of a path, which is written in capitals with backslashes."""
    value = 0xFFFFFFFF
    for char in path.upper().replace("/", "\\").encode("latin1", "replace"):
        value = (value * 33 + char) & 0xFFFFFFFF
    return value


@dataclass(frozen=True)
class Asset:
    """One file inside the blobs. `name` is empty while no candidate has matched its hash."""

    hash: int
    blob: int
    sector: int
    size: int
    extra: int
    name: str = ""

    @property
    def label(self) -> str:
        return self.name or f"#{self.hash:08X}"


class Zdir:
    """The index together with the image it indexes, so a file can be read straight off the disc."""

    def __init__(self, image, zdir_bytes: bytes, blob_lba: dict[int, int]) -> None:
        if len(zdir_bytes) % RECORD:
            raise ImageError(f"ZDIR.BIN mide {len(zdir_bytes)} bytes, que no es multiplo de {RECORD}")
        self._image = image
        self._blob_lba = blob_lba
        self.assets: list[Asset] = []
        for offset in range(0, len(zdir_bytes), RECORD):
            hash_, blob, sector, stream_sector, size, extra = struct.unpack_from("<6I", zdir_bytes, offset)
            if blob not in blob_lba:
                raise ImageError(f"el registro {offset // RECORD} apunta al blob {blob}, que no esta en el disco")
            # The two addressings must agree, or the record is not what this reader thinks it is.
            base = blob_lba[blob] - blob_lba[0]
            if stream_sector - sector != base:
                raise ImageError(
                    f"el registro {offset // RECORD} no cuadra: sector {sector} y {stream_sector} con base {base}"
                )
            self.assets.append(Asset(hash_, blob, sector, size, extra))

    @classmethod
    def open(cls, image_path: str) -> "Zdir":
        image = open_image(image_path)
        index = None
        blob_lba: dict[int, int] = {}
        for entry in image.walk():
            path = entry.path.upper().replace("\\", "/")
            if path == ZDIR_PATH:
                index = entry
            elif path.startswith(BLOB_PREFIX) and path.endswith(".BIN"):
                number = path[len(BLOB_PREFIX) : -len(".BIN")]
                if number.isdigit():
                    blob_lba[int(number)] = entry.lba
        if index is None:
            raise ImageError(f"el disco no trae {ZDIR_PATH}: no parece traer los datos de NFSU2")
        if 0 not in blob_lba:
            raise ImageError("el disco no trae ZZDATA0.BIN")
        return cls(image, image.read(index), blob_lba)

    def read(self, asset: Asset) -> bytes:
        offset = (self._blob_lba[asset.blob] + asset.sector) * SECTOR
        return self._image.read_at(offset, asset.size)

    def name_from(self, candidates: Iterable[str]) -> int:
        """Gives a name to every asset whose hash a candidate path matches. Returns how many were named."""
        by_hash: dict[int, str] = {}
        for candidate in candidates:
            by_hash.setdefault(name_hash(candidate), candidate.upper().replace("/", "\\"))
        named = 0
        for index, asset in enumerate(self.assets):
            if not asset.name and asset.hash in by_hash:
                self.assets[index] = Asset(asset.hash, asset.blob, asset.sector, asset.size, asset.extra, by_hash[asset.hash])
                named += 1
        return named

    def name_from_install(self, game_dir: str) -> int:
        """Candidates taken from a PC install: every path it holds, as the disc would spell it."""
        candidates: list[str] = []
        for dirpath, _dirnames, filenames in os.walk(game_dir):
            relative = os.path.relpath(dirpath, game_dir)
            for filename in filenames:
                path = filename if relative == "." else os.path.join(relative, filename)
                candidates.append(path)
                candidates.append(filename)
        return self.name_from(candidates)


def _matches(asset: Asset, patterns: list[str]) -> bool:
    if not patterns:
        return True
    label = asset.label.upper()
    return any(fnmatch.fnmatch(label, p.upper().replace("/", "\\")) or p.upper() in label for p in patterns)


def _load(args: argparse.Namespace) -> Zdir:
    zdir = Zdir.open(args.image)
    if args.names_from:
        named = zdir.name_from_install(args.names_from)
        print(f"{named} de {len(zdir.assets)} registros nombrados desde {args.names_from}", file=sys.stderr)
    return zdir


def _cmd_list(args: argparse.Namespace) -> int:
    zdir = _load(args)
    shown = total = 0
    for asset in sorted(zdir.assets, key=lambda a: a.label):
        if not _matches(asset, args.only):
            continue
        shown += 1
        total += asset.size
        print(f"{asset.label:52s} {asset.size:10,} bytes  blob {asset.blob} sector {asset.sector}")
    unnamed = sum(1 for a in zdir.assets if not a.name)
    print(f"\n{shown} ficheros, {total:,} bytes ({unnamed} sin nombre en total)")
    return 0


def _cmd_extract(args: argparse.Namespace) -> int:
    zdir = _load(args)
    written = total = 0
    for asset in zdir.assets:
        if not _matches(asset, args.only):
            continue
        name = asset.name or f"_unnamed\\{asset.hash:08X}.bin"
        target = os.path.join(args.out, name.replace("\\", os.sep))
        os.makedirs(os.path.dirname(target) or ".", exist_ok=True)
        if os.path.exists(target) and os.path.getsize(target) == asset.size:
            continue   # the index names some files twice, duplicated on the disc for the drive's sake
        with open(target, "wb") as handle:
            handle.write(zdir.read(asset))
        written += 1
        total += asset.size
        if args.verbose:
            print(f"{asset.label} -> {target}")
    print(f"{written} ficheros extraidos ({total:,} bytes) en {args.out}")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Lee ZDIR.BIN, el indice de assets del disco de PlayStation 2.")
    sub = parser.add_subparsers(dest="command", required=True)
    for name, func, help_text in (("list", _cmd_list, "lista los assets"), ("extract", _cmd_extract, "extrae assets")):
        p = sub.add_parser(name, help=help_text)
        p.add_argument("image")
        if name == "extract":
            p.add_argument("out")
            p.add_argument("--verbose", action="store_true")
        p.add_argument("--only", nargs="*", default=[], help="patrones de nombre (comodines o subcadena)")
        p.add_argument("--names-from", metavar="CARPETA", help="instalacion de PC de la que sacar los nombres")
        p.set_defaults(func=func)

    args = parser.parse_args(argv)
    try:
        return args.func(args)
    except ImageError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
