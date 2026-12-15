#!/usr/bin/env python3
"""Reads the file system of a console disc image: PlayStation 2 (ISO 9660) and Xbox (XISO).

The console hub takes its art and its menu data from the user's own discs, so the first step is listing and extracting
files out of an image without mounting it or depending on an external tool.

    python tools/console_iso.py list    "iso console/nfsu2_ps2.iso"
    python tools/console_iso.py find    "iso console/nfsu2_xbox.iso" FRONTEND
    python tools/console_iso.py extract "iso console/nfsu2_ps2.iso" out/ps2 --only FRONTEND

Both readers answer the same interface (walk/read), so the asset pipeline does not care which console a file came from.
"""

from __future__ import annotations

import argparse
import fnmatch
import os
import struct
import sys
from dataclasses import dataclass
from typing import BinaryIO, Iterator

SECTOR = 2048

# The game partition of an Xbox disc: a raw xiso starts at zero, a full disc dump after the video partition (XGD1 is the
# original Xbox, the other two are 360 images, cheap to try and they cost one read each).
XBOX_PARTITION_OFFSETS = (0x00000000, 0x18300000, 0x0FD90000, 0x02080000)
XBOX_MAGIC = b"MICROSOFT*XBOX*MEDIA"

# Directory flags.
ISO_FLAG_DIRECTORY = 0x02
XISO_ATTR_DIRECTORY = 0x10


@dataclass(frozen=True)
class Entry:
    """One file in the image: its path with forward slashes, where its data starts and how long it is."""

    path: str
    lba: int
    size: int
    is_dir: bool

    @property
    def offset(self) -> int:
        return self.lba * SECTOR


class ImageError(Exception):
    pass


class _Reader:
    """What both formats share: a handle, a base offset inside the image and reads by sector."""

    format = "?"

    def __init__(self, handle: BinaryIO, base: int = 0) -> None:
        self._handle = handle
        self._base = base

    def read_at(self, offset: int, length: int) -> bytes:
        """Raw bytes at an offset inside the image's own base, for a reader that indexes the blobs itself."""
        return self._read_at(offset, length)

    def _read_at(self, offset: int, length: int) -> bytes:
        self._handle.seek(self._base + offset)
        data = self._handle.read(length)
        if len(data) != length:
            raise ImageError(f"la imagen termina antes de lo que dice su tabla (pedidos {length} bytes en {offset:#x})")
        return data

    def _read_sectors(self, lba: int, length: int) -> bytes:
        return self._read_at(lba * SECTOR, length)

    def read(self, entry: Entry) -> bytes:
        """The bytes of one file."""
        if entry.size == 0:
            return b""
        return self._read_at(entry.offset, entry.size)

    def walk(self) -> Iterator[Entry]:
        raise NotImplementedError


