#!/usr/bin/env python3
"""Checks the asset index reader of console_zdir.py against an image this test builds itself.

The discs are the user's and are not in the repository, so the test writes a small ISO 9660 with NFSUNDER/ZDIR.BIN and
two blobs, and reads files back out of it by name. It also pins the index's hash, which is what turns a hash back into
a file name: the three values below were confirmed against the real PlayStation 2 and Xbox discs.

    python tools/console_zdir_tests.py
"""

from __future__ import annotations

import io
import struct
import sys

sys.path.insert(0, __file__.rsplit("tools", 1)[0] + "tools")

from console_iso import SECTOR, ImageError, Iso9660  # noqa: E402
from console_iso_tests import _iso_record  # noqa: E402
from console_zdir import RECORD, Zdir, name_hash  # noqa: E402

FAILURES: list[str] = []


def check(what: str, got, want) -> None:
    if got != want:
        FAILURES.append(f"{what}: {got!r} != {want!r}")


def build_disc(blob_count: int, files: dict[str, bytes], break_record: bool = False) -> bytes:
    """An image whose NFSUNDER holds ZDIR.BIN and `blob_count` blobs, with each file placed in a blob by turns."""
    # Layout: root table at 18, NFSUNDER's at 19, ZDIR.BIN at 20, then one sector-aligned blob per blob_count.
    blob_sectors = 4
    blob_lba = [21 + n * blob_sectors for n in range(blob_count)]

    placed = []   # (name, blob, sector inside it, bytes)
    used = {n: 0 for n in range(blob_count)}
    for index, (name, data) in enumerate(sorted(files.items(), key=lambda kv: name_hash(kv[0]))):
        blob = index % blob_count
        placed.append((name, blob, used[blob], data))
        used[blob] += (len(data) + SECTOR - 1) // SECTOR

    zdir = bytearray()
    for name, blob, sector, data in placed:
        stream = blob_lba[blob] - blob_lba[0] + sector
        if break_record:
            stream += 1   # the two addressings disagree: the reader must refuse the index
        zdir += struct.pack("<6I", name_hash(name), blob, sector, stream, len(data), 0)

    root = _iso_record(b"\x00", 18, SECTOR, True) + _iso_record(b"\x01", 18, SECTOR, True)
    root += _iso_record(b"NFSUNDER", 19, SECTOR, True)
    sub = _iso_record(b"\x00", 19, SECTOR, True) + _iso_record(b"\x01", 18, SECTOR, True)
    sub += _iso_record(b"ZDIR.BIN;1", 20, len(zdir), False)
    for n in range(blob_count):
        sub += _iso_record(f"ZZDATA{n}.BIN;1".encode(), blob_lba[n], blob_sectors * SECTOR, False)

    image = bytearray(SECTOR * (blob_lba[-1] + blob_sectors + 2))
    pvd = bytearray(SECTOR)
    pvd[0] = 1
    pvd[1:6] = b"CD001"
    pvd[6] = 1
    pvd[40:72] = b"NFSU2_ZDIR".ljust(32)
    pvd[156 : 156 + 34] = _iso_record(b"\x00", 18, SECTOR, True)[:34]
    image[16 * SECTOR : 17 * SECTOR] = pvd
    image[18 * SECTOR : 18 * SECTOR + len(root)] = root
    image[19 * SECTOR : 19 * SECTOR + len(sub)] = sub
    image[20 * SECTOR : 20 * SECTOR + len(zdir)] = zdir
    for name, blob, sector, data in placed:
        start = (blob_lba[blob] + sector) * SECTOR
        image[start : start + len(data)] = data
    return bytes(image)


def open_zdir(image_bytes: bytes) -> Zdir:
    """Opens the index the way the tool does, but over an image held in memory."""
    handle = io.BytesIO(image_bytes)
    image = Iso9660(handle)
    index = None
    blob_lba: dict[int, int] = {}
    for entry in image.walk():
        path = entry.path.upper()
        if path == "NFSUNDER/ZDIR.BIN":
            index = entry
        elif path.startswith("NFSUNDER/ZZDATA") and path.endswith(".BIN"):
            blob_lba[int(path[len("NFSUNDER/ZZDATA") : -len(".BIN")])] = entry.lba
    assert index is not None
    return Zdir(image, image.read(index), blob_lba)


def main() -> int:
    # The hash is the tool's contract with the discs: these three were confirmed against the real indexes.
    check("hash GLOBAL\\GLOBALB.BUN", name_hash("GLOBAL\\GLOBALB.BUN"), 0x4C937012)
    check("hash LANGUAGES\\ENGLISH.BIN", name_hash("LANGUAGES\\ENGLISH.BIN"), 0x27771A63)
    check("hash FRONTEND\\FRONTB.LZC", name_hash("FRONTEND\\FRONTB.LZC"), 0x14C5A53D)
    # Capitals and the slash are the index's spelling, so these must not change the answer.
    check("hash es indiferente a minusculas y barra", name_hash("global/globalb.bun"), 0x4C937012)

    files = {
        "FRONTEND\\FRONTB.LZC": b"frontend de consola" * 40,
        "LANGUAGES\\ENGLISH.BIN": b"english" * 100,
        "LANGUAGES\\SPANISH.BIN": b"espanol" * 100,
        "GLOBAL\\GLOBALB.BUN": bytes(range(256)) * 7,
    }

    # Four blobs is the PlayStation 2 disc, ten is the Xbox one: the reader must take the count from the image.
    for blob_count in (4, 10):
        zdir = open_zdir(build_disc(blob_count, files))
        check(f"registros ({blob_count} blobs)", len(zdir.assets), len(files))
        check(f"sin nombre antes de nombrar ({blob_count} blobs)", [a.name for a in zdir.assets], [""] * len(files))
        named = zdir.name_from(files)
        check(f"nombrados ({blob_count} blobs)", named, len(files))
        got = {a.name: zdir.read(a) for a in zdir.assets}
        check(f"contenido ({blob_count} blobs)", got, files)
        check(f"blobs usados ({blob_count} blobs)", len({a.blob for a in zdir.assets}), min(blob_count, len(files)))

    # A name the index does not hold leaves the others alone and names nothing.
    zdir = open_zdir(build_disc(4, files))
    check("un nombre ajeno no nombra nada", zdir.name_from(["TRACKS\\L4RA.BUN"]), 0)
    check("etiqueta de un registro sin nombre", zdir.assets[0].label, f"#{zdir.assets[0].hash:08X}")

    # An index whose two addressings disagree is not the format this reader understands: it must say so, not guess.
    try:
        open_zdir(build_disc(4, files, break_record=True))
        FAILURES.append("un indice incoherente no dio error")
    except ImageError:
        pass

    # A length that is not a whole number of records is refused too.
    try:
        Zdir(None, b"\x00" * (RECORD + 7), {0: 0})
        FAILURES.append("una longitud que no es multiplo del registro no dio error")
    except ImageError:
        pass

    if FAILURES:
        print("FALLOS:")
        for failure in FAILURES:
            print(f"  - {failure}")
        return 1
    print("console_zdir: todas las comprobaciones pasan (hash, 4 y 10 blobs, nombrado, lectura, indices invalidos)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
