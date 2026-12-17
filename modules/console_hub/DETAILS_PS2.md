# PlayStation 2 details that the code chooses, not the files

The PlayStation 2 half of [DETAILS.md](DETAILS.md): the same inventory, read from the PAL disc's executable `SLES_527.25` (EE ELF, MIPS,
one segment loaded at 0x100000 from file offset 0x1000, so a virtual address is the file offset + 0xFF000; `$gp` = 0x5695f0, from
`.reginfo`). Addresses below are the ELF's own virtual addresses unless they say "file".

How it was read:

- `tools/ps2_constants.py`: finds where code builds a 32-bit constant (MIPS has no 32-bit immediate, so `lui` + `ori`/`addiu`/load offset;
  `addiu` sign-extends, so the high half is one more when the low half is ≥ 0x8000). `--name` takes texture names and hashes them as the
  game does; `--words` finds whole words in data. Tested by `tools/ps2_constants_tests.py`.
- `tools/ps2_glyph_table.py`: dumps the input-to-glyph records (detail 3).
- `tools/ghidra_ps2/`: `import.sh` imports and analyses the ELF headless (MIPS:LE:64:64-32addr, cspec n32; Ghidra has no R5900 language),
  with `Ps2Prepare.java` fixing `$gp` and labelling the tables below; `Ps2Query.java` answers the same `f:`/`r:`/`d:` queries as
  `tools/ghidra_xbe/XbeQuery.java`. The ELF and the project stay out of the repository.

Unless a line says "deduced", everything here was read from the code or data: disassembly checked against Ghidra's decompilation.

## Result in one table

| detail | PS2 site | PC twin | PS2 value |
| --- | --- | --- | --- |
| street HUD d-pad (engage widget, state 3) | helper `0x248d30`, called from the three widgets at 0x249264, 0x2497f8, 0x249408 | `PUSH 0x6fff0767` at 0x4c8c6a, 0x4c8ea3, 0x4abb13 | `3rdperson_DPAD_PS2` 0x58C5E9CB; `3RDPERSON_DPAD_PS2_LEFT` 0x5A759CD2 when the configuration type is ≥ 5 |
| pad drawing, loading screen | `0x23ab90` (object 0x922A39C4 of `Loading_Controller.fng`) | none (the PC never opens the screen) | `Loading_controller_ps2` 0x42226734; 0xF00C0AE5 with the alternate guide lines; a wheel's drawing when one is plugged in |
| pad drawing, Controls screen | `0x2051a8` (`UI_OptionsController.fng`) | none (`UI_Options_PC_Controller.fng` is another screen) | the same choice |
| help-bar glyphs | records at `0x51e8c0` (file 0x41f8c0), 335 × 32 bytes | no such records | `PS2_*` of `GLOBALB` per event, table below |

## 1. The street HUD's d-pad (engage / SMS widget)

The three widget state machines switch on the widget's first byte, exactly as the Xbox's and the PC's do:

| PS2 function | state 3 calls the helper at | PC twin (jump table) | Xbox twin |
| --- | --- | --- | --- |
| `0x249148` | 0x249264 | `FUN_004c8b80` (0x4c8db4), site 0x4c8c6a | `FUN_000e09c0` |
| `0x2496f8` | 0x2497f8 | `FUN_004c8dd0` (0x4c9010), site 0x4c8ea3 | `FUN_000e0bc0` |
| `0x249380` | 0x249408 | `FUN_004abaf0` (0x4abe34), site 0x4abb13 | `FUN_000c5970` |

States: 2 sets `ENGAGE_PHONE_ICON` (0x6FFF0767) and its animations; 3 sets the helper's texture; 4 sets the byte to 3 and runs again;
6 sets `ENGAGE_CINGULAR_ICON` (0xEA570722). In `0x249380`, as at the PC's 0x4abb13, states 2 and 3 share the texture call: state 2 enters
with `ENGAGE_PHONE_ICON` in `a1` and state 3 with 0, and only a 0 calls the helper (`bnel a1, zero` at 0x249400). So replace the PC's
value only when the widget's byte is 3, as DETAILS.md already says.

The helper, `0x248d30`, whole:

```
idx = *(int *)(player + 0x10);
t   = *(int *)(0x4f1290 + idx * 0x40 + 0xbc);       /* the player's configuration type: 5 or more when steering with the d-pad */
return t < 5 ? 0x58C5E9CB /* 3rdperson_DPAD_PS2 */ : 0x5A759CD2 /* 3RDPERSON_DPAD_PS2_LEFT */;
```

