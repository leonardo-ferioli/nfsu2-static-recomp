with open("data/rdata.bin", "rb") as f:
    rdata = f.read()

import re
matches = re.findall(b"[a-zA-Z0-9_\\-\\.]*font[a-zA-Z0-9_\\-\\.]*", rdata, re.IGNORECASE)
unique = set(m.decode("latin1", errors="ignore") for m in matches if len(m) > 3)
print("Font strings in rdata:", sorted(unique)[:30])
