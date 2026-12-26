import ctypes
from ctypes import wintypes

THREAD_ALL_ACCESS = 0x1F03FF
CONTEXT_FULL = 0x10007
CONTEXT_CONTROL = 0x10001
CONTEXT_INTEGER = 0x10002

class WOW64_CONTEXT(ctypes.Structure):
    _fields_ = [
        ("ContextFlags", wintypes.DWORD),
        ("Dr0", wintypes.DWORD),
        ("Dr1", wintypes.DWORD),
        ("Dr2", wintypes.DWORD),
        ("Dr3", wintypes.DWORD),
        ("Dr6", wintypes.DWORD),
        ("Dr7", wintypes.DWORD),
        ("FloatSave", wintypes.BYTE * 112),
        ("SegGs", wintypes.DWORD),
        ("SegFs", wintypes.DWORD),
        ("SegEs", wintypes.DWORD),
        ("SegDs", wintypes.DWORD),
        ("Edi", wintypes.DWORD),
        ("Esi", wintypes.DWORD),
        ("Ebx", wintypes.DWORD),
        ("Edx", wintypes.DWORD),
        ("Ecx", wintypes.DWORD),
        ("Eax", wintypes.DWORD),
        ("Ebp", wintypes.DWORD),
        ("Eip", wintypes.DWORD),
        ("SegCs", wintypes.DWORD),
        ("EFlags", wintypes.DWORD),
        ("Esp", wintypes.DWORD),
        ("SegSs", wintypes.DWORD),
        ("ExtendedRegisters", wintypes.BYTE * 512),
    ]

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
OpenThread = k32.OpenThread
OpenThread.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
OpenThread.restype = wintypes.HANDLE

SuspendThread = k32.SuspendThread
SuspendThread.argtypes = [wintypes.HANDLE]
SuspendThread.restype = wintypes.DWORD

ResumeThread = k32.ResumeThread
ResumeThread.argtypes = [wintypes.HANDLE]
ResumeThread.restype = wintypes.DWORD

Wow64GetThreadContext = k32.Wow64GetThreadContext
Wow64GetThreadContext.argtypes = [wintypes.HANDLE, ctypes.POINTER(WOW64_CONTEXT)]
Wow64GetThreadContext.restype = wintypes.BOOL

CloseHandle = k32.CloseHandle

tid = 9976
hThread = OpenThread(THREAD_ALL_ACCESS, False, tid)
if not hThread:
    print(f"Failed to open thread {tid}: {ctypes.get_last_error()}")
else:
    SuspendThread(hThread)
    ctx = WOW64_CONTEXT()
    ctx.ContextFlags = CONTEXT_FULL
    if Wow64GetThreadContext(hThread, ctypes.byref(ctx)):
        print(f"EIP: 0x{ctx.Eip:08X}")
        print(f"EAX: 0x{ctx.Eax:08X} EBX: 0x{ctx.Ebx:08X} ECX: 0x{ctx.Ecx:08X} EDX: 0x{ctx.Edx:08X}")
        print(f"ESI: 0x{ctx.Esi:08X} EDI: 0x{ctx.Edi:08X} ESP: 0x{ctx.Esp:08X} EBP: 0x{ctx.Ebp:08X}")
        
        # Read stack
        PROCESS_ALL_ACCESS = 0x1F0FFF
        OpenProcess = k32.OpenProcess
        OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
        OpenProcess.restype = wintypes.HANDLE
        
        ReadProcessMemory = k32.ReadProcessMemory
        ReadProcessMemory.argtypes = [wintypes.HANDLE, wintypes.LPCVOID, wintypes.LPVOID, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
        ReadProcessMemory.restype = wintypes.BOOL
        
        hProc = OpenProcess(PROCESS_ALL_ACCESS, False, 20104)
        if hProc:
            import struct
            buf = (ctypes.c_byte * 256)()
            bytesRead = ctypes.c_size_t()
            if ReadProcessMemory(hProc, ctypes.c_void_p(ctx.Esp), buf, 256, ctypes.byref(bytesRead)):
                vals = struct.unpack_from("<64I", bytes(buf))
                print("Stack values:")
                for i, v in enumerate(vals[:20]):
                    print(f"  [ESP+0x{i*4:02X}] 0x{v:08X}")

            print("\nEBP Frame Chain:")
            cur_ebp = ctx.Ebp
            for depth in range(30):
                if cur_ebp < 0x10000 or cur_ebp > 0x7FFFFFFF:
                    break
                frame_buf = (ctypes.c_byte * 8)()
                if not ReadProcessMemory(hProc, ctypes.c_void_p(cur_ebp), frame_buf, 8, ctypes.byref(bytesRead)):
                    break
                s_ebp, ret = struct.unpack_from("<II", bytes(frame_buf))
                print(f"  [{depth:02d}] EBP: 0x{cur_ebp:08X} -> Ret: 0x{ret:08X}")
                cur_ebp = s_ebp
            CloseHandle(hProc)
    else:
        print(f"Wow64GetThreadContext failed: {ctypes.get_last_error()}")
    ResumeThread(hThread)
    CloseHandle(hThread)