The same condition as the Xbox's (`3RDPERSON_DPAD_XBOX` below 5, `_LEFT` from 5), read from the PS2's player settings at 0x4f1290 + player
× 0x40 instead of the Xbox's `DAT_00406d2c + player * 40`. On the PC, the module's scheme holds the configuration type, as for the Xbox.

## 2. The pad drawing of the loading and Controls screens

`0x23ab90` is the twin of the Xbox's `FUN_000dc8b0`: the PS2 build compiles the choice for every platform, and its platform function
`0x296450` is `return 0`, so only the PS2 branch runs. It stores the hash and sets object 0x922A39C4 of `Loading_Controller.fng`
(string at 0x4684d8) through `0x259f88` at 0x23ad70. `0x2051a8`, the twin of the Xbox's `FUN_000d0450`, does the same choice for
`UI_OptionsController.fng` (string at 0x464890), with only the PS2 branch compiled in. In both:

```
asian = region_is_asian();                            /* 0x2dbbf8 */
alt   = settings[player].word_at_0xc0 != 0;            /* "Steer With" = d-pad (below); the loading screen reads player 0 */
tex   = asian ? (alt ? 0xD8929236 : 0x07FBF7A5)        /* LOADING_CONTROLLER_PS2_, the Sony-logo drawing, and its alternate */
              : (alt ? 0xF00C0AE5 : 0x42226734);       /* Loading_controller_ps2 and its alternate */
port  = settings[player].word_at_0x10;
if (device_present(port)) {                            /* 0x32e2f0 */
    if (0x3304d0(devices, port))                        /* devices = *(gp - 0x798) */
        tex = 0x3304f0(devices, port) ? 0x9BCDE0DF /* 02_WHEEL_DRIVEFORCEPRO_ */ : 0x6DCDCA66 /* 05_WHEEL_LOGITECH_DRIVI */;
    else if (0x3304b0(devices, port))
        tex = 0x4ED4602B;                               /* 06_GTFORCE_WHEEL_JAPAN */
}
```

The region check, `0x2dbbf8`, is true when the region index at gp-0x1864 (0x567d8c) is 2–4 or 10–12. That index points into the region
table at 0x517140 (20-byte entries: name, code, PAL flag, suffix, boot ELF): 0 AMERICA (SLUS_21065), 1 EUROPE (SLES_52725), 2 KOREA,
3 JAPAN, 4 TAIWAN, 5–9 UK/FRANCE/GERMANY/ITALY/SPAIN, 10 ROA, 11 CHINA, 12 THAILAND, 13 SOUTH AMERICA. So the Sony-logo drawing is the
Asian discs'. On `SLES_527.25` the index is a constant: it is 1 in `.sdata` and nothing in the code writes it (no store through `$gp` or
an absolute address). **For this disc the value is `0x42226734`, or `0xF00C0AE5` when the settings word +0xc0 is set**, unless a Logitech wheel is
plugged in.

Which wheel each check detects, read from the code (game) and from Logitech's IOP module `LGDEV.IRX` (in `NFSUNDER\IRX281B.BUN` on the
disc, the third ELF of the bundle, at file 0x11f80; its addresses are file offsets in the bundle). The game talks to it through
`liblgdev` 1.11.036 (strings at 0x4955b8):

- `0x32ec70` (the game) enumerates the Logitech devices (`0x435c00`, which loops to the end of the list, and `0x435ce8`, which opens each one). It
  keeps each wheel's description type in the device table at `devices + 0x840 + n*4`. When the description's capabilities have bit 2 (value 4)
  set, it also writes 1 at `+0x8b0 + n*4`. Types 0x21 and 0x22 are closed again (`0x435da8`).
