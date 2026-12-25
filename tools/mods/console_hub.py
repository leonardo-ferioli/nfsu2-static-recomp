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

The loading screen with the pad. The consoles show Loading_Controller.fng while a race loads: the pad drawing (object 0x922A39C4) and
fourteen callouts, CButton_1..14, each with the action on that button for the player's control type (Xbox FUN_000f0490 -> FUN_000dc8b0,
FUN_000c2490). The PC build carries that package too (GLOBALB, loaded at boot) but never shows it: it shows PC_Loading.fng, its keyboard
legend, and names it by one string in every place (push, is-active, pop, which-is-up, its resources). So the console profiles swap the
name: every instruction that names "PC_Loading.fng" (all are PUSH imm32) takes the name from the mod variable console_hub_loading_screen,
which the module points at the console's screen; with the PC profile it stays the original. (They are immediates of the instructions, so
the spec lists them as immediates: as address operands, which are for memory operands, the generator left them as they were, without a
word, and the PC's screen kept showing.) What fills the screen is the module's, through the
front end's own helpers, named here (fn_console_hub_*): is a package up, find an object or a text object of a package by name, show, hide,
set a text's language key, set an object's texture. All are the PC twins of the Xbox helpers the console code uses, found by their bytes.

The PC's own help bar. The screens are the same on the three builds and carry the consoles' button bar ("$JOY_EVENT_FENG_HELP$ Help"),
but the PC's classes also open UI_PC_Help_Bar.fng (its mouse buttons, "Continue", "Quit Game"), which is drawn over that bar, and ask it
what a button press means. With a console's set in force the module leaves the bar's objects out of the front end's drawing and of its clicks
(mods_console_hub.cpp, do_without); it neither refuses the package, nor hides its objects, nor moves them (all three were tried: the
first crashed the game, the second left the keyboard's Enter dead in the quick race's options, the third did not hold).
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


