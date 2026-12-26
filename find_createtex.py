with open("data/text.bin", "rb") as f:
    text = f.read()

text_base = 0x00401000
import capstone
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

print("Searching for CreateTexture (call [reg + 0x5c])...")
for i in range(len(text) - 6):
    if text[i] == 0xFF and (text[i+1] & 0xF8) == 0x50 and text[i+2] == 0x5C: # call [reg + 0x5c]
        addr = text_base + i
        chunk = text[i:i+3]
        for ins in md.disasm(chunk, addr):
            print(f"Found {hex(addr)}: {ins.mnemonic} {ins.op_str}")
