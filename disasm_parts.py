import pefile, capstone

pe = pefile.PE(r'binaries\SPEED2.EXE')
image_base = pe.OPTIONAL_HEADER.ImageBase
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

def disasm_range(start_va, count_bytes):
    offset = pe.get_offset_from_rva(start_va - image_base)
    with open(r'binaries\SPEED2.EXE', 'rb') as f:
        f.seek(offset)
        code = f.read(count_bytes)
    print(f"=== Disasm at 0x{start_va:08X} ({count_bytes} bytes) ===")
    for ins in md.disasm(code, start_va):
        print(f"  0x{ins.address:08X}: {ins.mnemonic:8s} {ins.op_str}")

disasm_range(0x005BA760, 60)
disasm_range(0x005CB720, 100)
disasm_range(0x005CBA80, 80)