- `0x3304b0` → `0x32f028`: type == 0x11. `0x3304d0` → `0x32f040`: type == 0x12. `0x3304f0` → `0x32f058`: the `+0x8b0` flag.
- `LGDEV.IRX` sets the type and capabilities by USB id at 0x14ff4 (vendor 0x046D, Logitech; product names are the USB ids' usual ones):

| USB id | device | type | capabilities |
| --- | --- | --- | --- |
| 046D:C294 | Driving Force / "Logitech wheel" (only firmware 0x1xxx below 0x1102, checked at 0x14404) | 0x12 | 3 |
| 046D:C298 | Driving Force Pro | 0x12 | **7** (bit 2: the only model with it) |
| 046D:C293 | GT Force / WingMan Formula Force GP | 0x11 | 3 |
| 046D:C295 | MOMO Force | 0x11 | 3 |
| 046D:CA03 | MOMO Racing | 0x11 | 3 |
| 046D:C283, C285 | WingMan Force 3D / Strike Force 3D (joysticks) | 0x21 | 3 |
| 046D:CA00–CA7F | other Logitech devices, by a byte of their descriptor (0x1512c): bit 1 → 0x12, bit 0 → 0x11, bit 3 → 0x22, bit 2 → 0x21 | | |

So the drawings are: **Driving Force Pro → `02_WHEEL_DRIVEFORCEPRO_`** (type 0x12 with the bit); **Driving Force → `05_WHEEL_LOGITECH_DRIVI`**
(type 0x12 without it); **GT Force, MOMO Force and MOMO Racing → `06_GTFORCE_WHEEL_JAPAN`** (type 0x11). Before any of that, `0x32e2f0` asks
whether the player's port holds a wheel at all: the game's own controller kind for the port (`0x568470[port]`, read by `0x2e4328`) is
0x15, 0x16 or 0x23. ### The word at +0xc0 is the "Steer With" option

`settings[player] + 0xc0` is the value of **Steer With:** ("Girar con", text 0x93FEE5ED) on the Controls screen; that screen's
**Control Type** ("Tipo de configuración", 0xBA7306AA) is the configuration type at +0xbc. Read from the option's code:

- `0x255758` draws the option's value: with a wheel in the port, `Wheel` (0xE8F3D566). Otherwise, when the word is 1, the text
  `$JOY_EVENT_FENG_PAD_LEFT$` (0x32675D4F), which shows the d-pad's glyph; when it is 0, `$JOY_EVENT_FENG_PAD_LEFT_ALTERNATE$` (0x649DA17F),
  which shows the left stick's. So **1 = steer with the d-pad, 0 = steer with the left stick**.
- `0x2557f0` handles ← / → on it, and `0x250b18` does the same in the pause menu's options (it also takes a third event). Each flips the word
  (`^ 1`) and moves the configuration type into the matching half: 0–3 ↔ 5–8, plus 4 in both halves (`0x255290`, the Control Type option,
  cycles 0–3 with the stick, 5–8 with the d-pad, and 0–1 with a wheel). The Controls screen's refresh, `0x204fa8`, keeps the two consistent
  in the same way before it calls `0x2051a8`.

That ties details 1 and 2 together. Steering with the d-pad puts the configuration type at 5 or more, and then the street HUD shows
`3RDPERSON_DPAD_PS2_LEFT` and the pad drawing is the alternate one, whose guide lines label the d-pad instead of the left stick. The PC has
no such option: its executable does not contain any of these text hashes.

## 3. The help bars' button glyphs

Records at 0x51e8c0 (file 0x41f8c0); the count, 335, is at gp-0x628 (0x568fc8). `0x2e52e8` looks a record up by event. 32 bytes each:

| offset | field |
| --- | --- |
| +0x00 | u8[8]: contexts (control configurations) the record applies to. 0xFF = all; a 0 ends the list. A record whose list is empty from the first byte is never returned by the lookup (`0x2e52e8` only matches 0xFF or the context); what reads those records was not followed |
| +0x08 | JOY_EVENT id; the names are `{id, char*}` pairs at 0x518600 |
| +0x0C | handler (code) |
| +0x10 | physical input: `((0x10 + b) << 16) \| 1` for pad button bit `b`; a second button in the top byte (`0x1c190001` = △ + R2); 0x20/0x28 right stick X/Y and 0x30/0x38 left stick X/Y; other values in the wheel contexts (40–63) |
| +0x14 | flags (0x10000 for the front end's, 0 / 0x100 / 0x300... for driving) |
| +0x18 | glyph: hash of a `PS2_*` texture (pack `GLOBALB`, `Global\GlobalTexturesPSX2.tpk`); 0 = none |
| +0x1C | 0 |

Pad button bits: 0 Select, 1 L3, 2 R3, 3 Start, 4 Up, 5 Right, 6 Down, 7 Left, 8 L2, 9 R2, 10 L1, 11 R1, 12 △, 13 ○, 14 ✕, 15 □.
The physical-input codes are the PS2's own (the Xbox's 0x100000 = A, 0x10001 = d-pad up... are another encoding), so map the two
platforms' records by event, not by physical input.

The front end's records (contexts "all"):

| JOY_EVENT | id | PS2 button | glyph | hash |
| --- | --- | --- | --- | --- |
| FENG_START | 30 | Start | PS2_START | 0xE8B7D6A1 |
| FENG_BUTTON0 | 31 | Select | PS2_SELECT | 0xFEA90A33 |
| FENG_BUTTON1 | 32 | □ | PS2_SQUARE | 0xFF871084 |
| FENG_BUTTON2 | 33 | L2 | PS2_L2 | 0x739D7071 |
| FENG_BUTTON3 | 34 | R2 | PS2_R2 | 0x739D7137 |
| FENG_LTRIGGER | 35 | L1 | PS2_L1 | 0x739D7070 |
| FENG_RTRIGGER | 36 | R1 | PS2_R1 | 0x739D7136 |
| FENG_SELECT | 37 | ✕ | PS2_CROSS | 0xE795717D |
| FENG_CANCEL | 39 | △ | PS2_TRIANGLE | 0x1AC94CA9 |
| FENG_HELP | 41 | ○ | PS2_CIRCLE | 0xD9A22505 |
| FENG_PAD_UP / DOWN / LEFT / RIGHT | 42–45 | d-pad | PS2_DPADU / D / L / R | 0xE7A633C1 / 0xE7A633B0 / 0xE7A633B8 / 0xE7A633BE |
| FENG_PAD_*_ALTERNATE | 46–49 | left stick (contexts 20–38) | PS2_LEFTANALOG (RIGHT: PS2_RIGHTANALOG in 20–33 and 35–38) | 0xBB9B93F0 / 0x59EFA983 |
| SCROLL_UP / DOWN / LEFT / RIGHT | 4–7 | d-pad | PS2_DPADU / D / L / R | as above |
| START / SELECT | 8 / 9 | Start / Select | PS2_START / PS2_SELECT | as above |
| MENU_SELECT / CANCEL / BACK / HELP | 10–13 | ✕ / □ / △ / ○ | PS2_CROSS / SQUARE / TRIANGLE / CIRCLE | as above |
| MENU_L1 / L2 / R1 / R2, MENU_SQUARE | 14–17, 18 | L1 / L2 / R1 / R2, □ | their own glyphs | as above |
| EXIT_EDIT_TEXT / CLEAR_TEXT / CANCEL_EDIT_TEXT / DELETE_CHAR | 56–59 | ✕ / ○ / △ / □ | PS2_CROSS / CIRCLE / TRIANGLE / SQUARE | as above |
| REPLAY_* | 131–142 | Start, ✕, ←, →, □, △, L1, ○, Select, R2, L2, R1 | their buttons' glyphs | as above |

So "✕ Install", "□ Test N2O Purge" and "○ Help" are FENG_SELECT, FENG_BUTTON1 and FENG_HELP; Back is △ (FENG_CANCEL).

### Where the glyph is drawn, and the PC's twin

No help-bar function picks the glyphs and no FNG object receives them. The help texts carry tokens such as `$JOY_EVENT_FENG_SELECT$`
(strings at 0x4647d0, 0x467120), and the front end's string renderer draws each token as an inline image:

| step | PS2 | PC twin |
| --- | --- | --- |
| token → texture: reads the name between the `$`, `ICON_SPACER` → `GENERIC_SPACER` 0xBCA80379, else asks the next step, then looks the hash up (`0x1c61f0(hash, 1, 0)`; PC `0x4901d0`) | `0x28eed8` (called from 0x28eea4 and, through `0x28f080`, from 0x28f350) | `FUN_0050bb10` (one caller, at 0x52014c) |
| event name → glyph hash: event id by name (`0x2e4670`; PC `0x571ad0`), the first pad that is plugged in, the record for that event and that pad's context, and the record's +0x18 | `0x2e53b0` (`jal` at 0x28f048) | `FUN_00572190` (`CALL` at 0x50bbe5) |
| record lookup | `0x2e52e8` | `FUN_00572120` |

So the PC already has the whole path; only its records differ. The hook is the value `FUN_00572190` returns at 0x50bbea (or
`FUN_00572190` itself): the PS2 glyph for the event whose name is its first argument, from the table above. On the PS2, `0x2e53b0` also
retries with context 0x79 when the pad's own context has no record, and with no pad plugged in, it takes the context from the bytes at
0x513790; the PC function does neither.

Which context the front end is in (contexts are decimal in this document and in `ps2_glyph_table.py`):

- The pad is the first one plugged in.
- The kind is that pad's controller type (`0x568470[port]`). The wanted context is the port's current one,
  `*(0x517608 + port * 0x1c8 + 0x1c4)` (`0x2e51d0`; set by `0x2e51b0`, which the Control Type and Steer With options call with
  `list[configuration type]`).
- `0x2e5280` keeps the wanted context if the kind's list holds it, and otherwise takes the list's first. The lists are at 0x5212a0
  (7 × 0x14 bytes):

| kind | contexts |
| --- | --- |
| 0x41 (digital pad) | 10–13 |
| 0x53 | 20–23 |
| 0x73 (DualShock) | 20–23 |
| 0x79 (DualShock 2) | 30–38 |
| 0x23 | 40 |
| 0x16 | 50–53 |
| 0x15 | 60–63 |

So with a DualShock 2 the help bar is drawn in context 30 + Control Type. Before any is set, the context is 30. In context 34 (Control
Type 4), `FENG_PAD_RIGHT_ALTERNATE` shows `PS2_LEFTANALOG`; elsewhere it shows `PS2_RIGHTANALOG`. Nothing in this path reads the language:
unlike the Xbox's, the PS2's glyphs do not change with it.

The whole table, driving contexts included, is printed by `python tools/ps2_glyph_table.py <SLES_527.25>` (or `--csv`). Eight glyph
hashes the in-race and wheel records use are in no pack of any of the three discs; their names were found by hashing candidates, so
nothing draws them: `PS2_LEFTANALOGUP` 0x10D05B35, `PS2_LEFTANALOGUPDOWN` 0x6B6B930D, `PS2_LEFTANALOGLEFTRIGHT` 0xEE3BF919,
`PS2_RIGHTANALOGUP` 0x94802188, `PS2_RIGHTANALOGDOWN` 0xB505585B, `PS2_DPADLEFTRIGHT` 0x35ABD695, `PS2_TRIANGLE_L2` 0x3C341626,
`PS2_TRIANGLE_R2` 0x3C3416EC. 0xBCA80379 is `GENERIC_SPACER`.

## 4. The rest of what the PS2 code names by platform

Every texture whose name says a platform, a controller or a wheel (110 names across the three discs' packs, plus `LOADING_CONTROLLER_PC`
and the `3RDPERSON_DPAD_*` variants) was searched as lui pairs in `.text` and as words in the data:

- In code: only the d-pad helper (detail 1) and the two pad-drawing functions (detail 2). Those include the Xbox branch (`LOADING_CONTROLLER_XBOX`
  by language: 0x87E50855/0xC2EBFCE6, 0x6FD5B8A1/0xC2C1DFB2, 0x78DF9356/0x417DFCC7, 0x86736C80/0x7BF0A2B1) and the GameCube branch
  (0x5C3D109D `04_WHEEL_LOGITECH_GAMEC`, 0x302059B8/0xAC9780E9 `LOADING_CONTROLLER_GAME…`). Neither branch runs on the PS2.
- Also in code, at 0x249c88, `Engage_DPAD_Backing` (0xB996A84C), the widget's backing object. The PC builds the same constant in its widget
  set-up (0x4f8689, next to the same neighbouring object hashes), so it is not a detail.
- In data: besides the glyph records, only `05_GPTIPS_STEERINGCONTR` (0x0BFD311F) in the gameplay-tips table at 0x4e6b14. The PC has the
  same entry (0x7f655c), so it is not a detail either.

The screens differ as on the Xbox. Named only by the PS2 executable: `Loading.fng`, `Loading_Controller.fng`, `UI_OptionsController.fng`,
`MU_Main.fng`, `PostRaceMenu.fng`, `PC_MenuBar.fng`, and the `UI_OLX_*` ones, which the PS2 build carries but does not use online. Named
only by the PC executable: `PC_Loading.fng`, `UI_Options_PC_Controller.fng`, `PC_JoyPad_Config.fng`, `PC_Keyboard_Config.fng`,
`PC_Wheel_Config.fng`, `MU_Main_PC.fng`, `DiscErrorPC.fng`, `LS_BlankMovie.fng`, `LS_Chinese_Health.fng`, `UI_PC_LAN.fng`,
`UI_PC_Customize_Options.fng`, `UI_OLPassword.fng`, `PC_OL_*`. Opening the console's screens where the console does is the same work as
for the Xbox.
