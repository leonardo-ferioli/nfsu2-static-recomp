with open("data game (pc)/quad_diag.log", "r") as f:
    text = f.read()

import re
chunks = text.split("Quad #")
print(f"Total chunks: {len(chunks)}")
for c in chunks[1:51]:
    lines = [l.strip() for l in c.splitlines() if l.strip()]
    if not lines: continue
    num = lines[0].split(":")[0]
    dev_line = [l for l in lines if l.startswith("dev:") or "ps=" in l]
    diff_line = [l for l in lines if "diff=" in l]
    diff_str = diff_line[0] if diff_line else "no-diff"
    dev_str = dev_line[0] if dev_line else "no-dev"
    pos_line = [l for l in lines if "pos=" in l]
    pos_str = pos_line[0] if pos_line else "no-pos"
    print(f"Quad #{num:2s} | {pos_str[:40]} | {diff_str[diff_str.find('diff='):diff_str.find('diff=')+25]} | {dev_str}")
