import subprocess, os

c_code = r"""#include <windows.h>
#include <d3d9.h>
#include <stdio.h>

int main() {
    HMODULE hD3D9 = LoadLibraryA("d3d9.dll");
    typedef HRESULT (WINAPI *Direct3DCreate9Ex_t)(UINT, IDirect3D9Ex**);
    Direct3DCreate9Ex_t pCreate9Ex = (Direct3DCreate9Ex_t)GetProcAddress(hD3D9, "Direct3DCreate9Ex");
    IDirect3D9Ex* d3dEx = NULL;
    pCreate9Ex(D3D_SDK_VERSION, &d3dEx);

    HWND hwnd = CreateWindowExA(0, "STATIC", "test", WS_POPUP, 0, 0, 100, 100, NULL, NULL, NULL, NULL);
    D3DPRESENT_PARAMETERS pp;
    memset(&pp, 0, sizeof(pp));
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.BackBufferFormat = D3DFMT_UNKNOWN;

    IDirect3DDevice9Ex* devEx = NULL;
    HRESULT hr = d3dEx->CreateDeviceEx(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd,
                                      D3DCREATE_HARDWARE_VERTEXPROCESSING,
                                      &pp, NULL, &devEx);
    printf("CreateDeviceEx hr: 0x%08X, dev: %p\n", (unsigned int)hr, devEx);

    IDirect3DTexture9* texManaged = NULL;
    hr = devEx->CreateTexture(1, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &texManaged, NULL);
    printf("CreateTexture D3DPOOL_MANAGED hr: 0x%08X (D3DERR_INVALIDCALL=0x8876086C)\n", (unsigned int)hr);

    IDirect3DTexture9* texSysMem = NULL;
    hr = devEx->CreateTexture(1, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &texSysMem, NULL);
    printf("CreateTexture D3DPOOL_SYSTEMMEM hr: 0x%08X\n", (unsigned int)hr);
    if (SUCCEEDED(hr)) {
        HRESULT hrSet = devEx->SetTexture(0, texSysMem);
        printf("SetTexture with D3DPOOL_SYSTEMMEM hr: 0x%08X\n", (unsigned int)hrSet);
    }

    IDirect3DTexture9* texDefault = NULL;
    hr = devEx->CreateTexture(1, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &texDefault, NULL);
    printf("CreateTexture D3DPOOL_DEFAULT (no dynamic) hr: 0x%08X\n", (unsigned int)hr);
    if (SUCCEEDED(hr)) {
        D3DLOCKED_RECT lr;
        HRESULT hrLock = texDefault->LockRect(0, &lr, NULL, 0);
        printf("LockRect on D3DPOOL_DEFAULT hr: 0x%08X, pBits: %p\n", (unsigned int)hrLock, hrLock == 0 ? lr.pBits : NULL);
    }

    IDirect3DTexture9* texDynamic = NULL;
    hr = devEx->CreateTexture(1, 1, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &texDynamic, NULL);
    printf("CreateTexture D3DUSAGE_DYNAMIC D3DPOOL_DEFAULT hr: 0x%08X\n", (unsigned int)hr);
    if (SUCCEEDED(hr)) {
        D3DLOCKED_RECT lr;
        HRESULT hrLock = texDynamic->LockRect(0, &lr, NULL, 0);
        printf("LockRect on D3DUSAGE_DYNAMIC hr: 0x%08X, pBits: %p\n", (unsigned int)hrLock, hrLock == 0 ? lr.pBits : NULL);
    }

    DestroyWindow(hwnd);
    return 0;
}
"""

with open("test_tex.c", "w") as f:
    f.write(c_code)

p = subprocess.run(["clang", "-m32", "test_tex.c", "-o", "test_tex.exe"], capture_output=True, text=True)
if p.returncode == 0:
    p2 = subprocess.run(["test_tex.exe"], capture_output=True, text=True)
    print(p2.stdout)
    os.remove("test_tex.exe")
os.remove("test_tex.c")