class Iso9660(_Reader):
    """PlayStation 2 discs: a plain ISO 9660, read from the primary volume descriptor at sector 16."""

    format = "iso9660"

    def __init__(self, handle: BinaryIO, base: int = 0) -> None:
        super().__init__(handle, base)
        pvd = self._read_sectors(16, SECTOR)
        if pvd[1:6] != b"CD001" or pvd[0] != 1:
            raise ImageError("no hay un descriptor de volumen ISO 9660 en el sector 16")
        root = pvd[156:190]
        self._root_lba = struct.unpack_from("<I", root, 2)[0]
        self._root_size = struct.unpack_from("<I", root, 10)[0]
        self.volume_id = pvd[40:72].decode("ascii", "replace").strip()

    def walk(self) -> Iterator[Entry]:
        yield from self._walk_dir(self._root_lba, self._root_size, "")

    def _walk_dir(self, lba: int, size: int, prefix: str) -> Iterator[Entry]:
        data = self._read_sectors(lba, (size + SECTOR - 1) // SECTOR * SECTOR)
        pos = 0
        pending: list[tuple[int, int, str]] = []
        while pos < size:
            length = data[pos]
            if length == 0:
                # The rest of this sector is padding; records never cross a sector boundary.
                pos = (pos // SECTOR + 1) * SECTOR
                continue
            record = data[pos : pos + length]
            child_lba = struct.unpack_from("<I", record, 2)[0]
            child_size = struct.unpack_from("<I", record, 10)[0]
            flags = record[25]
            name_len = record[32]
            raw_name = record[33 : 33 + name_len]
            pos += length
            if name_len == 1 and raw_name in (b"\x00", b"\x01"):
                continue  # "." and ".."
            name = raw_name.decode("ascii", "replace").split(";")[0]
            path = f"{prefix}{name}"
            if flags & ISO_FLAG_DIRECTORY:
                yield Entry(path, child_lba, child_size, True)
                pending.append((child_lba, child_size, path + "/"))
            else:
                yield Entry(path, child_lba, child_size, False)
        for child_lba, child_size, child_prefix in pending:
            yield from self._walk_dir(child_lba, child_size, child_prefix)


class Xiso(_Reader):
    """Xbox discs: the XISO volume descriptor names a root directory whose entries form a binary tree."""

    format = "xiso"

    def __init__(self, handle: BinaryIO, base: int = 0) -> None:
        super().__init__(handle, base)
        header = self._read_sectors(32, SECTOR)
        if header[:20] != XBOX_MAGIC or header[0x7EC:0x800] != XBOX_MAGIC:
            raise ImageError("no hay un descriptor de volumen XISO en el sector 32")
        self._root_lba, self._root_size = struct.unpack_from("<II", header, 20)

    @classmethod
    def open_any(cls, handle: BinaryIO) -> "Xiso":
        """Tries the places a game partition can start inside a disc image."""
        errors = []
        for base in XBOX_PARTITION_OFFSETS:
            try:
                return cls(handle, base)
            except ImageError as exc:
                errors.append(f"{base:#x}: {exc}")
        raise ImageError("ninguna particion de juego Xbox encontrada (" + "; ".join(errors) + ")")

    def walk(self) -> Iterator[Entry]:
        yield from self._walk_dir(self._root_lba, self._root_size, "")

    def _walk_dir(self, lba: int, size: int, prefix: str) -> Iterator[Entry]:
        if size == 0:
            return
        data = self._read_sectors(lba, (size + SECTOR - 1) // SECTOR * SECTOR)
        pending: list[tuple[int, int, str]] = []
        # The tree is walked from its root; offsets are in units of four bytes from the start of the table.
        stack = [0]
        seen: set[int] = set()
        while stack:
            node = stack.pop()
            if node in seen:
                raise ImageError(f"la tabla de directorio en el sector {lba} se repite a si misma")
            seen.add(node)
            pos = node * 4
            if pos + 14 > len(data):
                raise ImageError(f"entrada de directorio fuera de la tabla (sector {lba}, nodo {node})")
            left, right, child_lba, child_size, attributes, name_len = struct.unpack_from("<HHIIBB", data, pos)
            if (left, right) == (0xFFFF, 0xFFFF):
                continue  # padding left by the writer
            name = data[pos + 14 : pos + 14 + name_len].decode("ascii", "replace")
            path = f"{prefix}{name}"
            if attributes & XISO_ATTR_DIRECTORY:
                yield Entry(path, child_lba, child_size, True)
                pending.append((child_lba, child_size, path + "/"))
            else:
                yield Entry(path, child_lba, child_size, False)
            for side in (left, right):
                if side not in (0, 0xFFFF):
                    stack.append(side)
        for child_lba, child_size, child_prefix in pending:
            yield from self._walk_dir(child_lba, child_size, child_prefix)


def open_image(path: str) -> _Reader:
    """Opens a disc image, deciding the format from what the image itself says."""
    handle = open(path, "rb")
    try:
        try:
            return Xiso.open_any(handle)
        except ImageError:
            pass
        return Iso9660(handle)
    except Exception:
        handle.close()
        raise


# --- command line -------------------------------------------------------------------------------------------------


def _matches(entry: Entry, patterns: list[str]) -> bool:
    if not patterns:
        return True
    upper = entry.path.upper()
    return any(fnmatch.fnmatch(upper, p.upper()) or p.upper() in upper for p in patterns)


def _cmd_list(args: argparse.Namespace) -> int:
    image = open_image(args.image)
    files = total = 0
    for entry in image.walk():
        if entry.is_dir:
            if not args.only:
                print(f"[dir ] {entry.path}/")
            continue
        if not _matches(entry, args.only):
            continue
        files += 1
        total += entry.size
        print(f"[file] {entry.path}  {entry.size:,} bytes  @ sector {entry.lba}")
    print(f"\n{image.format}: {files} ficheros, {total:,} bytes")
    return 0


def _cmd_find(args: argparse.Namespace) -> int:
    args.only = args.pattern
    return _cmd_list(args)


def _cmd_extract(args: argparse.Namespace) -> int:
    image = open_image(args.image)
    written = total = 0
    for entry in image.walk():
        if entry.is_dir or not _matches(entry, args.only):
            continue
        target = os.path.join(args.out, entry.path.replace("/", os.sep))
        os.makedirs(os.path.dirname(target) or ".", exist_ok=True)
        with open(target, "wb") as handle:
            handle.write(image.read(entry))
        written += 1
        total += entry.size
        if args.verbose:
            print(f"{entry.path} -> {target}")
    print(f"{written} ficheros extraidos ({total:,} bytes) en {args.out}")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Lee el sistema de ficheros de una imagen de PS2 (ISO 9660) o Xbox (XISO).")
    sub = parser.add_subparsers(dest="command", required=True)

    p_list = sub.add_parser("list", help="lista el contenido de la imagen")
    p_list.add_argument("image")
    p_list.add_argument("--only", nargs="*", default=[], help="patrones de ruta (comodines o subcadena)")
    p_list.set_defaults(func=_cmd_list)

    p_find = sub.add_parser("find", help="busca rutas que contengan un texto")
    p_find.add_argument("image")
    p_find.add_argument("pattern", nargs="+")
    p_find.set_defaults(func=_cmd_find)

    p_extract = sub.add_parser("extract", help="extrae ficheros a una carpeta")
    p_extract.add_argument("image")
    p_extract.add_argument("out")
    p_extract.add_argument("--only", nargs="*", default=[], help="patrones de ruta (comodines o subcadena)")
    p_extract.add_argument("--verbose", action="store_true")
    p_extract.set_defaults(func=_cmd_extract)

    args = parser.parse_args(argv)
    try:
        return args.func(args)
    except ImageError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
