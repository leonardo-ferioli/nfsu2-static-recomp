import struct

with open('binaries/SPEED2.EXE', 'rb') as f:
    data = f.read()

target = 0x005B9B70
for i in range(0x1000, len(data) - 5):
    if data[i] == 0xE8:
        rel = struct.unpack('<i', data[i+1:i+5])[0]
        call_target = 0x00400000 + i + 5 + rel
        if call_target == target:
            print(f"CALL to 0x{target:08X} at file offset 0x{i:08X}, VA 0x{0x00400000 + i:08X}")
