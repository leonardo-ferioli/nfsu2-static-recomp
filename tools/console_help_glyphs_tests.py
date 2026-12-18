#!/usr/bin/env python3
"""Checks console_help_glyphs.py against an executable this test writes: the real ones are the user's.

    python tools/console_help_glyphs_tests.py
"""

from __future__ import annotations

import struct
import sys

sys.path.insert(0, __file__.rsplit("tools", 1)[0] + "tools")

from console_help_glyphs import (  # noqa: E402
    RECORD, GlyphError, Image, check, emit_inc, event_names, front_end_glyphs, main, name_hash,
)

FAILURES: list[str] = []


def expect(what: str, got, want) -> None:
    if got != want:
        FAILURES.append(f"{what}: {got!r} != {want!r}")


BASE = 0x10000
EVENTS = {0: "JOY_EVENT_NULL", 37: "JOY_EVENT_FENG_SELECT", 41: "JOY_EVENT_FENG_HELP", 47: "JOY_EVENT_FENG_PAD_UP_ALTERNATE",
          60: "JOY_EVENT_CAR_ACCELERATE"}


def executable(record_list: list[tuple[bytes, int, int]], strings: list[str] = ()) -> tuple[bytes, int]:
    """A flat image: the event names, their {id, char*} pairs, the records and the count after them, then extra strings."""
    data = bytearray(0x40)
    text_at = {}
    for name in list(EVENTS.values()) + list(strings):
        text_at[name] = BASE + len(data)
        data += name.encode() + b"\0"
    while len(data) % 4:
        data += b"\0"
    for event, name in EVENTS.items():
        data += struct.pack("<II", event, text_at[name])
    data += struct.pack("<II", 0, 0)
    while len(data) % 32:
        data += b"\0"
    table = BASE + len(data)
    for contexts, event, icon in record_list:
        data += contexts.ljust(8, b"\0") + struct.pack("<IIIIII", event, 0x1234, 0x100000, 0x10000, icon, 0)
    data += struct.pack("<I", len(record_list))
    return bytes(data), table


def test_hash() -> None:
    expect("XBOX_A", name_hash("XBOX_A"), 0x8522E0A0)              # the Xbox pack's own hash for it
    expect("upper case", name_hash("xbox_a"), name_hash("XBOX_A"))
    expect("PS2_CROSS", name_hash("PS2_CROSS"), 0xE795717D)


def test_names() -> None:
    data, _ = executable([])
    expect("event names", event_names(Image(data, BASE)), EVENTS)


def test_glyphs() -> None:
    records = [
        (b"\x14\x15", 47, 0xAAAA0001),        # a context's record first: taken only when no any-context record follows
        (b"\xff", 37, 0x8522E0A0),
        (b"\x05", 41, 0xBBBB0001),            # context 5's help ...
        (b"\xff", 41, 0x8522E0B8),            # ... and the one for any context, which wins
        (b"\xff", 60, 0xCCCC0001),            # not a front-end event: left out
    ]
    data, table = executable(records, ["XBOX_LEFT_TRIGGER_FRENCH", "XBOX_RIGHTANALOG_SWEDISH"])
    glyphs = front_end_glyphs(Image(data, BASE), table, len(records))
    expect("icons", glyphs.icons, {"JOY_EVENT_FENG_SELECT": 0x8522E0A0, "JOY_EVENT_FENG_HELP": 0x8522E0B8,
                                   "JOY_EVENT_FENG_PAD_UP_ALTERNATE": 0xAAAA0001})
    expect("context bound", glyphs.context_bound, ["JOY_EVENT_FENG_PAD_UP_ALTERNATE"])
    expect("languages", [(base, language, name) for base, language, _, name in glyphs.languages],
           [(name_hash("XBOX_LEFT_TRIGGER"), 1, "XBOX_LEFT_TRIGGER_FRENCH"), (name_hash("XBOX_RIGHTANALOG"), 6, "XBOX_RIGHTANALOG_SWEDISH")])
    expect("language icon", glyphs.languages[0][2], 0xBCC1C032)
    expect("missing token", check(glyphs, "xbox", ["JOY_EVENT_FENG_SELECT", "JOY_EVENT_FENG_CANCEL"]),
           ["xbox: JOY_EVENT_FENG_CANCEL sin icono"])
    inc = emit_inc({"xbox": glyphs}, {0x8522E0A0: "XBOX_A"})
    expect("inc row", 'HELP_GLYPH(xbox, "JOY_EVENT_FENG_SELECT", 0x8522E0A0)  // XBOX_A' in inc, True)
    expect("inc language row", "HELP_GLYPH_LANGUAGE(xbox, 0x68FDF2FD, 1, 0xBCC1C032)  // XBOX_LEFT_TRIGGER_FRENCH" in inc, True)


