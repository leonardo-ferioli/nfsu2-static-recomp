#!/usr/bin/env python3
"""JDLZ, the compression the game's bundles use.

A JDLZ stream is 'JDLZ', a version, the size once unpacked and the size packed, then a body of literal bytes and
back-references driven by two bit streams: one says literal or reference, the other says which of the two shapes a
reference takes (a short, near one or a longer, far one). The bits of each stream arrive a byte at a time, lowest bit
first, refilled when spent.

The bundles nest it: a frontend bundle is itself a JDLZ stream, and each screen package inside it is another one.
"""

from __future__ import annotations

import struct

MAGIC = b"JDLZ"
HEADER = 16


class JdlzError(Exception):
    pass


def is_jdlz(data: bytes, offset: int = 0) -> bool:
    return data[offset : offset + 4] == MAGIC


def unpacked_size(data: bytes, offset: int = 0) -> int:
    """What the header says the stream unpacks to."""
    if not is_jdlz(data, offset):
        raise JdlzError("no empieza por JDLZ")
    return struct.unpack_from("<I", data, offset + 8)[0]


def decompress(data: bytes, offset: int = 0) -> bytes:
    """Unpacks a JDLZ stream. Raises if the header and the body do not agree."""
    if not is_jdlz(data, offset):
        raise JdlzError("no empieza por JDLZ")
    size = struct.unpack_from("<I", data, offset + 8)[0]
    out = bytearray()

    def need(at: int, count: int) -> None:
        """The body must still hold `count` bytes, or the stream is shorter than its header claims."""
        if at + count > len(data):
            raise JdlzError(f"el cuerpo se acaba antes de los {size} bytes que anuncia la cabecera")

    need(offset + HEADER, 2)
    position = offset + HEADER + 2
    kind_bits = data[offset + HEADER]        # literal (0) or reference (1)
    kind_left = 8
    shape_bits = data[offset + HEADER + 1]   # near (1) or far (0), read only for a reference
    shape_left = 8

    while len(out) < size:
        is_reference = kind_bits & 1
        kind_bits >>= 1
        kind_left -= 1
        used_shape = False

        if not is_reference:
            need(position, 1)
            out.append(data[position])
            position += 1
        else:
            need(position, 2)
            first, second = data[position], data[position + 1]
            position += 2
            near = shape_bits & 1
            shape_bits >>= 1
            shape_left -= 1
            used_shape = True
            if near:
                count = (((first & 0xF0) << 4) | second) + 3
                distance = (first & 0x0F) + 1
            else:
                count = (first & 0x1F) + 3
                distance = (((first & 0xE0) << 3) | second) + 17
            if distance > len(out):
                raise JdlzError(f"una referencia mira {distance} bytes atras y solo hay {len(out)}")
            for _ in range(count):
                out.append(out[-distance])

        if len(out) >= size:
            break
        if kind_left == 0:
            need(position, 1)
            kind_bits = data[position]
            position += 1
            kind_left = 8
        if used_shape and shape_left == 0:
            need(position, 1)
            shape_bits = data[position]
            position += 1
            shape_left = 8

    return bytes(out[:size])


VERSION = b"\x02\x10\x00\x00"   # what the game's own .lzc files carry after the magic


def compress_stored(data: bytes) -> bytes:
    """A JDLZ stream that holds every byte as a literal: no back-references, so nothing to get wrong, and any JDLZ reader takes it.

    The kind stream is all zeros (literal), one byte of it before each run of eight literals except the first, whose byte is in the header
    pair; the shape stream is never read, since there are no references. About an eighth larger than the data. The packed size in the header
    counts the whole stream, header included, as the game's own files do.
    """
    body = bytearray(b"\x00\x00")   # first kind byte, first shape byte
    for start in range(0, len(data), 8):
        if start:
            body.append(0)
        body += data[start : start + 8]
    total = HEADER + len(body)
    return MAGIC + VERSION + struct.pack("<II", len(data), total) + bytes(body)


NEAR_DISTANCE = 16              # a near reference: 1..16 bytes back, 3..4098 long (runs and padding)
NEAR_LENGTH = 0xFFF + 3
FAR_DISTANCE = 0x7FF + 17       # a far one: 17..2064 bytes back, 3..34 long
FAR_LENGTH = 0x1F + 3
MIN_LENGTH = 3


