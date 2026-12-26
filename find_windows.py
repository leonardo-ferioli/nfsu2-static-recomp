import ctypes
from ctypes import wintypes
import subprocess

u32 = ctypes.WinDLL('user32')
WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

# Get current PID of speed.exe
out = subprocess.check_output(['powershell', '-Command', '(Get-Process speed -ErrorAction SilentlyContinue).Id']).decode().strip()
if not out:
    print("speed.exe is not running!")
    exit(0)

target_pid = int(out.splitlines()[0])
print(f"Inspecting speed.exe PID: {target_pid}")

found = []
def enum_cb(hwnd, lparam):
    pid = wintypes.DWORD()
    tid = u32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    if pid.value == target_pid:
        buf = (ctypes.c_char * 256)()
        u32.GetWindowTextA(hwnd, buf, 256)
        cls = (ctypes.c_char * 256)()
        u32.GetClassNameA(hwnd, cls, 256)
        vis = u32.IsWindowVisible(hwnd)
        rc = wintypes.RECT()
        u32.GetWindowRect(hwnd, ctypes.byref(rc))
        style = u32.GetWindowLongA(hwnd, -16)
        exstyle = u32.GetWindowLongA(hwnd, -20)
        print(f"HWND: 0x{hwnd:08X} class='{cls.value.decode()}' title='{buf.value.decode()}' visible={vis} rect=({rc.left},{rc.top},{rc.right},{rc.bottom}) size={rc.right-rc.left}x{rc.bottom-rc.top} style=0x{style:08X} exstyle=0x{exstyle:08X}")
        found.append(hwnd)
    return True

u32.EnumWindows(WNDENUMPROC(enum_cb), 0)

if not found:
    print("Checking EnumChildWindows of Desktop...")
    u32.EnumChildWindows(u32.GetDesktopWindow(), WNDENUMPROC(enum_cb), 0)

if not found:
    print("Checking EnumThreadWindows for all threads...")
    out_threads = subprocess.check_output(['powershell', '-Command', f"(Get-Process -Id {target_pid}).Threads.Id"]).decode().strip().splitlines()
    for t in out_threads:
        tid = int(t.strip())
        u32.EnumThreadWindows(tid, WNDENUMPROC(enum_cb), 0)

if not found:
    print(f"NO windows of ANY kind found for PID {target_pid}!")
    # Test IsWindow directly on the created HWND
    test_hwnd = 0x003A079A
    print(f"Direct IsWindow(0x{test_hwnd:08X}): {u32.IsWindow(wintypes.HWND(test_hwnd))}")
