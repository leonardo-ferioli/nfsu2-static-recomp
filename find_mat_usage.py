with open("data/text.bin", "rb") as f:
    text = f.read()

text_base = 0x00401000
import capstone
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

chunk = text[0x5c5020 - text_base : 0x5c5600 - text_base]
for ins in md.disasm(chunk, 0x5c5020):
    if "ebp + 0xc" in ins.op_str or "ebp + 0x0c" in ins.op_str or "ebp + 12" in ins.op_str:
        print(f"{hex(ins.address)}: {ins.mnemonic} {ins.op_str}")
