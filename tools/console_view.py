"""See the same function of the PC, Xbox and PlayStation 2 versions side by side, in the browser.

    python tools/console_view.py OUT --build [--pc-export export --xbox-export DIR --ps2-elf FILE --ps2-generated DIR]
    python tools/console_view.py OUT [--port 8765] [--no-browser]

OUT is the folder of tools/console_table.py. --build gathers the code into OUT/view.db: the C of tools/console_export/DecompileAll.java when
OUT/<version>_c.jsonl.gz exists, the assembly, and the translated C++ of the PlayStation 2. Then the second form serves the page on this computer only.
Functions and data that are paired get the same name (the PC's address), so what is left coloured is what differs."""
import argparse
import bisect
import difflib
import gzip
import http.server
import json
import re
import sqlite3
import sys
import urllib.parse
import webbrowser
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
VERSIONS = ("pc", "xbox", "ps2")
SYMBOL = re.compile(r"\b(?:FUN|thunk_FUN|LAB|DAT|PTR|PTR_FUN|PTR_LAB|PTR_DAT|_DAT|UNK|s_[^\s;,()]*?|u_[^\s;,()]*?|switchD|caseD|f|L)_([0-9a-f]{5,8})\b|\b0x([0-9a-f]{5,8})\b")


def exported(folder):
    """Function entry -> assembly text, from an export and the entries of a model."""
    with gzip.open(Path(folder) / "instructions.jsonl.gz", "rt", encoding="utf-8") as stream:
        for line in stream:
            begin = line.index('"asm":"') + 7
            yield int(line[5:line.index(",")]), line[begin:line.index('"', begin)]


def decompiled(path):
    """Function entry -> its C. A file still being written gives what it has."""
    with gzip.open(path, "rt", encoding="utf-8") as stream:
        try:
            for line in stream:
                r = json.loads(line)
                yield r["a"], r["c"].strip()
        except (EOFError, ValueError):
            print(path, "is not finished: run --build again when it is")


def group(rows, entries):
    out = {}
    for a, text in sorted(rows):
        i = bisect.bisect_right(entries, a) - 1
        if i >= 0:
            out.setdefault(entries[i], []).append(f"{a:08x}  {text}")
    return out


def build(out, args):
    db = sqlite3.connect(out / "view.db")
    db.execute("create table if not exists code(version text, address integer, kind text, body blob, primary key(version, address, kind))")

    def put(version, kind, rows):
        n = 0
        for a, text in rows:
            db.execute("insert or replace into code values(?,?,?,?)", (version, a, kind, gzip.compress(text.encode("utf-8"), 3)))
            n += 1
        db.commit()
        print(version, kind, n, flush=True)
    for v in VERSIONS:                                       # whatever is not given again keeps what the last --build put
        entries = [f["a"] for f in json.loads((out / f"{v}.json").read_text(encoding="utf-8"))["functions"]]
        folder = {"pc": args.pc_export, "xbox": args.xbox_export}.get(v)
        if folder:
            put(v, "asm", ((a, "\n".join(t)) for a, t in group(exported(folder), entries).items()))
        if v == "ps2" and args.ps2_elf:
            import generate_ps2
            import ps2_isa
            p = generate_ps2.Program(Path(args.ps2_elf).read_bytes())
            put(v, "asm", ((a, "\n".join(t)) for a, t in group(((p.start + 4 * i, ps2_isa.text(w, p.start + 4 * i)) for i, w in enumerate(p.words)), entries).items()))
        if v == "ps2" and args.ps2_generated:
            for path in Path(args.ps2_generated).glob("code_*.cpp"):
                parts = re.split(r"^(?=void f_[0-9a-f]+\(Cpu& c\)\{)", path.read_text(encoding="utf-8"), flags=re.M)[1:]
                for part in parts:
                    db.execute("insert or replace into code values(?,?,?,?)", (v, int(part[7:part.index("(")], 16), "cpp", gzip.compress(part.encode("utf-8"), 3)))
        source = out / f"{v}_c.jsonl.gz"
        if source.exists():
            put(v, "c", decompiled(source))
    db.commit()
    db.close()


