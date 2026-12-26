with open("data/text.bin", "rb") as f:
    text = f.read()

text_base = 0x00401000
import capstone
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

def dis_func(addr, start_back=0x150, length=0x200):
    start = addr - start_back
    off = start - text_base
    chunk = text[off:off+length]
    print(f"=== Function around {hex(addr)} ===")
    for ins in md.disasm(chunk, start):
        if ins.address == addr:
            print(f">>> {hex(ins.address)}: {ins.mnemonic} {ins.op_str} <<<")
        else:
            print(f"    {hex(ins.address)}: {ins.mnemonic} {ins.op_str}")

dis_func(0x5c54f8, 0x100, 0x140)
