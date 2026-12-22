"""One table of the functions of the three versions, and what changes between them.

    python tools/console_table.py OUT        (OUT holds pc.json, xbox.json and ps2.json of tools/console_model.py)

Pairs each two versions (tools/console_match.py), then uses the third as a bridge: a PC function whose Xbox twin has a PlayStation 2 twin gets that
one too, and what follows from it. Pairs where the direct way and the bridge disagree are dropped to "conflict" and listed. Writes OUT/table.json and
OUT/table.csv, for tools/console_view.py. They hold strings and constants of the game: they stay outside the repository."""
import collections
import concurrent.futures
import csv
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import console_match as cm  # noqa: E402

PAIRS = (("pc", "xbox"), ("pc", "ps2"), ("xbox", "ps2"))
RANK = {"high": 3, "medium": 2, "low": 1}


def known(out):
    """Pairs somebody established by reading the code: OUT/known.json, [{"pc": "4c8b80", "xbox": "e09c0", "ps2": "249148"}, ...]."""
    path = out / "known.json"
    return json.loads(path.read_text(encoding="utf-8")) if path.exists() else []


def match(out, x, y, extra=()):
    a, b = cm.Side(out / f"{x}.json"), cm.Side(out / f"{y}.json")
    m = cm.Matcher(a, b)
    for row in known(out):
        if row.get(x) and row.get(y):
            m.add(a.index[int(row[x], 16)], b.index[int(row[y], 16)], "read")
    m.by_name()
    m.by_instructions()
    m.by_mentions()
    for u, v in extra:
        m.add(a.index[u], b.index[v], "bridge")
    m.run()
    return {r["a"]: r for r in m.rows()}, sorted(m.data.items())


def bridges(maps):
    """Pairs of each two versions that follow from the other two, where nothing pairs them directly; and the share of direct pairs a bridge confirms."""
    forward = {k: {a: r["b"] for a, r in rows.items() if r["confidence"] != "low"} for k, rows in maps.items()}
    back = {k: {b: a for a, b in rows.items()} for k, rows in forward.items()}
    ways = {("pc", "ps2"): [(a, forward["xbox", "ps2"].get(b)) for a, b in forward["pc", "xbox"].items()],
            ("xbox", "ps2"): [(b, forward["pc", "ps2"].get(a)) for a, b in forward["pc", "xbox"].items()],
            ("pc", "xbox"): [(a, back["xbox", "ps2"].get(b)) for a, b in forward["pc", "ps2"].items()]}
    extra, agree = {}, {}
    for k, rows in ways.items():
        rows = [(a, b) for a, b in rows if b is not None]
        both = [(a, b) for a, b in rows if a in forward[k]]
        agree[k] = (sum(forward[k][a] == b for a, b in both), len(both))
        taken = {r["b"] for r in maps[k].values()}
        extra[k] = [(a, b) for a, b in rows if a not in maps[k] and b not in taken]
    return extra, agree


def compare(f, g, twin):
    """(verdict, only in f, only in g) of two paired functions; `twin` maps function addresses of f's version to g's."""
    if f["hash"] and f["hash"] == g["hash"]:
        return "identical", [], []
    own = [collections.Counter(tuple(i) for i in h["seq"] if i[0] in "sk") for h in (f, g)]
    x = collections.Counter(twin.get(i[1], ("?", i[1])) for i in f["seq"] if i[0] == "c")
    y = collections.Counter(i[1] for i in g["seq"] if i[0] == "c")
    values = set(twin.values())
    only_f = [list(k) for k in own[0] if k not in own[1]] + [["c", k[1]] if isinstance(k, tuple) else ["c", k, "twin"] for k in x if k not in y]
    only_g = [list(k) for k in own[1] if k not in own[0]] + [["c", k] if k not in values else ["c", k, "twin"] for k in y if k not in x]
    if not only_f and not only_g:
        # Nothing to compare but the size and the fields: say so instead of calling them equal.
        told = any(own) or x or y or f["off"] and f["off"] == g["off"] and min(f["n"], g["n"]) >= 0.7 * max(f["n"], g["n"])
        return "equivalent" if told else "no data", [], []
    unknown = all(i[0] == "c" and len(i) == 2 for i in only_f + only_g) and len(only_f) == len(only_g)
    return "equivalent?" if unknown else "changes", only_f, only_g