class Data:
    def __init__(self, out):
        self.out = out
        table = json.loads((out / "table.json").read_text(encoding="utf-8"))
        self.rows, self.alone = table["rows"], table["alone"]
        self.names = {v: {} for v in VERSIONS}                # address -> shared name
        for r in self.rows:
            shared = r.get("pc") or r.get("xbox")
            for v in VERSIONS:
                if r.get(v):
                    self.names[v][r[v]] = f"fn_{shared:x}"
        for v, k in (("xbox", 1), ("ps2", 1)):
            path = out / f"data_{v}.json"
            if path.exists():
                for a, b in json.loads(path.read_text()):
                    self.names["pc"].setdefault(a, f"data_{a:x}")
                    self.names[v].setdefault(b, f"data_{a:x}")
        notes = out / "names.json"                            # {"pc address in hex": "what it is"}
        self.notes = json.loads(notes.read_text(encoding="utf-8")) if notes.exists() else {}

        hashes = out / "constants.json"                       # {"hash": "label or texture"}, from console_labels.py
        self.constants = {int(h, 16): n for h, n in json.loads(hashes.read_text(encoding="utf-8")).items()} if hashes.exists() else {}

    def list(self):
        return {"rows": [[r.get("pc"), r.get("xbox"), r.get("ps2"), self.notes.get(f"{r['pc']:x}" if r.get("pc") else "", ""), r.get("text", "")[:80],
                          r.get("conf_xbox"), r.get("verdict_xbox"), r.get("conf_ps2"), r.get("verdict_ps2")] for r in self.rows],
                "alone": self.alone}

    def text(self, v, a, kind):
        db = sqlite3.connect(self.out / "view.db")
        try:
            for k in dict.fromkeys((kind, "asm")):
                row = db.execute("select body from code where version=? and address=? and kind=?", (v, a, k)).fetchone()
                if row:
                    return gzip.decompress(row[0]).decode("utf-8"), k
        finally:
            db.close()
        return "(sin código)", kind

    def named(self, v, text):
        names = self.names[v]

        def swap(m):
            value = int(m.group(1) or m.group(2), 16)
            n = names.get(value) or (self.constants.get(value) if m.group(2) else None)
            return n if n else m.group()
        return SYMBOL.sub(swap, text)

    def function(self, addresses, kind):
        columns = {}
        for v, a in addresses.items():
            text, used = self.text(v, a, kind)
            columns[v] = {"address": a, "kind": used, "lines": self.named(v, text).split("\n")}
        order = [v for v in VERSIONS if v in columns]
        if len(order) > 1:
            first = columns[order[0]]
            for other in order[1:]:
                x, y = [plain(t) for t in first["lines"]], [plain(t) for t in columns[other]["lines"]]
                rows = [["=" if tag == "equal" else "~" if tag == "replace" else "+", a0, a1, b0, b1]
                        for tag, a0, a1, b0, b1 in difflib.SequenceMatcher(None, x, y, autojunk=False).get_opcodes()]
                columns[other]["blocks"] = rows
        return columns


def plain(line):
    """A line without what changes for no reason: local names, types, address column."""
    line = re.sub(r"^[0-9a-f]{8}  ", "", line)
    line = re.sub(r"\b[a-z]{1,4}Var\d+\b|\b(?:local|param|in|unaff|extraout|uStack|iStack|pcStack|auStack|puStack|piStack|fStack)_\w+\b|\bparam_\d+\b", "v", line)
    line = re.sub(r"\b(?:undefined\d*|uint|int|dword|byte|char|bool|void|float|short|ushort|uchar|long|ulong)\b|__\w+call", "", line)
    return re.sub(r"\s+", "", line)


