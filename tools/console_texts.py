"""The game's texts, compared between versions.

    python tools/console_texts.py <output .json> <version>=<LANGUAGES folder> ...      (the first version is the one compared against)

A language file is a chunk 0x39000: size, then (from the chunk's body at 8) offset of the letter table's start, number of texts, offset of the
index, offset of the texts. The index is 8 bytes a text: hash of its label, offset. Labels.bin has the labels themselves. English texts of two
versions with the same label are compared word for word; the other languages only by which labels they lack or change."""
import json
import struct
import sys
from pathlib import Path


def read(path):
    data = Path(path).read_bytes()
    kind, size, _, count, index, texts = struct.unpack_from("<6I", data)
    if kind != 0x39000 or 8 + size > len(data):
        raise ValueError(f"{path}: not a language file")
    out = {}
    for i in range(count):
        h, at = struct.unpack_from("<II", data, 8 + index + 8 * i)
        start = 8 + texts + at
        out[h] = data[start:data.index(b"\0", start)].decode("latin1")
    return out


def language(folder, name):
    return next((read(p) for p in Path(folder).iterdir() if p.name.lower() == name.lower() + ".bin"), {})


def main():
    versions = [a.split("=", 1) for a in sys.argv[2:]]
    names = {}
    for v, folder in versions:
        for h, label in language(folder, "labels").items():
            names.setdefault(h, label)
    name = lambda h: names.get(h) or f"#{h:08X}"  # noqa: E731
    base, base_folder = versions[0]
    english = language(base_folder, "english")
    out = {}
    for v, folder in versions[1:]:
        other = language(folder, "english")
        row = out[v] = {
            "only_here": sorted([name(h), other[h]] for h in set(other) - set(english)),
            f"only_{base}": sorted([name(h), english[h]] for h in set(english) - set(other)),
            "different": sorted([name(h), english[h], other[h]] for h in set(english) & set(other) if english[h] != other[h]),
            "languages": {}}
        for p in sorted(Path(folder).glob("*")):
            stem = p.stem.lower()
            if p.suffix.lower() == ".bin" and stem not in ("labels", "largest", "languagetextures", "english"):
                a, b = language(base_folder, stem), language(folder, stem)
                row["languages"][stem] = {"texts": len(b), "different": sorted(name(h) for h in set(a) & set(b) if a[h] != b[h])}
        print(v, {k: len(x) for k, x in row.items() if k != "languages"}, {k: len(x["different"]) for k, x in row["languages"].items()})
    Path(sys.argv[1]).write_text(json.dumps(out, indent=1, ensure_ascii=False), encoding="utf-8")


if __name__ == "__main__":
    main()
