"""What the code of the consoles names that the PC's does not, pair by pair, without what the compilers only moved.

    python tools/console_differences.py COMPARE_DIR [FIRST-LAST ...]

COMPARE_DIR is the folder of console_table.py. A compiler that inlines a function moves its constants to the caller, so what a function names is looked
for in its twin AND in what the twin calls, two levels down: what is left is a texture, text, object of a screen or number that one side really does not
have there. `console` is what both consoles have when both have the function; `alone` is what only one of them names: often two hashes a compiler folded
into one sum, `(-(a < 5) & X) + Y`, so the Y there can be a texture chosen by a condition. Writes COMPARE_DIR/differences.json and prints the PC
functions between FIRST and LAST (hexadecimal, all by default). `constants.json` and `object_names.json` there, if present, give names to the hashes."""
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from console_textures import name_hash  # noqa: E402


class Version:
    def __init__(self, functions, names):
        self.functions, self.names, self.memory = {f["a"]: f for f in functions}, names, {}

    def own(self, a):
        """Texts (as their hash), hashes and numbers that function `a` itself names."""
        out = set()
        for kind, v in self.functions[a]["seq"]:
            if kind == "s" and len(v) > 2 and v.isascii() and v.isprintable():
                out.add(name_hash(v))
                self.names.setdefault(name_hash(v), v)
            elif kind in ("k", "d"):
                v &= 0xFFFFFFFF
                if v >= 0x01000000 and v & 0xFFFF or number(v):
                    out.add(v)
        return out

    def reach(self, a, depth=2):
        """The same for `a` and what it calls."""
        if a not in self.functions:
            return set()
        if (a, depth) not in self.memory:
            out = self.own(a)
            if depth:
                for kind, v in self.functions[a]["seq"]:
                    if kind == "c" and v != a:
                        out |= self.reach(v, depth - 1)
            self.memory[a, depth] = out
        return self.memory[a, depth]


def number(v):
    return 0x34 <= v >> 24 <= 0x4A or 0xB4 <= v >> 24 <= 0xCA


def show(names, v):
    if v in names:
        return names[v]
    if number(v):
        f = struct.unpack("<f", struct.pack("<I", v))[0]
        return f"{f:g}f" if abs(f - round(f, 3)) <= 1e-6 * max(1, abs(f)) else None    # an odd one is a sum the compiler did beforehand
    return f"0x{v:08x}"


def differences(models, rows, names):
    versions = {v: Version(m["functions"], names) for v, m in models.items()}
    pc, out = versions["pc"], []
    for r in sorted((r for r in rows if r.get("pc") in pc.functions), key=lambda r: r["pc"]):
        sides = []
        for v in ("xbox", "ps2"):
            if r.get(v) in versions[v].functions and r.get("conf_" + v) != "low":
                other = versions[v]
                sides.append((v, other.own(r[v]) - pc.reach(r["pc"]), pc.own(r["pc"]) - other.reach(r[v])))
        if not sides:
            continue
        both = [set.intersection(*(s[i] for s in sides)) for i in (1, 2)]
        if len(sides) == 2:                                        # also what one of the consoles only has inside a call
            for (v, own, _), (w, _, _) in (sides, sides[::-1]):
                both[0] |= own & versions[w].reach(r[w])
        alone = {}
        if len(sides) == 2:
            near = {h >> 16 for h in pc.reach(r["pc"]) | both[0]}  # the PlayStation 2 makes a constant from the last one
            for v, own, _ in sides:
                left = [show(names, h) for h in own - both[0] if not number(h) and h >> 16 not in near]
                if left:
                    alone[v] = sorted(left)
        named = [sorted(filter(None, (show(names, h) for h in s))) for s in both]
        if named[0] or named[1] or alone:
            out.append({"pc": r["pc"], "xbox": r.get("xbox"), "ps2": r.get("ps2"), "seen_in": [s[0] for s in sides], "console": named[0], "only_pc": named[1],
                        "alone": alone})
    return out


def main():
    folder = Path(sys.argv[1])
    read = lambda n: json.loads((folder / n).read_text(encoding="utf-8")) if (folder / n).exists() else {}  # noqa: E731
    names = {int(h, 16): n for f in ("object_names.json", "constants.json") for h, n in read(f).items() if n.isascii() and n.isprintable()}
    out = differences({v: read(v + ".json") for v in ("pc", "xbox", "ps2")}, read("table.json")["rows"], names)
    (folder / "differences.json").write_text(json.dumps(out, indent=1), encoding="utf-8")
    ranges = [tuple(int(x, 16) for x in a.split("-")) for a in sys.argv[2:]] or [(0, 1 << 32)]
    for r in out:
        if any(first <= r["pc"] <= last for first, last in ranges):
            where = " ".join(f"{v} {r[v]:x}" for v in ("pc", "xbox", "ps2") if r[v])
            print(where, f"({'+'.join(r['seen_in'])})", "consoles:", r["console"], "pc:", r["only_pc"], r["alone"] or "")
    print(len(out), "functions with something only one side names")


if __name__ == "__main__":
    main()
