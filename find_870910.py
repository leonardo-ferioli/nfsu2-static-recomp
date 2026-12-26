with open("data/text.bin", "rb") as f:
    text = f.read()

text_base = 0x00401000
import capstone, struct
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

print("Searching for 0x870910 in text.bin...")
target = struct.pack("<I", 0x00870910)
for i in range(len(text) - 4):
    if text[i:i+4] == target:
        addr = text_base + i
        # disassemble a few instructions around it
        start = max(text_base, addr - 10)
        off = start - text_base
        chunk = text[off:off+25]
        for ins in md.disasm(chunk, start):
            if "870910" in ins.op_str:
                print(f"{hex(ins.address)}: {ins.mnemonic} {ins.op_str}")
