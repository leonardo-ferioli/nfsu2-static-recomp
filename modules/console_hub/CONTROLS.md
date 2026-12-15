# The console versions' controls, read off the discs

What the PlayStation 2 and Xbox versions offer on their **Controls** screen — a configuration type, vibration, and a drawing of the pad with an
arrow to each button — and where each piece of it was found. Everything below comes from the user's own discs; nothing was typed in from memory.

## The screen

`UI_OptionsController.fng` is the same package on both consoles and on the PC (45,608 bytes unpacked on all three). It has fourteen callouts,
`CButton_1` to `CButton_14`, seven down each side of the pad drawing. The code fills each callout with the text of the action on that button,
for the configuration type the player has chosen.

On the Xbox the code is plain enough to read in full (default.xbe, analysed in Ghidra through `tools/xbe_image.py` and `tools/ghidra_xbe/`):

```c
// 0xb6020, run when the screen refreshes
configuration = player_settings[player].configuration_type;   // DAT_00406d2c + player * 40
for (i = 0; i < 14; i++)                                     // CButton_1 .. CButton_14
    text[i] = label(configuration, i, port, open_world);   // open_world is 0 in two game modes (0x8 and 0x200)

// 0x1196b0
label = table[0x3a2fa0 + configuration * 4 + callout * 0x24];   // rows of nine
if (!open_world && label is World Map, Career Statistics, Display SMS or Enter Shop)
    label = "Not Used";
```

So the presets are a table of **fourteen callouts by nine configurations**, and what the table holds is not text but the hash of a language key.

## The tables

The language files (`LANGUAGES\ENGLISH.BIN`) map those hashes back to text: chunk `0x39000`, then a count, the offset of a table of
`(hash, string offset)` pairs and the offset of the strings. With that, `tools/console_controls.py` finds every run of 14 × 9 words that are all
control labels. Each executable holds exactly two:

| | PlayStation 2 (`SLES_527.25`) | Xbox (`default.xbe`) |
| --- | --- | --- |
| table for the PlayStation pad drawing | file offset `0x414980` | VA `0x3a2b40` |
| table for the Xbox pad drawing | file offset `0x414de0` | VA `0x3a2fa0` (the one the Xbox code reads) |

**Both executables hold the same two tables, byte for byte.** The tool writes them to `console_controls.inc`, which the module compiles in.

