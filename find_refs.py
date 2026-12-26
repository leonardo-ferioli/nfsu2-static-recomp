import pefile, capstone

pe = pefile.PE(r'binaries\SPEED2.EXE')
image_base = pe.OPTIONAL_HEADER.ImageBase

md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

with open(r'binaries\SPEED2.EXE', 'rb') as f:
    exe_data = f.read()

text_sec = None
for s in pe.sections:
    name = s.Name.decode('utf-8', errors='ignore').strip('\x00')
    if name == '.text':
        text_sec = s
        break

text_start_va = image_base + text_sec.VirtualAddress
text_end_va = text_start_va + text_sec.Misc_VirtualSize
text_bytes = exe_data[text_sec.PointerToRawData : text_sec.PointerToRawData + text_sec.SizeOfRawData]

print(f".text range: 0x{text_start_va:08X} - 0x{text_end_va:08X}")

# Search for 0x00870850 in .text
needle = (0x00870850).to_bytes(4, 'little')
idx = 0
found_addrs = []
while True:
    idx = text_bytes.find(needle, idx)
    if idx == -1:
        break
    va = text_start_va + idx
    found_addrs.append(va)
    idx += 1

print(f"Found {len(found_addrs)} references to 0x00870850:")
for addr in found_addrs:
    # disassemble instructions around addr
    disasm_start = max(text_start_va, addr - 15)
    offset = disasm_start - text_start_va
    chunk = text_bytes[offset : offset + 35]
    for ins in md.disasm(chunk, disasm_start):
        if ins.address <= addr < ins.address + ins.size:
            print(f"  0x{ins.address:08X}: {ins.mnemonic} {ins.op_str}")