def test_contexts() -> None:
    # The PS2's way: the base icon is context 30's, and a control type whose context (30 + type) finds another record gets its own row.
    records = [
        (b"\x22", 47, 0xAAAA0034),            # context 34 only (type 4), listed first: the lookup takes the first that matches
        (b"\x14\x1e\x1f\x20\x21\x22\x23", 47, 0xAAAA0001),   # 20, 30-35
        (b"\xff", 37, 0x8522E0A0),
    ]
    data, table = executable(records)
    glyphs = front_end_glyphs(Image(data, BASE), table, len(records), 30)
    expect("context 30 base", glyphs.icons["JOY_EVENT_FENG_PAD_UP_ALTERNATE"], 0xAAAA0001)
    expect("by control", glyphs.by_control, [("JOY_EVENT_FENG_PAD_UP_ALTERNATE", 4, 0xAAAA0034)])
    inc = emit_inc({"ps2": glyphs}, {})
    expect("inc control row", 'HELP_GLYPH_CONTROL(ps2, "JOY_EVENT_FENG_PAD_UP_ALTERNATE", 4, 0xAAAA0034)  //  (context 34)' in inc, True)
    plain = front_end_glyphs(Image(data, BASE), table, len(records))
    expect("no contexts: first record", (plain.icons["JOY_EVENT_FENG_PAD_UP_ALTERNATE"], plain.by_control), (0xAAAA0034, []))


def test_count_check(tmp: str) -> None:
    records = [(b"\xff", 37, 0x8522E0A0)]
    data, table = executable(records)
    path = f"{tmp}/flat.bin"
    with open(path, "wb") as handle:
        handle.write(data)
    expect("right count", main(["--xbox", path, hex(BASE), hex(table), "1"]), 0)
    try:
        main(["--xbox", path, hex(BASE), hex(table), "2"])
        FAILURES.append("a wrong count was accepted")
    except GlyphError:
        pass
    expect("token without icon", main(["--xbox", path, hex(BASE), hex(table), "1", "--tokens", "JOY_EVENT_FENG_HELP"]), 1)


def test_elf() -> None:
    # One loadable segment mapped at 0x100000 from file offset 0x80.
    body = b"\0" * 16 + b"JOY_EVENT_NULL\0"
    header = bytearray(0x80)
    header[:4] = b"\x7fELF"
    struct.pack_into("<I", header, 0x1C, 0x34)
    struct.pack_into("<HH", header, 0x2A, 32, 1)
    struct.pack_into("<IIIIII", header, 0x34, 1, 0x80, 0x100000, 0x100000, len(body), len(body))
    image = Image(bytes(header) + body)
    expect("elf offset", image.offset(0x100010), 0x90)
    expect("elf string", image.string(0x100010), "JOY_EVENT_NULL")
    try:
        image.offset(0x200000)
        FAILURES.append("an address outside the segments was mapped")
    except GlyphError:
        pass


if __name__ == "__main__":
    import tempfile
    test_hash()
    test_names()
    test_glyphs()
    test_contexts()
    with tempfile.TemporaryDirectory() as tmp:
        test_count_check(tmp)
    test_elf()
    for failure in FAILURES:
        print("FALLO: " + failure)
    print("console_help_glyphs: " + ("todas las pruebas pasan" if not FAILURES else f"{len(FAILURES)} fallos"))
    sys.exit(1 if FAILURES else 0)