def compress(data: bytes, chain: int = 24) -> bytes:
    """A JDLZ stream with back-references, smaller than the data for anything but noise, in the layout the game reads (and decompress
    above): the kind and shape bytes of each run of eight tokens go where the reader refills them, right after the token that spent the
    last bit, and after the last token too when it spent the last bit of its byte (the game reads it).

    The game unpacks a bundle in place: the packed stream sits at the end of the buffer the unpacked data fills from the front. A stream
    bigger than its data (compress_stored) makes the output overrun the input, so a bundle the game loads must be packed with this.
    Greedy matching over a hash of three bytes, `chain` candidates each."""
    size = len(data)
    body = bytearray(b"\x00\x00")
    kind_at, kind_bits, kind_count = 0, 0, 0
    shape_at, shape_bits, shape_count = 1, 0, 0
    heads: dict[bytes, list[int]] = {}
    position = 0

    def remember(at: int) -> None:
        if at + MIN_LENGTH <= size:
            bucket = heads.setdefault(data[at : at + MIN_LENGTH], [])
            bucket.append(at)
            if len(bucket) > 4 * chain:
                del bucket[: len(bucket) - chain]

    while position < size:
        best_length, best_distance = 0, 0
        if position + MIN_LENGTH <= size:
            # A run against the last 16 bytes first: the near shape goes long.
            for distance in range(1, min(NEAR_DISTANCE, position) + 1):
                limit = min(NEAR_LENGTH, size - position)
                length = 0
                while length < limit and data[position + length] == data[position + length - distance]:
                    length += 1
                if length > best_length:
                    best_length, best_distance = length, distance
                    if length == limit:
                        break
            if best_length < FAR_LENGTH:
                for candidate in reversed(heads.get(data[position : position + MIN_LENGTH], ())[-chain:]):
                    distance = position - candidate
                    if distance > FAR_DISTANCE:
                        break
                    if distance <= NEAR_DISTANCE:
                        continue
                    limit = min(FAR_LENGTH, size - position)
                    length = 0
                    while length < limit and data[position + length] == data[candidate + length]:
                        length += 1
                    if length > best_length:
                        best_length, best_distance = length, distance
                        if length == limit:
                            break
        is_reference = best_length >= MIN_LENGTH
        if is_reference:
            kind_bits |= 1 << kind_count
            count = best_length - 3
            if best_distance <= NEAR_DISTANCE:
                shape_bits |= 1 << shape_count
                body += bytes((((count >> 4) & 0xF0) | (best_distance - 1), count & 0xFF))
            else:
                far = best_distance - 17
                body += bytes((((far >> 3) & 0xE0) | count, far & 0xFF))
            shape_count += 1
            for at in range(position, position + min(best_length, 64)):
                remember(at)
            position += best_length
        else:
            body.append(data[position])
            remember(position)
            position += 1
        kind_count += 1
        if position >= size:
            break
        if kind_count == 8:
            body[kind_at] = kind_bits
            kind_at, kind_bits, kind_count = len(body), 0, 0
            body.append(0)
        if is_reference and shape_count == 8:
            body[shape_at] = shape_bits
            shape_at, shape_bits, shape_count = len(body), 0, 0
            body.append(0)
    body[kind_at] = kind_bits
    body[shape_at] = shape_bits
    # The game's reader (FUN_00573700) does not stop at the data's size: it counts the stream's bytes down to 0 and, after every token,
    # the last one too, reads the next kind byte when the eight are spent and the next shape byte when its eight are. So a stream whose
    # last token ends a run of eight must carry those bytes, or the count goes past 0 and the reader writes on past the buffer.
    if kind_count == 8:
        body.append(0)
    if shape_count == 8 and is_reference:
        body.append(0)
    total = HEADER + len(body)
    return MAGIC + VERSION + struct.pack("<II", size, total) + bytes(body)


def game_reads_cleanly(data: bytes, offset: int = 0) -> bool:
    """Whether the game's reader (FUN_00573700) ends this stream exactly at its end: it counts the bytes down from the header's total less
    the header and the first two flag bytes, and after each token reads a new kind / shape byte when the eight bits are spent; it stops
    when the count is 0. A count that steps past 0 never stops (the game writes past its buffer)."""
    if not is_jdlz(data, offset):
        return False
    total = struct.unpack_from("<I", data, offset + 12)[0]
    left, position = total - HEADER - 2, offset + HEADER + 2
    kind, shape = data[offset + HEADER] | 0x100, data[offset + HEADER + 1] | 0x100
    while left > 0:
        if kind & 1:
            position, left, shape = position + 2, left - 2, shape >> 1
        else:
            position, left = position + 1, left - 1
        kind >>= 1
        if kind == 1:
            if position >= offset + total:
                return False
            kind, position, left = data[position] | 0x100, position + 1, left - 1
        if shape == 1:
            if position >= offset + total:
                return False
            shape, position, left = data[position] | 0x100, position + 1, left - 1
    return left == 0 and position == offset + total


def unpack_if_needed(data: bytes) -> bytes:
    """The bundles are sometimes packed and sometimes not; this takes either."""
    return decompress(data) if is_jdlz(data) else data
