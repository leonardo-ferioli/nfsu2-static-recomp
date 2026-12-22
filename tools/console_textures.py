"""The names of the interface's textures in each version, and which versions lack one.

    python tools/console_textures.py <output .json> <version>=<game folder> ...

Reads the texture packs of the front end and in-race bundles, of DYNTEX.BIN and of LANGUAGETEXTURES.BIN (tables 0x33310002, 0x33310004 and
0x33310003, see console_tpk.py). The hash is the one the code and the screens ask for; the name is the one the pack or a screen gives."""
import json
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from jdlz import decompress  # noqa: E402

BUNDLES = ["FRONTEND/FRONTB.LZC", "GLOBAL/GLOBALA.BUN", "GLOBAL/GLOBALB.BUN", "GLOBAL/INGAMECOMMON.BUN", "GLOBAL/INGAMEDRAG.BUN", "GLOBAL/INGAMEDRIFT.BUN",
           "GLOBAL/INGAMERACE.BUN", "GLOBAL/INGAMEFREEROAM.BUN", "GLOBAL/INGAMEPERFORMANCETUNING.BUN", "GLOBAL/DYNTEX.BIN",
           "LANGUAGES/LANGUAGETEXTURES.BIN"]


def name_hash(text):
    h = 0xFFFFFFFF
    for c in text.upper().encode("latin1", "replace"):
        h = (h * 33 + c) & 0xFFFFFFFF
    return h


def find(folder, path):
    """The file whatever the case of its name and folders."""
    at = Path(folder)
    for part in path.split("/"):
        at = next((p for p in at.iterdir() if p.name.upper() == part), None) if at and at.is_dir() else None
    return at


def chunks(data, start, end):
    while start + 8 <= end:
        kind, size = struct.unpack_from("<II", data, start)
        if size > end - start - 8:
            return
        yield kind, start + 8, start + 8 + size
        start += 8 + size


def textures(data):
    """hash -> name cut at 23 letters, or '' when the pack does not say."""
    out = {}

    def visit(start, end):
        for kind, a, b in chunks(data, start, end):
            if kind & 0x80000000:
                visit(a, b)
            elif kind == 0x33310002:
                for i in range(a, b - 7, 8):
                    out.setdefault(struct.unpack_from("<I", data, i)[0], "")
            elif kind == 0x33310004:
                a = next((x for x in range(a, a + 16, 4) if data[x:x + 12] == bytes(12)), a)
                for i in range(a, b - 123, 124):
                    out[struct.unpack_from("<I", data, i + 36)[0]] = data[i + 12:i + 36].split(b"\0")[0].decode("latin1")
    visit(0, len(data))
    return out


def main():
    versions = dict(a.split("=", 1) for a in sys.argv[2:])
    have, names = {}, {}
    for v, folder in versions.items():
        have[v] = {}
        for bundle in BUNDLES:
            path = find(folder, bundle)
            if not path:
                print(v, "has no", bundle)
                continue
            data = path.read_bytes()
            if data[:4] == b"JDLZ":
                data = decompress(data)
            for h, name in textures(data).items():
                have[v].setdefault(h, []).append(bundle.rpartition("/")[2])
                if name:
                    names.setdefault(h, name)
            for m in re.findall(rb"([A-Za-z0-9_ \-]{3,60})\.tga", data, re.I):
                names[name_hash(m.decode())] = m.decode().upper()
    every = sorted(set().union(*have.values()), key=lambda h: names.get(h, "~"))
    out = [{"name": names.get(h) or f"#{h:08X}", "hash": f"{h:08x}", **{v: have[v].get(h, []) for v in versions}} for h in every
           if not all(h in have[v] for v in versions)]
    Path(sys.argv[1]).write_text(json.dumps(out, indent=1))
    print({v: len(x) for v, x in have.items()}, len(out), "not in all")


if __name__ == "__main__":
    main()
