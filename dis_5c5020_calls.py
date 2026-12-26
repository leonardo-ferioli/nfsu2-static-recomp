with open("data/text.bin", "rb") as f:
    text = f.read()

text_base = 0x00401000
import capstone
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

chunk = text[0x5c5020 - text_base : 0x5c5600 - text_base]
print("Searching for texture/material/call in 0x5c5020..0x5c5600...")
for ins in md.disasm(chunk, 0x5c5020):
    if ins.mnemonic in ("call", "jmp") and ("[" in ins.op_str or ins.op_str.startswith("0x5")):
        print(f"{hex(ins.address)}: {ins.mnemonic} {ins.op_str}")
