#!/usr/bin/env python3
"""Checks ps2_constants.py against MIPS code this test assembles itself (the real executable is the user's and stays out of the repo).

    python tools/ps2_constants_tests.py
"""

from __future__ import annotations

import struct
import sys

sys.path.insert(0, __file__.rsplit("tools", 1)[0] + "tools")

from ps2_constants import find_constants, find_words, name_hash, elf_segments, Segment  # noqa: E402

FAILURES: list[str] = []


def check(what: str, got, want) -> None:
    if got != want:
        FAILURES.append(f"{what}: {got!r} != {want!r}")


def i_type(op: int, rs: int, rt: int, imm: int) -> int:
    return (op << 26) | (rs << 21) | (rt << 16) | (imm & 0xFFFF)


def lui(rt, imm): return i_type(0x0F, 0, rt, imm)
def ori(rt, rs, imm): return i_type(0x0D, rs, rt, imm)
def addiu(rt, rs, imm): return i_type(0x09, rs, rt, imm)
def lw(rt, base, imm): return i_type(0x23, base, rt, imm)
def jr(rs): return (rs << 21) | 0x08
def addu(rd, rs, rt): return (rs << 21) | (rt << 16) | (rd << 11) | 0x21


NOP = 0
BASE = 0x00248000


def assemble(*words: int) -> bytes:
    return struct.pack("<%dI" % len(words), *words)


# --- the name hash ------------------------------------------------------------------------------------------------
# Values the brief and DETAILS.md give, checked against the game's own data.
check("hash 3RDPERSON_DPAD_PS2", name_hash("3rdperson_DPAD_PS2"), 0x58C5E9CB)
check("hash ENGAGE_PHONE_ICON", name_hash("ENGAGE_PHONE_ICON"), 0x6FFF0767)
check("hash 3RDPERSON_DPAD_XBOX", name_hash("3RDPERSON_DPAD_XBOX"), 0x718741F7)
check("hash Loading_controller_ps2", name_hash("Loading_controller_ps2"), 0x42226734)

# --- lui + ori: the high half is the constant's own ---------------------------------------------------------------
code = assemble(lui(4, 0x58C5), NOP, ori(4, 4, 0xE9CB), jr(31), NOP)
hits = find_constants(code, BASE)
check("ori value", [h.value for h in hits], [0x58C5E9CB])
check("ori addresses", [(h.lui_at, h.use_at, h.how, h.register) for h in hits], [(BASE, BASE + 8, "ori", 4)])

# --- lui + addiu with a low half >= 0x8000: the high half was written one more ------------------------------------
code = assemble(lui(5, 0x6FFF + 0), addiu(5, 5, 0x0767), lui(6, 0xEA58), addiu(6, 6, 0x8722))
values = sorted(h.value for h in find_constants(code, BASE))
check("addiu values", values, [0x6FFF0767, 0xEA578722])

# --- a load through the lui's register: the offset completes the address ------------------------------------------
code = assemble(lui(2, 0x0057), lw(3, 2, -0x7FF0))
check("mem value", [(h.value, h.how) for h in find_constants(code, BASE)], [(0x00568010, "mem")])

# --- the register is overwritten before the ori: no constant ------------------------------------------------------
code = assemble(lui(4, 0x1234), addu(4, 5, 6), ori(4, 4, 0x5678))
check("overwritten", find_constants(code, BASE), [])

# --- a jump ends the block after its delay slot -------------------------------------------------------------------
code = assemble(lui(4, 0x1234), jr(31), ori(4, 4, 0x5678), ori(4, 4, 0x9ABC))
check("delay slot", [h.value for h in find_constants(code, BASE)], [0x12345678])

# --- wanted filters -------------------------------------------------------------------------------------------------
code = assemble(lui(4, 0x1234), ori(4, 4, 0x5678), lui(5, 0x58C5), ori(5, 5, 0xE9CB))
check("wanted", [h.value for h in find_constants(code, BASE, {0x58C5E9CB})], [0x58C5E9CB])

# --- whole words in data, and the ELF segment reader ----------------------------------------------------------------
blob = assemble(0, 0x58C5E9CB, 7, 0x58C5E9CB)
check("words", find_words(blob, [Segment(0x500000, 0, len(blob), False)], {0x58C5E9CB}), [(0x500004, 0x58C5E9CB), (0x50000C, 0x58C5E9CB)])

header = bytearray(52 + 32)
header[:6] = b"\x7fELF\x01\x01"
struct.pack_into("<I", header, 28, 52)
struct.pack_into("<HH", header, 42, 32, 1)
struct.pack_into("<8I", header, 52, 1, 0x1000, 0x100000, 0x100000, 0x200, 0x300, 7, 0x1000)
check("segments", elf_segments(bytes(header)), [Segment(0x100000, 0x1000, 0x200, True)])

if FAILURES:
    print("\n".join(FAILURES))
    sys.exit(1)
print("ps2_constants: todo bien")
