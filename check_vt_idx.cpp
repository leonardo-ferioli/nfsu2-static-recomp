#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <stdint.h>

typedef HRESULT (__stdcall *CreateTextureFn_t)(
    IDirect3DDevice9* This, UINT Width, UINT Height, UINT Levels,
    DWORD Usage, D3DFORMAT Format, D3DPOOL Pool,
    IDirect3DTexture9** ppTexture, HANDLE* pSharedHandle
);
CreateTextureFn_t orig = NULL;
bool hookCalled = false;

HRESULT __stdcall MyHook(
    IDirect3DDevice9* This, UINT Width, UINT Height, UINT Levels,
    DWORD Usage, D3DFORMAT Format, D3DPOOL Pool,
    IDirect3DTexture9** ppTexture, HANDLE* pSharedHandle
) {
    hookCalled = true;
    printf("MyHook CALLED! %ux%u pool=%d\n", Width, Height, Pool);
    return orig(This, Width, Height, Levels, Usage, Format, Pool, ppTexture, pSharedHandle);
}

int main() {
    typedef HRESULT (WINAPI *D3DCreate9ExFn)(UINT, IDirect3D9Ex**);
    HMODULE hD3D9 = LoadLibraryA("d3d9.dll");
    if (!hD3D9) { printf("Failed to load d3d9.dll\n"); return 1; }
    D3DCreate9ExFn pCreateEx = (D3DCreate9ExFn)GetProcAddress(hD3D9, "Direct3DCreate9Ex");
    if (!pCreateEx) { printf("No Direct3DCreate9Ex\n"); return 1; }

    IDirect3D9Ex* d3dEx = NULL;
    HRESULT hr = pCreateEx(D3D_SDK_VERSION, &d3dEx);
    printf("Direct3DCreate9Ex: hr=0x%08X\n", (uint32_t)hr);

    HWND hwnd = CreateWindowExA(0, "STATIC", "test", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, NULL, NULL, NULL, NULL);

    D3DPRESENT_PARAMETERS pp;
    memset(&pp, 0, sizeof(pp));
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = hwnd;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferWidth = 640;
    pp.BackBufferHeight = 480;

    IDirect3DDevice9Ex* devEx = NULL;
    hr = d3dEx->CreateDeviceEx(0, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, NULL, &devEx);
    printf("CreateDeviceEx: hr=0x%08X, dev=%p\n", (uint32_t)hr, devEx);

    if (devEx) {
        void** vt = *(void***)devEx;
        printf("dev vtable = %p, vt[23] = %p\n", vt, vt[23]);

        DWORD oldProt = 0;
        BOOL vp1 = VirtualProtect(&vt[23], sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProt);
        printf("VirtualProtect to RW: %d, oldProt=0x%lX\n", vp1, oldProt);
        orig = (CreateTextureFn_t)vt[23];
        vt[23] = (void*)MyHook;
        BOOL vp2 = VirtualProtect(&vt[23], sizeof(void*), oldProt, &oldProt);
        printf("VirtualProtect restore: %d, new vt[23]=%p\n", vp2, vt[23]);

        IDirect3DTexture9* tex = NULL;
        printf("Calling CreateTexture directly via C++ method...\n");
        hr = devEx->CreateTexture(64, 64, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex, NULL);
        printf("CreateTexture returned hr=0x%08X, hookCalled=%d\n", (uint32_t)hr, hookCalled);
    }
    return 0;
}
