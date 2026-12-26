#include <windows.h>
#include <d3d9.h>
#include <stdio.h>

int main() {
    IDirect3DDevice9Vtbl* vt = (IDirect3DDevice9Vtbl*)0x1000;
    unsigned int off = (unsigned int)((char*)&vt->CreateTexture - (char*)vt);
    printf("CreateTexture: 0x%X (idx: %u)\n", off, off / 4);
    return 0;
}
