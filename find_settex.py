with open("data/text.bin", "rb") as f:
    text = f.read()

text_base = 0x00401000
import capstone
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

print("Searching for SetTexture (call [reg + 0x104])...")
# In x86, call dword ptr [eax + 0x104] is FF 90 04 01 00 00
# call dword ptr [ecx + 0x104] is FF 91 04 01 00 00
# call dword ptr [edx + 0x104] is FF 92 04 01 00 00
# call dword ptr [ebx + 0x104] is FF 93 04 01 00 00
# call dword ptr [esi + 0x104] is FF 96 04 01 00 00
# call dword ptr [edi + 0x104] is FF 97 04 01 00 00

for i in range(len(text) - 6):
    if text[i] == 0xFF and (text[i+1] & 0xF8) == 0x90:
        if text[i+2:i+6] == b"\x04\x01\x00\x00":
            addr = text_base + i
            chunk = text[i:i+6]
            for ins in md.disasm(chunk, addr):
                print(f"Found {hex(addr)}: {ins.mnemonic} {ins.op_str}")