def main():
    out = Path(sys.argv[1])
    models = {k: {f["a"]: f for f in json.loads((out / f"{k}.json").read_text(encoding="utf-8"))["functions"]} for k in ("pc", "xbox", "ps2")}
    extra, agree = {k: () for k in PAIRS}, {}
    with concurrent.futures.ProcessPoolExecutor(3) as pool:
        for turn in range(2):
            jobs = {k: pool.submit(match, out, *k, extra[k]) for k in PAIRS}
            maps, data = ({k: j.result()[n] for k, j in jobs.items()} for n in (0, 1))
            print(turn, {"-".join(k): len(v) for k, v in maps.items()}, flush=True)
            more, agree = bridges(maps)
            print("  direct pairs a bridge confirms:", {"-".join(k): f"{a} of {b}" for k, (a, b) in agree.items()}, flush=True)
            extra = {k: list(extra[k]) + more[k] for k in PAIRS}
    direct = {k: {a: r["b"] for a, r in rows.items()} for k, rows in maps.items()}
    from_xbox = {b: a for a, b in direct["pc", "xbox"].items()}
    from_ps2 = {b: a for a, b in direct["pc", "ps2"].items()}
    rows, conflicts = [], 0
    for a, f in sorted(models["pc"].items()):
        x, p = maps["pc", "xbox"].get(a), maps["pc", "ps2"].get(a)
        if not x and not p:
            continue
        row = {"pc": a, "xbox": x and x["b"], "ps2": p and p["b"], "how_xbox": x and x["how"], "how_ps2": p and p["how"],
               "conf_xbox": x and x["confidence"], "conf_ps2": p and p["confidence"]}
        if x and p:
            via = direct["xbox", "ps2"].get(x["b"])
            row["bridge"] = None if via is None else via == p["b"]
            if via is not None and via != p["b"]:
                conflicts += 1
        rows.append(row)
    for b, r in sorted(maps["xbox", "ps2"].items()):
        if b not in from_xbox and r["b"] not in from_ps2:
            rows.append({"pc": None, "xbox": b, "ps2": r["b"], "how_ps2": r["how"], "conf_ps2": r["confidence"]})
    for row in rows:
        for k, side in (("xbox", "pc"), ("ps2", "pc")) if row["pc"] else (("ps2", "xbox"),):
            if row.get(k):
                verdict, one, other = compare(models[side][row[side]], models[k][row[k]], direct[side, k])
                row["verdict_" + k], row["only_" + side + "_" + k], row["only_" + k] = verdict, one, other
        texts = [i[1] for k in ("pc", "xbox", "ps2") if row.get(k) for i in models[k][row[k]]["seq"] if i[0] == "s"]
        row["text"] = max(texts, key=lambda s: (s.endswith(".fng"), "_" in s, len(s) < 40, len(s)), default="")
    paired = {k: {r[k] for r in rows if r.get(k)} for k in models}
    alone = {k: [a for a in models[k] if a not in paired[k]] for k in models}
    (out / "table.json").write_text(json.dumps({"rows": rows, "alone": alone}), encoding="utf-8")
    with open(out / "table.csv", "w", newline="", encoding="utf-8-sig") as stream:
        w = csv.writer(stream)
        w.writerow(["PC", "Xbox", "PS2", "texto", "como Xbox", "confianza Xbox", "PC-Xbox", "como PS2", "confianza PS2", "PC-PS2"])
        for r in rows:
            w.writerow([f"{r[k]:08x}" if r.get(k) else "" for k in ("pc", "xbox", "ps2")] + [r["text"]] +
                       [r.get(k) or "" for k in ("how_xbox", "conf_xbox", "verdict_xbox", "how_ps2", "conf_ps2", "verdict_ps2")])
    for v in ("xbox", "ps2"):
        (out / f"data_{v}.json").write_text(json.dumps(data["pc", v]))
    count = lambda k: dict(collections.Counter(r.get(k) for r in rows if r.get(k)))              # noqa: E731
    print("rows", len(rows), "with the three", sum(bool(r["pc"] and r["xbox"] and r["ps2"]) for r in rows), "conflicts", conflicts)
    print("Xbox", count("conf_xbox"), count("verdict_xbox"))
    print("PS2 ", count("conf_ps2"), count("verdict_ps2"))
    print("alone", {k: len(v) for k, v in alone.items()})


if __name__ == "__main__":
    main()
