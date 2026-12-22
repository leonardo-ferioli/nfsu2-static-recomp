# The Xbox and PlayStation 2 executables as C++, to compare them with the PC game

The game that runs is always the PC one. The two console executables are translated to C++ to read them, to run single functions of them, and to pair
their functions with the PC's, so that what a console does differently can be reproduced in the PC game (the console hub). There is no console edition
to start (docs/LAUNCHER_EDITIONS.md is discarded).

**Nothing that comes from a disc is in this repository**: not the executables, nor the exports, the C++, the tables of paired functions or their
texts. They stay in a folder next to it (`console_recomp`, called `R` below); the repository has the tools, this page and tests on made-up data.

```
R/xbox/   default.xbe  default.flat  sections.json  seeds.txt  ghidra_xbe/  export/  generated/
R/ps2/    SLES_527.25  ghidra_ps2_n32/  export/  generated/  ps2_run.exe
R/compare/  pc.json  xbox.json  ps2.json  known.json  table.json  table.csv  screens.json  view.db
```

## Xbox

`default.xbe` is x86 for a Pentium III, so it goes through the PC's generator. `tools/xbe_image.py` lays it out flat; Ghidra analyses it.

| step | command |
| --- | --- |
| export | `tools/console_export/export.sh R/xbox/ghidra_xbe nfsu2_xbe default.flat R/xbox/sections.json R/xbox/export seed=R/xbox/seeds.txt` |
| look for code Ghidra left out | `python tools/console_export/find_gaps.py ...`, and export again until it adds nothing |
| translate | `python tools/generate_fast.py --program R/xbox/export --original R/xbox/default.flat --host x86_64 --out R/xbox/generated` |
| compile | `python tools/cross_gate.py R/xbox/generated x86_64-pc-windows-msvc --jobs 4 --out <objects>` |

`sections.json` lists the sections: `[{"name", "start", "size", "code"}]`. `--program` leaves the mods and the PC's own entry points out. It changes nothing
of the PC's output.

What the PC game did not need and the Xbox does: `PSHUFW`, `PMULHUW`, `MINPS`, `MAXPS` (userops_pure.hpp), and branches inside one instruction with a
4-byte offset (`BSF`, `BSR`). What is translated to a fault, because it needs the console: `IN`/`OUT`, `INT 2Dh`, `SGDT`, `CLI`/`STI`, `HLT`. There is
no Xbox kernel, Direct3D or DirectSound here: a function that calls one stops there.

## PlayStation 2

`SLES_527.25` is MIPS for the Emotion Engine (R5900). Ghidra has no language for it, and its generic MIPS64 is not enough: of the 863,982 words of
code it leaves 33 % undecoded and reads 1.3 % as other instructions (`SQ` comes out as DSP arithmetic). `python tools/ps2_coverage.py <ELF> [<export>]`
counts it. So the translator works from the machine words:

| step | command |
| --- | --- |
| translate | `python tools/generate_ps2.py R/ps2/SLES_527.25 --out R/ps2/generated --entries R/ps2/export/manifest.json` |
| compile | `clang++ -std=c++20 -O1 -I. -c` each file, then `ps2/ps2_run.cpp` with them |
| run one function | `ps2_run <ELF> <address> [a0=value ...] [w:<address>=<word>] [r:<address>=<answer>] [d:<address>:<words>] [trace]` |
| test | `python ps2/ps2_tests.py <work folder>` |

`tools/ps2_isa.py` is the instruction table, `ps2/ps2_runtime.hpp` the state and the operations. One C++ function per game function, a comment with the
assembly on each line. Covered: the integer instructions, the 128-bit ones the game uses, the floating point with the EE's own rules (no infinities, no
denormals, results truncated), VU0 in macro mode. Not covered: the VU1 programs (`.vutext`, graphics), the hardware registers and the kernel. The game
starts no VU0 microprogram from its code. The estimates of the last bit of `DIV`, `SQRT` and VU operations follow truncation; they were not checked
against a console.

