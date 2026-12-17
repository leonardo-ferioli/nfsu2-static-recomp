# Render every .svg in a folder to a 4x transparent PNG next to it, using headless Edge or Chrome.
# usage: python render_png.py buttons [scale]
import os, re, subprocess, sys, tempfile, time, shutil
folder = sys.argv[1]
K = int(sys.argv[2]) if len(sys.argv) > 2 else 4
CANDS = [r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe", r"C:\Program Files\Microsoft\Edge\Application\msedge.exe",
         r"C:\Program Files\Google\Chrome\Application\chrome.exe", "/usr/bin/chromium", "/usr/bin/google-chrome"]
exe = next((c for c in CANDS if os.path.exists(c)), None) or shutil.which("chromium") or shutil.which("google-chrome")
if not exe: sys.exit("no Edge/Chrome found")
tmp = tempfile.mkdtemp(); prof = tempfile.mkdtemp()
for f in sorted(os.listdir(folder)):
    if not f.endswith(".svg"): continue
    src = open(os.path.join(folder, f), encoding="utf-8").read()
    m = re.search(r'width="(\d+)" height="(\d+)"', src); w, h = int(m[1]) * K, int(m[2]) * K
    big = src.replace(m[0], f'width="{w}" height="{h}"', 1)
    tmpf = os.path.join(tmp, f); open(tmpf, "w", encoding="utf-8").write(big)
    final = os.path.join(folder, f[:-4] + ".png")
    png = os.path.join(tmp, f[:-4] + ".png")   # render in a temp dir: Edge mishandles a --screenshot path with spaces
    subprocess.Popen([exe, "--headless=new", "--disable-gpu", "--no-first-run", "--hide-scrollbars", f"--user-data-dir={prof}",
                      "--default-background-color=00000000", f"--window-size={w},{h}", f"--screenshot={png}", "file:///" + tmpf.replace("\\", "/")],
                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for _ in range(80):
        time.sleep(.5)
        if os.path.exists(png) and os.path.getsize(png) > 0: break
    time.sleep(1.5)
    ok = os.path.exists(png) and os.path.getsize(png) > 0
    if ok: shutil.copyfile(png, final)
    print(f, ok, flush=True)
