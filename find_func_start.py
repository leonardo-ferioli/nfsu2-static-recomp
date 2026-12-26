with open("data/text.bin", "rb") as f:
    text = f.read()

text_base = 0x00401000
import capstone
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

# Let's find function prologue before 0x5c54f8
# Looking backwards for push ebp / mov ebp, esp or sub esp, ...
for a in range(0x5c54f8, 0x5c4000, -1):
    off = a - text_base
    b = text[off:off+3]
    if b[0] == 0x55 and b[1] == 0x8b and b[2] == 0xec: # push ebp; mov ebp, esp
        print(f"Found function start (push ebp; mov ebp, esp) at {hex(a)}")
        break
    if b[0] == 0x83 and b[1] == 0xec: # sub esp, imm8
        # check if preceded by ret / nop
        prev = text[off-1]
        if prev in (0xc3, 0xc2, 0xcc, 0x90):
            print(f"Found function start (sub esp, xx) at {hex(a)}")
            break
    if b[0] == 0x81 and b[1] == 0xec: # sub esp, imm32
        prev = text[off-1]
        if prev in (0xc3, 0xc2, 0xcc, 0x90):
            print(f"Found function start (sub esp, xxxx) at {hex(a)}")
            break
    if b[0] in (0x53, 0x56, 0x57) and text[off-1] in (0xc3, 0xc2, 0xcc): # push ebx/esi/edi after ret
        print(f"Found function start at {hex(a)}")
        break
