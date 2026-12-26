import subprocess

code = r"""#include <windows.h>
#include <d3d9.h>
#include <stdio.h>

int main() {
    printf("SetFVF: 0x%X\n", (unsigned)&((IDirect3DDevice9Vtbl*)0)->SetFVF);
    printf("SetVertexDeclaration: 0x%X\n", (unsigned)&((IDirect3DDevice9Vtbl*)0)->SetVertexDeclaration);
    return 0;
}
"""

with open("test_vtable.c", "w") as f:
    f.write(code)

subprocess.run(["clang", "-m32", "test_vtable.c", "-o", "test_vtable.exe"], check=True)
p = subprocess.run(["test_vtable.exe"], capture_output=True, text=True)
print(p.stdout)
