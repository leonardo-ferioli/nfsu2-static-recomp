"""The in-place __ftol of gen_regs.py (CALL 0x75dd28 replaced, virtual x87 builds) against the function, on random registers, memory, flags, x87 stacks and control words.

    python tools/test_ftol_inline.py [trials]

Generates the page of one caller (0x63f) with the 64-bit generator, cuts out the statement block it emits for the CALL, and compiles ftol_inline_tests.cpp
around it (clang++ from the PATH, or $CXX)."""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parent.parent
trials = sys.argv[1] if len(sys.argv) > 1 else "20000"
cxx = os.environ.get("CXX", "clang++")
with tempfile.TemporaryDirectory() as tmp:
    out = Path(tmp) / "gen"
    subprocess.run([sys.executable, str(root / "tools/generate_fast.py"), "--host", "x86_64", "--x87", "double", "--export-only", "--pages", "63f", "--reg-params", "x86:3",
                    "--out", str(out)], check=True, cwd=root, stdout=subprocess.DEVNULL)
    page = (out / "page_0063f.cpp").read_text(encoding="latin1")
    m = re.search(r"\{u32 sp_=r4\(G\+16\);.*?\{\[\[clang::musttail\]\] return blk_[0-9a-f]+\(ARGS\);\}\}", page)
    if not m:
        sys.exit("no inline __ftol in the generated page (is it disabled, or the bytes of 0x75dd28 not the expected ones?)")
    snippet = re.sub(r"\{\[\[clang::musttail\]\] return blk_[0-9a-f]+\(ARGS\);\}\}$", "goto ftol_done;}", m.group(0))
    (Path(tmp) / "ftol_inline_snippet.inc").write_text(snippet, encoding="latin1")
    exe = Path(tmp) / "ftol_inline_tests.exe"
    subprocess.run([cxx, "-std=c++20", "-O1", "-DNFSU2_X87_VIRTUAL=1", "-Wno-unused-label", "-I", str(tmp), "-I", str(root), str(root / "ftol_inline_tests.cpp"), "-o", str(exe)], check=True)
    sys.exit(subprocess.run([str(exe), trials]).returncode)
