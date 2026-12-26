with open("data game (pc)/quad_diag.log", "r") as f:
    text = f.read()

import re
matches = re.findall(r"tex0=([0-9a-fA-F]+)", text)
non_zero_tex = [m for m in matches if m != "00000000"]
print(f"Total tex0 entries: {len(matches)}, non-zero tex0 entries: {len(non_zero_tex)}")
if non_zero_tex:
    print("Non-zero textures found:", set(non_zero_tex))
