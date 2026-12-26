with open("data game (pc)/ps_active.bin", "rb") as f:
    ps = f.read()

# Let's use d3dcompiler or disassembler
import ctypes

try:
    d3dcompiler = ctypes.windll.d3dcompiler_47
except:
    try:
        d3dcompiler = ctypes.windll.LoadLibrary("D3DCompiler_47.dll")
    except:
        d3dcompiler = None

if d3dcompiler:
    pDisasm = ctypes.c_void_p()
    # D3DDisassemble(LPCVOID pSrcData, SIZE_T SrcDataSize, UINT Flags, LPCSTR szComments, ID3DBlob** ppDisassembly)
    hr = d3dcompiler.D3DDisassemble(ps, len(ps), 0, None, ctypes.byref(pDisasm))
    if hr == 0 and pDisasm:
        # ID3DBlob: vtable: 0: QueryInterface, 1: AddRef, 2: Release, 3: GetBufferPointer, 4: GetBufferSize
        blob = pDisasm.value
        vt = ctypes.cast(blob, ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents
        fn_get_ptr = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_void_p)(vt[3])
        text_ptr = fn_get_ptr(blob)
        print("D3DDisassemble output:")
        print(ctypes.string_at(text_ptr).decode("ascii", errors="ignore"))
    else:
        print("D3DDisassemble failed hr:", hex(hr))
else:
    print("d3dcompiler not loaded")
