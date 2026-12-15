"""Patch points of the full map ([detail] full_map=on in the 64-bit launcher) against this executable.

    python tools/mods/fullmap.py        ->  mods/fullmap_spec.json

A port of the "full map" and "LOD A" parts of NFSU2 ForceLOD 2 by LUCENT (MIT License, https://github.com/Lucent-Mods/NFSU2_ForceLOD2,
commit 75e991ec9f4421dcb00ca52775a01751f32c1dc1; third_party/forcelod2 has the licence, the provenance and the rule tables). The plug-in
patches the running SPEED2.EXE; here every place it writes is found in the original .text (the bytes are checked) and recorded as a patch
point of the translated code. The addresses, the data layouts and the reasons are theirs (docs/full_map.md, docs/lod_a.md,
docs/addresses.md of that repository); mods_fullmap.cpp has the run-time side. With no handler installed and the variables at their
defaults the game is unchanged.

  streamer limits   the wanted list (TrackStreamer+0x29C, 256 entries) and the deferred list (+0x188, 64) have no bound check: their 14 + 4
                    disp32 operands become variables (the lists move to 1024-entry arrays); the stream heap gets 1024 more block nodes
                    after its constructor (hook after the call at 0x5E4ED7); the scenery draw list (0x5E9A35 / 0x5E9A55), the ePoly /
                    FrameMalloc buffers (0x48CD62...) and the replay snapshot buffer (0x57908F / 0x5790AB) get larger.
  slot pools        bNewSlotPool 0x440DF0: the world pools are raised to whole-region counts (hook on its entry, count argument).
  stream everything after BuildWantedList (the call at 0x5E7BEC) every unit of the region is wanted (hook on the next instruction).
  loading screen    after loader step 7 (the call at 0x57FA11) TrackStreamer_BlockUntilLoaded runs; the mesh loader creates vertex
                    buffers at load (the jnz at 0x5CC3BD becomes a jmp).
  drawing           DrawVisibleSections 0x5E99C0 walks a list in a guest buffer (room for 1024 from GetVisibleSectionList, then the
                    extra sections of the rule tables), with a per-section precull choice; the BooBoo map's precull switch (jz at
                    0x5E9B5A) can be skipped.
  LOD A             ScenerySection_AddInstance's LOD block (0x5D6653..0x5D673A): a hook on its second instruction picks LOD A, culls an
                    instance whose LOD A is not in memory, or leaves the game's own branch.
"""
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from widescreen import Spec, ROOT  # noqa: E402


def section_bytes(address, count):
    """Bytes of the exported image at `address` (any exported section)."""
    for f in (ROOT / "export").glob("memory_*.bin"):
        base = int(f.stem.split("_")[1], 16)
        data = f.read_bytes()
        if base <= address and address + count <= base + len(data):
            return data[address - base:address - base + count]
    raise ValueError(f"{address:#x} is not in the exported image")


def expect(address, hex_bytes):
    """The original bytes at `address` must be these (the plug-in's own check before it writes a site)."""
    want = bytes.fromhex(hex_bytes)
    have = section_bytes(address, len(want))
    if have != want:
        raise ValueError(f"{address:#x}: expected {want.hex(' ')}, found {have.hex(' ')}")
    return address


# The wanted list's 14 operands and the deferred list's 4 (instruction, offset of the disp32 in it), as docs/addresses.md lists them.
WANTED = [(0x5D5ECF, 2), (0x5D60AF, 2), (0x5D61A7, 2), (0x5DA945, 2), (0x5DAC78, 3), (0x5DAD3D, 3), (0x5DAEF6, 2), (0x5DF16A, 2),
          (0x5DF18D, 3), (0x5DF5A1, 2), (0x5DF747, 2), (0x5E6276, 2), (0x5E8406, 2), (0x5E84EB, 2)]
DEFERRED = [(0x5DA8FF, 2), (0x5DAC61, 2), (0x5DF13F, 3), (0x5E7CF2, 2)]


