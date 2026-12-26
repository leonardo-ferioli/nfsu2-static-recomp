import pefile
import capstone

pe = pefile.PE('data game (pc)/SPEED2.EXE')
image_base = pe.OPTIONAL_HEADER.ImageBase
def get_bytes(va, length):
    offset = pe.get_offset_from_rva(va - image_base)
    return pe.get_data(offset, length)

def read_str(va):
    try:
        data = get_bytes(va, 64)
        zero = data.find(b'\0')
        if zero > 0:
            return data[:zero].decode('ascii', errors='ignore')
    except:
        pass
    return None

md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
raw = get_bytes(0x005FF000, 0x700)
for ins in md.disasm(raw, 0x005FF000):
    if ins.mnemonic == 'push' and ins.op_str.startswith('0x'):
        try:
            val = int(ins.op_str, 16)
            if 0x00700000 <= val <= 0x008A0000:
                s = read_str(val)
                if s and len(s) > 2 and all(32 <= ord(c) < 127 for c in s):
                    print(f'  0x{ins.address:08X}: push "{s}" (0x{val:08X})')
        except:
            pass
