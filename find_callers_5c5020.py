with open("data/text.bin", "rb") as f:
    text = f.read()

text_base = 0x00401000
import capstone, struct
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

target = 0x005C5020
print(f"Searching for callers of {hex(target)}...")
for i in range(len(text) - 5):
    if text[i] == 0xE8: # call rel32
        rel = struct.unpack("<i", text[i+1:i+5])[0]
        addr = text_base + i
        dest = addr + 5 + rel
        if dest == target:
            start = max(text_base, addr - 15)
            off = start - text_base
            chunk = text[off:off+25]
            for ins in md.disasm(chunk, start):
                if ins.address == addr:
                    print(f"CALL at {hex(ins.address)}: {ins.mnemonic} {ins.op_str}")
