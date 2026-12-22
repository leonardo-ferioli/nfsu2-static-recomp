"""The table of screens of each version: which class opens each .fng, and which screens only some versions have.

    python tools/console_screens.py <PC export> <Xbox export> <PS2 ELF> OUT_DIR

The three executables hold the same table, records of 28 bytes: name, function that makes the screen's object, hash of the name, flags, 0, size of the
object, 0. Writes OUT_DIR/screens.json and prints the differences. The table is found by its first record, UI_Main.fng."""
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import console_model  # noqa: E402
import generate_ps2  # noqa: E402


def x86_image(folder):
    folder = Path(folder)
    blocks = []
    for m in json.loads((folder / "manifest.json").read_text(encoding="utf-8"))["memory"]:
        path = folder / m["file"] if m.get("file") else None
        if m["start"] < 0xF0000000:
            blocks.append((m["start"], m["size"], path.read_bytes() if path and path.exists() else b"", bool(m["execute"])))
    return console_model.Image(blocks)


def ps2_image(path):
    return console_model.Image([(a, len(d), d, name == ".text") for name, a, d in generate_ps2.Program(Path(path).read_bytes()).sections])


def screens(image):
    """[{at, name, make, hash, flags, size}] of the longest run of records whose first word points to a .fng name."""
    best = []
    for start, _, data, code in image.blocks:
        if code:
            continue
        for i in range(0, len(data) - 28, 4):
            row, a = [], start + i
            while (r := record(image, a)) is not None:
                row.append(r)
                a += 28
            if len(row) > len(best):
                best = row
            if len(best) > 100:
                return best
    return best


def record(image, a):
    name = image.text(image.word(a) or 0)
    if not name or not name.lower().endswith(".fng"):
        return None
    make, key, flags, _, size = (image.word(a + 4 * k) for k in range(1, 6))
    return {"at": a, "name": name, "make": make, "hash": key, "flags": flags, "size": size}


def names(image):
    """Every .fng name in the data."""
    out = set()
    for start, _, data, code in image.blocks:
        if not code:
            out |= {m.decode("latin-1") for part in data.split(b"\0") if part.lower().endswith(b".fng") for m in [part[-60:]] if m.isascii() and b"%" not in m}
    return out


def main():
    images = {"pc": x86_image(sys.argv[1]), "xbox": x86_image(sys.argv[2]), "ps2": ps2_image(sys.argv[3])}
    tables = {k: screens(i) for k, i in images.items()}
    named = {k: names(i) for k, i in images.items()}
    out = Path(sys.argv[4])
    out.mkdir(parents=True, exist_ok=True)
    (out / "screens.json").write_text(json.dumps({"tables": tables, "names": {k: sorted(v) for k, v in named.items()}}, indent=1), encoding="utf-8")
    keys = {k: {r["name"].lower(): r for r in t} for k, t in tables.items()}
    for k, t in tables.items():
        print(k, len(t), "screens at", hex(t[0]["at"]), "and", len(named[k]), "names")
    for title, sets in (("table", {k: set(v) for k, v in keys.items()}), ("named", {k: {n.lower() for n in v} for k, v in named.items()})):
        everything = set().union(*sets.values())
        for who in (("pc",), ("xbox",), ("ps2",), ("xbox", "ps2"), ("pc", "xbox"), ("pc", "ps2")):
            only = sorted(n for n in everything if all((n in sets[k]) == (k in who) for k in sets))
            print(f"{title}: only {'+'.join(who)} ({len(only)}):", ", ".join(only))
    for n in sorted(keys["pc"].keys() & keys["xbox"].keys() & keys["ps2"].keys()):
        rows = [keys[k][n] for k in keys]
        if len({r["flags"] for r in rows}) > 1:
            print("flags differ:", n, [hex(r["flags"]) for r in rows])


if __name__ == "__main__":
    main()
