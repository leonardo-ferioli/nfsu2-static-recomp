with open("data/text.bin", "rb") as f:
    text = f.read()

text_base = 0x00401000
import capstone
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

sites = [
    0x005C2A39,
    0x005C54F8,
    0x005C572B,
    0x005C57BC,
    0x005C5EC1,
    0x005C6481,
    0x005C6823,
    0x005C7074,
    0x005C7DBF,
    0x005CF866
]

for s in sites:
    off = (s - 0x30) - text_base
    chunk = text[off:off+0x40]
    print(f"=== Call site at {hex(s)} ===")
    for ins in md.disasm(chunk, s - 0x30):
        print(f"  {hex(ins.address)}: {ins.mnemonic} {ins.op_str}")
