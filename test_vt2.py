import subprocess, os

c_code = r"""#include <windows.h>
#include <d3d9.h>
#include <stdio.h>

#define CHECK(fn) printf("%s: 0x%X (index %d)\n", #fn, (unsigned int)((char*)&vt->fn - (char*)vt), (int)((char*)&vt->fn - (char*)vt)/4)

int main() {
    IDirect3DDevice9Vtbl* vt = (IDirect3DDevice9Vtbl*)0x1000;
    CHECK(SetRenderState);
    CHECK(GetRenderState);
    CHECK(SetTextureStageState);
    CHECK(GetTextureStageState);
    CHECK(SetSamplerState);
    CHECK(GetSamplerState);
    CHECK(DrawPrimitiveUP);
    return 0;
}
"""

with open("test_vt2.c", "w") as f:
    f.write(c_code)

p = subprocess.run(["clang", "-m32", "test_vt2.c", "-o", "test_vt2.exe"], capture_output=True, text=True)
if p.returncode == 0:
    p2 = subprocess.run(["test_vt2.exe"], capture_output=True, text=True)
    print(p2.stdout)
    os.remove("test_vt2.exe")
os.remove("test_vt2.c")