**The column is the control type the game keeps, 0–8** (console-ps2-details read the PlayStation 2's Controls code, DETAILS_PS2.md): the
screen's "Control Type" cycles 0–3 while steering with the left stick and 5–8 while steering with the d-pad, and "Steer With:" moves the value
into the other half; 4 is shared and the cycling never reaches it. So each half is shown as types 1–4. The d-pad half (5–8) moves the left-hand
callouts by one, because its drawing (the alternate guide lines, LOADING_CONTROLLER_PS2_ 0xF00C0AE5) points callout 3 at the d-pad (Steer)
and callouts 4–7 at the left stick (Engage, World Map, Race Stats, SMS). The module has schemes for types 0–4; the d-pad half needs stick
directions as bindings, which it does not model yet. Earlier notes here called the columns "configuration types 1–5" and the d-pad half "a drawing this module
does not use"; both were wrong.

The label texts that occur: Accelerate, Brake / Reverse, Handbrake, Nitrous, Look Back, Shift Up, Shift Down, Change Camera, Steer, World Map,
Career Statistics, Display SMS, Enter Shop / Challenge Opponent, Not Used, "Up: Accelerate / Down: Brake / Reverse" (a stick) and "Shift Up
(Down) / Shift Down (Up)" (a stick).

## Which button each callout points at

The pad drawings are in `GLOBAL\DYNTEX.BIN`, pack DYNAMIC (decoded by `tools/console_tpk.py` on the `console-tpk` branch). The arrows are drawn
into the texture, and each one was followed to its button:

| callout | PlayStation drawing | Xbox drawing (Controller S) |
| ---: | --- | --- |
| 1 | L2 | left trigger |
| 2 | L1 | left stick |
| 3 | d-pad up | d-pad up |
| 4 | d-pad left | d-pad left |
| 5 | d-pad down | d-pad down |
| 6 | d-pad right | d-pad right |
| 7 | left stick | right stick |
| 8 | R2 | right trigger |
| 9 | R1 | Y |
| 10 | Triangle | B |
| 11 | Circle | Black |
| 12 | Cross | White |
| 13 | Square | A |
| 14 | right stick | X |

Each table also tells which drawing it is for, by the callout no configuration changes: on the PlayStation one the right stick accelerates and
brakes in all five; on the Xbox one White changes camera in all five.

## Checked against the game running

The user's captures of the PlayStation 2 game's Controls screen (an emulator, configuration types 1, 2 and 3, Spanish) match the PlayStation
table column for column, and in on-screen order: the left-hand texts of configuration 1, top to bottom — *Bajar marcha, Nitroso, Entrar en
tienda / Desafiar a oponente, Mapa del mundo, Estadísticas de carrera, Mostrar SMS, Girar* — are callouts 1 to 7 of column 0, and the same holds
for the right-hand side and for the other two. Configuration types 4 and 5 are in the table but were not in the captures. The Xbox presets have
not been seen on a running game; they rest on the code above, the table and the drawing.

## The presets

PlayStation 2 (L2, L1, R2, R1, Circle change between types; the rest stays):

| | 1 | 2 | 3 | 4 | 5 |
| --- | --- | --- | --- | --- | --- |
| L2 | Shift Down | Shift Down | Nitrous | Change Camera | Not Used |
| L1 | Nitrous | Nitrous | Shift Down | Nitrous | Shift Down |
| R2 | Shift Up | Shift Up | Handbrake | Look Back | Not Used |
| R1 | Handbrake | Look Back | Shift Up | Handbrake | Shift Up |
| Triangle | Change Camera | Change Camera | Change Camera | Shift Up | Change Camera |
| Circle | Look Back | Handbrake | Look Back | Shift Down | Look Back |
| Cross | Accelerate | Accelerate | Accelerate | Accelerate | Handbrake |
| Square | Brake / Reverse | Brake / Reverse | Brake / Reverse | Brake / Reverse | Nitrous |
| right stick | up accelerates, down brakes | | | | |
| left stick | Steer | | | | |
| d-pad | up Enter Shop / Challenge, left World Map, down Career Statistics, right Display SMS | | | | |

Xbox:

| | 1 | 2 | 3 | 4 | 5 |
| --- | --- | --- | --- | --- | --- |
| left trigger | Brake / Reverse | Shift Down | Brake / Reverse | Nitrous | Brake / Reverse |
| right trigger | Accelerate | Shift Up | Accelerate | Handbrake | Accelerate |
| Y | Shift Down | Nitrous | Shift Up | Shift Down | Handbrake |
| B | Nitrous | Handbrake | Handbrake | Shift Up | Look Back |
| Black | Look Back | Look Back | Look Back | Look Back | Nitrous |
| White | Change Camera | Change Camera | Change Camera | Change Camera | Change Camera |
| A | Handbrake | Accelerate | Nitrous | Accelerate | Shift Down |
| X | Shift Up | Brake / Reverse | Shift Down | Brake / Reverse | Shift Up |
| right stick | Not Used | Not Used | shifts (up / down) | up accelerates, down brakes | Not Used |
| left stick | Steer | | | | |
| d-pad | as on the PlayStation | | | | |

## What is the port's, not the disc's

Pause and the menu buttons are not in the tables, because the screen does not draw them. The module puts pause on Start, accept on Cross / A
and back on Triangle / B; those three are the port's own choice and are not claimed to be the consoles'.

## Dead ends, kept so nobody walks them again

- `.data` VA `0x38ef38` of default.xbe holds nineteen English button names ("A Button", "Pad Up / Down", "Black / White", ...). They belong to
  the developers' camera tool (their neighbours are camera-script fields: `EYE_SPACE`, `START_FOCAL_DIST`, `SCRUBBER`), nothing references the
  array, and the screen the player sees uses language hashes instead.
- Scanning the data for small action ids (the engine's own, 1 Throttle … 17 SMS) finds only decompression tables and the engine-sound table:
  the console presets store label hashes, not action ids.
