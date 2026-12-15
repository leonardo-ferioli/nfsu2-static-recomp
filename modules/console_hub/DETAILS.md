# Console details that the code chooses, not the files

Some of what makes a console version look like itself is not in its screens or its textures: the console's code picks a texture by platform
at run time. The PC build carries most of those textures too (the race HUD pack holds `3RDPERSON_DPAD_PC`, `..._PS2`, `..._XBOX`, their
`_LEFT` variants and two GameCube ones, on every platform), but its own code picks the PC's or something else. Loading the console's screens
and textures therefore cannot show these details; each one has to be found in the console's code and reproduced at the matching place of
the PC's code, which is the same source compiled for PC.

The way to find one: take a texture only a console's code names (its hash as a constant in default.xbe), decompile the function around it
(tools/ghidra_xbe), then find the PC's twin of that function by the constants both share and compare the branch.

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

So the Xbox detail is one value at one place of the PC's code: the texture pushed at 0x4c8c6a while the widget is in state 3. The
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

## How they will be applied

Each detail becomes a hook at its PC site, the way the mods' hooks are (mods/*_spec.json, consumed by tools/generate_fast.py): the
console hub module answers with the console's value for the profile in force, or leaves the PC's when the profile is the PC's.
