"""Pair the functions of two versions of the game from the models of tools/console_model.py.

    python tools/console_match.py OUT/pc.json OUT/xbox.json OUT/pc_xbox.json [--check known.txt] [--holdout]

Evidence, strongest first:
  1. the same instructions once addresses are blanked (x86 only), when just one function on each side has them;
     Or a record of the data gives them the same name (the constructors in the table of screens);
  2. what a function mentions: strings, constants (the hashes of interface objects and texts among them) and floats. A mention counts more the fewer
     functions make it, and two functions pair when each is the other's best by a margin;
  3. what is already paired: calls and data at the same places of two paired functions, the same slot of paired pointer tables, and the functions in
     between two paired neighbours (both versions link the same files in much the same order).
Step 3 repeats until nothing new comes out. Each pair says how it was found, a score of what the two have in common (0..1) and a confidence:
  high    equal instructions, or strong own mentions, or a call position confirmed by what the functions mention
  medium  position in calls or tables agrees and nothing contradicts it
  low     only its neighbours or a weak likeness
--check reads lines `address address` of pairs known from reading the code and reports how many come out right; they are never used as evidence.
--holdout hides a fifth of the own-mention pairs and reports how many of them step 3 finds again, and how many it gets wrong."""
import argparse
import collections
import difflib
import json
import math
import random
from pathlib import Path


class Side:
    def __init__(self, path):
        model = json.loads(Path(path).read_text(encoding="utf-8"))
        self.functions = model["functions"]
        self.index = {f["a"]: i for i, f in enumerate(self.functions)}
        self.tables = {}
        for a, rows in model["tables"]:
            self.tables.setdefault(a, [self.index[r] for r in rows if r in self.index])
        names = collections.defaultdict(set)
        for text, a in model.get("named", ()):
            names[text].add(self.index[a])
        uses = collections.Counter(i for s in names.values() for i in s)
        self.named = {text: next(iter(s)) for text, s in names.items() if len(s) == 1 and uses[next(iter(s))] == 1}
        # Once each: a compiler that copies small functions into their callers repeats what they mention.
        self.own = [collections.Counter({(i[0], i[1].lower() if i[0] == "s" else i[1]) for i in f["seq"] if i[0] in "sk"}) for f in self.functions]
        self.callers = collections.defaultdict(set)
        for i, f in enumerate(self.functions):
            for item in f["seq"]:
                if item[0] in "cp" and item[1] in self.index:
                    self.callers[self.index[item[1]]].add(i)