LOADING_IS_UP_THEN_POP = "68 ?? ?? ?? ?? E8 ?? ?? ?? ?? 83 C4 04 84 C0 74 0B 68 ?? ?? ?? ?? E8"   # FUN_004a9310, PC_Loading's pop
HIDE = "8B 44 24 04 85 C0 74 3C 8B 0D ?? ?? ?? ?? 85 C9 75 06 F6 40 1C 01 75 07 81 48 1C 01 00 40 00"
SHOW = "8B 44 24 04 85 C0 74 49 8B 0D ?? ?? ?? ?? 85 C9 75 06 F6 40 1C 01 74 0F 8B 48 1C 83 E1 FE 81 C9 00 00 40 00"
# FUN_004a8480: find object (by package name), show it, find its text object, set the text's language key; on the object 0x3c44a2c.
OBJECT_AND_TEXT = "8B 46 04 68 2C 4A C4 03 50 E8 ?? ?? ?? ?? 50 E8 ?? ?? ?? ?? 8B 4F 08 8B 46 04 83 C4 0C 51 68 2C 4A C4 03 50 E8 ?? ?? ?? ?? 83 C4 08 50 E8"
PC_LOADING = b"PC_Loading.fng\0"
# The PC's loading screen over the world. The boot's own (loading_boot.fng) is left alone: the game shows it by its record in the screen
# table (0x7f7f18), not by these names, and only pops it by name (FUN_0057ff10, which then pushes PC_Loading.fng, so the console's);
# naming the console's screen there left the boot's screen up for good.
OTHER_LOADING = [(b"HUD_World_Loading.fng", "console_hub_loading_world")]
# FUN_0051c860: the visitor a package's load runs over its objects (vtable 0x79ab8c, from 0x54e55d): hides every object flagged 0x40, the
# objects only the consoles show (the bars of their screens: the main menu's player name, cash and Help, ...). ret 4.
# The PC's text drawing (FUN_0051c1xx, this = the string's render object in ebx, the text pointer in ebp) at a $token$: `JE`, then
# `MOV ecx,[esp+0x14]; PUSH ecx; PUSH ebp; CALL skip-token` (FUN_0050bac0). The consoles look the token's icon up, draw it as a quad and
# move the pen by its width before skipping (Xbox FUN_00139eae, its icon quad FUN_00128f80); the PC only skips.
TOKEN_SKIP = "74 1A 8B 4C 24 14 51 55 E8 ?? ?? ?? ?? 83 C4 08 8B E8 C6 44 24 54 01"
# FUN_0050bb10: a $token$'s icon (its texture's info, +0x44 width, +0x46 height), or 0. ret 4.
TOKEN_LOOKUP = "55 8B EC 83 E4 F8 81 EC 00 01 00 00 8B 4D 08 56 33 C0 66 83 39 24"
# FUN_0051bfc0: a glyph's quad; its CALL FUN_00519fc0 (add a quad to a render list; thiscall, 12 arguments, returns the quad, whose +0x90
# is a texture that replaces the font's) is at +0x139.
GLYPH_QUAD = "83 EC 1C 8B 54 24 20 0F B7 42 04 56 8B 71 08"
# FUN_0057fb00: the load of GLOBAL\\GLOBALA.BUN: PUSH 0,0,0,1, name; CALL open-as-resource-file (FUN_0057cef0, cdecl, 5 arguments); the
# file's load (FUN_0057bd70, thiscall, 2 arguments); then while [pending] CALL serve (FUN_0057ef60). The hub's own bundle goes in right
# after it, from the module's own memory through the chunk loader (mods_console_hub.cpp, load_globala).
LOAD_GLOBALA = "6A 00 6A 00 6A 00 6A 01 68 ?? ?? ?? ?? E8 ?? ?? ?? ?? 83 C4 14 6A 00 6A 00 8B C8 E8 ?? ?? ?? ?? A1 ?? ?? ?? ?? 85 C0 74 15"
# FUN_00577ab0: load the chunks of a bundle in memory (cdecl: data, size): each chunk, first to last, goes to its loader (FUN_00570d70,
# the handler's +8). The hub's bundle is handed to it straight from memory of the module's own, so it takes nothing from the game's pools.
# Its twin right after it, FUN_00577b10 (`SUB ESP,0x100`, last chunk to first, the handler's +0xc), UNLOADS them: called on a bundle that
# was never loaded it crashed in the texture pack's unloader.
LOAD_CHUNKS = "8B 44 24 08 56 8B 74 24 08 57 8D 3C 06 3B F7 73 22 E8 ?? ?? ?? ?? 56 E8"
LOAD_ONE_CHUNK = "57 8B 7C 24 08 8B 07 85 C0 75 07 B8 01 00 00 00 5F C3 50 E8 ?? ?? ?? ?? 83 C4 04 85 C0 74 0B 8B 40 08 57 FF D0"
CONSOLE_ONLY_HIDER = "8B 54 24 04 F6 42 1C 40 74 22 52 E8"
# Titles the PC's code names where a console's names another (a language key, PUSH imm32), from the comparison of the three executables
# (console_recomp, out of the repository). Each is a mod variable the module sets to the key of the front end in force; the keys are all
# in the PC's language files. (variable, the PC's key, the bytes from the PUSH on, how many places have them, which one.)
#   the title screen, FUN_004a90f0: after TITLE_SCREEN_START_PROMPT the PC sets TITLE_SCREEN_START_PROMPT_PC ("Press Enter Key") on the
#     same text; the Xbox, TITLE_SCREEN_START_PROMPT_XBOX; the PlayStation 2 leaves the first;
#   the options menu, FUN_004b6230: OPT_DISPLAY with the icon 0x8A006328, which the consoles title OPT_VIDEO. The pause's options
#     (FUN_004c3000, further on) push the same pair with the same bytes around; the consoles have no such entry there and it is left;
#   the two players' screen, FUN_004b2890: PLAYER_ONE / PLAYER_TWO_PRESS_START, which the PlayStation 2 names with _PS2.
MENU_TEXTS = [
    ("console_hub_text_title_prompt", 0x1F182080, "68 80 20 18 1F 68 ?? ?? ?? ?? E8", 1, 0),
    ("console_hub_text_options_display", 0x4204D527, "68 27 D5 04 42 68 28 63 00 8A", 2, 0),
    ("console_hub_text_player_one", 0xFC6731A6, "68 A6 31 67 FC EB 05 68 1E BC C4 5B", 1, 0),
    ("console_hub_text_player_two", 0x5BC4BC1E, "68 1E BC C4 5B E8 ?? ?? ?? ?? 50 68", 1, 0),
]
# FUN_0051bb70: the front end's record of a loaded package, by name (thiscall on its list at 0x8637b0, the name; ret 4): the name's last
# path part is hashed (FUN_00505450) and the list walked for a 0x00030203 chunk whose PkHd name hashes alike, or a 0x00030210 one with
# that hash; the one found moves to the list's front. Every use of a screen by name starts here (59 call sites). The module only calls
# it.
FIND_PACKAGE = "53 56 8B 74 24 0C 57 56 8B F9 E8 ?? ?? ?? ?? 03 C6 83 C4 04 3B C6 74 0D 80 38 5C 74"
# FUN_0051bc40: the game fetches a package to load it (thiscall on the same list, the name; ret 4): the record of that name
# (FUN_0051bb70), and its package: a 0x00030203 chunk's is in the chunk (the record's +0xc), a 0x00030210 one's is unpacked now into the
# game's heap. Called by the front end's library alone, through a table, each time a screen is pushed. Hooked: this is where a console's
# package comes in, in the game's own record of that name (mods_console_hub.cpp, fetch_package).
FETCH_PACKAGE = "8B 44 24 04 56 50 E8 ?? ?? ?? ?? 8B F0 85 F6 74 40 8B 46 10 8B 08 81 F9 03 02 03 00 75 07 8B 46 0C 5E C2 04 00"
# FUN_0051bb30: the record that holds a chunk (thiscall on the same list, the chunk; ret 4), asked by FUN_00542530 alone, when the game
# unloads the chunk's file. Hooked: a record that holds a console's chunk takes its own back first (record_of_chunk).
RECORD_OF_CHUNK = "8B 41 04 85 C0 8D 51 04 74 05 83 C0 FC EB 02 33 C0 56 8B 74 24 08 85 D2 74 05 8D 4A FC EB 02 33 C9 3B C1 74 15 39 70 10 74 12"

