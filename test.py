import subprocess, os

c_code = r"""#include <windows.h>
#include <d3d9.h>
#include <stdio.h>

int main() {
    IDirect3DDevice9Vtbl* vt = (IDirect3DDevice9Vtbl*)0x1000;
    printf("SetTexture: 0x%X\n", (unsigned int)((char*)&vt->SetTexture - (char*)vt));
    printf("DrawPrimitiveUP: 0x%X\n", (unsigned int)((char*)&vt->DrawPrimitiveUP - (char*)vt));
    printf("SetVertexShader: 0x%X\n", (unsigned int)((char*)&vt->SetVertexShader - (char*)vt));
    printf("SetPixelShader: 0x%X\n", (unsigned int)((char*)&vt->SetPixelShader - (char*)vt));
    return 0;
}
"""

with open("test_v.c", "w") as f:
    f.write(c_code)

p = subprocess.run(["clang", "-m32", "test_v.c", "-o", "test_v.exe"], capture_output=True, text=True)
print("Compile err:", p.stderr)
if p.returncode == 0:
    p2 = subprocess.run(["test_v.exe"], capture_output=True, text=True)
    print("Run stdout:\n", p2.stdout)
    os.remove("test_v.exe")
os.remove("test_v.c")
