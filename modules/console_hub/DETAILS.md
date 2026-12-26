# Console details that the code chooses, not the files

Some of what makes a console version look like itself is not in its screens or its textures: the console's code picks a texture by platform
at run time. The PC build carries most of those textures too (the race HUD pack holds `3RDPERSON_DPAD_PC`, `..._PS2`, `..._XBOX`, their
`_LEFT` variants and two GameCube ones, on every platform), but its own code picks the PC's or something else. Loading the console's screens
and textures therefore cannot show these details; each one has to be found in the console's code and reproduced at the matching place of
the PC's code, which is the same source compiled for PC.

The way to find one: take a texture only a console's code names (its hash as a constant in default.xbe), decompile the function around it
(tools/ghidra_xbe), then find the PC's twin of that function by the constants both share and compare the branch.

## The Xbox inventory (complete for what the code names)

Every texture whose name says its platform (115 of them across the three builds' packs) was looked for in default.xbe, at any alignment.
Only four are named by the Xbox code: `3RDPERSON_DPAD_XBOX` (three sites), `LOADING_CONTROLLER_XBOX`, `LOADING_CONTROLLER_PS2_` and
`Loading_controller_ps2` (the two functions that pick the pad drawing). The other platform textures it uses are in data: the nineteen
`XBOX_*` button icons in the input records the texts' button tokens are drawn from. And the screens it opens differ from the
PC's by name. So the Xbox details are of three kinds:

| kind | what | PC side | how |
| --- | --- | --- | --- |
| a value at a PC site | the street HUD's d-pad icon | three sites, below | hook: push the console's texture instead |
| data the PC lacks | the texts' button icons (A, B, X, Y...) | the same input records, every icon 0 | hook: the console's icon for the token's event |
| screens the PC never opens | `Loading.fng` + `Loading_Controller.fng`, `UI_OptionsController.fng`, `MU_Main.fng` | `PC_Loading.fng`, `UI_Options_PC_Controller.fng` (+ `PC_JoyPad_Config`, `PC_Keyboard_Config`, `PC_Wheel_Config`), `MU_Main_PC.fng` | the PC executable does not even name them, so their logic is not in it: open the console screen and supply its behaviour from the module |

The Xbox Live screens (`UI_OLX_*`) and the PC's online and LAN ones differ too; online play is not part of this.

## Found so far

### The engage / SMS widget of the street HUD

What the user sees on the Xbox: the d-pad drawn as a cross, idle, and lit with the envelope when a message comes in.

Xbox, `FUN_000e09c0` (and `FUN_000c5970`, its twin), a state machine on the widget's first byte:

| state | Xbox | PC (`FUN_004c8b80`, jump table at 0x4c8db4) |
| --- | --- | --- |
| 2 | `ENGAGE_PHONE_ICON`, animations Pulse / pulse / Blink | the same (0x4c8bad) |
| 3 | **`3RDPERSON_DPAD_XBOX`** (0x718741F7), or **`3RDPERSON_DPAD_XBOX_LEFT`** (0xEA84017E) when the player's control type is 5 or more (steering with the d-pad) | **`ENGAGE_PHONE_ICON`** (0x6FFF0767): `PUSH 0x6fff0767` at **0x4c8c6a**, then `CALL 0x50c990` (set an object's texture) |
| 4 | goes to 3 | goes to 3 (0x4c8b9a) |
| 6 | `ENGAGE_CINGULAR_ICON`, animation static | the same (0x4c8d10) |

There are three such widgets on the Xbox and four on the PC. All five Xbox code sites of `ENGAGE_PHONE_ICON` were looked at: three are
state 2 of the three widgets, and the other two belong to a small function that never shows the d-pad, whose PC twin is `FUN_004aba30`
(two phone sites too), left as it is. The PC sites to hook, each checked against its jump table:

| PC site | PC function, jump table | which state | Xbox twin |
| --- | --- | --- | --- |
| `PUSH 0x6fff0767` at 0x4c8c6a | `FUN_004c8b80`, 0x4c8db4 | 3 | `FUN_000e09c0` |
| `PUSH 0x6fff0767` at 0x4c8ea3 | `FUN_004c8dd0`, 0x4c9010 | 3 | `FUN_000e0bc0` |
| `PUSH 0x6fff0767` at 0x4abb13 | `FUN_004abaf0`, 0x4abe34 | 2 and 3 share it: replace only when the widget's first byte is 3 | `FUN_000c5970` |

The value: `3RDPERSON_DPAD_XBOX` (0x718741F7) while the control type (0–8, control_scheme.hpp) is below 5, `3RDPERSON_DPAD_XBOX_LEFT` (0xEA84017E) from 5 up
(Xbox reads it from the player's settings, `DAT_00406d2c + player * 40`; on the PC the module's own scheme holds it). The
PlayStation 2 one is, by its textures' names, `3rdperson_DPAD_PS2` / `3RDPERSON_DPAD_PS2_LEFT`; its code is MIPS and is not read yet
(MIPS builds a 32-bit constant from two halves, so searching for the hash as one word finds nothing).

