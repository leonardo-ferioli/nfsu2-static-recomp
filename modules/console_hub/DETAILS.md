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
`XBOX_*` button icons, about 145 times, in the input-to-icon records the help bars are drawn from. And the screens it opens differ from the
PC's by name. So the Xbox details are of three kinds:

| kind | what | PC side | how |
| --- | --- | --- | --- |
| a value at a PC site | the street HUD's d-pad icon | three sites, below | hook: push the console's texture instead |
| data the PC lacks | the help bars' button icons (A, B, X, Y...) | no such records (two, empty) | the module supplies the records and the icons |
| screens the PC never opens | `Loading.fng` + `Loading_Controller.fng`, `UI_OptionsController.fng`, `MU_Main.fng` | `PC_Loading.fng`, `UI_Options_PC_Controller.fng` (+ `PC_JoyPad_Config`, `PC_Keyboard_Config`, `PC_Wheel_Config`), `MU_Main_PC.fng` | the PC executable does not even name them, so their logic is not in it: open the console screen and supply its behaviour from the module |

The Xbox Live screens (`UI_OLX_*`) and the PC's online and LAN ones differ too; online play is not part of this.

## Found so far

### The engage / SMS widget of the street HUD

What the user sees on the Xbox: the d-pad drawn as a cross, idle, and lit with the envelope when a message comes in.

Xbox, `FUN_000e09c0` (and `FUN_000c5970`, its twin), a state machine on the widget's first byte:

| state | Xbox | PC (`FUN_004c8b80`, jump table at 0x4c8db4) |
| --- | --- | --- |
| 2 | `ENGAGE_PHONE_ICON`, animations Pulse / pulse / Blink | the same (0x4c8bad) |
| 3 | **`3RDPERSON_DPAD_XBOX`** (0x718741F7), or **`3RDPERSON_DPAD_XBOX_LEFT`** (0xEA84017E) when the player's configuration type is 5 or more | **`ENGAGE_PHONE_ICON`** (0x6FFF0767): `PUSH 0x6fff0767` at **0x4c8c6a**, then `CALL 0x50c990` (set an object's texture) |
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

The value: `3RDPERSON_DPAD_XBOX` (0x718741F7) while the configuration type is below 5, `3RDPERSON_DPAD_XBOX_LEFT` (0xEA84017E) from 5 up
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

### The help bars' button icons

What the user sees: "Ⓐ Select Car  Ⓨ Help" on the Xbox, "✕ Install  □ Test N2O Purge  ○ Help" on the PlayStation 2.

Both consoles keep a table of 32-byte records mapping an input event to a physical button and its icon (layout read by the
console-ps2-details work, the same on both): `+0x00` u8[8] contexts (0xFF = all, 0 ends the list), `+0x08` JOY_EVENT id, `+0x0C` handler,
`+0x10` physical input, `+0x14` flags, `+0x18` the icon's texture hash, `+0x1C` 0. Xbox: from VA 0x3a5fd0, 145 records with an icon.
PlayStation 2: VA 0x51e8c0, 335 records, looked up by event at 0x2e52e8. The JOY_EVENT ids are the PC's too (FENG_SELECT 37,
FENG_HELP 41...; the names are `{id, char*}` pairs in each executable).

| front-end event | Xbox | PlayStation 2 |
| --- | --- | --- |
| FENG_SELECT (37) | XBOX_A | PS2_CROSS |
| FENG_CANCEL (39) | XBOX_B | PS2_TRIANGLE |
| FENG_HELP (41) | XBOX_Y | PS2_CIRCLE |
| FENG_BUTTON0 (31) | XBOX_BLACK_BUTTON | PS2_SELECT |
| FENG_BUTTON1 (32) | XBOX_X | PS2_SQUARE |
| FENG_BUTTON2 (33) | XBOX_WHITE_BUTTON | PS2_L2 |
| FENG_BUTTON3 (34) | XBOX_BLACK_BUTTON | PS2_R2 |
| FENG_LTRIGGER (35) / FENG_RTRIGGER (36) | XBOX_LEFT_TRIGGER / XBOX_RIGHT_TRIGGER | PS2_L1 / PS2_R1 |
| FENG_START (30) | XBOX_START | PS2_START |
| FENG_PAD_UP / DOWN / LEFT / RIGHT (42-45) | XBOX_DPAD_UP_DOWN / XBOX_DPAD_LEFT_RIGHT | PS2_DPADU / D / L / R |
| FENG_CANCEL_ALTERNATE | XBOX_BACK | -- |

The user's captures agree: "Ⓐ Select Car / Ⓨ Help" is FENG_SELECT / FENG_HELP on the Xbox, "✕ Install / □ Test N2O Purge / ○ Help" is
FENG_SELECT / FENG_BUTTON1 / FENG_HELP on the PlayStation 2.

The PC has no such records (a search with this layout finds nothing but chance matches): its help bar is its own, with clickable PC
buttons and key icons. So the hook goes where the PC fills a help bar item for an event, and sets the console's icon for that event; which
function that is, and which object of a console screen takes the icon, comes from the console code that calls the lookup.

## How they will be applied

Each detail becomes a hook at its PC site, the way the mods' hooks are (mods/*_spec.json, consumed by tools/generate_fast.py): the
console hub module answers with the console's value for the profile in force, or leaves the PC's when the profile is the PC's.
