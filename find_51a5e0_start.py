with open("data/text.bin", "rb") as f:
    text = f.read()

text_base = 0x00401000
import capstone
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

for a in range(0x51a5e0, 0x519000, -1):
    off = a - text_base
    b = text[off:off+3]
    if b[0] == 0x55 and b[1] == 0x8b and b[2] == 0xec:
        print(f"Function start at {hex(a)}")
        break
    if b[0] in (0x81, 0x83) and b[1] == 0xec and text[off-1] in (0xc3, 0xcc, 0x90):
        print(f"Function start at {hex(a)}")
        break
    if b[0] in (0x53, 0x56, 0x57) and text[off-1] in (0xc3, 0xcc, 0x90):
        print(f"Function start at {hex(a)}")
        break