### The pad drawing of the loading screen

Xbox `FUN_000dc8b0` sets the texture of object 0x922A39C4 of `Loading_Controller.fng`, by platform:

- PlayStation 2: `Loading_controller_ps2` (0x42226734), or `LOADING_CONTROLLER_PS2_` with the Sony logo (0x07FBF7A5) when a check is
  true; each with its alternate guide lines (0xF00C0AE5 / 0xD8929236) when a byte of the player's settings is set.
- Xbox: by language: French `G/D` (0x87E50855), Italian `S/D` (0x6FD5B8A1), Swedish `V/H` (0x78DF9356), any other `L/R`
  (0x86736C80); each with its alternate guide lines when that same byte is set.
- GameCube: its own.
- PC: the hash of `LOADING_CONTROLLER_PC`, a texture no pack holds.

The PC's executable does not name object 0x922A39C4 at all, so its loading screens do not show the pad; reproducing this one means showing
`Loading_Controller.fng` where the console does, not just changing a value. `FUN_000d0450` does the same choice for the Controls screen.

How the consoles run it (Xbox, the screen's class: constructor `FUN_000f0490`, vtable 0x3509e4):

1. `FUN_000c2570` hides the drawing, the fourteen callouts `CButton_1..14` (their objects are the hashes of those names) and a tip
   (0xBE813131);
2. `FUN_000dc8b0` picks the drawing (above), sets it on 0x922A39C4 and asks DYNTEX for it (`FUN_000ad580`, with a callback);
3. when it has loaded, `FUN_000c2490` sets each callout's language key, `FUN_001196b0(control type, callout, port, open world)` =
   `table[0x3a2fa0 + type * 4 + callout * 0x24]`, except that away from the free roam (game mode 1) Enter Shop / Challenge, World Map, Career
   Statistics and Display SMS become "Not Used" (0xF8B4303B); a 0 key hides the callout; then it shows the drawing.

Which screen: `FUN_000dd350` pushes `Loading_Controller.fng` for a race's loading (`Loading.fng`, no pad, in game mode 8 and in mode 1 with a
flag); `FUN_000dd300` pushes `Loading.fng` at boot; `FUN_000c3110` pops both, `FUN_000c3150` / `FUN_000c3190` ask which is up.

The PC build carries and loads `Loading_Controller.fng` (GLOBALB; the user's feng_packages.log lists it in memory) and never shows it: it
shows `PC_Loading.fng`, its keyboard legend, and names it by one string everywhere (18 instructions: push, is-up, pop, which-is-up, its
resources). How the hub does it (tools/mods/console_hub.py, mods_console_hub.cpp):

Checked without a window: `speed_fast64 --boot64` with `NFSU2_BOOT64_CONSOLE_HUB=xbox|ps2` and `NFSU2_BOOT64_CONSOLE_HUB_DIR=<hub folder>`
(runner.cpp) boots the game with the hub as the launcher installs it, on the null renderer. `NFSU2_BOOT64_INPUT=<script>` plays a keyboard
and pads into it; its steps can wait for the game to open a screen (the syntax is in runner.cpp), and `NFSU2_BOOT64_APPDATA=<folder>`
gives the game a place for its saves, without which its first screen never goes on. With `NFSU2_BOOT64_CONSOLE_HUB=auto` the front end
follows the scripted devices as the launcher's follows the real ones. `tools/test_console_hub_boot.py` plays seven tours with it (`--list`)
and requires each screen to lead to the next: into a race, its pause menu, out and into the main menu again, by keyboard and by pad; the
options; the garage and its shops; the profiles; the career's first screen; changes of device in the menu, during a load and in the race.
2026-12-22: the 25 of them pass (six in each of Xbox, PlayStation 2, PC and auto, and the changes of device in auto). Until then the test
only asked for the game to be still running, and a game standing still on its first screen passed it (below). Not covered: a race run to
its end and the results, and anything drawn. None of the scripted pad's buttons 1 to 15 pauses a race, with the PC's profile either; not
looked into.

- with a console profile, every PUSH of that name (17 instructions; the eighteenth match of its address is bytes inside another
  instruction) takes it from a mod variable that points at the console's screen. They are immediates, so the spec lists them as
  `immediates`. Listed as `addresses` (which the generator applies to memory operands only) they were left as they were, with no
  complaint: the PC's screen kept showing however the bundle was built;
- the screen is the hub's own tagged copy, `Loading_Controller_xbox.fng` / `Loading_Controller_ps2.fng`, in the hub's own bundle
  `CONSOLEHUB\Loading_xbox.bun` / `Loading_ps2.bun` (tools/console_frontend_port.py, `loading_bundle`), loaded as a module's assets:
  the module hooks the game's load of GLOBALA.BUN (FUN_0057fb00) and right after reads its bundle into memory of its own (the guest
  arena, not the game's pools, which the game lays out by replaying recorded allocations: Global\GlobalMemoryFile.bin,
  FrontEndMemoryFile.bin) and hands it to the game's chunk loader, **FUN_00577ab0** (cdecl: data, size; each chunk, first to last, to
  FUN_00570d70, which calls its handler's +8). The function right after it, FUN_00577b10, looks alike and is the unloader (last
  chunk to first, the handlers' +0xc): handed a bundle that was never loaded it crashed in the texture pack's unloader;