# FUN_00537b80 and FUN_00537c00 (cdecl, the package's name, an object's id first): print a text into a text object (a format and one
# argument), and run an object's script by its name (and 1). They differ in what follows the same lookup. The module only calls them.
PRINT_TEXT = "56 8B 74 24 08 85 F6 57 8B 7C 24 10 74 19 56 E8 ?? ?? ?? ?? 83 C4 04 85 C0 74 0C 57 8B C8 E8 ?? ?? ?? ?? 85 C0 75 17 A1 ?? ?? ?? ?? 85 C0 74 2A 8B 48 08 56 57 E8 ?? ?? ?? ?? 85 C0 74 1C 83 78 18 02 75 16 8B 54 24 14"
RUN_SCRIPT = "56 8B 74 24 08 85 F6 57 8B 7C 24 10 74 19 56 E8 ?? ?? ?? ?? 83 C4 04 85 C0 74 0C 57 8B C8 E8 ?? ?? ?? ?? 85 C0 75 17 A1 ?? ?? ?? ?? 85 C0 74 0C 8B 48 08 56 57 E8 ?? ?? ?? ?? EB 02 33 C0 8B 4C 24 18 8B 54 24 14 51 52 50 E8"
# FUN_0051cf70, the script by its name (it hashes it); RUN_SCRIPT's twin FUN_00537c60 calls FUN_0051cfe0 instead, by the hash.
SCRIPT_BY_NAME = "57 8B 7C 24 08 85 FF 74 56 55 56 8B 77 4C 85 F6 74 4B 8B 6C 24 14 55 E8"

# FUN_005370a0 (thiscall, the object, a number; ret 8): draws one object of the front end; the four kinds' own functions are called from here
# alone. Hooked: the objects of the PC's a console's screen does without are not drawn.
DRAW_OBJECT = "8B 44 24 04 56 57 8B F9 83 78 18 07 75 07 81 48 1C 00 00 00 02 8B 35"
# FUN_0051d9f0 (cdecl, the object, room for a rectangle; al = 0 when it takes up nothing): asked by the test of a click (FUN_0052d020, which the
# widescreen fix hooks). Hooked: the same objects take up nothing, so they are not clicked.
OBJECT_RECTANGLE = "83 EC 18 53 55 8B 6C 24 24 85 ED 57 75 09 5F 5D 32 C0 5B 83 C4 18 C3 8B 45 18"