## Pairing the functions

```
python tools/console_model.py pc   export               R/compare/pc.json
python tools/console_model.py xbox R/xbox/export        R/compare/xbox.json
python tools/console_model.py ps2  R/ps2/SLES_527.25    R/compare/ps2.json R/ps2/export
python tools/console_table.py R/compare
python tools/console_screens.py export R/xbox/export R/ps2/SLES_527.25 R/compare
```

`console_model.py` lists what each function mentions; `console_match.py` pairs two versions and says in its header what counts as evidence;
`console_table.py` pairs the three and compares each pair. A pair has a confidence and a verdict:

| verdict | meaning |
| --- | --- |
| identical | the same instructions, addresses aside (PC and Xbox only) |
| equivalent | the same texts, constants and calls; the instructions differ |
| equivalent? | only calls to functions without a pair differ |
| changes | a text, constant or call is only on one side. **A compiler that copies a small function into its caller also gives this**: read it before believing it |
| no data | nothing to compare but the size |

How good it is: `console_match.py A B - --holdout` hides a fifth of the pairs found by their own mentions and looks at what comes back by the other
evidence. The hidden ones are functions with a lot to say, so the figure is kinder than for the small ones. `known.json` holds pairs established by
reading (`[{"pc": "4c8b80", "xbox": "e09c0", "ps2": "249148"}]`); they are used as evidence.

The three executables have the same table of screens, 28 bytes a record: name, function that makes the screen, hash of the name, flags, 0, size of the
object, 0. PC 0x7f7dc8 (180 records), Xbox 0x3a13f0 (173), PlayStation 2 0x5121f8 (174). `console_screens.py` compares them.

## What the consoles have and the PC does not

| tool | what it compares |
| --- | --- |
| `console_files.py <PC folder> <Xbox ISO> <PS2 ISO> R/compare/files.json <programs>` | the files of the discs, by the names the programs write (the disc's index has only hashes) |
| `console_texts.py R/compare/texts.json pc=<LANGUAGES> xbox=... ps2=...` | the language files, by label |
| `console_textures.py R/compare/textures.json pc=<folder> ...` | the names of the interface's textures |
| `console_packages.py R/compare/packages.json <Labels.bin> pc=<folder> ... -- <programs>` | the objects and animations inside the screens all of them have |
| `console_labels.py R/compare <Labels.bin> ...` | the texts each version's code names: a function that fills a menu names the title of each entry, so its difference is the menu's. Run it again after `console_table.py` and before the page below, which shows labels by name (`constants.json`) |

| `console_differences.py R/compare [FIRST-LAST ...]` | what the code of the consoles names (texts, objects of a screen, textures, numbers) that its twin on the PC does not, nor what the twin calls: the "changes" above without the inlining. Run it after `console_table.py` |

A name's hash is the same everywhere (labels, textures, screen objects, files): from 0xFFFFFFFF, `h = h * 33 + letter`, in capitals.

## Reading them side by side

```
tools/console_export/decompile.sh R/xbox/ghidra_xbe nfsu2_xbe default.flat R/compare/xbox_c.jsonl.gz      (and pc_c, ps2_c)
python tools/console_view.py R/compare --build --pc-export export --xbox-export R/xbox/export --ps2-elf R/ps2/SLES_527.25 --ps2-generated R/ps2/generated
python tools/console_view.py R/compare
```

For the PlayStation 2, decompile a second time with `returns` at the end and append the output to the first (`cat second >> first`): Ghidra takes the
allocator for a function that never returns and cuts every function that makes an object.

The last one opens a page served only on this computer: the list of functions with a search box, and the code in two or three columns with paired
functions and data under one name, so what is left coloured is what differs. For the PlayStation 2, Ghidra's C is wrong where it misreads an instruction;
the C++ and the assembly are right.
