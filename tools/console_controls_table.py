"""The consoles' own table of controls, read from the user's disc: which button gives each action in each control configuration.

    python tools/console_controls_table.py --xbox <default.xbe> --ps2 <SLES_527.25> --hubs <console hubs folder>

The game's code names its actions (JOY_EVENT_THROTTLE_ANALOG, JOY_EVENT_PAUSE ...) in a table of (id, name) pairs and binds them in a table of
records of 0x20 bytes, looked up by action, control type and configuration (Xbox FUN_0017bbc0; the PC's build has the same function,
FUN_00572120, over a table of its own whose records carry the PC's action numbers instead of buttons):

    +0x00  eight configurations it holds in (signed bytes; -1 first: all of them; 0: end)
    +0x08  the action's id
    +0x0c  the function that reads it
    +0x10  what it reads: the low half word 1: a bit of the pad's digital buttons (the byte at +0x12); else the bit offset of a byte or a stick
    +0x14  how

Both tables are found by what they hold, not by address. Written as text to <hubs>/<console>/CONSOLEHUB/Controls_<c>.txt, one record a line:
name, configurations, reader's words. It is the disc's data, so it stays with the hubs and out of the repository; the module joins it with the
PC game's table by the actions' names while the game runs (modules/console_hub/console_bindings.hpp)."""
import argparse
import struct
from pathlib import Path


def xbe_image(data: bytes) -> tuple[bytes, int]:
    base, = struct.unpack_from("<I", data, 0x104)
    size, = struct.unpack_from("<I", data, 0x10C)
    count, headers = struct.unpack_from("<II", data, 0x11C)
    image = bytearray(size)
    for i in range(count):
        _, va, vsize, raw, rsize = struct.unpack_from("<5I", data, headers - base + i * 0x38)
        image[va - base: va - base + min(vsize, rsize)] = data[raw: raw + min(vsize, rsize)]
    return bytes(image), base


def elf_image(data: bytes) -> tuple[bytes, int]:
    offset, = struct.unpack_from("<I", data, 0x1C)
    size, count = struct.unpack_from("<HH", data, 0x2A)
    loads = [struct.unpack_from("<8I", data, offset + i * size) for i in range(count)]
    loads = [p for p in loads if p[0] == 1 and p[4]]
    base = min(p[2] for p in loads)
    image = bytearray(max(p[2] + p[5] for p in loads) - base)
    for p in loads:
        image[p[2] - base: p[2] - base + p[4]] = data[p[1]: p[1] + p[4]]
    return bytes(image), base


def controls(image: bytes, base: int) -> list[tuple[str, list[int], tuple[int, int]]]:
    def text(address: int) -> str:
        at = address - base
        if not 0 <= at < len(image):
            return ""
        return image[at: image.index(b"\0", at)].decode("latin1") if image[at: at + 4] == b"JOY_" else ""

    null = image.index(b"JOY_EVENT_NULL\0") + base
    first = [at for at in range(4, len(image) - 8, 4) if image[at: at + 4] == struct.pack("<I", null)]
    names = {}
    for at in first:
        found, i = {}, 0
        while (name := text(struct.unpack_from("<I", image, at + 8 * i)[0])) or i < 0xDF:
            if name:
                found[struct.unpack_from("<I", image, at - 4 + 8 * i)[0]] = name
            i += 1
            if i > 0x200:
                break
        names = max(names, found, key=len)
    wanted = next(i for i, name in names.items() if name == "JOY_EVENT_PAUSE")

    def record(at: int) -> bool:
        if not 0 <= at <= len(image) - 0x20:
            return False
        event, reader = struct.unpack_from("<II", image, at + 8)
        configurations = struct.unpack_from("<8b", image, at)
        return event < 0x100 and any(configurations) and min(configurations) >= -1 and (reader == 0 or base < reader < base + len(image))

    best = (0, 0)
    for at in range(0, len(image) - 0x20, 4):
        if struct.unpack_from("<I", image, at + 8)[0] != wanted or not record(at):
            continue
        low = high = at
        while record(low - 0x20):
            low -= 0x20
        while record(high + 0x20):
            high += 0x20
        best = max(best, ((high - low) // 0x20 + 1, low))
    out = []
    for i in range(best[0]):
        at = best[1] + i * 0x20
        event, _, word, how = struct.unpack_from("<4I", image, at + 8)
        configurations = [c for c in struct.unpack_from("<8b", image, at) if c]
        if event in names:
            out.append((names[event], configurations, (word, how)))
    return out


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--xbox")
    parser.add_argument("--ps2")
    parser.add_argument("--hubs", required=True)
    args = parser.parse_args()
    for path, image_of, folder, short in ((args.xbox, xbe_image, "xbox", "xbox"), (args.ps2, elf_image, "playstation", "ps2")):
        if not path:
            continue
        records = controls(*image_of(Path(path).read_bytes()))
        out = Path(args.hubs) / folder / "CONSOLEHUB" / f"Controls_{short}.txt"
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text("".join(f"{name} {','.join(map(str, configurations))} {word:08x} {how:08x}\n" for name, configurations, (word, how) in records))
        print(f"{short}: {len(records)} records -> {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
