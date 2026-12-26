import ctypes
import struct

k32 = ctypes.WinDLL('kernel32')
h = k32.OpenProcess(0x1F0FFF, False, 10444)
if not h:
    print("Cannot open process 10444")
    exit(0)

buf = (ctypes.c_uint8 * 64)()
br = ctypes.c_size_t()

# Read 0x00865484 (pFn, pArg, pName, state)
k32.ReadProcessMemory(h, ctypes.c_void_p(0x00865484), buf, 36, ctypes.byref(br))
pFn, pArg, pName, pSubName, state = struct.unpack('<IIIII', bytes(buf[:20]))

strBuf = (ctypes.c_char * 64)()
name = ""
if pName > 0x10000:
    k32.ReadProcessMemory(h, ctypes.c_void_p(pName), strBuf, 64, ctypes.byref(br))
    name = strBuf.value.decode(errors='ignore')

subName = ""
if pSubName > 0x10000:
    k32.ReadProcessMemory(h, ctypes.c_void_p(pSubName), strBuf, 64, ctypes.byref(br))
    subName = strBuf.value.decode(errors='ignore')

# Read DAT_008654a4 (flow stage)
k32.ReadProcessMemory(h, ctypes.c_void_p(0x008654A4), buf, 4, ctypes.byref(br))
flowStage = struct.unpack('<I', bytes(buf[:4]))[0]

print(f"GameFlow Stage (0x008654A4): {flowStage}")
print(f"Current State Function: 0x{pFn:08X}")
print(f"State Name (0x0086548C): '{name}'")
print(f"SubState Name (0x0086549C): '{subName}'")

# Read FNG state
k32.ReadProcessMemory(h, ctypes.c_void_p(0x00864F8C), buf, 4, ctypes.byref(br))
pFngName = struct.unpack('<I', bytes(buf[:4]))[0]
fngName = ""
if pFngName > 0x10000:
    k32.ReadProcessMemory(h, ctypes.c_void_p(pFngName), strBuf, 64, ctypes.byref(br))
    fngName = strBuf.value.decode(errors='ignore')
print(f"Active FNG screen (0x00864F8C): '{fngName}'")
