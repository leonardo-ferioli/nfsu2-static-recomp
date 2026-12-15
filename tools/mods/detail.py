"""Patch points of the optional detail settings ([detail] in launcher.ini) against this executable.

    python tools/mods/detail.py        ->  mods/detail_spec.json

What the game does (SPEED2.EXE v1.2, ScenerySection_AddInstance and the car renderer; the addresses agree with the notes of the
NFSU2 ForceLOD 2 plugin by HellRaven-Mods, which is a separate, unlicensed project: nothing of its code is used here):
  * a scenery instance in the main view is dropped when it covers fewer than 17 pixels (`cmp eax,0x11`);
  * its detailed model (LOD A) is drawn only when it is loaded and its pixel size divided by the model's own size reaches 4.0
    (a float of .rdata read only there), else the coarse model (LOD B): distant scenery switches to the detailed model late;
  * cars and tyres pick their LOD unless the engine's debug overrides (two ints, -1 = off) name one: 0 forces LOD A.
The patch points below let the launcher change those numbers; with the defaults the game is unchanged.
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pattern as P  # noqa: E402
from widescreen import Spec, u32_at, ROOT  # noqa: E402


def build():
    s = Spec()
    # ---- scenery LOD (ScenerySection_AddInstance) -------------------------------------------------------------------------------
    # 5d6694  cmp eax,11h ; jl cull ; mov eax,[edi+30h] ; fld [zero]   (main views: the pixel limit, then the LOD A test)
    cull = P.get("83 F8 11 0F 8C ? ? ? ? 8B 47 30 D9 05", count=1)
    s.var("world_min_pixels", 0x11)
    s.immediates.append({"insn": s.instruction_of(cull), "byte": cull + 2, "value": 0x11, "var": "world_min_pixels",
                         "note": "scenery: fewer pixels than this are not drawn (main views)"})
    # 5d66f2  fidivr dword [esp+0Ch] ; fcomp dword [ratio] ; fnstsw ax ; test ah,1   (pixels / model size must reach the ratio)
    ratio = P.get("DA 7C 24 0C D8 1D ? ? ? ? DF E0 F6 C4 01", count=1) + 6
    s.data_pointer("lod_a_ratio", ratio)
    # ---- cars and tyres: the engine's LOD overrides (-1 = automatic) ----------------------------------------------------------
    # 616795  mov eax,[body] ; cmp eax,-1 ; jz ; mov ecx,eax ; mov [esp+0B8h],ecx ; mov eax,[tyre] ; cmp eax,-1 ; jz
    car = P.get("A1 ? ? ? ? 83 F8 FF 74 09 8B C8 89 8C 24 ? ? ? ? A1 ? ? ? ? 83 F8 FF", count=1)
    s.data_pointer("force_car_lod", car + 1)
    s.data_pointer("force_tire_lod", car + 20)
    # ---- sections drawn per view (0x5e96b0, called by 0x5e99c0 for each view) ----------------------------------------------------
    # The list of scenery sections a view draws comes from the map's visibility data for the camera's position (0x5e00d0): the
    # sections 2600..2699 that are loaded, then the record's own list of loaded sections. Sections the streamer has loaded but the
    # record does not name are not drawn. The hook `visible_sections` runs where the list is complete (EBP = the list of words,
    # ESI = its length, [esp+1Ch] = its capacity) and can append more before the function goes on.
    # 5e98b6  mov eax,[esp+20h] ; mov ecx,[eax+40h] ; cmp dword [ecx+4],1 ; jnz ... ; mov ecx,[esp+10h] ; or ebx,-1
    done = P.get("8B 44 24 20 8B 48 40 83 79 04 01 0F 85 ? ? ? ? 8B 4C 24 10 83 CB FF", count=1)
    s.hook("visible_sections", done, mode="before")
    # ---- the views' instance lists (ScenerySection_AddInstance 0x5d6570) -------------------------------------------------------------
    # An instance that passed culling and LOD is appended to its view's list (view+0x4c = the next free entry, view+0x50 = the end),
    # in one of two places; when the list is full it is dropped (jnc to the function's exit). The hooks `instance_slot_a/b` run on
    # the compare (EAX = next free, ECX = the view) for the streamer trace's counts.
    # 5d674b  mov eax,[ecx+4Ch] ; cmp eax,[ecx+50h] ; jnc exit ; lea edx,[eax+0Ch] ; mov [ecx+4Ch],edx
    slot_a = P.get("8B 41 4C 3B 41 50 0F 83 ? ? ? ? 8D 50 0C 89 51 4C 8B 4D 10", count=1)
    s.hook("instance_slot_a", slot_a + 3, mode="before")
    # 5d67b1  mov eax,[ecx+4Ch] ; cmp eax,[ecx+50h] ; mov [esp+0Ch],eax ; jnc exit
    slot_b = P.get("8B 41 4C 3B 41 50 89 44 24 0C 0F 83", count=1)
    s.hook("instance_slot_b", slot_b + 3, mode="before")
    # ---- where ScenerySection_AddInstance drops an instance (NFSU2_STREAM_TRACE counts only) -------------------------------------
    # Offsets from the function's start (0x5d6570, the pixel limit's compare is at +0x124), each a point an instance reaches only if it
    # passed the tests before it: entry; past the section's visibility bits (+0x4c); past the view's frustum and the 1-pixel limit
    # (+0xe3); past the main views' pixel limit (+0x12d, EAX = [EDI+0x30] the detailed model about to be read); LOD A taken (+0x1a5);
    # a model chosen (+0x1ca, EBX = the model or 0).
    entry = cull - 0x124
    # 5d65b0  test byte [edx+edi],bl ; jnz exit   (the section's precomputed visibility bits hide the instance from this view)
    # The flag world_ignore_visibility_bits skips that jnz: every instance of a drawn section goes on to the frustum and size tests.
    s.nop(entry + 0x43, "world_ignore_visibility_bits")
    # The view frustum test (0x48ac60 -> 0x5bc300: 0 outside, 1 crossing a plane, 2 inside) runs on a section's box (0x5d6a2e, then
    # mov edx,[esp+14h] ; mov bl,al) and on an instance's box (0x5d661c, then test eax,eax). The hooks `frustum_section` and
    # `frustum_instance` run right after each call and can turn "outside" into "crossing" (a diagnostic: NFSU2_NO_FRUSTUM=1).
    s.hook("frustum_section", P.get("E8 ? ? ? ? 8B 54 24 14 8A D8 84 DB", count=1) + 5, mode="before")
    s.hook("frustum_instance", entry + 0xb1, mode="before")
    for name, offset in (("funnel_entry", 0), ("funnel_visible", 0x4c), ("funnel_in_view", 0xe3), ("funnel_big_enough", 0x12d),
                         ("funnel_lod_a", 0x1a5), ("funnel_model", 0x1ca)):
        s.hook(name, entry + offset, mode="before")
    return s


def main():
    s = build()
    spec = {"vars": [{"name": k, "default": v} for k, v in s.vars.items()], "immediates": s.immediates, "addresses": s.addresses,
            "nops": s.nops, "hooks": s.hooks, "data": s.data, "retargets": s.retargets, "force_jumps": s.force_jumps}
    out = ROOT / "mods/detail_spec.json"
    out.write_text(json.dumps(spec, indent=1) + "\n")
    print(f"{len(s.immediates)} immediates, {len(s.data)} data addresses -> {out}: " + ", ".join(f"{d['name']}={d['address']:#x}" for d in s.data))


if __name__ == "__main__":
    main()