- its textures are tagged copies (`U2_Menu_Box_xbox.tga` ..., key = hash of the tagged name) in the bundle's
  `Global\ConsolePads.tpk`, with the pad drawings. A pack carries its hash (of its path) twice: in its header (0x33310001, +0x60) and
  in its data header (0x33320001, +0x0C), and the game gives a data chunk to the pack its data header names. The pack is built on a
  sample of the PC's (GlobalTextures.tpk) and its data header kept the sample's hash: GlobalTextures took its pixels from the pad
  drawings and read past them (the crash in the texture upload), and this pack had none. The tool now writes both and checks every
  pack of everything it writes (`packs_with_another_hash`);
- the launcher names both (`loading_controller_screen`, `hub_bundle_path`) and loads the bundle only when the hub folder has it;
- the PC's loading screen over the world, `HUD_World_Loading.fng` (4 PUSHes, FUN_006038f0 picks it or PC_Loading), names the
  console's screen too (another mod variable): the user's consoles show the controller screen for every load. The boot's own,
  `loading_boot.fng`, is left alone: the game does not push it by name (it has a record in the screen table, 0x7f7f18) and only
  pops it by name, in FUN_0057ff10, which then pushes PC_Loading.fng, so the console's screen: it comes up in the game's first
  frame (after the boot's blocking loads, during which nothing of the front end is drawn) and stays until the front end is in;
- each frame, when that screen has just come up, the module fills it as the console does, through the PC's own twins of the console
  helpers: is a package up (0x52cf60), find an object / a text object of a package by name (0x5379c0 / 0x537a10), hide / show (0x50ca00 /
  0x50ca50), set a text's language key (0x50c900), set an object's texture (0x50c990). The drawing and the callouts follow the pad in hand
  (its glyphs) and the control type; the language swaps the Xbox drawing's letters;
- the drawings are DYNTEX textures, which the game streams only for what its own code asks; the hub builds them into a pack of its own,
  resident in GLOBALB (`Global\ConsolePads.tpk`: the twenty drawings of the disc, pads by language and guide lines, and wheels).

### The consoles' screens, without touching the game's files (2026-12-21)

The first hub replaced the game's bundles: a folder with the PC's FrontB, GLOBALB and race bundles rebuilt around the console's screens,
mounted in front of the game's. That fixed the front end at the start, changed the size of what the game loads (see the open crash below)
and, on the PlayStation 2, swapped 922 of the PC's textures for the same pictures stored the PlayStation's way (compared one by one,
shrunk to 16x16: 744 of 879 differ by less than 2 in 255, none of the menus' by 10; 67 are just smaller). What a console really adds is
small: its screens (107 packages differ from the PC's, 5.0 MB unpacked, and all but two are the same on both consoles), its button
icons (70 textures, 0.16 MB) and its pad drawings.

So the game now reads its own files whatever the profile, and the consoles' are the module's (tools/console_hub_bundle.py writes them
into each hub's CONSOLEHUB folder; console_hub_folders.hpp `own_files`; mods_console_hub.cpp):

- `Glyphs_<console>.bun` and `Loading_<console>.bun` are chunks for the game's chunk loader: the console's icons
  (`Global\GlobalTextures<XBOX|PSX2>.tpk`) and its loading screen with the pad drawings (`Global\ConsolePads_<console>.tpk`: one path
  per console, since both are loaded and two packs of one hash are one);
- `Screens_<console>.bun` (the menus: GLOBALB and FrontB, 107 packages) and `Race_<console>.bun` (the race bundles: the HUD, the pause
  menu, the results; 38 packages) are the console's screens as plain 0x00030203 chunks, each under the name the game knows it by. The module
  keeps them in its own memory (a package both consoles share, once) and puts one into the game's own record of that name when the game
  fetches the package to load it.

Why the name must be the game's: the front end's record of a loaded package is found by name in `FUN_0051bb70` (thiscall on the list at
0x8637b0; it hashes the name's last path part with `FUN_00505450` and walks the list for a 0x00030203 chunk whose PkHd name hashes alike or
a 0x00030210 one carrying that hash), and a screen's class is made from the hash of the package's own name (`FUN_0051b9d0` ->
`FUN_0050b790`, the screen table at 0x7f7dc8). Loading adds a record without looking for the name (`FUN_0051bd30` -> `FUN_0051bca0`) and
unloading finds it by its chunk (`FUN_005425a0` -> `FUN_00542530` -> `FUN_0051bb30`), so two packages of one name can live side by side,
and every use of a screen by name (59 call sites: push, is it up, find an object of it, pop) starts at `FUN_0051bb70`.

The hook is on `FUN_0051bc40` (thiscall on the same list, the name): the game fetches a package to load it. It finds the record of that
name and answers with the record's package (a plain chunk's is in the chunk, the record's +0xc; a packed one's is unpacked into the game's
heap now and freed when its screen closes, `FUN_0051ba60`). Only the front end's library calls it, through a table, each time a screen is
pushed. Before the game's code runs, the module puts into that record (+0x10 the chunk, +0xc the package) the chunk of the set in force,
or the game's own back. Three rules keep the game's logic as it is: only when the game has that package loaded; never while the record
is on show (+0x18, its screen), so a screen open across a change stays the one it is until it closes; and the console's package carries
the same name, so its class is the PC's. When the game unloads a file it asks for the record that holds each chunk (`FUN_0051bb30`, also
hooked): a record holding a console's chunk takes its own back first, so the game finds it, closes it and deletes it as ever.

The first version (in the builds 098ba0d and 1210159) answered every lookup by name (`FUN_0051bb70`) with a record of the module's own,
in no list of the game's. Every screen opened with a console's set then stood still: the boot's first screen (MC_Bootup) never went on,
and past it the title screen took no key. The same packages inside the game's own FrontB (the hybrid file of the first hub) ran through
to a race, so it was the separate record and not the packages; which of the game's paths misses it was not looked for. It went unseen
because the check without a window only asked whether the game was still running.

A race's screens have a set of their own (`race_set`): the profile's, except while the touch HUD is in
force, which is built on the PC's HUD; a race keeps the HUD it started with, since its screens are on show until it ends. The widescreen
fix moves the HUD's pieces by where they are drawn (its table of 73 positions): every one of those that a PC screen holds, the console's
same screen holds too, on both consoles. The set in force is asked every time (`screen_set`: 0 the PC's, else the console's), and the loading
screen's name, the PC's help bar and the console-only objects follow it too, so the profile can change while the game runs: the icons at
once, the loading screen at the next load, each menu the next time it opens.

Which front end is in force (profile_chooser.hpp, console_hub_live.hpp): with `[console_hub] profile=auto`, the default, the console of the
device in use: an Xbox pad the Xbox's, a PlayStation pad the PlayStation 2's (a pad of neither counts as an Xbox one), the keyboard or the
mouse the PC's. The device used last decides, not the one plugged in last, and another device takes over only once the one in force has
been quiet for two seconds, so two used in turn do not make the menus flicker; before anything is used, the newest pad connected says;
when the pad in force is unplugged, the newest that is left, or the keyboard. A use is a key, a mouse button, a pad's button or hat, or a
stick pushed well off its centre. `profile=pc|ps2|xbox`, or `--pc`, `--playstation`, `--xbox` for one run, hold one. The module is on by
default and installs nothing when the hubs folder has none of its files.

By hand: the key of `[console_hub] switch_key` (F9) goes round the settings, auto -> pc -> xbox -> ps2 -> auto, while the game runs, and is
not counted as a use of the keyboard. What is chosen that way is kept next to the game's saved settings (`console_hub_profile.ini`, one
line) and wins over launcher.ini at the next start; the command line wins over both for one run and is never kept.

Titles. A menu's titles are named by its class, not by its package, so the consoles' screens come up with the PC's. Where a console's
code names another language key (from the comparison of the three executables, console_recomp), the PC's `PUSH` reads the key from a mod
variable the module sets for the set in force (tools/mods/console_hub.py `MENU_TEXTS`; the keys are all in the PC's language files):

| where | the PC | Xbox | PlayStation 2 |
| --- | --- | --- | --- |
| the title screen, FUN_004a90f0, 0x4a91e6 | TITLE_SCREEN_START_PROMPT_PC, "Press Enter Key" | ..._XBOX, "Please press START to begin" | TITLE_SCREEN_START_PROMPT, "Press START button" |
| the options menu, FUN_004b6230, 0x4b62b1 | OPT_DISPLAY, "Display" | OPT_VIDEO, "Video" | OPT_VIDEO |
| two players, FUN_004b2890, 0x4b28d5 / 0x4b28dc | PLAYER_ONE / TWO_PRESS_START | the same | ..._PS2, "... Press START button" |

Left as the PC has them: the garage's "View Rewards" (the consoles say "View Signed Sponsors" there, but it is another screen behind it,
not another name), the controller entry (`CONTROLLER_TITLE_PS2` reads the same), and the entries the consoles add (split screen, their
video options, another game's demo).

### What a console's class does that the PC's does not (read in the code, 2026-12-22; nothing of it done yet)

The consoles' screens run with the PC's classes, so whatever a console's class fills and the PC's leaves alone stays as the package has
it. From the comparison of the three executables (console_recomp, out of the repository: `compare\DIFERENCIAS_CODIGO_PANTALLAS.md`,
`CLASES_DE_PANTALLAS.md`), read in the code and not tried in the game:

- **The race's HUD** (HUD_SingleRace, HUD_Drag, HUD_Drift, HUD_Short_Track): the same objects are named in the three; the only thing the
  consoles add is the pad's texture in the three engage widgets, which the module already answers. **The pause menu and the results**:
  nothing the consoles fill and the PC does not.
- **UI_ReplayControl** (PC `FUN_004c0aa0`): the PC hides objects 0x7139516D and 0x5497B9BF; the consoles give the first its animation and
  `UI_START`, the second `UI_REPLAY_SELECT_XBOX` or, on the PlayStation 2, `UI_REPLAY_SELECT` (0x93243268).
- **MC_Bootup / MC_Main**: the title is `SAVELOAD_TITLE_XBOX` / `_PS2` where the PC pushes `_PC` (`FUN_004bebe0`); the consoles also dim
  and restore the background (object 0x47FF4E7C).
- **Prompts the PC moved to its help bar or to `UI_PC_Generic_Button_*`**, so the console's own object is left unfilled: UI_QRCarSelect
  (`FilterType`; the PC fills `PC_FilterType` and its trigger icons), UI_InGame_WorldMap (0x21FFE496, 0xCBBC3F1A with `ACTIVATE_GPS` /
  `DEACTIVATE_GPS`, 0x632B4FA8, 0xE8CA2E25; the PC's are in `FUN_0052d330`), UI_ChooseVinylLayer (`CUSTOMIZE`, `JOY_EVENT_CUSTOMIZE`,
  0x76BD10F1), UI_Showcase_Preview (three buttons, 0xD0E625F2..F4 and 0x609FF3E8..EA).
- **The Controls screen** has no class on the PC at all (Xbox `f6b30` / `e6b50` / `f6c90`, PlayStation 2 `204820` / `204cf8` / `2049e8`; the
  callouts are written by `b6020` / `204ea8`).
- **Only the Xbox**: a dialog when the pad in use is unplugged (`c18e0`, `ERROR_UNPLUGGED_CONTROLLER`).
- Not wanted (the user's decisions, through the coordinating session): the consoles' video options and the other game's demo. Split
  screen: not decided.

Done since (2026-12-25, `prompts_frame` in mods_console_hub.cpp): the two prompts of UI_ReplayControl, the filter's name in UI_QRCarSelect, the trigger icons
of UI_ChooseVinylLayer, the three buttons of UI_Showcase_Preview, and the filter and GPS prompts of UI_InGame_WorldMap. Each frame, while the screen is
open with a console's package, they are given what the PC's class says: from its own objects and fields, and for the map from the help bar's mask
(its class's +0x64; `FUN_0052d330` has the keys). Seen without a window only for UI_QRCarSelect, in both consoles; the others are read from the
code and not seen. The profile screen keeps the PC's title ("Save/Load"): the consoles' say "Xbox hard disk" and "memory card (PS2)", and the
saves are on the PC.

### What the pad's buttons do while driving (2026-12-25)

The consoles' code binds each action, by name, to a place on the pad in a table looked up by action, control type and configuration (Xbox
`FUN_0017bbc0`, the PlayStation 2's twin `FUN_002e52e8`). The PC's build has the same function (`FUN_00572120`) over a table with the same names and the PC's
action numbers; what a pad's buttons mean is in the device object instead (0x874c40, six of 0x370 bytes: +0x18 the buttons' actions, +0x58 the d-pad's, down up left
right, +0x344.. the axes), and a pad the game does not know gets a fixed one (`FUN_005c11a0`): A brakes, B accelerates, X looks back, Start shifts up, the triggers
nothing. With the 8BitDo in the Xbox's order the user saw just that in the free roam.

So there is no list of keys here: `tools/console_controls_table.py` reads the console's table off the user's disc into `CONSOLEHUB\Controls_<c>.txt` (the disc's data, with the
hubs), console_bindings.hpp joins it by the actions' names with the PC's table read from the running game, and `pad_controls_frame` puts the result into the
device object, the two pedals through the game's own function for assigning an axis (`FUN_005b8250`, what the options call). The port gives the triggers as one
axis, right minus left, which the PC's combined pedal axis takes, so they stay analog. What the player assigned in the options is left alone: only the game's
fixed assignment and the consoles' own are ever replaced, and with the PC's front end the game's comes back. The records read in the menus and the replay
(their byte at +0x16) and the developers' (debug camera, editors) are left out: they share buttons with the driving ones (Start is a debug camera's too).

Checked without a window with a scripted pad (runner.cpp, `axis=`) by reading the actions the game holds (0x86eaf0): Xbox type 1: A handbrake, B nitrous, X / Y shift
up / down, LB camera, RB look back, Back reset, Start pause, the d-pad engage / statistics / map / messages; right trigger drives off through the gears, left brakes and
reverses, half a trigger is less. PlayStation 2 type 1: cross accelerates, square brakes, R1 handbrake, L1 nitrous. Not covered: the PlayStation 2's shifts on L2 / R2 (the PC
takes only the pedals from an axis; the gearbox is automatic by default), the other control types, and the console's hydraulics button.

### Open: an occasional crash in the game's audio, which is not the hub's (2026-12-20 to 21)

The headless boot (above) sometimes ends by itself within its first 40 seconds, on the game's main thread wherever it was looked at, in
the game's audio code. It was first seen with a hub folder in front of the game's and taken for the hub's doing; it is not. Counted so far:

| what ran | ended by itself |
| --- | --- |
| the plain game, no hub (four at a time) | 0 of 68 |
| the plain game, no hub (eight at a time) | 1 of 16 |
| the PC's own FrontB with 17,920 zero bytes added | 3 of 32, then 1 of 40 |
| the same FrontB packed again at its own size | 0 of 16 |
| the first hub's FrontB (the consoles' screens in it) | 13 of about 140 |
| this scheme, the PC's profile, the hub's bundles loaded | 4 of 46 |
| this scheme, the PC's profile, no bundles | 1 of 16 |
| this scheme, Xbox, PlayStation 2, and switching every 5 s | 0 of 42 |

