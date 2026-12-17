#!/usr/bin/env python3
"""Checks the disc readers of console_iso.py against images this test builds itself.

The real discs are the user's and are not in the repository, so the readers are tested against minimal images written
here: one ISO 9660 (PlayStation 2) and one XISO (Xbox), each with a directory, a file inside it and a file at the root.

    python tools/console_iso_tests.py
"""

from __future__ import annotations

import io
import struct
import sys

sys.path.insert(0, __file__.rsplit("tools", 1)[0] + "tools")

from console_iso import SECTOR, XBOX_MAGIC, ImageError, Iso9660, Xiso, open_image  # noqa: E402

FAILURES: list[str] = []


def check(what: str, got, want) -> None:
    if got != want:
        FAILURES.append(f"{what}: {got!r} != {want!r}")


# --- an ISO 9660 image --------------------------------------------------------------------------------------------


def _iso_record(name: bytes, lba: int, size: int, is_dir: bool) -> bytes:
    """One directory record; the length is padded to an even number of bytes as the standard asks."""
    flags = 0x02 if is_dir else 0x00
    length = 33 + len(name)
    pad = length % 2
    record = bytearray(length + pad)
    record[0] = length + pad
    struct.pack_into("<I", record, 2, lba)
    struct.pack_into(">I", record, 6, lba)
    struct.pack_into("<I", record, 10, size)
    struct.pack_into(">I", record, 14, size)
    record[25] = flags
    record[32] = len(name)
    record[33 : 33 + len(name)] = name
    return bytes(record)


def build_iso9660() -> tuple[bytes, dict[str, bytes]]:
    """Root at sector 18 with FRONTEND/ and SPEED.TXT; FRONTEND's own table at 19; file data from sector 20."""
    files = {"SPEED.TXT": b"hub de consola\n", "FRONTEND/FRONTB.BUN": bytes(range(256)) * 9}

    root = _iso_record(b"\x00", 18, SECTOR, True) + _iso_record(b"\x01", 18, SECTOR, True)
    root += _iso_record(b"FRONTEND", 19, SECTOR, True)
    root += _iso_record(b"SPEED.TXT;1", 20, len(files["SPEED.TXT"]), False)

    sub = _iso_record(b"\x00", 19, SECTOR, True) + _iso_record(b"\x01", 18, SECTOR, True)
    sub += _iso_record(b"FRONTB.BUN;1", 21, len(files["FRONTEND/FRONTB.BUN"]), False)

    image = bytearray(SECTOR * 24)
    pvd = bytearray(SECTOR)
    pvd[0] = 1
    pvd[1:6] = b"CD001"
    pvd[6] = 1
    pvd[40:72] = b"NFSU2_TEST".ljust(32)
    pvd[156 : 156 + 34] = _iso_record(b"\x00", 18, SECTOR, True)[:34]
    image[16 * SECTOR : 17 * SECTOR] = pvd
    image[18 * SECTOR : 18 * SECTOR + len(root)] = root
    image[19 * SECTOR : 19 * SECTOR + len(sub)] = sub
    image[20 * SECTOR : 20 * SECTOR + len(files["SPEED.TXT"])] = files["SPEED.TXT"]
    image[21 * SECTOR : 21 * SECTOR + len(files["FRONTEND/FRONTB.BUN"])] = files["FRONTEND/FRONTB.BUN"]
    return bytes(image), files


# --- an XISO image ------------------------------------------------------------------------------------------------


def _xiso_entry(name: bytes, lba: int, size: int, is_dir: bool, left: int = 0, right: int = 0) -> bytes:
    entry = bytearray(14 + len(name))
    struct.pack_into("<HHIIBB", entry, 0, left, right, lba, size, 0x10 if is_dir else 0x20, len(name))
    entry[14:] = name
    while len(entry) % 4:
        entry.append(0xFF)
    return bytes(entry)


def build_xiso(base: int = 0) -> tuple[bytes, dict[str, bytes]]:
    """Root table at sector 33: FRONTEND (left child) and SPEED.TXT; FRONTEND's table at 34, data from 35."""
    files = {"SPEED.TXT": b"mando de consola\n", "FRONTEND/FRONTB.BUN": bytes(range(256)) * 5}

    # The root's first entry is the tree's root node: its left child is the directory, written after it.
    first = _xiso_entry(b"SPEED.TXT", 35, len(files["SPEED.TXT"]), False)
    left_node = len(first) // 4   # offset of the left child, in units of four bytes
    root = first + _xiso_entry(b"FRONTEND", 34, SECTOR, True)
    root = bytearray(root)
    struct.pack_into("<H", root, 0, left_node)   # the left offset of the first entry

    sub = _xiso_entry(b"FRONTB.BUN", 36, len(files["FRONTEND/FRONTB.BUN"]), False)

    image = bytearray(base + SECTOR * 40)
    header = bytearray(SECTOR)
    header[:20] = XBOX_MAGIC
    struct.pack_into("<II", header, 20, 33, SECTOR)
    header[0x7EC:0x800] = XBOX_MAGIC
    image[base + 32 * SECTOR : base + 33 * SECTOR] = header
    image[base + 33 * SECTOR : base + 33 * SECTOR + len(root)] = root
    image[base + 34 * SECTOR : base + 34 * SECTOR + len(sub)] = sub
    image[base + 35 * SECTOR : base + 35 * SECTOR + len(files["SPEED.TXT"])] = files["SPEED.TXT"]
    image[base + 36 * SECTOR : base + 36 * SECTOR + len(files["FRONTEND/FRONTB.BUN"])] = files["FRONTEND/FRONTB.BUN"]
    return bytes(image), files


# --- the checks ---------------------------------------------------------------------------------------------------


def read_all(reader) -> dict[str, bytes]:
    return {e.path: reader.read(e) for e in reader.walk() if not e.is_dir}


def main() -> int:
    image, files = build_iso9660()
    reader = Iso9660(io.BytesIO(image))
    check("iso9660 volume", reader.volume_id, "NFSU2_TEST")
    check("iso9660 files", read_all(reader), files)
    check("iso9660 directory listed", [e.path for e in reader.walk() if e.is_dir], ["FRONTEND"])

    for base in (0x00000000, 0x18300000):
        image, files = build_xiso(base)
        reader = Xiso.open_any(io.BytesIO(image))
        check(f"xiso files @ {base:#x}", read_all(reader), files)
        check(f"xiso directory listed @ {base:#x}", [e.path for e in reader.walk() if e.is_dir], ["FRONTEND"])

    # The format is decided by the image, not by its name: a PS2 image must not be read as an Xbox one.
    iso_image, iso_files = build_iso9660()
    xiso_image, xiso_files = build_xiso()
    for data, want, want_format in ((iso_image, iso_files, "iso9660"), (xiso_image, xiso_files, "xiso")):
        handle = io.BytesIO(data)
        try:
            reader = Xiso.open_any(handle)
        except ImageError:
            reader = Iso9660(handle)
        check(f"formato detectado ({want_format})", reader.format, want_format)
        check(f"ficheros ({want_format})", read_all(reader), want)

    # A file whose size runs past the end of the image is an error, not a short read.
    truncated = bytearray(iso_image)
    del truncated[21 * SECTOR :]
    try:
        read_all(Iso9660(io.BytesIO(bytes(truncated))))
        FAILURES.append("una imagen truncada no dio error")
    except ImageError:
        pass

    if FAILURES:
        print("FALLOS:")
        for failure in FAILURES:
            print(f"  - {failure}")
        return 1
    print("console_iso: todas las comprobaciones pasan (iso9660, xiso en 2 offsets, deteccion de formato, truncado)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
