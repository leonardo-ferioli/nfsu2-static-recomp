# One launcher, three editions (DISCARDED)

**Discarded on 2026-12-21.** The user does not want the Xbox or PlayStation 2 programs to run: the game is always the PC one, with its
graphics and everything else; what is wanted from the consoles is their menus, extra assets and the like, shown when a console's
controller is detected and switched to quickly. That is the console hub (modules/console_hub) with a switch at run time, not an
edition. Nothing below is to be built: no `--edition`, no per-edition cores, no change to `nfsu2_fast64` for it. Kept as a record.

---


Status: design only. Nothing here is built until a console edition boots on its own, headless (as `speed_fast64 --boot64` boots the PC
game today). The static recompilation of the Xbox and PlayStation 2 executables is the console-recomp session's work; this
note says how the launcher would pick between the three once they exist.

## Words

Two different things must not share a name:

| Concept | What it changes | Name | Today |
|---|---|---|---|
| **Edition** | which game program runs: the PC executable, the Xbox XBE or the PlayStation 2 ELF, each statically recompiled | `--edition pc\|xbox\|ps2`, `[launcher] edition` | does not exist |
| **Front end** (console hub) | the PC game's menus, help bars, loading screen and icons, taken from a console disc | `--console-hub pc\|xbox\|ps2`, `[console_hub] profile` | exists; `--xbox`, `--playstation`/`--ps2`, `--pc` are its short forms |

Proposal: keep `--console-hub` as the front end's name and keep its short forms as they are (they are in use and documented in the
launcher's help). The edition gets only the long form `--edition`: no `--xbox-edition` style short forms, so that a bare `--xbox`
never means two things. The launcher's help and log name both on separate lines ("edition: pc", "front end: xbox").
`--console-hub` applies only to the PC edition: with `--edition xbox` or `ps2` the console's own menus are already the game's, and the
launcher says the option is ignored.

## How each edition is built

Each edition is a **core**: its generated code, its guest runtime and its platform layer, behind one entry point.

```
nfsu2_launcher64            NUE window, settings, input, saves, upscaling, touch HUD, the edition picker
 ├─ nfsu2_core_pc           generated_fast64/ (x86 guest), Platform64 + Win32/Direct3D 9/DirectSound/DirectInput facades, mods
 ├─ nfsu2_core_xbox         generated_xbox64/ (x86 guest), xboxkrnl exports by ordinal, Xbox Direct3D (NV2A push buffer), Xbox DirectSound
 └─ nfsu2_core_ps2          generated_ps2_64/ (MIPS R5900 guest), EE/IOP services, GS, VIF/VU1, SPU2, pad, memory card
```

- **No mixing of generated code.** Every page today is a global C++ function named by its guest address (`page_00401`, the dispatch
  table, `ent_*`). The PC and Xbox programs are both x86 at overlapping addresses, so their pages would collide. The generator gets an
  option that puts all emitted symbols in a namespace per edition (`nfsu2::pc`, `nfsu2::xbox`, `nfsu2::ps2`); each core is a static
  library of its own (as `nfsu2_fast64` is now), and the launcher links whichever cores exist.
- **One process runs one edition.** The cores share the guest arena and the guest memory model (docs/MEMORY_MODEL_64.md), but the
  launcher creates them for the edition it starts and never for two at once. No global state of one core is touched by another.
- **Static libraries, not plug-ins.** A loadable library per core (DLL/.so) was considered: it isolates symbols without the namespace
  option, but iOS does not allow loading code at run time, and Android already loads one `libmain.so`. Static linking with namespaces
  works on every host the port has.
- **Optional at configure time.** CMake builds a core only if its generated sources are present, as it does for `generated_fast64`
  today (`EXISTS generated_fast64/dispatch.cpp`). A console core's sources come from a folder outside the repository
  (`NFSU2_XBOX_GENERATED_DIR`, `NFSU2_PS2_GENERATED_DIR`, empty by default). A launcher built without them offers only the editions it has.
- **The x86 runtime is shared, the PS2 one is new.** PC and Xbox run on the same translated-code runtime (`Cpu`, x87, `runtime.hpp`);
  `Platform64` is split into the part every x86 guest needs (arena, threads, dispatch of native calls) and the Win32 imports of the PC.
  The PS2 core needs its own generator back end (MIPS) and runtime; nothing of the x86 runtime applies to it.

## What is shared and what is per edition

Shared, in the launcher (one copy):

- NUE: window (SDL3), graphics device (bgfx), audio output, input devices, virtual file system and packages, power and performance hints.
- Settings file and command line, logs, crash reports, the upscaler, the frame limiter, the touch HUD and its layouts.
- Input mapping from the host's devices to a guest pad (each core asks for "pad state"; the launcher's mapping fills it).
- The save root (docs/SAVES.md), with one folder per edition below it: `saves/pc` (the PC game's own format), `saves/xbox`
  (the Xbox title's save area), `saves/ps2` (memory card image). Saves are never converted between editions.

Per edition (in its core):

| | PC | Xbox | PlayStation 2 |
|---|---|---|---|
| Guest code | x86, `generated_fast64` | x86, its own generated pages | MIPS R5900 (EE), new generator back end |
| System layer | Win32 subset (legacy_win32) | xboxkrnl exports (threads, files, events), by ordinal | EE kernel calls, IOP modules (cdvd, pad, mc, sound) as services |
| Graphics | Direct3D 9 facade → bgfx | the title's own linked Xbox D3D writes NV2A push buffers: translated to bgfx | GS packets through VIF/VU1 microcode: translated to bgfx |
| Audio | DirectSound → NUE | Xbox DirectSound (linked into the title) → NUE | SPU2 voices → NUE |
| Data | the PC install | files from the user's own Xbox disc | files from the user's own PS2 disc |
| Mods | `mods/*_spec.json` by PC address | a spec of its own by Xbox address | a spec of its own by PS2 address |

Function matching between the three (the comparison the user asked for) is an output of the generator sessions: a table of guest
addresses per edition for the same function. The launcher does not need it; mods may use it later to carry a fix from one edition to another.

## What stays out of the public repository

Per the user's rule for the consoles: the Xbox and PS2 executables, their generated code, their exports and anything dumped from the
discs (including the function-match tables, until the user decides otherwise) live in the user's local folders. The repository holds
the generator, the cores' hand-written runtime and platform code, the launcher's picker and this note. The integration session does
not merge a branch that carries any of those files and tells the main session if it sees one.

## Order of work

1. Xbox core boots headless from the user's files (a `--boot-xbox` mode of the runner, like `--boot64`), no launcher change.
2. Generator namespace option; `nfsu2_fast64` becomes `nfsu2_core_pc` with no change in behaviour (the PC tests and the headless boot
   must give the same results).
3. `--edition` in the launcher, with the PC edition as default and the Xbox core linked when present.
4. PS2: the MIPS back end and its runtime, then the same steps.