PAGE = """<!doctype html><html lang=es><meta charset=utf-8><title>NFSU2: PC, Xbox y PS2</title><style>
:root{color-scheme:light dark;--bg:light-dark(#fff,#16181c);--fg:light-dark(#1b1d21,#d9dce1);--line:light-dark(#d9dce1,#30343b);--soft:light-dark(#f4f5f7,#1e2127);
--chg:light-dark(#fff0c2,#4a3d12);--new:light-dark(#d5f2da,#1d4527);--sel:light-dark(#dbe7ff,#263a63)}
*{box-sizing:border-box}body{margin:0;height:100vh;display:grid;grid-template-columns:min(30vw,430px) 1fr;background:var(--bg);color:var(--fg);font:13px system-ui}
aside{border-right:1px solid var(--line);display:flex;flex-direction:column;min-height:0}.f{padding:10px;display:grid;gap:6px;border-bottom:1px solid var(--line)}
input,select,button{font:inherit;color:inherit;background:var(--bg);border:1px solid var(--line);border-radius:5px;padding:5px 7px}
.sel{display:flex;gap:6px}.sel select{flex:1;min-width:0}#n{color:light-dark(#5b616b,#9aa1ad)}#list{overflow:auto;flex:1}
#list div{padding:5px 10px;border-bottom:1px solid var(--line);cursor:pointer}#list div:hover{background:var(--soft)}#list .on{background:var(--sel)}
#list code{font:12px ui-monospace,Consolas,monospace}#list small{display:block;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;opacity:.75}
main{display:flex;flex-direction:column;min-width:0;min-height:0}#top{padding:8px 12px;border-bottom:1px solid var(--line);display:flex;gap:14px;align-items:center;flex-wrap:wrap}
#cols{flex:1;overflow:auto}table{border-collapse:collapse;font:12px/1.45 ui-monospace,Consolas,monospace;min-width:100%}
th{position:sticky;top:0;background:var(--soft);text-align:left;padding:5px 8px;border-right:1px solid var(--line)}td{white-space:pre;vertical-align:top;padding:0 8px;border-right:1px solid var(--line);tab-size:2}
.c{background:var(--chg)}.a{background:var(--new)}td a{color:light-dark(#1f55c4,#86aefc);cursor:pointer}#what{white-space:pre-wrap;max-height:9em;overflow:auto;padding:0 12px}
#what div{padding:2px 0}</style>
<aside><div class=f><input id=q placeholder="Dirección, texto o nombre"><div class=sel><select id=v><option value="">Cualquier diferencia<option value=changes>Cambia<option value=equivalent>Equivalente<option value=identical>Idéntica<option value="no data">Sin datos</select>
<select id=w><option value="">Todas<option value=3>En las tres<option value=x>PC y Xbox<option value=p>PC y PS2<option value=n>Con nombre<option value=xo>Solo Xbox<option value=po>Solo PS2<option value=co>Solo PC</select></div><span id=n></span></div><div id=list></div></aside>
<main><div id=top><select id=k><option value=c>C (Ghidra)<option value=asm>Ensamblador<option value=cpp>C++ traducido (PS2)</select><span id=t>Elige una función de la lista.</span></div><div id=what></div><div id=cols></div></main>
<script>
const $=i=>document.getElementById(i),hex=a=>a?a.toString(16).padStart(6,"0"):"—",esc=s=>s.replace(/[&<>]/g,c=>({"&":"&amp;","<":"&lt;",">":"&gt;"}[c]));
const CONF={high:"alta",medium:"media",low:"baja"},VER={identical:"idéntica",equivalent:"equivalente","equivalent?":"equivalente, con llamadas sin emparejar",changes:"cambia","no data":"sin datos que comparar"};
let D,rows,cur;const by={};
fetch("list").then(r=>r.json()).then(d=>{D=d;d.rows.forEach(r=>{by["fn_"+(r[0]||r[1]).toString(16)]=r});show();const h=location.hash.slice(1);if(h&&by["fn_"+h])open_(by["fn_"+h])});
function show(){const q=$("q").value.trim().toLowerCase().replace(/^(0x|fun_)0*/,""),v=$("v").value,w=$("w").value;
 const one={xo:["xbox",1],po:["ps2",2],co:["pc",0]}[w];
 rows=one?D.alone[one[0]].map(a=>{const r=[null,null,null,"","",0,0,0,0];r[one[1]]=a;return r}):D.rows.filter(r=>(!v||(r[6]||"").startsWith(v)||(r[8]||"").startsWith(v))&&(!w||(w=="3"?r[0]&&r[1]&&r[2]:w=="x"?r[0]&&r[1]:w=="p"?r[0]&&r[2]:r[3])));
 if(q)rows=rows.filter(r=>[0,1,2].some(i=>r[i]&&hex(r[i]).includes(q))||(r[3]+" "+r[4]).toLowerCase().includes(q));
 $("n").textContent=rows.length+" funciones"+(rows.length>800?" (se ven 800; escribe para filtrar)":"");$("list").innerHTML="";
 rows.slice(0,800).forEach(r=>{const e=document.createElement("div");e.innerHTML=`<code>${hex(r[0])} · ${hex(r[1])} · ${hex(r[2])}</code><small>${esc(r[3]||r[4]||"")}</small>`;e.onclick=()=>open_(r,e);$("list").append(e)})}
["q","v","w"].forEach(i=>$(i).oninput=show);$("k").onchange=()=>cur&&open_(cur);
async function open_(r,e){cur=r;document.querySelectorAll("#list .on").forEach(x=>x.classList.remove("on"));if(e)e.classList.add("on");
 const p=new URLSearchParams({k:$("k").value});["pc","xbox","ps2"].forEach((v,i)=>r[i]&&p.set(v,r[i]));const d=await(await fetch("code?"+p)).json();if(r[0]||r[1])history.replaceState(0,"","#"+(r[0]||r[1]).toString(16));
 $("t").textContent=[r[3],r[5]&&`Xbox: ${VER[r[6]]}, confianza ${CONF[r[5]]}`,r[7]&&`PS2: ${VER[r[8]]}, confianza ${CONF[r[7]]}`].filter(Boolean).join(" · ");
 $("what").innerHTML=(d.what||[]).map(x=>`<div>${esc(x)}</div>`).join("");
 const vs=["pc","xbox","ps2"].filter(v=>d.code[v]),A=d.code[vs[0]].lines,out=A.map(t=>[[t,""]]),extra=Array.from({length:A.length+1},()=>[]);
 vs.slice(1).forEach((v,n)=>{const c=n+1,L=d.code[v].lines;for(const[tag,a0,a1,b0,b1]of d.code[v].blocks){const m=Math.min(a1-a0,b1-b0);
  for(let i=0;i<m;i++)out[a0+i][c]=[L[b0+i],tag=="="?"":"c"];for(let i=a0+m;i<a1;i++)out[i][c]=["","c"];
  for(let i=m;i<b1-b0;i++){const at=a0+m,k=i-m;(extra[at][k]=extra[at][k]||[])[c]=[L[b0+i],"a"]}}});
 const link=t=>esc(t).replace(/\\bfn_[0-9a-f]+\\b/g,m=>by[m]?`<a data-f="${m}">${m}</a>`:m),row=x=>"<tr>"+vs.map((_,c)=>{const y=x[c]||["",""];return`<td class="${y[1]}">${link(y[0])}</td>`}).join("")+"</tr>";
 let h="<table><tr>"+vs.map(v=>`<th>${{pc:"PC",xbox:"Xbox",ps2:"PlayStation 2"}[v]} ${hex(d.code[v].address)}${d.code[v].kind!=$("k").value?" (ensamblador)":""}</th>`).join("")+"</tr>";
 for(let i=0;i<=A.length;i++){extra[i].forEach(x=>h+=row(x||[]));if(i<A.length)h+=row(out[i])}
 $("cols").innerHTML=h+"</table>";$("cols").scrollTop=0;$("cols").querySelectorAll("[data-f]").forEach(x=>x.onclick=()=>open_(by[x.dataset.f]))}
</script></html>"""


