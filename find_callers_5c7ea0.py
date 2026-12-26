with open("data/text.bin", "rb") as f:
    text = f.read()

text_base = 0x00401000
import capstone, struct
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

target = 0x005C7EA0
print(f"Searching for references to {hex(target)}...")
target_bytes = struct.pack("<I", target)
for i in range(len(text) - 5):
    if text[i] == 0xE8:
        rel = struct.unpack("<i", text[i+1:i+5])[0]
        addr = text_base + i
        if addr + 5 + rel == target:
            print(f"CALL at {hex(addr)}")
    if text[i:i+4] == target_bytes:
        addr = text_base + i
        print(f"POINTER at {hex(addr)}")