def build():
    s = Spec()
    # ---- streamer limits (ForceLOD 2 src/pools.cpp) --------------------------------------------------------------------------------------
    for insn, at in WANTED:
        if struct.unpack_from("<I", section_bytes(insn + at, 4))[0] != 0x29C:
            raise ValueError(f"{insn:#x}: no TrackStreamer+0x29C operand")
        s.immediate(insn + at, "full_map_wanted_offset", "TrackStreamer+0x29C: the wanted list (256 entries -> 1024 of the mod)")
    for insn, at in DEFERRED:
        if struct.unpack_from("<I", section_bytes(insn + at, 4))[0] != 0x188:
            raise ValueError(f"{insn:#x}: no TrackStreamer+0x188 operand")
        s.immediate(insn + at, "full_map_deferred_offset", "TrackStreamer+0x188: the deferred list (64 entries -> 1024 of the mod)")
    # 5e4ed7  call StreamHeap_ctor (0x5e4b70, thiscall, ret 10h, returns this) ; 5e4edc  jmp 5e4ee0   (InitMemoryPool 0x5e4e70)
    expect(0x5E4ED7, "E8 94 FC FF FF EB 02")
    s.hook("full_map_heap_built", 0x5E4EDC, mode="before")
    # 5e9a34  mov eax,876de0h (the scenery draw list's start) ; 5e9a4f  mov dword [ebp+6cch],8832c0h (its end: the BooBoo map follows)
    s.immediate(expect(0x5E9A34, "B8 E0 6D 87 00") + 1, "full_map_draw_list_start", "scenery draw list start")
    s.immediate(expect(0x5E9A4F, "C7 85 CC 06 00 00 C0 32 88 00") + 6, "full_map_draw_list_end", "scenery draw list end")
    # ePoly / FrameMalloc: two buffers of 0x64000 bytes (48cd61 push ; 48cd6b push ; 48cd90 add eax ; 48cd9c mov [82da54h])
    expect(0x48CD61, "68 00 40 06 00 E8")
    expect(0x48CD6B, "68 00 40 06 00")
    expect(0x48CD90, "05 00 40 06 00")
    expect(0x48CD9C, "C7 05 54 DA 82 00 00 40 06 00")
    for byte in (0x48CD62, 0x48CD6C, 0x48CD91, 0x48CDA2):
        s.immediate(byte, "full_map_poly_bytes", "ePoly / FrameMalloc buffer size")
    # replay snapshot: 57908e push 171e8h (allocation) ; 5790a5 mov dword [eax+1e4h],17000h (data size)
    s.immediate(expect(0x57908E, "68 E8 71 01 00") + 1, "full_map_replay_alloc", "replay snapshot allocation")
    s.immediate(expect(0x5790A5, "C7 80 E4 01 00 00 00 70 01 00") + 6, "full_map_replay_size", "replay snapshot data size")
    # streaming pool sizes in KB (.rdata): city, two players, L4RG
    expect(0x79DC54, "60 EA 00 00 F8 A7 00 00 A0 8C 00 00")
    s.named_address("stream_pool_sizes", 0x79DC54)
    # ---- world slot pools (src/fullmap.cpp kPoolGrow) ----------------------------------------------------------------------------------------
    # 440df0  mov eax,[esp+10h] ; mov ecx,[esp+0Ch] ; mov edx,[esp+8]   bNewSlotPool(size, count, name, flags)
    expect(0x440DF0, "8B 44 24 10 8B 4C 24 0C")
    s.hook("full_map_new_slot_pool", 0x440DF0, mode="before")
    # ---- stream in everything (src/lod.cpp BuildWantedHook) ----------------------------------------------------------------------------------
    # 5e7bea  mov ecx,ebp ; call BuildWantedList (0x5e5110) ; 5e7bf1  mov byte [864f74h],1   (SwitchZones, ebp = TheTrackStreamer)
    expect(0x5E7BEA, "8B CD E8 1F D5 FF FF C6 05 74 4F 86 00 01")
    s.hook("full_map_wanted_built", 0x5E7BF1, mode="before")
    s.named_address("fn_add_sections_to_load", s.boundary(0x5DACB0))   # thiscall(ts, int16* units, count, slot), ret 0Ch
    # ---- loading screen (src/fullmap.cpp LoaderStepHook, step 7 of the loader) ----------------------------------------------------------------
    # 57fa0c  mov ecx,81e810h ; call 0x420030 (the streaming traffic cars' step) ; 57fa16  mov al,[865498h]
    expect(0x57FA0C, "B9 10 E8 81 00 E8 1A 06 EA FF A0 98 54 86 00")
    s.hook("full_map_loader_step", 0x57FA16, mode="before")
    s.named_address("fn_block_until_loaded", s.boundary(0x5E79D0))
    # 5cc3ba  cmp dword [eax],4 ; jnz 5cc3d9   (the mesh loader defers CreateVertexBuffer to the first draw while the race runs)
    expect(0x5CC3BA, "83 38 04 75 1A")
    s.force_jump(0x5CC3BD, "full_map_vertex_buffers_at_load")
    # ---- drawing (src/fullmap.cpp DrawVisibleSectionsFull) -------------------------------------------------------------------------------------
    # 5e99d0  push ebx ; push 80h ; lea eax,[esp+14h] ; push eax ; call GetVisibleSectionList (0x5e96b0) ; 5e99e0  mov edi,eax
    expect(0x5E99D0, "53 68 80 00 00 00 8D 44 24 14 50 E8 D0 FC FF FF 8B F8")
    s.hook("full_map_list_buffer", 0x5E99D1, 0x5E99DB, "replace")      # the list goes to a guest buffer with room for 1024
    s.hook("full_map_list_ready", 0x5E99E0, mode="before")             # EAX = the game's count: the extras are appended
    # 5e99f0  movsx eax,word [esp+esi*2+0Ch] ; test eax,eax ...   (the loop over the list, calling 0x5d69b0 per section)
    expect(0x5E99F0, "0F BF 44 74 0C 85 C0")
    s.hook("full_map_list_entry", 0x5E99F0, 0x5E99F5, "replace")
    # 5e9a1d  pop edi ; pop esi ; pop ebx ; add esp,100h ; ret 4   (the loop's end)
    expect(0x5E9A1D, "5F 5E 5B 81 C4 00 01 00 00 C2 04 00")
    s.hook("full_map_list_done", 0x5E9A1D, mode="before")
    # 5e9b54  test [edi+8832c0h],dl ; jz 5e9b5e ; xor bl,bl   (BuildCullLists: precull off for every view in a BooBoo cell)
    expect(0x5E9B54, "84 97 C0 32 88 00 74 02 32 DB")
    s.force_jump(0x5E9B5A, "full_map_booboo_precull")
    # ---- LOD A (src/lod.cpp LodHook) -----------------------------------------------------------------------------------------------------------
    # 5d6653  mov ebx,[ebx+44h] ; 5d6656  test bh,18h ; jnz 5d671a (the reflection branch) ...  5d673a  test ebx,ebx (ebx = the model)
    expect(0x5D6653, "8B 5B 44 F6 C7 18 0F 85 BB 00 00 00")
    s.hook("full_map_lod_a", 0x5D6656, mode="before")
    s.named_address("lod_model_chosen", s.boundary(0x5D673A))
    s.named_address("lod_culled", expect(0x5D69A1, "5F 5E 5B 8B E5 5D C2 0C 00"))
    s.named_address("fn_find_solid", s.boundary(0x48DF90))
    s.named_address("fn_model_set_solid", s.boundary(0x48D780))
    return s


def main():
    s = build()
    spec = {"vars": [{"name": k, "default": v} for k, v in s.vars.items()], "immediates": s.immediates, "addresses": s.addresses,
            "nops": s.nops, "hooks": s.hooks, "data": s.data, "retargets": s.retargets, "force_jumps": s.force_jumps}
    out = ROOT / "mods/fullmap_spec.json"
    out.write_text(json.dumps(spec, indent=1) + "\n")
    print(f"{len(s.immediates)} immediates, {len(s.hooks)} hooks, {len(s.force_jumps)} forced jumps, {len(s.data)} addresses -> {out}")


if __name__ == "__main__":
    main()
