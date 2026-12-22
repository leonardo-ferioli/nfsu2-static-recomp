"""The files of the two console discs that the PC installation does not have, and the other way round.

    python tools/console_files.py <PC game folder> <Xbox image> <PS2 image> <output .json> [<program> ...]

The discs keep their files in blobs with an index of name hashes (NFSUNDER/ZDIR.BIN, one 24-byte record a file, see console_zdir.py: hash,
blob, sector, sector in all the blobs, size, a word). Names are found by hashing candidates: the PC installation's paths, the paths written in
the executables given (their %d and %s filled in), every known
name with every extension seen, and the movies of each language. What stays unnamed is reported by
its hash and by what its first bytes look like."""
import collections
import itertools
import json
import os
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from console_iso import SECTOR, open_image  # noqa: E402

LANGUAGES = "ENGLISH FRENCH GERMAN ITALIAN SPANISH DUTCH SWEDISH DANISH KOREAN JAPANESE CHINESE THAILAND".split()
MOVIE_LANGUAGES = ["_EN", "_IT", "_SW", "_DU", "_SP", "_GR", "_FR", "_DN", "_JP"]      # as the programs write them
SHORT = "EN FR GE GR IT SP ES DU NL SW DA KO JP CH TH US UK ENG FRE GER ITA SPA DUT SWE DAN KOR JPN CHI THA USA NTSC PAL".split()


def name_hash(path):
    h = 0xFFFFFFFF
    for c in path.upper().replace("/", "\\").encode("latin1", "replace"):
        h = (h * 33 + c) & 0xFFFFFFFF
    return h


class Disc:
    def __init__(self, image):
        self.image = open_image(image)
        blobs, index, self.outside = {}, None, []
        for e in self.image.walk():
            path = e.path.upper().replace("\\", "/")
            if e.is_dir:
                continue
            if path == "NFSUNDER/ZDIR.BIN":
                index = self.image.read(e)
            elif re.fullmatch(r"NFSUNDER/ZZDATA\d+\.BIN", path):
                blobs[int(re.findall(r"\d+", path)[-1])] = e.lba
            else:
                self.outside.append((path, e.size))
        self.files = {}                                       # hash -> (size, byte offset)
        for h, blob, sector, _, size, _ in struct.iter_unpack("<6I", index):
            self.files.setdefault(h, (size, (blobs[blob] + sector) * SECTOR))

    def head(self, h, n=64):
        size, at = self.files[h]
        return self.image.read_at(at, min(size, n))


def written_paths(program):
    """Paths in the bytes of an executable, their formats filled in."""
    out = set()
    for raw in re.findall(rb"[\x20-\x7e]{4,120}", Path(program).read_bytes()):
        text = raw.decode("latin1")
        if not re.search(r"\.[A-Za-z0-9]{2,4}$", text) or " " in text.strip():
            continue
        text = re.sub(r"^(cdrom0:|host0?:|d:|\.)[\\/]+", "", text.strip(), flags=re.I)
        text = re.sub(r";1$", "", text)
        parts = re.split(r"(%0?\d*[dius])", text)
        if len(parts) > 5:
            continue
        choices = []
        for p in parts:
            if re.fullmatch(r"%0?\d*[diu]", p):
                choices.append([p % n for n in range(100 if len(parts) <= 3 else 30)])
            elif p == "%s":
                choices.append(LANGUAGES + SHORT)
            else:
                choices.append([p])
        out.update("".join(c) for c in itertools.product(*choices))
    return out


def short_names(program):
    """The names alone in a string of the executable: a movie, a texture, a bank."""
    return {m.decode().upper() for m in re.findall(rb"(?<=\0)[A-Za-z][A-Za-z0-9_]{2,15}(?=\0)", Path(program).read_bytes())}


def installed(folder):
    return {os.path.relpath(os.path.join(d, f), folder).replace("/", "\\").upper(): os.path.getsize(os.path.join(d, f))
            for d, _, fs in os.walk(folder) for f in fs}


def looks(head):
    magic = head[:4]
    known = {b"MVhd": "EA movie (VP6)", b"SCHl": "EA sound stream", b"XMV\0": "Xbox movie", b"PT\0\0": "EA sound", b"MOIR": "EA sound map",
             b"JDLZ": "compressed bundle", b"BNKl": "EA sound bank", b"ABKC": "EA sound bank", b"\0\0\1\xba": "MPEG stream", b"MPCh": "EA movie (MPEG)"}
    if magic in known:
        return known[magic]
    if head[12:16] == b"xobX":
        return "Xbox movie"
    word = struct.unpack("<I", magic)[0] if len(magic) == 4 else 0
    return f"chunk {word:08x}" if word else "?"


def main():
    pc_folder, *images, out = sys.argv[1:5]
    pc = installed(pc_folder)
    names = set(pc) | set().union(*(written_paths(p) for p in sys.argv[5:]), set())
    names = {n.upper().replace("/", "\\") for n in names}
    discs = dict(zip(("xbox", "ps2"), (Disc(i) for i in images)))
    wanted = set().union(*(d.files for d in discs.values()))
    found = {name_hash(n): n for n in names if name_hash(n) in wanted}
    # Every base name with the folder it is in and every extension there is, and as a movie of each language.
    extensions = {"." + n.rpartition(".")[2] for n in found.values()} | {".MPC", ".XMV", ".PSS", ".ICO", ".XBX", ".ELF", ".TXT"}
    stems = {n.rpartition(".")[0] for n in names if "\\" in n}
    short = set().union(*(short_names(p) for p in sys.argv[5:]), set())
    movies = {"MOVIES\\" + s for s in short} | {s for s in stems if s.startswith("MOVIES\\")}
    more = itertools.chain((s + e for s in stems | {"MEMCARD\\" + s for s in short} for e in extensions),
                           (s + x + e for s in movies for x in [""] + MOVIE_LANGUAGES for e in (".VP6", ".MPC", ".XMV")))
    left = wanted - set(found)
    for n in more:
        h = name_hash(n)
        if h in left:
            found.setdefault(h, n)
    rows = []
    for h in sorted(wanted, key=lambda h: (found.get(h, "~"), h)):
        name = found.get(h, "")
        row = {"name": name or f"#{h:08X}", "pc": pc.get(name), **{v: d.files[h][0] if h in d.files else None for v, d in discs.items()}}
        if not name or row["pc"] is None:
            row["looks"] = looks(next(d for d in discs.values() if h in d.files).head(h))
        rows.append(row)
    on_disc = {found[h] for h in found}
    only_pc = sorted(n for n in pc if n not in on_disc)
    Path(out).write_text(json.dumps({"files": rows, "only_pc": [[n, pc[n]] for n in only_pc],
                                     "outside": {v: d.outside for v, d in discs.items()}}, indent=1))
    for v, d in discs.items():
        print(v, len(d.files), "files,", sum(h in found for h in d.files), "named,", sum(1 for h in d.files if found.get(h, "") in pc), "also on the PC")
    kinds = collections.Counter((r["xbox"] is not None, r["ps2"] is not None, r["pc"] is not None, not r["name"].startswith("#")) for r in rows)
    print("(xbox, ps2, pc, named):", dict(kinds), "only on the PC:", len(only_pc))


if __name__ == "__main__":
    main()
