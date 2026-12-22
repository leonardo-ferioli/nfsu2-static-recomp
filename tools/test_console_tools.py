"""The console comparison tools on made-up programs (no game data): python tools/test_console_tools.py"""
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parent / "console_export"))
import console_differences  # noqa: E402
import console_match  # noqa: E402
import console_model  # noqa: E402
import console_packages  # noqa: E402
import console_screens  # noqa: E402
import console_table  # noqa: E402
import console_texts  # noqa: E402
import console_textures  # noqa: E402
import console_view  # noqa: E402
import find_gaps  # noqa: E402
import ps2_isa  # noqa: E402


class Isa(unittest.TestCase):
    def test_text(self):
        for word, want in ((0x27BDFFF0, "addiu sp,sp,-16"), (0x7FBF0000, "sq ra,0(sp)"), (0x78A20010, "lq v0,16(a1)"), (0x03E00008, "jr ra"), (0, "nop"),
                           (0x3C011234, "lui at,0x1234"), (0x46001034, "c.lt.s f2,f0"), (0xD8810000, "lqc2 vf1,0(a0)"), (0x4BE2081B, "vmulw.xyzw vf0,vf1,vf2")):
            self.assertEqual(ps2_isa.text(word), want)

    def test_branches(self):
        self.assertEqual(ps2_isa.branch_target(0x1000FFFF, 0x100000), 0x100000)
        self.assertEqual(ps2_isa.branch_target(0x0C040004, 0x100000), 0x100010)
        self.assertIsNone(ps2_isa.branch_target(0x03E00008, 0x100000))

    def test_unknown_word(self):
        self.assertEqual(ps2_isa.decode(0x4FFFFFFF), (None, None))


def image():
    data = bytearray(0x200)
    data[0:12] = b"UI_One.fng\0\0"
    data[16:28] = b"UI_Two.fng\0\0"
    for i, (name, make) in enumerate(((0x2000, 0x1000), (0x2010, 0x1040))):
        struct.pack_into("<7I", data, 0x40 + 28 * i, name, make, 0xABCD0000 + i, 0x405, 0, 0x100, 0)
    struct.pack_into("<3I", data, 0x100, 0x1000, 0x1040, 0x1080)
    return console_model.Image([(0x1000, 0x100, bytes(0x100), True), (0x2000, 0x200, bytes(data), False)])


class Model(unittest.TestCase):
    def test_screens_and_tables(self):
        i, entries = image(), {0x1000, 0x1040, 0x1080}
        self.assertEqual([(r["name"], r["make"], r["flags"], r["size"]) for r in console_screens.screens(i)],
                         [("UI_One.fng", 0x1000, 0x405, 0x100), ("UI_Two.fng", 0x1040, 0x405, 0x100)])
        self.assertEqual(i.tables(entries), [[0x2100, [0x1000, 0x1040, 0x1080]]])
        self.assertEqual(i.named(entries), [["UI_One.fng", 0x1000], ["UI_Two.fng", 0x1040]])

    def test_items(self):
        i = image()
        self.assertEqual(console_model.value_item(i, {0x1000}, 0x1000), ["p", 0x1000])
        self.assertEqual(console_model.value_item(i, set(), 0x2010), ["s", "UI_Two.fng"])
        self.assertEqual(console_model.value_item(i, set(), 0xDEADBEEF), ["k", 0xDEADBEEF])
        self.assertIsNone(console_model.value_item(i, set(), 0x20))


def version(base, order, extra=None):
    """A made-up version of one program: functions 0..n laid out in `order` from `base`, each calling the next."""
    at = {f: base + 0x100 * k for k, f in enumerate(order)}
    functions = []
    for f in order:
        seq = [["s", f"text of {f}"], ["k", 0x10000 + f * 7919], ["k", 0x90000 + f * 104729]] if f % 3 else []
        seq += [["c", at[g]] for g in ((f + 1) % len(order), (f + 5) % len(order))] + (extra or {}).get(f, [])
        functions.append({"a": at[f], "seq": seq, "off": [f % 11 * 4, 100 + f % 7 * 4], "n": 20 + f % 13, "hash": ""})
    return {"functions": functions, "tables": [], "named": []}, at


class Gaps(unittest.TestCase):
    def test_seeds(self):
        try:
            import capstone
        except ImportError:
            self.skipTest("needs capstone")
        md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
        code = bytearray(b"\xCC" * 0x60)
        code[0x00:0x01] = b"\xC3"                             # decoded already
        code[0x10:0x16] = b"\x31\xC0\x40\xC3\xCC\xCC"         # XOR EAX,EAX; INC EAX; RET after padding: a function
        struct.pack_into("<2I", code, 0x20, 0x1000, 0x1010)   # a jump table
        code[0x30:0x32] = b"\xE4\x10"                         # IN AL,10h: data that decodes
        i = find_gaps.Image([(0x1000, bytes(code))], [(0x1000, 1)])
        found = [a + at for a, data, at in find_gaps.candidates(i, set()) if find_gaps.accept(i, md, a, data, at)]
        self.assertEqual(found, [0x1010])
        self.assertEqual(find_gaps.summary(i)["jump tables"], 8)


