"""What differs inside the screens the versions share: objects, animations and texts of their FEng packages.

    python tools/console_packages.py <output .json> <Labels.bin> <version>=<game folder> ... -- [<program> ...]

A package (chunk 0x30210, a hash and JDLZ, or 0x30203, plain) is a tree of tagged chunks: `FObj` objects with `ObjD` (tags `Oh` the hash of its name, `Ot` its type) and `Scrp`
animations (tag `Sh`: hash of the name, length). A name's hash is the one of the game's strings, so the names come from the programs given and from
the labels. The first version is the one compared against. An object or animation without a known name is written #hash."""
import json
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from console_files import name_hash, short_names  # noqa: E402
from console_frontend import NAME_RE  # noqa: E402
from console_texts import read  # noqa: E402
from console_textures import BUNDLES, find  # noqa: E402
from jdlz import decompress, is_jdlz  # noqa: E402


def packages(data):
    data = decompress(data) if is_jdlz(data) else data
    i = 0
    while i + 8 <= len(data):
        kind, size = struct.unpack_from("<II", data, i)
        if size <= 0 or i + 8 + size > len(data):
            i += 8
            continue
        if kind == 0x30203:                                   # as it is, without its hash in front
            yield data[i + 8:i + 8 + size]
        elif kind == 0x30210:
            body = data[i + 8:i + 8 + size]
            if body[4:8] != b"HUFF":                          # a few of the smallest; not read
                body = body[4:] if is_jdlz(body, 4) else body
                yield decompress(body) if is_jdlz(body) else body
        i += 8 + size


def tags(data, start, end):
    """The two-letter tags of an ObjD or Scrp chunk: (tag, body)."""
    while start + 4 <= end:
        size = struct.unpack_from("<H", data, start + 2)[0]
        yield data[start:start + 2], data[start + 4:start + 4 + size]
        start += 4 + size


def objects(package):
    """[(name hash, type, {animation hash: (length, body)}, data)] in the package's order."""
    out = []

    def visit(start, end):
        while start + 8 <= end:
            tag, size = package[start:start + 4], struct.unpack_from("<I", package, start + 4)[0]
            a, b = start + 8, min(start + 8 + size, end)
            if tag == b"FObj" or tag == b"FOb\xea":
                out.append([0, 0, {}, b""])
                visit(a, b)
            elif tag == b"ObjD":
                t = dict(tags(package, a, b))
                out[-1][0] = struct.unpack("<I", t.get(b"Oh", bytes(4))[:4])[0]
                out[-1][1] = struct.unpack("<I", t.get(b"Ot", bytes(4))[:4])[0]
                out[-1][3] = package[a:b]
            elif tag == b"Scrp" and out:
                head = next((x for k, x in tags(package, a, b) if k == b"Sh"), bytes(8))
                h, length = struct.unpack_from("<II", head)
                out[-1][2][h] = (length, package[a:b])
            elif tag == b"Obj\xcc":
                visit(a, b)
            start = b
    visit(8, len(package))
    return out


def main():
    split = sys.argv.index("--")
    versions = [a.split("=", 1) for a in sys.argv[3:split]]
    names = {h: label for h, label in read(sys.argv[2]).items()}
    for p in sys.argv[split + 1:]:
        for n in short_names(p):
            names.setdefault(name_hash(n), n)
        for m in re.findall(rb"(?<=\0)[A-Za-z][A-Za-z0-9_ ]{2,40}(?=\0)", Path(p).read_bytes()):
            names.setdefault(name_hash(m.decode()), m.decode())
    show = lambda h: names.get(h, f"#{h:08x}")  # noqa: E731
    screens = {}
    for v, folder in versions:
        for bundle in BUNDLES[:9]:
            path = find(folder, bundle)
            for package in packages(path.read_bytes()) if path else ():
                m = NAME_RE.search(package[:4096])
                if m:
                    name = m.group(1).decode("latin1").replace("\\", "/").rpartition("/")[2].lower()
                    screens.setdefault(name, {}).setdefault(v, (m.group(1).decode("latin1"), package))
    base, out = versions[0][0], []
    for name, got in sorted(screens.items()):
        if base not in got or len(got) < 2:
            continue
        a = objects(got[base][1])
        row = {"screen": got[base][0], "same_bytes": [v for v in got if v != base and got[v][1] == got[base][1]]}
        for v in got:
            if v == base or v in row["same_bytes"]:
                continue
            b = objects(got[v][1])
            by_a, by_b = {}, {}
            for side, by in ((a, by_a), (b, by_b)):
                for o in side:
                    if o[0]:
                        by.setdefault(o[0], o)
            both = set(by_a) & set(by_b)
            changed = {}
            for h in both:
                x, y = by_a[h][2], by_b[h][2]
                diff = {show(s): [x[s][0] if s in x else None, y[s][0] if s in y else None] for s in set(x) | set(y) if x.get(s) != y.get(s)}
                if diff:
                    changed[show(h)] = diff
            row[v] = {"objects": [len(a), len(b)], "only_here": sorted(show(h) for h in set(by_b) - both), f"only_{base}": sorted(show(h) for h in set(by_a) - both),
                      "placed_differently": sorted(show(h) for h in both if by_a[h][3] != by_b[h][3]), "animations": changed}
        out.append(row)
    Path(sys.argv[1]).write_text(json.dumps(out, indent=1))
    other = [v for v, _ in versions[1:]]
    print({v: (sum(v in r["same_bytes"] for r in out), sum(v in r for r in out)) for v in other}, "(same bytes, different) of", len(out), "shared screens")


if __name__ == "__main__":
    main()
