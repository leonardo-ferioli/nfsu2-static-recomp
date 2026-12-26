import ctypes
from ctypes import wintypes
import struct

u32 = ctypes.WinDLL('user32')
g32 = ctypes.WinDLL('gdi32')

hwnd = 0x0038064C
if not u32.IsWindow(wintypes.HWND(hwnd)):
    print(f"HWND {hex(hwnd)} is not valid!")
    exit(1)

rc = wintypes.RECT()
u32.GetClientRect(wintypes.HWND(hwnd), ctypes.byref(rc))
w = rc.right - rc.left
h = rc.bottom - rc.top

if w <= 0 or h <= 0:
    w = 1024
    h = 768

hdcWindow = u32.GetDC(wintypes.HWND(hwnd))
hdcMem = g32.CreateCompatibleDC(hdcWindow)
hbm = g32.CreateCompatibleBitmap(hdcWindow, w, h)
g32.SelectObject(hdcMem, hbm)

# PrintWindow flag 2 (PW_RENDERFULLCONTENT) or 0
res = u32.PrintWindow(wintypes.HWND(hwnd), hdcMem, 2)
if not res:
    res = u32.PrintWindow(wintypes.HWND(hwnd), hdcMem, 0)
print(f"PrintWindow result: {res}")

# Get bitmap bits
class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [
        ('biSize', wintypes.DWORD),
        ('biWidth', wintypes.LONG),
        ('biHeight', wintypes.LONG),
        ('biPlanes', wintypes.WORD),
        ('biBitCount', wintypes.WORD),
        ('biCompression', wintypes.DWORD),
        ('biSizeImage', wintypes.DWORD),
        ('biXPelsPerMeter', wintypes.LONG),
        ('biYPelsPerMeter', wintypes.LONG),
        ('biClrUsed', wintypes.DWORD),
        ('biClrImportant', wintypes.DWORD)
    ]

bmi = BITMAPINFOHEADER()
bmi.biSize = ctypes.sizeof(BITMAPINFOHEADER)
bmi.biWidth = w
bmi.biHeight = -h # top-down
bmi.biPlanes = 1
bmi.biBitCount = 32
bmi.biCompression = 0

buf = (ctypes.c_uint8 * (w * h * 4))()
g32.GetDIBits(hdcMem, hbm, 0, h, buf, ctypes.byref(bmi), 0)

# Clean up GDI objects
g32.DeleteObject(hbm)
g32.DeleteDC(hdcMem)
u32.ReleaseDC(wintypes.HWND(hwnd), hdcWindow)

# Write directly to standard .BMP file
with open("window_capture.bmp", "wb") as f:
    # BITMAPFILEHEADER (14 bytes)
    file_size = 54 + (w * h * 4)
    f.write(struct.pack('<2sIHHI', b'BM', file_size, 0, 0, 54))
    # BITMAPINFOHEADER (40 bytes)
    f.write(struct.pack('<IIIHHIIIIII', 40, w, h, 1, 32, 0, w * h * 4, 0, 0, 0, 0))
    # Invert rows to standard bottom-up BMP
    row_size = w * 4
    raw_bytes = bytes(buf)
    for y in range(h - 1, -1, -1):
        f.write(raw_bytes[y * row_size : (y + 1) * row_size])

print(f"Saved window_capture.bmp ({w}x{h}).")
# Check non-black pixels
raw_bytes = bytes(buf)
non_zero = sum(1 for b in raw_bytes if b != 0)
print(f"Total non-zero byte samples: {non_zero} / {len(raw_bytes)}")
