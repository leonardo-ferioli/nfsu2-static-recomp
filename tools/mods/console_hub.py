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

The icons of the texts' $event$ tokens (help bars and the like). The text renderer's token function (FUN_0050bb10, the Xbox's
FUN_001183e0) copies the name between the dollars, gives ICON_SPACER its blank and asks the input records for the rest:

    8d 84 24 88 00 00 00   lea eax, [esp+0x88]     ; the event's name, in ASCII
    57                     push edi                ; the port
    50                     push eax
    e8 ..                  call 0x572190           ; the event's record -> its icon (+0x18), which on the PC is always 0
    83 c4 08               add esp, 8              ; <- hook: [esp] the name, eax the icon
    6a 00 6a 01 50 e8 ..   push 0; push 1; push eax; call 0x4901d0   ; draw the icon inline

The hook runs only for a real token (the spacer and a text with no token jump past it) and puts the console's icon in eax. The Xbox
swaps some icons by language, so the hook also reads the game's language: the variable its getter returns (FUN_004ff970,
`mov eax, [0x7f70d0]; ret`), found as the call whose result goes straight to the language-name function (FUN_004ff640) and kept in
the mod variable console_hub_language_global.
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


TOKEN_ICON = "8D 84 24 88 00 00 00 57 50 E8 ?? ?? ?? ?? 83 C4 08 6A 00 6A 01 50 E8"   # the add esp, 8 is 14 bytes in
LANGUAGE_NAME = "8B 54 24 04 33 C0 B9 ?? ?? ?? ?? EB 03 8D 49 00 39 11 74 12"          # FUN_004ff640: language id -> name
CALL_THEN_PUSH_THEN_CALL = "E8 ?? ?? ?? ?? 50 E8"


def call_target(site):
    return (site + 5 + int.from_bytes(P.text()[site - P.TEXT_BASE + 1: site - P.TEXT_BASE + 5], "little", signed=True)) & 0xFFFFFFFF


def language_global():
    """The address of the game's language id: what the function whose result is handed to the language-name function reads."""
    name_function = P.get(LANGUAGE_NAME, count=1)
    getters = {call_target(site) for site in P.find_all(CALL_THEN_PUSH_THEN_CALL) if call_target(site + 6) == name_function}
    found = set()
    for getter in getters:
        body = P.text()[getter - P.TEXT_BASE: getter - P.TEXT_BASE + 6]
        if body[0] == 0xA1 and body[5] == 0xC3:   # mov eax, [address]; ret
            found.add(int.from_bytes(body[1:5], "little"))
    if len(found) != 1:
        raise ValueError(f"the language getter is not found once: {sorted(hex(a) for a in found)}")
    return found.pop()


def build():
    s = Spec()
    found = P.find_all(STATE3_ONLY)
    missing = [hex(a) for a in STATE3_TARGETS if a not in found]
    if missing:
        raise ValueError(f"the engage widget's state-3 code is not where expected: {missing} (pattern found at {[hex(a) for a in found]})")
    sites = [a + 11 for a in STATE3_TARGETS] + [P.get(STATES_2_AND_3, count=1) + 12]
    for number, site in enumerate(sites, start=1):
        s.hook(f"console_hub_engage_icon_{number}", site, mode="before")
    s.hook("console_hub_help_glyph", P.get(TOKEN_ICON, count=1) + 14, mode="before")
    s.var("console_hub_language_global", language_global())
    return s


def main():
    s = build()
    spec = {"vars": [{"name": k, "default": v} for k, v in s.vars.items()], "immediates": s.immediates, "addresses": s.addresses,
            "nops": s.nops, "hooks": s.hooks, "data": s.data, "retargets": s.retargets, "force_jumps": s.force_jumps}
    out = ROOT / "mods/console_hub_spec.json"
    out.write_text(json.dumps(spec, indent=1) + "\n")
    print(f"{len(s.hooks)} hooks at {', '.join(hex(h['begin']) for h in s.hooks)}, language at {s.vars['console_hub_language_global']:#x} -> {out}")


if __name__ == "__main__":
    main()
