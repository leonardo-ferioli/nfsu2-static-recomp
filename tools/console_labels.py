"""Which texts the code of each version asks for: the labels whose hash is a constant of its code or a word of its data.

    python tools/console_labels.py <compare folder> <Labels.bin> [<Labels.bin> ...]

Reads pc.json, xbox.json, ps2.json and table.json (console_model.py, console_table.py) and writes labels.json: for every label that not all the
versions name in code, the functions of each version that do, and the PC function paired with them. A label named by all is left out. Labels put
together at run time (from a printed name) are not seen. menus.json has the paired functions that name different labels, in the order they do: a
function that fills a menu names the label of each entry."""
import collections
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from console_texts import read  # noqa: E402

VERSIONS = ("pc", "xbox", "ps2")


def main():
    folder = Path(sys.argv[1])
    names = {}
    for path in sys.argv[2:]:
        for h, label in read(path).items():
            names.setdefault(h, label)
    users, named = {}, {}
    for v in VERSIONS:
        users[v], named[v] = collections.defaultdict(list), collections.defaultdict(list)
        for f in json.loads((folder / f"{v}.json").read_text())["functions"]:
            for kind, value in f["seq"]:
                if kind == "k" and value & 0xFFFFFFFF in names and f["a"] not in users[v][value & 0xFFFFFFFF]:
                    users[v][value & 0xFFFFFFFF].append(f["a"])
                    named[v][f["a"]].append(names[value & 0xFFFFFFFF])
    pc_of = {v: {r[v]: r["pc"] for r in json.loads((folder / "table.json").read_text())["rows"] if r.get(v) and r.get("pc")} for v in ("xbox", "ps2")}
    out = []
    for h, label in sorted(names.items(), key=lambda x: x[1]):
        got = {v: users[v].get(h, []) for v in VERSIONS}
        if any(got.values()) and not all(got.values()):
            out.append({"label": label, **{v: [f"{a:x}" for a in got[v]] for v in VERSIONS},
                        "paired": {v: sorted({f"{pc_of[v][a]:x}" for a in got[v] if a in pc_of[v]}) for v in pc_of}})
    (folder / "labels.json").write_text(json.dumps(out, indent=1))
    print({v: len(users[v]) for v in VERSIONS}, "labels named in code")
    menus = []
    for r in json.loads((folder / "table.json").read_text())["rows"]:
        got = {v: named[v].get(r[v], []) for v in VERSIONS if r.get(v)}
        if len({frozenset(x) for x in got.values()}) > 1:
            common = set.intersection(*map(set, got.values()))
            menus.append({**{v: f"{r[v]:x}" if r.get(v) else None for v in VERSIONS}, "in_all": sorted(common),
                          "own": {v: [x for x in got[v] if x not in common] for v in got}})
    (folder / "menus.json").write_text(json.dumps(menus, indent=1))
    constants = {f"{h:08x}": label for h, label in names.items() if h != 0xFFFFFFFF}
    textures = folder / "textures.json"                       # the ones not every version has (console_textures.py)
    for r in json.loads(textures.read_text()) if textures.exists() else ():
        constants.setdefault(r["hash"], r["name"])
    (folder / "constants.json").write_text(json.dumps(constants, indent=0))
    print(len(menus), "paired functions name different labels")
    print(collections.Counter("+".join(v for v in VERSIONS if r[v]) for r in out))


if __name__ == "__main__":
    main()
