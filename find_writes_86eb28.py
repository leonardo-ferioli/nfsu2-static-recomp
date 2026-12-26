with open("data/text.bin", "rb") as f:
    text = f.read()

text_base = 0x00401000
import capstone, struct
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

print("Searching for writes to 0x86eb28 in text.bin...")
target = struct.pack("<I", 0x0086eb28)
for i in range(len(text) - 4):
    if text[i:i+4] == target:
        addr = text_base + i
        start = max(text_base, addr - 15)
        off = start - text_base
        chunk = text[off:off+30]
        for ins in md.disasm(chunk, start):
            if "86eb28" in ins.op_str and ins.mnemonic == "mov" and ins.op_str.startswith("dword ptr ["):
                print(f"WRITE at {hex(ins.address)}: {ins.mnemonic} {ins.op_str}")