# The PC's own table of controls: FUN_00571ad0 looks an action's id up by its name (pairs of id and name at its operand - 4), FUN_00572120 finds an
# action's record (their count, then the records of 0x20 bytes).
EVENT_BY_NAME = "56 57 8B 7C 24 0C 33 F6 EB 06 8D 9B 00 00 00 00 8B 04 F5 ?? ?? ?? ?? 57 50 E8"
EVENT_RECORD = "8B 44 24 0C 8B 4C 24 08 53 55 56 57 50 51 E8 ?? ?? ?? ?? 8B 2D ?? ?? ?? ?? 83 C4 08 33 DB 85 ED 8B F8 7E 42 8B 74 24 14 B8"
# FUN_005b8250 (thiscall on an input device, an axis' offset, its direction; ret 8): the options give the axis to the action being assigned
# (the device's +0x33c). It ends by clearing the "waiting for a control" byte.
TAKE_AXIS = "8B 54 24 04 53 56 57 8D B9 44 03 00 00 33 DB 33 C0 8B F7 3B 16 75 07 88 9C 08 64 03 00 00 40 83 C6 04 83 F8 04 7C EC"
# The first of the six input devices, as the function that puts a profile's controls into them loads it (FUN_005b9570, mov ebp).
DEVICES = "BD 40 4C 87 00"


def rdata_address(text):
    """The address of a NUL-terminated string in the exported read-only data (it must be there once)."""
    data = (ROOT / "export/memory_783000.bin").read_bytes()
    found = [i for i in range(len(data)) if data.startswith(text + b"\0", i) and (i == 0 or data[i - 1] == 0)]
    if len(found) != 1:
        raise ValueError(f"{text!r} is in .rdata {len(found)} times")
    return 0x783000 + found[0]


