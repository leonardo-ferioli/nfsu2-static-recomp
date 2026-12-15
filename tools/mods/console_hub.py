"""Patch points of the console hub module (modules/console_hub) against this executable.

    python tools/mods/console_hub.py        ->  mods/console_hub_spec.json

The street HUD's engage / SMS widget (modules/console_hub/DETAILS.md). The game has three of them that show a d-pad on the consoles, each a
state machine on the widget's first byte; in state 3 the Xbox build sets the icon object's texture to 3RDPERSON_DPAD_XBOX (or _LEFT), and
this PC build sets it to ENGAGE_PHONE_ICON instead. In all three the code is the same:

    8b 46 08         mov eax, [esi+8]          ; the widget's objects (esi is the widget)
    8b 08            mov ecx, [eax]            ; the icon object
   (53               push ebx)                 ; only the third, which shares this code between states 2 and 3
    68 67 07 ff 6f   push 0x6fff0767           ; ENGAGE_PHONE_ICON
    51               push ecx
    e8 ..            call 0x50c990             ; set the object's texture

so one hook, before the call, sees the widget in esi, its state in byte [esi], the object at [esp] and the texture at [esp+4]: when the
state is 3 and the profile is a console's, the console's d-pad goes in place of the phone. Sites: the calls at 0x4c8c70 and 0x4c8ea9
(state 3 only) and 0x4abb19 (states 2 and 3). With no handler installed nothing changes.
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pattern as P  # noqa: E402
from widescreen import Spec, ROOT  # noqa: E402

STATE3_ONLY = "8B 46 08 8B 08 68 67 07 FF 6F 51 E8"        # the call is 11 bytes in
STATES_2_AND_3 = "8B 46 08 8B 08 53 68 67 07 FF 6F 51 E8"  # the call is 12 bytes in


# The same bytes set the phone in state 2 as well, and in the small widget whose Xbox twin never shows a d-pad (FUN_004aba30): the
# pattern matches six places. The two to hook are where the jump tables send state 3 (0x4c8db4 -> 0x4c8c65, 0x4c9010 -> 0x4c8e9e);
# they are named here and the pattern is required to match at exactly those addresses, so a different executable fails loudly.
STATE3_TARGETS = (0x4C8C65, 0x4C8E9E)


def build():
    s = Spec()
    found = P.find_all(STATE3_ONLY)
    missing = [hex(a) for a in STATE3_TARGETS if a not in found]
    if missing:
        raise ValueError(f"the engage widget's state-3 code is not where expected: {missing} (pattern found at {[hex(a) for a in found]})")
    sites = [a + 11 for a in STATE3_TARGETS] + [P.get(STATES_2_AND_3, count=1) + 12]
    for number, site in enumerate(sites, start=1):
        s.hook(f"console_hub_engage_icon_{number}", site, mode="before")
    return s


def main():
    s = build()
    spec = {"vars": [{"name": k, "default": v} for k, v in s.vars.items()], "immediates": s.immediates, "addresses": s.addresses,
            "nops": s.nops, "hooks": s.hooks, "data": s.data, "retargets": s.retargets, "force_jumps": s.force_jumps}
    out = ROOT / "mods/console_hub_spec.json"
    out.write_text(json.dumps(spec, indent=1) + "\n")
    print(f"{len(s.hooks)} hooks at {', '.join(hex(h['begin']) for h in s.hooks)} -> {out}")


if __name__ == "__main__":
    main()
