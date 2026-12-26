import subprocess, os

c_code = r"""#include <windows.h>
#include <d3d9.h>
#include <stdio.h>

int main() {
    printf("D3DRS_ALPHABLENDENABLE: %d (0x%X)\n", D3DRS_ALPHABLENDENABLE, D3DRS_ALPHABLENDENABLE);
    printf("D3DRS_SRCBLEND: %d (0x%X)\n", D3DRS_SRCBLEND, D3DRS_SRCBLEND);
    printf("D3DRS_DESTBLEND: %d (0x%X)\n", D3DRS_DESTBLEND, D3DRS_DESTBLEND);
    printf("D3DRS_BLENDFACTOR: %d (0x%X)\n", D3DRS_BLENDFACTOR, D3DRS_BLENDFACTOR);
    printf("D3DRS_COLORWRITEENABLE: %d (0x%X)\n", D3DRS_COLORWRITEENABLE, D3DRS_COLORWRITEENABLE);
    return 0;
}
"""

with open("test_rs.c", "w") as f:
    f.write(c_code)

p = subprocess.run(["clang", "-m32", "test_rs.c", "-o", "test_rs.exe"], capture_output=True, text=True)
if p.returncode == 0:
    p2 = subprocess.run(["test_rs.exe"], capture_output=True, text=True)
    print(p2.stdout)
    os.remove("test_rs.exe")
os.remove("test_rs.c")
