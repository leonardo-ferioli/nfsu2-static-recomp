"""Patch point of the frame pacing ([launcher] frame_wait in the 64-bit launcher) against this executable.

    python tools/mods/pacing.py        ->  mods/pacing_spec.json

What the game does (SPEED2.EXE v1.2): at the end of a frame it computes the time left until the frame's deadline, `remaining` in
seconds (a float at [esp+8]), and waits for it by reading QueryPerformanceCounter over and over (its tick reader 0x43bdf0 and
the difference 0x43be20, in a loop that does nothing else), then adds `remaining` to the frame's elapsed time ([esp+0x14]):

    57eb4e  push ebx ; call ticks ; fld [esp+0Ch] ; fmul [scale] ; mov ebx,eax ; fstp [esp+10h]
    57eb64  call ticks ; push eax ; push ebx ; call elapsed ; fcomp [esp+18h] ; add esp,8 ; fnstsw ax ; test ah,5 ; jnp 57eb64
    57eb7e  fld [esp+0Ch] ; pop ebx ; fadd [esp+14h] ; fstp [esp+14h]
    57eb8b  ...

That loop keeps one core busy for the whole wait (about 30,000 calls per frame in the menus). The hook `frame_wait` replaces the
range 57eb4e..57eb8b: a host wait of `remaining` seconds that sleeps most of it, then the same addition. With no handler
installed the game's loop runs unchanged.
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pattern as P  # noqa: E402
from widescreen import Spec, ROOT  # noqa: E402


def build():
    s = Spec()
    begin = P.get("53 E8 ? ? ? ? D9 44 24 0C D8 0D ? ? ? ? 8B D8 D9 5C 24 10 E8 ? ? ? ? 50 53 E8 ? ? ? ? D8 5C 24 18 83 C4 08 "
                  "DF E0 F6 C4 05 7B E6 D9 44 24 0C 5B D8 44 24 14 D9 5C 24 14", count=1)
    end = begin + 0x3D   # the instruction after `fstp [esp+14h]`
    s.hook("frame_wait", begin, end, "replace")
    s.data_pointer("frame_wait_scale", begin + 12)   # the float `remaining` is multiplied by to compare with the tick difference
    return s


def main():
    s = build()
    spec = {"vars": [{"name": k, "default": v} for k, v in s.vars.items()], "immediates": s.immediates, "addresses": s.addresses,
            "nops": s.nops, "hooks": s.hooks, "data": s.data, "retargets": s.retargets, "force_jumps": s.force_jumps}
    out = ROOT / "mods/pacing_spec.json"
    out.write_text(json.dumps(spec, indent=1) + "\n")
    print(f"{len(s.hooks)} hooks, {len(s.data)} data pointers -> {out}")


if __name__ == "__main__":
    main()
