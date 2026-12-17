# NFS Underground 2 - NUE, v0.1.0

The first general version of the 64-bit static recompilation. Every branch with live work is brought together on `integrate-port`,
on NUE-Engine **v0.2.0** (`60a2134`, API 0.2.0). Status: **experimental**. Tag: `v0.1.0` (annotated) on commit **`da5fd0f`**,
the commit every check below ran on. `main`, the default branch, carries on after it. There is no GitHub Release.

You need your own copy of the game (PC, the supported `SPEED2.EXE`). No game data files are in the package.

## What is in

**Program**
- `nfsu2_launcher64`, one 64-bit program on NUE (SDL3 window, bgfx graphics, NUE audio and input), the whole game translated ahead of time (AOT): no interpreter or JIT runs game code.
- Windows x64 package `dist/NFSU2-x64` (`tools/package_launcher64.py`): no DLLs next to the exe, `launcher.ini` with every option.

**Platform layers**
- Win32, DirectInput, Direct3D 9 (on bgfx through NUE's legacy-d3d9 layer) and DirectSound (NUE layer, now on every 64-bit host: Windows, Linux, Android).
- DirectInput: the system mouse always exists, as on Windows; pad GUIDs use the whole 32-bit pad id (synthetic touch pad and real pads never share one).
- Frame wait: the game's spin loop becomes a precise sleep (`frame_wait=sleep`, default): about 60 fps at a quarter of a core.
- Upscaling through NUE's upscale module (`[upscale]` in `launcher.ini`, `--upscaler`, `--render`): the game renders at a size
  with the screen's aspect ratio and a spatial upscaler draws it into the window; `auto` picks SGSR 1, then FSR 1, then bilinear
  on phones and tablets, and is off elsewhere.
- The desktop resolution is always in the game's resolution list.

**Files, saves and packages**
- The game's files through NUE's virtual file system and `.nuepack` packages; the original bytes are rebuilt from the package.
- Folder layouts `system` (Windows, Linux x86_64) and `app` (Android, iOS, macOS, Linux aarch64); saves in `saves/NFS Underground 2`.
- The whole game in one expansion file (OBB): stored entries served by mapping, no game folder needed. Android plays from the OBB only.
- Tools: `make_nuepack.py`, `make_obb.py`, `prepare_android_data.py`, `make_game_manifest.py`.

**Mods (all ported to 64 bits)**
- Widescreen (ThirteenAG's), with the mouse mapping fixed in menus, races and framed windows.
- World detail up to `extreme`, `full_map` (ForceLOD 2 port, MIT), graphics and interface mods, gamma, registry.
- Console hub: PlayStation 2 and Xbox front ends from the user's discs, native button icons, live pad detection, the loading screen with the pad; `--xbox`, `--playstation` (`--ps2`), `--pc`.

**Touch (mobile)**
- Touch HUD (`modules/touch_hud`): on-screen controls, the game's HUD laid out for touch (`[touch] hud_layout`), drag HUD, main menu bar that follows swipes, taps that move the game's pointer before pressing.
- The user's touch assets in `touch_assets/`.

**Android**
- `android/` project and the `android-arm64` CI job: `libmain.so` and a debug APK (`nfsu2-android-apk` artifact).
- Android plays from the expansion file (OBB) only; `console.log` on the device; FSAA off by default.

## What is not verified

- **Android:** the APK started on one phone (Nothing A015, Android 16) up to the translated code; a full play-through on the phone is not confirmed.
- **Linux x64:** built and linked in CI; not played.
- **iOS:** not built for this version (waiting for the Apple account).
- **32-bit:** not built and not tested. Only 64-bit is supported.
- **Widescreen mouse fix:** not yet confirmed by the user in the game; the minimap with the widescreen mod is still misplaced.
- 47 of 768 packages are not rebuilt from `.nuepack` yet (they fall back to the loose file); they wait for NUE's asset exporter fix.

## Checks run for this version

On Windows x64, on NUE v0.2.0:
- full build; ctest 83/83 (`fast64_boot` failed once and passed 3 of 3 on rerun: a known race in the order of two threads' imports);
- `tools/test_launcher64.py` 27/27;
- headless boot (`speed_fast64 --boot64`, mods on): 60 fps, no stop;
- package `dist/NFSU2-x64` built;
- `port64` CI run 49963685129 on `da5fd0f`: linux-x64 and android-arm64 success.

Commits after `da5fd0f` (on `main` from `1285dd3`: no multisampling by default on Android, the upscaler chosen by the GPU's
maker, the game's audio threads paused while the app is in the background) are not part of v0.1.0.

## Not included

- `console-ps2-details`: only its notes and Python tools are in (`DETAILS_PS2.md`, `ps2_constants.py`, `ps2_glyph_table.py`);
  `tools/ghidra_ps2/` waits for the user's go-ahead.
- `private-experiment` (the old 32-bit line, October 2026), `nuepack-mali`, `nuepack-script` (already here under other commits), `bgfx`'s provisional AI-policy note.