def describe(row, constants):
    """What changes between the versions of a row, in words."""
    out = []
    kinds = {"s": "texto", "k": "constante", "c": "llamada"}

    def item(i):
        return f'"{i[1]}"' if i[0] == "s" else (f"fn {i[1]:06x}" if i[0] == "c" else constants.get(i[1] & 0xFFFFFFFF, f"0x{i[1]:x}"))
    for side, other, key in (("PC", "Xbox", "xbox"), ("PC" if row.get("pc") else "Xbox", "PS2", "ps2")):
        base = "pc" if side == "PC" else "xbox"
        for name, items in ((side, row.get(f"only_{base}_{key}")), (other, row.get(f"only_{key}"))):
            for k in "skc":
                found = [item(i) for i in items or () if i[0] == k]
                if found:
                    out.append(f"Solo en {name} (frente a {other if name == side else side}), {kinds[k]}: " + ", ".join(found[:14]) + (f" y {len(found) - 14} más" if len(found) > 14 else ""))
    return out


def serve(out, port, browser):
    data = Data(out)
    index = {}
    for r in data.rows:
        for v in VERSIONS:
            if r.get(v):
                index[v, r[v]] = r

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            url = urllib.parse.urlparse(self.path)
            query = dict(urllib.parse.parse_qsl(url.query))
            if url.path == "/":
                body, kind = PAGE.encode("utf-8"), "text/html; charset=utf-8"
            elif url.path == "/list":
                body, kind = json.dumps(data.list()).encode(), "application/json"
            elif url.path == "/code":
                want = {v: int(query[v]) for v in VERSIONS if v in query}
                row = next((index[k] for k in want.items() if k in index), None)
                body, kind = json.dumps({"code": data.function(want, query.get("k", "c")), "what": describe(row, data.constants) if row else []}).encode(), "application/json"
            else:
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *args):
            pass
    server = http.server.ThreadingHTTPServer(("127.0.0.1", port), Handler)
    print(f"http://127.0.0.1:{port}/  (Ctrl+C para salir)", flush=True)
    if browser:
        webbrowser.open(f"http://127.0.0.1:{port}/")
    server.serve_forever()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("out", type=Path)
    parser.add_argument("--build", action="store_true")
    parser.add_argument("--pc-export")
    parser.add_argument("--xbox-export")
    parser.add_argument("--ps2-elf")
    parser.add_argument("--ps2-generated")
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--no-browser", action="store_true")
    args = parser.parse_args()
    build(args.out, args) if args.build else serve(args.out, args.port, not args.no_browser)


if __name__ == "__main__":
    main()