class Match(unittest.TestCase):
    def test_pairs(self):
        a, at = version(0x1000, list(range(60)))
        b, bt = version(0x900000, list(range(30, 60)) + list(range(30)), {7: [["s", "only here"]]})
        with tempfile.TemporaryDirectory() as folder:
            for name, model in (("a", a), ("b", b)):
                (Path(folder) / f"{name}.json").write_text(json.dumps(model))
            m = console_match.Matcher(console_match.Side(f"{folder}/a.json"), console_match.Side(f"{folder}/b.json"))
        m.by_mentions()
        self.assertGreaterEqual(len(m.pair), 35)              # two of three functions say something of their own
        m.run()
        got = {r["a"]: r["b"] for r in m.rows()}
        self.assertEqual([f for f in range(60) if at[f] in got and got[at[f]] != bt[f]], [])
        self.assertEqual(len(got), 60)                        # the silent ones come from the calls

    def test_verdicts(self):
        f = {"hash": "", "n": 10, "off": [4], "seq": [["s", "x"], ["c", 1]]}
        g = {"hash": "", "n": 11, "off": [4], "seq": [["s", "x"], ["c", 2]]}
        self.assertEqual(console_table.compare(f, g, {1: 2})[0], "equivalent")
        self.assertEqual(console_table.compare(f, g, {})[0], "equivalent?")
        self.assertEqual(console_table.compare(f, dict(g, seq=g["seq"] + [["k", 5000]]), {1: 2}), ("changes", [], [["k", 5000]]))
        silent = {"hash": "", "n": 10, "off": [], "seq": []}
        self.assertEqual(console_table.compare(silent, silent, {})[0], "no data")
        self.assertEqual(console_table.compare(dict(f, hash="a"), dict(g, hash="a"), {})[0], "identical")


class View(unittest.TestCase):
    def test_plain(self):
        self.assertEqual(console_view.plain("  iVar1 = fn_50 (param_1);"), console_view.plain("  uVar22 = fn_50(param_1);"))
        self.assertNotEqual(console_view.plain("  iVar1 = 5;"), console_view.plain("  iVar1 = 6;"))

    def test_names(self):
        data = console_view.Data.__new__(console_view.Data)
        data.names, data.constants = {"pc": {0x401000: "fn_401000"}}, {0x9DBFABCD: "UI_SOMETHING"}
        self.assertEqual(data.named("pc", "FUN_00401000(0x9dbfabcd,0x12345678)"), "fn_401000(UI_SOMETHING,0x12345678)")


def chunk(tag, body):
    return tag + struct.pack("<I", len(body)) + body


def tag(name, body):
    return name + struct.pack("<H", len(body)) + body


class Inventory(unittest.TestCase):
    def test_language_file(self):
        texts = [(0x11, b"One"), (0x22, b"Two \xe9")]
        index, body = b"", b""
        for h, text in texts:
            index += struct.pack("<II", h, len(body))
            body += text + b"\0"
        payload = struct.pack("<IIII", 16, len(texts), 16, 16 + len(index)) + index + body
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "English.bin"
            path.write_bytes(struct.pack("<II", 0x39000, len(payload)) + payload)
            self.assertEqual(console_texts.language(folder, "ENGLISH"), {0x11: "One", 0x22: "Two \xe9"})
            path.write_bytes(struct.pack("<II", 0x39001, len(payload)) + payload)
            self.assertRaises(ValueError, console_texts.read, path)

    def test_package(self):
        script = tag(b"Sh", struct.pack("<II", 0xAAAA, 30))
        one = chunk(b"FOb\xea", chunk(b"ObjD", tag(b"Oh", struct.pack("<I", 0x1234)) + tag(b"Ot", struct.pack("<I", 2))) + chunk(b"Scrp", script))
        two = chunk(b"FOb\xea", chunk(b"ObjD", tag(b"Oh", struct.pack("<I", 0x5678)) + tag(b"Ot", struct.pack("<I", 5))))
        package = bytes(8) + chunk(b"Obj\xcc", one + two)
        found = list(console_packages.packages(struct.pack("<II", 0x30210, len(package)) + package))
        self.assertEqual(found, [package])
        self.assertEqual(list(console_packages.packages(struct.pack("<II", 0x30203, len(package)) + package)), [package])
        got = console_packages.objects(found[0])
        self.assertEqual([(h, kind, {s: n for s, (n, _) in scripts.items()}) for h, kind, scripts, _ in got], [(0x1234, 2, {0xAAAA: 30}), (0x5678, 5, {})])

    def test_differences(self):
        function = lambda a, *seq: {"a": a, "seq": [list(s) for s in seq]}  # noqa: E731
        models = {"pc": {"functions": [function(1, ("c", 2), ("s", "Only_PC")), function(2, ("k", 0x12345678))]},
                  "xbox": {"functions": [function(11, ("k", 0x12345678), ("s", "Button"), ("k", 0x40A00000))]},
                  "ps2": {"functions": [function(21, ("k", 0x12345678), ("c", 22), ("k", 0x77654321)), function(22, ("s", "Button"))]}}
        rows = [{"pc": 1, "xbox": 11, "ps2": 21, "conf_xbox": "high", "conf_ps2": "high"}]
        got = console_differences.differences(models, rows, {})
        # the constant is in what the PC's function calls; the 5.0 is only the Xbox's
        self.assertEqual(got, [{"pc": 1, "xbox": 11, "ps2": 21, "seen_in": ["xbox", "ps2"], "console": ["Button"], "only_pc": ["Only_PC"],
                                "alone": {"ps2": ["0x77654321"]}}])
        rows[0]["conf_ps2"] = "low"
        self.assertEqual(console_differences.differences(models, rows, {})[0]["console"], ["5f", "Button"])

    def test_name_hash(self):
        self.assertEqual(console_textures.name_hash(""), 0xFFFFFFFF)
        self.assertEqual(console_textures.name_hash("a"), (0xFFFFFFFF * 33 + 65) & 0xFFFFFFFF)
        self.assertEqual(console_textures.name_hash("Some_Name"), console_textures.name_hash("SOME_NAME"))


if __name__ == "__main__":
    unittest.main()
