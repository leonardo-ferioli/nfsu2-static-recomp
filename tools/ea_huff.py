#!/usr/bin/env python3
"""HUFF, the Huffman coding EA's tools gave some of the game's streamed textures (type 0x30FB and its relatives).

Read from the PC build's own decoder (SPEED2.EXE, 0x573840, called by the 'HUFF' wrapper at 0x5744C0); nothing here
is taken from elsewhere. A stream is:

  'HUFF', version 1, three bytes, the unpacked size and the packed size (little-endian), then, read as a bit stream
  most significant bit first:
    16 bits    the type: 0x30FB plain, 0x32FB delta, 0x34FB double delta; 0x8000 set means 32-bit sizes, 0x100 set
               means a second size follows the first and is skipped
    24/32 bits the unpacked size
    8 bits     the escape symbol
    for each code length n = 1, 2, ...: how many codes have that length (a number, see `_number`), until the code
               space is full
    for each code: its symbol, as how many unused symbols to skip after the previous one, minus one
    the codes, canonical Huffman. The escape symbol is followed by a number r: r > 0 repeats the last byte r times;
               r = 0 is followed by a bit, 0 for a literal byte in the next 8 bits, 1 for the end of the stream.

The 0x32FB and 0x34FB types store the bytes as differences, undone at the end.
"""

from __future__ import annotations

import struct

MAGIC = b"HUFF"
WRAPPER = 16


class HuffError(Exception):
    pass


class _Bits:
    """Most significant bit first. Past the end it reads zeros, as the game's decoder reads whatever follows."""

    def __init__(self, data: bytes, offset: int) -> None:
        self.data = data
        self.position = offset
        self.buffer = 0
        self.count = 0

    def _fill(self, need: int) -> None:
        while self.count < need:
            byte = self.data[self.position] if self.position < len(self.data) else 0
            self.position += 1
            self.buffer = (self.buffer << 8) | byte
            self.count += 8

    def peek(self, n: int) -> int:
        self._fill(n)
        return (self.buffer >> (self.count - n)) & ((1 << n) - 1)

    def get(self, n: int) -> int:
        if n == 0:
            return 0
        value = self.peek(n)
        self.count -= n
        self.buffer &= (1 << self.count) - 1
        return value

    def overrun(self) -> int:
        """Bytes read beyond the end of the data, less what is still unread in the buffer."""
        return max(0, self.position - len(self.data) - self.count // 8)


def _number(bits: _Bits) -> int:
    """The decoder's variable-length number (0x573AA9 and its two copies)."""
    if bits.peek(1):
        return bits.get(3) - 4                      # 1xx: 0..3
    if bits.peek(16):
        zeros = 0
        while not bits.peek(zeros + 1) & 1:
            zeros += 1
        bits.get(zeros + 1)                         # the zeros and the one
        length = zeros + 2
    else:
        # Sixteen zeros or more: the decoder counts bit by bit and so counts the one as well.
        length = 2
        while True:
            length += 1
            if bits.get(1):
                break
    if length > 16:
        value = (bits.get(length - 16) << 16) | bits.get(16)
    else:
        value = bits.get(length)
    return (value + (1 << length) - 4) & 0xFFFFFFFF


def decompress(data: bytes, offset: int = 0) -> bytes:
    """Unpacks a 'HUFF' stream. Raises if it does not end where its header says."""
    if data[offset : offset + 4] != MAGIC:
        raise HuffError("no empieza por HUFF")
    if data[offset + 4] != 1:
        raise HuffError(f"version {data[offset + 4]} de HUFF; el juego solo lee la 1")
    wrapped_size = struct.unpack_from("<I", data, offset + 8)[0]
    bits = _Bits(data, offset + WRAPPER)

    kind = bits.get(16)
    if kind & 0x8000:
        if kind & 0x100:
            bits.get(32)
        size = bits.get(32)
    else:
        if kind & 0x100:
            bits.get(24)
        size = bits.get(24)
    kind &= ~0x100
    if kind not in (0x30FB, 0x32FB, 0x34FB, 0xB0FB, 0xB2FB, 0xB4FB):
        raise HuffError(f"tipo 0x{kind:04X} desconocido")
    if size != wrapped_size:
        raise HuffError(f"el envoltorio dice {wrapped_size} bytes y la cabecera {size}")
    escape = bits.get(8)

    # Code lengths: delta[n] turns a code of length n into an index in the symbol list; limit[n] is the first 16-bit
    # left-justified value past the codes of length n or less.
    delta: dict[int, int] = {}
    limit: dict[int, int] = {}
    base = total = 0
    length = 1
    while True:
        if length > 32:
            raise HuffError("tabla de longitudes sin fin")
        base <<= 1
        delta[length] = base - total
        count = _number(bits)
        base += count
        total += count
        limit[length] = ((base << ((16 - length) & 31)) & 0xFFFF) if count else 0
        if count and limit[length] == 0:
            break
        length += 1
    longest = length
    limit[longest] = 0xFFFFFFFF
    if total > 256:
        raise HuffError(f"{total} codigos para 256 simbolos")

    symbols = []
    used = [False] * 256
    last = 0xFF
    for _ in range(total):
        skip = _number(bits) + 1
        if skip > 256 * 2:
            raise HuffError("salto de simbolo imposible")
        while True:
            last = (last + 1) & 0xFF
            if not used[last]:
                skip -= 1
                if skip == 0:
                    break
        used[last] = True
        symbols.append(last)

    order = [n for n in range(1, longest + 1)]
    out = bytearray()
    while True:
        top = bits.peek(16)
        for n in order:
            if top < limit[n]:
                break
        index = bits.get(n) - delta[n]
        if not 0 <= index < total:
            raise HuffError("codigo fuera de la tabla")
        symbol = symbols[index]
        if symbol != escape:
            out.append(symbol)
        else:
            run = _number(bits)
            if run:
                if not out:
                    raise HuffError("repeticion antes del primer byte")
                out += bytes((out[-1],)) * run
            elif bits.get(1):
                break
            else:
                out.append(bits.get(8))
        if len(out) > size:
            raise HuffError(f"sale mas de los {size} bytes anunciados")
        if bits.overrun() > 4:
            raise HuffError("el flujo se acaba sin codigo de fin")

    if len(out) != size:
        raise HuffError(f"salieron {len(out)} bytes y la cabecera dice {size}")
    if kind & 0x7FFF == 0x32FB:
        acc = 0
        for i, b in enumerate(out):
            acc = (acc + b) & 0xFF
            out[i] = acc
    elif kind & 0x7FFF == 0x34FB:
        acc = run_sum = 0
        for i, b in enumerate(out):
            acc = (acc + b) & 0xFFFFFFFF
            run_sum = (run_sum + acc) & 0xFF
            out[i] = run_sum
    return bytes(out)


def is_huff(data: bytes, offset: int = 0) -> bool:
    return data[offset : offset + 4] == MAGIC