class Matcher:
    def __init__(self, a, b):
        self.a, self.b = a, b
        self.pair, self.back, self.how = {}, {}, {}
        self.data, self.data_back, self.aligned = {}, {}, {}
        self.reordered = not (a.functions[0]["hash"] and b.functions[0]["hash"])     # another processor: strings, calls and data change order
        seen_a, seen_b = collections.Counter(), collections.Counter()
        for own in a.own:
            seen_a.update(own.keys())
        for own in b.own:
            seen_b.update(own.keys())
        total = len(a.own) + len(b.own)
        self.weight = {k: math.log(total / (seen_a[k] + seen_b[k])) * (1.3 if k[0] == "s" else 1) for k in seen_a.keys() & seen_b.keys()}
        self.lonely = 4.0                                     # weight of a mention that the other version never makes
        self.seen_a, self.seen_b = seen_a, seen_b

    def own_score(self, i, j):
        """(shared weight, likeness 0..1) of what two functions mention themselves."""
        x, y = self.a.own[i], self.b.own[j]
        shared = sum(self.weight[k] * min(n, y[k]) for k, n in x.items() if k in y)
        total = max(sum(self.weight.get(k, self.lonely) * n for k, n in x.items()), sum(self.weight.get(k, self.lonely) * n for k, n in y.items()))
        return shared, shared / total if total else 0.0

    def likeness(self, i, j):
        """0..1 over everything comparable: own mentions, structure offsets, paired calls and size."""
        f, g = self.a.functions[i], self.b.functions[j]
        parts = []
        if self.a.own[i] or self.b.own[j]:
            parts.append((3, self.own_score(i, j)[1]))
        x, y = set(f["off"]), set(g["off"])
        if x or y:
            parts.append((1.5, len(x & y) / len(x | y)))
        x = collections.Counter(self.pair.get(self.a.index.get(s[1]), -1 - k) for k, s in enumerate(f["seq"]) if s[0] == "c")
        y = collections.Counter(self.b.index.get(s[1]) for s in g["seq"] if s[0] == "c")
        if x or y:
            both = sum(min(n, y[k]) for k, n in x.items() if k in y)
            unknown = sum(n for k, n in x.items() if k is not None and k < 0)
            slack = min(unknown, sum(n for k, n in y.items() if k not in self.back))
            parts.append((2, (both + 0.5 * slack) / max(sum(x.values()), sum(y.values()))))
        parts.append((1, min(f["n"], g["n"]) / max(f["n"], g["n"], 1)))
        return sum(w * v for w, v in parts) / sum(w for w, _ in parts)

    def add(self, i, j, how):
        if i in self.pair or j in self.back:
            return False
        self.pair[i], self.back[j], self.how[i] = j, i, how
        return True

    def by_instructions(self):
        x, y = collections.defaultdict(list), collections.defaultdict(list)
        for side, table in ((self.a, x), (self.b, y)):
            for i, f in enumerate(side.functions):
                if f["hash"] and f["n"] >= 8:
                    table[f["hash"]].append(i)
        for h, members in x.items():
            if len(members) == 1 and len(y.get(h, ())) == 1:
                self.add(members[0], y[h][0], "instructions")

    def by_name(self):
        for text, i in self.a.named.items():
            if text in self.b.named:
                self.add(i, self.b.named[text], "name")

    def by_mentions(self, floor=9.0, ratio=1.25):
        where = collections.defaultdict(list)
        for j, own in enumerate(self.b.own):
            for k in own:
                where[k].append(j)
        best, second_b = {}, collections.defaultdict(list)
        for i, own in enumerate(self.a.own):
            if i in self.pair:
                continue
            candidates = {j for k in own if k in self.weight and len(where[k]) <= 40 for j in where[k] if j not in self.back}
            scored = sorted(((self.own_score(i, j), j) for j in candidates), reverse=True)
            scored = [(s * (0.4 + r), s, r, j) for (s, r), j in scored]
            scored.sort(reverse=True)
            for v, _, _, j in scored[:4]:
                second_b[j].append((v, i))
            if scored and scored[0][1] >= floor and scored[0][2] >= 0.3 and (len(scored) == 1 or scored[0][0] >= ratio * scored[1][0]):
                best[i] = scored[0]
        n = 0
        for i, (v, s, r, j) in best.items():
            others = [x for x, k in second_b[j] if k != i]
            if not others or v >= ratio * max(others):
                n += self.add(i, j, "mentions")
        return n

    def align(self, i, j):
        """Pairs of items at the same place of two paired functions: ((kind, address), (kind, address))."""
        def key(item, side_a):
            kind, v = item
            if kind in "sk":
                return (kind, v)
            if kind in "cp":
                n = (self.a if side_a else self.b).index.get(v)
                n = n if not side_a else self.pair.get(n)
                return ("f", n) if n is not None and (side_a or n in self.back) else ("f?",)
            v = self.data.get(v) if side_a else v if v in self.data_back else None
            return ("d", v) if v is not None else ("d?",)
        for kinds in ("skcpd", "c", "d") if self.reordered else ("skcpd",):
            f = [t for t in self.a.functions[i]["seq"] if t[0] in kinds]
            g = [t for t in self.b.functions[j]["seq"] if t[0] in kinds]
            if f and g and len(f) * len(g) <= 4_000_000:
                x, y = [key(t, True) for t in f], [key(t, False) for t in g]
                old = self.aligned.get((i, j, kinds))            # most functions see nothing new from one round to the next
                if old is None or old[0] != x or old[1] != y:
                    old = self.aligned[i, j, kinds] = (x, y, list(self.align_items(f, g, x, y)))
                yield from old[2]

    @staticmethod
    def align_items(f, g, x, y):
        for tag, a0, a1, b0, b1 in difflib.SequenceMatcher(None, x, y, autojunk=False).get_opcodes():
            if tag == "equal":
                for u, v in zip(f[a0:a1], g[b0:b1]):
                    if u[0] not in "sk":
                        yield u, v, True
            elif tag == "replace" and a1 - a0 == b1 - b0:
                for u, v in zip(f[a0:a1], g[b0:b1]):
                    if u[0] == v[0] and u[0] not in "sk":
                        yield u, v, False

    def round(self, floor):
        votes, data_votes = collections.defaultdict(lambda: [0.0, set()]), collections.Counter()
        for i, j in list(self.pair.items()):
            for u, v, equal in self.align(i, j):
                if u[0] == "d" and v[0] == "d":
                    data_votes[(u[1], v[1])] += 2 if equal else 1
                elif u[0] != "d" and v[0] != "d" and u[1] in self.a.index and v[1] in self.b.index:
                    p = (self.a.index[u[1]], self.b.index[v[1]])
                    if p[0] not in self.pair and p[1] not in self.back:
                        votes[p][0] += 1.0 if equal else 0.6
                        votes[p][1].add("calls")
        top_a, top_b = collections.defaultdict(list), collections.defaultdict(list)
        for (u, v), n in data_votes.items():
            top_a[u].append((n, v))
            top_b[v].append((n, u))
        self.data, self.data_back = {}, {}
        for u, rows in top_a.items():
            rows.sort(reverse=True)
            n, v = rows[0]
            others = sorted(top_b[v], reverse=True)
            if others[0][1] == u and (len(rows) == 1 or n > rows[1][0]) and (len(others) == 1 or n > others[1][0]):
                self.data[u], self.data_back[v] = v, u
        for u, v in self.data.items():
            s, t = self.a.tables.get(u), self.b.tables.get(v)
            if not s or not t:
                continue
            x, y = [self.pair.get(i, -1) for i in s], [j if j in self.back else -1 for j in t]
            if len(s) == len(t):
                rows = list(zip(s, t))
            else:
                rows = [(s[p + k], t[q + k]) for p, q, size in difflib.SequenceMatcher(None, x, y, autojunk=False).get_matching_blocks() for k in range(size)]
            for i, j in rows:
                if i not in self.pair and j not in self.back:
                    votes[(i, j)][0] += 1.0
                    votes[(i, j)][1].add("table")
        anchors = sorted(self.pair.items())
        for (i0, j0), (i1, j1) in zip(anchors, anchors[1:]):
            gap = i1 - i0
            if 1 < gap <= 12 and j1 - j0 == gap:
                for k in range(1, gap):
                    if j0 + k not in self.back:
                        votes[(i0 + k, j0 + k)][0] += 0.8
                        votes[(i0 + k, j0 + k)][1].add("neighbours")
        rated = []
        for (i, j), (n, kinds) in votes.items():
            like = self.likeness(i, j)
            rated.append((like + 0.25 * min(n, 3), like, i, j, kinds))
        best_a, best_b = collections.defaultdict(list), collections.defaultdict(list)
        for r in rated:
            best_a[r[2]].append(r[0])
            best_b[r[3]].append(r[0])
        added = 0
        for value, like, i, j, kinds in sorted(rated, key=lambda r: (-r[0], r[2], r[3])):
            rivals = sorted(best_a[i], reverse=True)[1:2] + sorted(best_b[j], reverse=True)[1:2]
            if value >= floor and like >= 0.35 and all(value >= r + 0.08 for r in rivals):
                added += self.add(i, j, "+".join(sorted(kinds)))
        return added

    def run(self):
        for floor in (1.1, 1.1, 1.0, 1.0, 0.9, 0.9, 0.8, 0.8, 0.75, 0.75, 0.7, 0.7):
            if not self.round(floor) and floor <= 0.7:
                break
        for _ in range(3):                                    # again with the rivals that found their pair out of the way
            if not self.by_mentions(7.0):
                break
            for floor in (0.9, 0.8, 0.7):
                self.round(floor)

    def rows(self):
        out = []
        for i, j in sorted(self.pair.items()):
            shared, own = self.own_score(i, j)
            like, how = self.likeness(i, j), self.how[i]
            strong = how in ("instructions", "name", "read") or how == "mentions" and (shared >= 14 or own >= 0.6) or how not in ("mentions", "neighbours") and shared >= 6 and own >= 0.5
            medium = how == "mentions" or how != "neighbours" and like >= 0.5 or like >= 0.75
            out.append({"a": self.a.functions[i]["a"], "b": self.b.functions[j]["a"], "how": how, "like": round(like, 2),
                        "confidence": "high" if strong else "medium" if medium else "low"})
        return out


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("a")
    parser.add_argument("b")
    parser.add_argument("out")
    parser.add_argument("--check")
    parser.add_argument("--holdout", action="store_true")
    args = parser.parse_args()
    a, b = Side(args.a), Side(args.b)
    m = Matcher(a, b)
    m.by_name()
    m.by_instructions()
    first = len(m.pair)
    m.by_mentions()
    second = len(m.pair) - first
    if args.holdout:
        hidden = random.Random(1).sample(sorted(m.pair.items()), len(m.pair) // 5)
        for i, j in hidden:
            del m.pair[i], m.back[j], m.how[i]
        m.run()
        found = [(i, j) for i, j in hidden if i in m.pair]
        right = sum(m.pair[i] == j for i, j in found)
        by_level = collections.defaultdict(lambda: [0, 0])
        level = {a.index[r["a"]]: r["confidence"] for r in m.rows()}
        for i, j in found:
            by_level[level[i]][m.pair[i] != j] += 1
        print(f"holdout: {len(hidden)} hidden, {len(found)} found again, {right} the same ({100 * right / max(len(found), 1):.1f} %); right/other by confidence {dict(by_level)}")
        return
    m.run()
    rows = m.rows()
    Path(args.out).write_text(json.dumps({"pairs": rows, "data": [[u, v] for u, v in sorted(m.data.items())]}), encoding="utf-8")
    print(f"{len(a.functions)} and {len(b.functions)} functions; {first} by name or instructions, {second} by mentions, {len(rows)} in all")
    print(collections.Counter(r["confidence"] for r in rows), collections.Counter(r["how"] for r in rows).most_common(8))
    if args.check:
        got = {r["a"]: r["b"] for r in rows}
        for line in Path(args.check).read_text().splitlines():
            u, v, *note = line.split()
            u, v = int(u, 16), int(v, 16)
            print(f"  {u:06x} -> {got.get(u, 0):06x}", "ok" if got.get(u) == v else f"expected {v:06x}", *note)


if __name__ == "__main__":
    main()
