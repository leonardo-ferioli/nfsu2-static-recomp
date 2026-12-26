with open("data/text.bin", "rb") as f:
    text = f.read()

text_base = 0x00401000
import capstone
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

def dis(addr, sz):
    off = addr - text_base
    chunk = text[off:off+sz]
    print(f"=== Disassembly of {hex(addr)} ({sz} bytes) ===")
    for ins in md.disasm(chunk, addr):
        print(f"  {hex(ins.address)}: {ins.mnemonic} {ins.op_str}")

dis(0x5c32c0, 0x40)
dis(0x488b70, 0x30)
dis(0x5c3120, 0x40)
dis(0x488b60, 0x30)
