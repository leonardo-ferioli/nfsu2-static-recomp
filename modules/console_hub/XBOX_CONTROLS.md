# What the Xbox executable says about its controls

Recovered from the user's own disc: `default.xbe` of the Xbox image, certificate title `NFS Underground 2`, 4,038,656 bytes, image base
`0x10000`, 14 sections, `.text` at VA `0x11000` (2,970,052 bytes of x86). The other two executables on that disc are not the game
(`update.xbe` is the online updater, `dashupdate.xbe` the dashboard updater), and the `B3/` folder of that image is a different game entirely.

Section table, as the XBE header gives it:

| section | VA | virtual size | raw | raw size |
| --- | --- | --- | --- | --- |
| `.text` | `0x11000` | 2,970,052 | `0x1000` | 2,970,052 |
| `.rdata` | `0x33f800` | 312,900 | `0x331000` | 312,884 |
| `.data` | `0x38be60` | 935,900 | `0x37e000` | 314,536 |

## The pad's inputs, with the game's own names for them

`.data` holds a contiguous array of 19 pointers at VA `0x38ef38` (raw `0x3810d8`), each to a string in `.rdata`. This is the Xbox version's own
list of the inputs a control can be put on, in this order:

| index | string | index | string |
| ---: | --- | ---: | --- |
| 0 | `Left Stick` | 10 | `X Button` |
| 1 | `Right Stick` | 11 | `B Button` |
| 2 | `Pad Left` | 12 | `X / B Button` |
| 3 | `Pad Right` | 13 | `R / L` |
| 4 | `Pad Up` | 14 | `Black / White` |
| 5 | `Pad Down` | 15 | `Left Stick Push` |
| 6 | `Pad Up / Down` | 16 | `Right Stick Push` |
| 7 | `Pad Left / Right` | 17 | `L Trigger` |
| 8 | `A Button` | 18 | `R Trigger` |
| 9 | `Y Button` | | |

Two things worth reading off that list. The Xbox build names the shoulder buttons `Black` and `White` and the triggers `L`/`R`, which is the
original Xbox pad and not a later one. And five of the nineteen are pairs — `Pad Up / Down`, `Pad Left / Right`, `X / B Button`, `R / L`,
`Black / White` — which is how one row of the options screen covers an action that needs two directions, such as shifting or steering.

## What is still missing, and why

The pairing of an action to one of those indices is **not recovered yet**. The array is not referenced anywhere in the image by its own address,
so whatever reads it computes the address another way, and the pairing has to be read out of the code. The entry points for that are the three
references to `UI_OptionsController.fng` (its string is at VA `0x34ccb4`): code at VA `0xb6112` and VA `0xce2be`, and a `.data` entry at VA
`0x3a2618`. That is a disassembly job on x86 the port has no tooling pointed at yet; the Ghidra export in this repository covers the PC
`SPEED2.EXE` only.

Until that is done, the tables in `control_scheme.cpp` stay marked `SchemeSource::port_default`, which is the module's way of saying the mapping
is this port's own guess and not something read off a disc.

## What the game's own data already settles

Two pieces of the controls do not need the executable at all:

- **The actions**, from the game's language files: Accelerate, Brake / Reverse, Handbrake, Nitrous, Look Back, Shift Up, Shift Down and Steer,
  with the settings that sit beside them (Steering Assist, Shift Assist, Vibration, Rumble Feature).
- **The action ids the engine uses internally**, already established by the touch work against the PC build (see
  `modules/touch_hud/game_actions.hpp`): 1 Throttle, 2 Brake (reverse too; there is no separate reverse), 3 Left, 4 Right, 5 Handbrake,
  6 Nitrous, 7 Shift Up, 8 Shift Down, 9 Look Back, 10 Camera, 12 Pause, 14 Respot, 15 Engage, 16 World Map, 17 SMS. The engine is shared, so
  these are what an Xbox mapping table would hold on one side of each pair.

So what remains is one table, between two sets of values that are both already known.

## The pad drawing

Every build — both discs and the PC — references a single texture for it, `Loading_controller_ps2.tga`, from `UI_OptionsController.fng`, and each
platform's texture pack holds its own image under that name. The screen itself is byte-for-byte the same size on all three (45,608 bytes
unpacked), so the drawing is a texture swap, not a different screen.