And side by side, eight at a time, 70 runs each, on the integration build of this scheme (2026-12-21): the plain game 2, the PC's profile 3,
PlayStation 2 1, Xbox 0. The hub's three profiles together, 4 of 210; the plain game, 2 of 70: the hub does not make it more often. (That
build has no crash report of its own, so those seven are counted by their exit code, not by their form; the PlayStation 2 one ended
six seconds in, before its loading screen came up.)

So it comes with the plain game too, more often the busier the machine, and what is loaded only moves how often. Three forms:

- `FUN_00739130` (from the sound update `FUN_00483b40` -> `FUN_00482350`; it calls the stream's callback `FUN_0046c3e0`, which services
  the stream through `FUN_0046c130` when the stream's byte +0x65 is set) reads `[0x8b7bb0] + 0x38` with that global null: the usual one;
- `FUN_00465600` (a "STRM" stream's step) with `[its argument + 0xc]` holding 0xAAAAAAAA, the fill the game's allocator gives every new
  block (`FUN_0043fc80`, the pool's byte +0x38, set to 1 when a pool is made: the retail game fills too);
- once, the allocator's own fill (0x43fe97) writing at a page that is not there (0x209aa000).

They read as a stream of the game's audio used before it is set up, or after it is gone. Ruled out: the consoles' screens, this project's
packing (the game's reader ends cleanly on every file and the unpacking in place never overtakes what it has not read), the module's hooks
and bundles, the game's pools running out (its allocator stops on INT3 then), and the port's heap giving freed large blocks back (a
build that never does crashed as often: 2 of 40 against 1 of 40). Not found: who reads the stream, and why the timing matters. A crash at
a loading screen that the user saw before the fixes had the second form.

To try it without anything of the consoles: `nfsu2_consolehub_test\repro_frontb_padded` (the PC's FrontB with a chunk of zeros added),
or simply the plain game several at a time.

### The Controls screen (`UI_OptionsController.fng`)

The same package on the three builds (45,608 bytes, byte for byte): the options list's rows (`option_name` / `option_data`), "Player 1",
the help bar (`$JOY_EVENT_FENG_HELP$` Help, `$JOY_EVENT_FENG_BUTTON1$` Player Select), the drawing and the fourteen `CButton_n`. Its Xbox
class's message handler is `FUN_000f6c90`:

| message | what it does |
| --- | --- |
| 0x92B703B5, 0xAF0BBD92 (an option changed) | `FUN_000b6020`: the fourteen callouts, as on the loading screen (key 0 hides; away from the free roam the four free-roam actions say "Not Used") |
| 0xC98356BA (each update) | `FUN_000d0450`: the drawing, by language and steering half, as on the loading screen; streamed from DYNTEX the first time |
| 0xC519BFC0 (BUTTON1) | Player 1 / Player 2 (`DAT_003f9be4`), in the two-player mode only |
| 0xE1FDE1D1 (back) | to `UI_OptionsMain.fng` |

The option rows themselves (Control Type, Steer With, Vibration) are made by the class's constructor (`FUN_000ce1b0`, which names the
package) out of the options list's generic items. The PC build has the package but no such class: its controller screen is
`UI_Options_PC_Controller.fng` (with `PC_JoyPad_Config`, `PC_Keyboard_Config`, `PC_Wheel_Config`), a rebinding screen.

Not done yet: the boot uses the same screen (the consoles show `Loading.fng` there); away from the free roam the callouts keep their free-roam
texts (the PC's game mode variable is not read); the tip stays hidden, as the console's constructor leaves it.

### The help bars' button icons

What the user sees: "Ⓐ Select Car  Ⓨ Help" on the Xbox, "✕ Install  □ Test N2O Purge  ○ Help" on the PlayStation 2.

The icons are not images of the screens: they are texts. The language files carry inline tokens, the same 1239 in all three builds
(`$JOY_EVENT_FENG_SELECT$`, `$JOY_EVENT_FENG_CANCEL$`, `$ICON_SPACER$`... twelve kinds), and the text renderer turns each into the icon of
the button bound to that event. The token function is the same code in the Xbox (`FUN_001183e0`) and the PC (`FUN_0050bb10`):

1. copy the name between the dollars, in ASCII;
2. `ICON_SPACER` -> 0xBCA80379, a blank the width of an icon;
3. otherwise the event's input record -> the icon's texture hash at +0x18 (Xbox `FUN_0017bc40` -> `FUN_0017bbc0`, PC `FUN_00572190` ->
   `FUN_00572120`);
4. draw it inline (Xbox `FUN_000a1580(icon, 1, 0)`, PC `FUN_004901d0`).

Where the tokens are:

- **The screens' button bars** ("Ⓐ Select Car  Ⓨ Help"): each pair is two text objects of the screen's own FNG, an icon object whose
  default text is the bare token (`St` = `$JOY_EVENT_FENG_SELECT$`) and a label object about 30 units to its right (`St` "Select Car",
  `SH` its language key). `UI_CareerCarLot.fng` is byte for byte the same on both discs, and the PC's differs only in rounded positions:
  the three builds have the same bars with the same tokens. Some labels are set by code instead (`Test N2O Purge`, 0xba0e1020, is named
  by all three executables and by no screen).
- **The Help screens' legends** (HelpDialog_*): long texts of the language files, set by code, with several tokens each
  (`$JOY_EVENT_FENG_PAD_LEFT$ $JOY_EVENT_FENG_PAD_LEFT_ALTERNATE$ Switch Cars ...`). 159 such texts, identical in the three builds.

A per-screen table (screen, label, event, PS2 icon, Xbox icon, PC) is built by `tools/console_button_table.py` from the discs, outside the repository
(`assets console/BOTONES_POR_PANTALLA.md`, 269 pairs over 111 screens; the label of a pair is found by position and is a guess where a
screen's labels are placeholders the code fills).

On the PC the bars are there with their tokens, and the tokens draw no icon: besides its input records having no icons, its text drawing
(`FUN_0051c1xx`) skips a `$token$` (`FUN_0050bac0`) where the consoles' drawing (Xbox `FUN_00139eae`) looks its icon up (`FUN_001183e0`,
PC `FUN_0050bb10`), draws it as a quad (`FUN_00128f80`: the icon's size at the pen, centred on the font height when the font's +0x28 is
not 0, the icon's texture in the quad's +0x90 in place of the font's) and moves the pen by its width. The PC kept the quad's +0x90 and
its renderer honours it (`FUN_0051a5d0`), so the module draws the icon there as the consoles do (hook before 0x51c36e; the quad is
`FUN_00519fc0`, called by the PC's glyph quad `FUN_0051bfc0`). The PC measures icons only in a layout used by a few widgets
(`FUN_00520070`). Also the PC adds its own bar (`UI_PC_HELP_BAR.fng`, six generic
buttons for the mouse whose texts its code sets). Whether the PC also hides the console bars' labels is not read yet.

With a console profile the module lets the PC's bar open and leaves everything in it out of the drawing and of the clicks: every object of the
front end is drawn through `FUN_005370a0` (thiscall, the object, a number; its kinds' own functions are called from there alone), and the
test of a click asks `FUN_0051d9f0` what rectangle an object takes up. The hooks on the two answer "nothing" for the objects of the bar's screen
(the screen on show, the record's +0x18; its first object at +0x4c, the next at an object's +4, a group's children from +0x64). The objects
themselves are as the PC's classes leave them, because the classes ask the bar what a button press means. Tried before, and why not:
hiding them (Enter did nothing in the quick race's options, UI_QRModeOptions); moving them 20000 down each frame (in the build c466c1c, seen by the
user 2026-12-25: "Continue" and "Quit Game" still drawn over the console's Help; nothing without a window could show it); and finding them by
the ids in the package (some objects are not found that way). Checked without a window by counting at the draw function: about 11,000 of the
bar's draws left out at the main menu and 1 let through, in the frame the bar opens.
Refusing the bar's push instead (`FUN_00555d00`, the package's name its second argument) crashed the game
about ten seconds in, in `FUN_00542990` (a screen's show/hide walk of its widget list) on a widget list that was never made: the PC's
screens keep calling into the bar's screen, so the bar has to exist.

The consoles' bars (the main menu's player name, cash and `$JOY_EVENT_FENG_HELP$` Help, group 0x84ccbbca; the other screens' bars
alike) are the same objects in the PC's packages, flagged 0x40 (ObjD `OP` flags, object +0x1c). The PC hides every object so flagged when a
package loads: the visitor `FUN_0051c860` (vtable 0x79ab8c), run over the package's objects from 0x54e55d. With a console profile the
module answers that visitor without hiding, so those objects stay as the console has them. (The 4 s wait of `FUN_004c5580` and its byte
0x836495 belong to the splash screens, MW/UG_LS_Splash: their Press Start group, also 0x2ddf58c by name; not the main menu.)

The input records are 32 bytes: `+0x00` u8[8] contexts (0xFF = any, 0 ends the list), `+0x08` JOY_EVENT id, `+0x0C` handler, `+0x10`
physical input, `+0x14` flags, `+0x18` the icon, `+0x1C`. The lookup takes the first record of the event whose contexts hold 0xFF or the
context in force. Xbox: 213 records from 0x3a5f90, the count stored right after them (0x3a7a30). PlayStation 2: 335 from 0x51e8c0. PC: 83
from 0x7fdd10, **every icon 0**: the same input table with no icons, so on the PC the tokens draw nothing. The JOY_EVENT ids and names are
the same in all three (`{id, char*}` pairs; Xbox 0x3a40f8, PlayStation 2 0x518600).

`tools/console_help_glyphs.py` reads both consoles' tables into `console_help_glyphs.inc`:

| front-end event | Xbox | PlayStation 2 |
| --- | --- | --- |
| FENG_SELECT | XBOX_A | PS2_CROSS |
| FENG_CANCEL | XBOX_B | PS2_TRIANGLE |
| FENG_HELP | XBOX_Y | PS2_CIRCLE |
| FENG_BUTTON0 / FENG_BUTTON3 | XBOX_BLACK_BUTTON | PS2_SELECT / PS2_R2 |
| FENG_BUTTON1 | XBOX_X | PS2_SQUARE |
| FENG_BUTTON2 | XBOX_WHITE_BUTTON | PS2_L2 |
| FENG_LTRIGGER / FENG_RTRIGGER | XBOX_LEFT_TRIGGER / XBOX_RIGHT_TRIGGER | PS2_L1 / PS2_R1 |
| FENG_START | XBOX_START | PS2_START |
| FENG_PAD_UP, _DOWN / _LEFT, _RIGHT | XBOX_DPAD_UP_DOWN / XBOX_DPAD_LEFT_RIGHT | PS2_DPADU, D, L, R |
| FENG_PAD_UP/DOWN/LEFT_ALTERNATE, _RIGHT_ALTERNATE | XBOX_LEFTANALOG, XBOX_RIGHTANALOG | PS2_LEFTANALOG, PS2_RIGHTANALOG |
| FENG_CANCEL_ALTERNATE | XBOX_BACK | -- |

The PlayStation 2 looks the records up in the context of the pad in hand: with a DualShock 2, 30 + the Control Type (0-8). The table's
PlayStation 2 icons are context 30's, and `HELP_GLYPH_CONTROL` rows hold the Control Types whose context finds another record. In the PAL
disc there is one: in context 34 (Control Type 4, "Configuration 5") FENG_PAD_RIGHT_ALTERNATE is PS2_LEFTANALOG, as the disc's records
show for contexts 30-38. `help_glyph_now` follows the control type in force, so the stick icon changes with it.

The user's captures agree: "Ⓐ Select Car / Ⓨ Help" is FENG_SELECT / FENG_HELP on the Xbox, "✕ Install / □ Test N2O Purge / ○ Help" is
FENG_SELECT / FENG_BUTTON1 / FENG_HELP on the PlayStation 2.

Two details on top:

- **The Xbox swaps four icons by language** (`FUN_0017bc40`, on the language id `FUN_00110560` returns): the triggers and the sticks have
  French (1), Italian (3) and Swedish (6) versions (`XBOX_LEFT_TRIGGER_FRENCH`...), all in its glyph pack. The PC's language ids are the
  same (its table at 0x7f7020; the id in force at 0x7f70d0, what `FUN_004ff970` returns). The PlayStation 2 has no such names.
- **The PlayStation 2's stick events depend on the context**: they have no any-context record, only records for given contexts, most of
  them the left stick (the right stick for `_RIGHT_ALTERNATE`), a few with `ICON_SPACER`. The table takes the first record. The PlayStation 2's lookup
  (console-ps2-details, DETAILS_PS2.md) uses the first connected pad's context, tries context 0x79 when that has no record, and with no
  pad takes the context from the bytes at 0x513790; which context the front end's bars are in is not read yet.

The hook (`tools/mods/console_hub.py`): right after `FUN_0050bb10`'s call to the record lookup (`add esp, 8` at 0x50bbea), where `[esp]` is
the event's name and `eax` the PC's icon (0), the module puts the console's icon in `eax`. It is reached only for a real token. Which
console's icons: the glyph set in force (`[console_hub] glyphs`, the connected pad's when automatic), not the profile, so both hub folders
carry both consoles' glyph packs (`console_frontend_port.py --glifos-de`).

## How they will be applied

Each detail becomes a hook at its PC site, the way the mods' hooks are (mods/*_spec.json, consumed by tools/generate_fast.py): the
console hub module answers with the console's value for the profile in force, or leaves the PC's when the profile is the PC's.