def rdata_string(address):
    """The NUL-terminated bytes at an address of the exported read-only data."""
    data = (ROOT / "export/memory_783000.bin").read_bytes()
    start = address - 0x783000
    if not 0 <= start < len(data):
        raise ValueError(f"{address:#x} is not in .rdata")
    return data[start: data.index(b"\0", start) + 1]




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

    # The loading screen: its name, and the front end's helpers.
    def pushed(site):
        return int.from_bytes(P.text()[site - P.TEXT_BASE + 1: site - P.TEXT_BASE + 5], "little")
    # The same "is it up, then pop it" exists for other screens: the one is PC_Loading's, by the string both pushes name.
    pops = [site for site in P.find_all(LOADING_IS_UP_THEN_POP)
            if pushed(site) == pushed(site + 17) and rdata_string(pushed(site)) == PC_LOADING]
    if len(pops) != 1:
        raise ValueError(f"PC_Loading.fng's pop is not found once: {[hex(site) for site in pops]}")
    pop = pops[0]
    name = pushed(pop)
    def pushes_of(address, what):
        """The PUSH imm32 instructions that name the string at `address` (the operand's byte). The same four bytes inside another
        instruction are not a use of the name."""
        found = [byte for byte in P.find_all(" ".join(f"{b:02X}" for b in address.to_bytes(4, "little")))
                 if P.text()[byte - 1 - P.TEXT_BASE] == 0x68 and s.instruction_of(byte) == byte - 1]
        if not found:
            raise ValueError(f"{what} is not named by any PUSH")
        return found
    sites = pushes_of(name, "PC_Loading.fng")
    for byte in sites:
        s.immediate(byte, "console_hub_loading_screen", "the loading screen's name")
    # The consoles show their loading screen for every load; the PC has another of its own over the world (HUD_World_Loading.fng). Each
    # PUSH naming it names the console's screen as well.
    for other, var in OTHER_LOADING:
        for byte in pushes_of(rdata_address(other), other.decode()):
            s.immediate(byte, var, f"{other.decode()}'s name, which the module sets to the console's screen")
    s.named_address("fn_console_hub_screen_up", call_target(pop + 5))
    s.named_address("fn_console_hub_hide", P.get(HIDE, count=1))
    s.named_address("fn_console_hub_show", P.get(SHOW, count=1))
    labels = P.get(OBJECT_AND_TEXT, count=1)
    s.named_address("fn_console_hub_find_object", call_target(labels + 9))
    if call_target(labels + 15) != P.get(SHOW, count=1):
        raise ValueError("the object-and-text code does not show what it finds with the show helper")
    s.named_address("fn_console_hub_find_text", call_target(labels + 36))
    s.named_address("fn_console_hub_set_text_key", call_target(labels + 45))
    s.named_address("fn_console_hub_set_texture", call_target(STATE3_TARGETS[0] + 11))
    s.function_hook("console_hub_console_only_objects", P.get(CONSOLE_ONLY_HIDER, count=1), 4)
    s.function_hook("console_hub_draw_object", P.get(DRAW_OBJECT, count=1), 8)
    s.function_hook("console_hub_object_rectangle", P.get(OBJECT_RECTANGLE, count=1), 0)
    s.hook("console_hub_token_draw", P.get(TOKEN_SKIP, count=1) + 2, mode="before")
    globala = P.get(LOAD_GLOBALA, count=1)
    if rdata_string(pushed(globala + 8)) != b"GLOBAL\\GLOBALA.BUN\0":
        raise ValueError(f"{globala:#x} does not load GLOBAL\\GLOBALA.BUN")
    s.function_hook("console_hub_load_globala", globala, 0)
    for var, key, pattern, places, which in MENU_TEXTS:
        site = P.get(pattern, count=places, index=which)
        if int.from_bytes(P.text()[site + 1 - P.TEXT_BASE: site + 5 - P.TEXT_BASE], "little") != key:
            raise ValueError(f"{site:#x} does not push {key:#x}")
        s.immediate(site + 1, var, "a title the consoles name otherwise")
    find_package = P.get(FIND_PACKAGE, count=1)
    fetch_package = P.get(FETCH_PACKAGE, count=1)
    if call_target(fetch_package + 6) != find_package:
        raise ValueError(f"{fetch_package:#x} does not start by finding the package's record")
    s.named_address("fn_console_hub_find_package", find_package)
    s.function_hook("console_hub_fetch_package", fetch_package, 4)
    s.function_hook("console_hub_record_of_chunk", P.get(RECORD_OF_CHUNK, count=1), 4)
    load_chunks = P.get(LOAD_CHUNKS, count=1)
    if call_target(load_chunks + 23) != P.get(LOAD_ONE_CHUNK, count=1):
        raise ValueError(f"{load_chunks:#x} does not hand each chunk to the chunk loader (the handler's +8)")
    s.named_address("fn_console_hub_load_chunks", load_chunks)
    s.named_address("fn_console_hub_print_text", P.get(PRINT_TEXT, count=1))
    by_name = P.get(SCRIPT_BY_NAME, count=1)
    runners = [site for site in P.find_all(RUN_SCRIPT) if call_target(site + len(RUN_SCRIPT.split()) - 1) == by_name]
    if len(runners) != 1:
        raise ValueError(f"the function that runs a script by its name is not found once: {[hex(site) for site in runners]}")
    s.named_address("fn_console_hub_run_script", runners[0])
    def operand(address):
        at = address - P.TEXT_BASE
        return int.from_bytes(P.text()[at: at + 4], "little")
    s.named_address("console_hub_event_names", operand(P.get(EVENT_BY_NAME, count=1) + 19) - 4)
    record = P.get(EVENT_RECORD, count=1)
    s.named_address("console_hub_event_count", operand(record + 21))
    s.named_address("console_hub_event_records", operand(record + 41))
    s.named_address("fn_console_hub_take_axis", P.get(TAKE_AXIS, count=1))
    s.named_address("console_hub_taking_control", operand(P.get(TAKE_AXIS, count=1) + 0x5D))
    devices = {operand(site + 1) for site in P.find_all(DEVICES)}
    if len(devices) != 1:
        raise ValueError("the input devices are not found")
    s.named_address("console_hub_devices", devices.pop())
    s.named_address("fn_console_hub_token_icon", P.get(TOKEN_LOOKUP, count=1))
    s.named_address("fn_console_hub_add_quad", call_target(P.get(GLYPH_QUAD, count=1) + 0x139))
    return s


def main():
    s = build()
    spec = {"vars": [{"name": k, "default": v} for k, v in s.vars.items()], "immediates": s.immediates, "addresses": s.addresses,
            "nops": s.nops, "hooks": s.hooks, "data": s.data, "retargets": s.retargets, "force_jumps": s.force_jumps}
    out = ROOT / "mods/console_hub_spec.json"
    out.write_text(json.dumps(spec, indent=1) + "\n")
    print(f"{len(s.hooks)} hooks at {', '.join(hex(h['begin']) for h in s.hooks)}, language at {s.vars['console_hub_language_global']:#x}, "
          f"loading screen name at {len(s.immediates)} sites, helpers {', '.join(f'{d['name']}={d['address']:#x}' for d in s.data)} -> {out}")


if __name__ == "__main__":
    main()
