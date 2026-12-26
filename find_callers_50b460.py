with open("data/text.bin", "rb") as f:
    text = f.read()

text_base = 0x00401000
import capstone, struct
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

target = 0x0050b460
print(f"Searching for callers of {hex(target)}...")
for i in range(len(text) - 5):
    if text[i] == 0xE8:
        rel = struct.unpack("<i", text[i+1:i+5])[0]
        addr = text_base + i
        dest = addr + 5 + rel
        if dest == target:
            print(f"CALL at {hex(addr)}")
