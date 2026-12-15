# The app's folders, the load order and the first-start conversion

## Which hosts use it: the layout switch

The user's rule: **Windows and Linux x86_64 use the system's usual folders** (the game folder as always, `--game-dir`; the saves where the game puts them; no `NUE Recomp` tree, no
conversion; `.nuepack` packages stay optional with `--pack-dir` / `--pack-policy`, loose files first by default). **Android, iOS, macOS and Linux aarch64 use the tree below.**

`platform/app_folders.hpp`: `Layout { system, app }`, `default_layout()` by compile target (`_WIN32` / x86_64 Linux: system; Android, iOS, macOS, Linux on ARM: app), forced with
`--layout system|app` or `[launcher] layout=` (so the tree can be tried on x64). `AppFolders::layout` carries the result; with `system` the launcher makes and reads none of the
folders, converts nothing and adds no Documents candidate. The saves session reads the same switch (`AppFolders::saves` only with `app`).

One set of folders per game, the same layout on every app-layout host. Code: `platform/app_folders.*` (where the folders are), `platform/nue/nue_overlay_storage.*` (mods),
`platform/nue/nue_pack_storage.*` (packages), `platform/nue/pack_convert.*` (conversion), wired in `launcher64.cpp`. `<game>` is one constant, `[launcher] game_id=`
(default `nfsu2`; letters, digits, `-`, `_`).

```
<app data>/<game>/
    saves/          profiles and settings            (the saves session: how the game's own "NFS Underground 2" folder maps onto it is save_location.hpp's job)
    mods/           ASSET mods: loose files in the game's own folder layout, they win over the packages
    packs/main/     the converted assets (.nuepack), the equivalent of the OBB
    packs/patch/    updates: same layout, win over main
<documents>/NUE Recomp/<game>/     the user's copy of the PC game (GLOBAL, CARS, TRACKS...): read only for the app, never modified, never deleted
```

`mods/` are asset mods, not the launcher's native mods (widescreen, detail, pacing...): those are compiled in and configured in `launcher.ini`.

## Where, per host (`platform/app_folders.cpp`, tested with a made-up environment in `app_folders_tests`)

| host | `<app data>` | `<documents>` |
|---|---|---|
| Windows (only with `--layout app`: not used by default) | `%LOCALAPPDATA%\NUE Recomp\<game>` | `%USERPROFILE%\Documents\NUE Recomp\<game>` |
| macOS | `~/Library/Application Support/NUE Recomp/<game>` | `~/Documents/NUE Recomp/<game>` |
| Linux | `$XDG_DATA_HOME` (`~/.local/share`)`/NUE Recomp/<game>` | `$XDG_DOCUMENTS_DIR` (`~/Documents`)`/NUE Recomp/<game>` |
| Android | NUE's `user` root = `Android/data/<package>/files/<game>` | shared storage `Documents/NUE Recomp/<game>` (`/storage/emulated/0/Documents/...`), needs the user's grant |
| iOS | NUE's `user` root = the app's Application Support `/<game>` | the app's `Documents/NUE Recomp/<game>` (visible in Files) |

The user's two folders can be named with `--app-data-dir DIR` / `app_data_dir=` (the folder that holds `saves/`, `mods/`, `packs/`) and `--source-dir DIR` / `source_dir=`
(the PC copy). `--game-dir` still names the game folder directly (a developer's install); without it the game folder is looked for in the program's folder, the working
directory, the user's copy (`<documents>/NUE Recomp/<game>`) and last `<app data>`.

Not decided here, to be settled with the saves session and nue-core:
* The Windows saves of the original game live in `%LOCALAPPDATA%\NFS Underground 2`; whether the port moves them under `saves/` is the saves session's decision (`save_location.hpp`).
* NUE has no `documents` root (`nue/storage.h`: data, user, cache, settings, temp). Until it has one, Documents is derived from the environment (Windows: `%USERPROFILE%\Documents`,
  which a OneDrive-redirected Documents folder makes wrong: the real folder needs `SHGetKnownFolderPath`; macOS and Linux: `HOME`/XDG; Android: a constant; iOS: nothing). The
  launcher already asks NUE for a root called `documents` first (`nue_vfs_has_root("documents")`), so adding one in the engine needs no change here. Requested from nue-core.

## Load order

For a file the game asks for (`data:GLOBAL/GLOBALB.BUN`), first match wins:

1. `mods/` (loose file)
2. patch: `packs/patch/` (packages), then the patch expansion files (`patch.<version>.<package>.obb`, the higher version first)
3. main: `packs/main/`, then the main expansion files (`main.<version>.<package>.obb`)
4. the user's copy of the PC game (the unconverted loose file, the fallback)

Expansion files (`.obb`) are looked for in `Android/obb/<package>/` (found from NUE's user root, `Android/data/<package>/files`), in the app's `packs/` folder, and in `--obb-dir`.

Writes (saves) go to the lower layer, never into `mods/` or a package. `--pack-dir DIR` (a developer's folder of packages) goes in front of patch; `--pack-policy loose`
swaps 3 and 4 (the loose file before the packages). A package NUE cannot rebuild falls back to the loose file. See `docs/NUEPACK_STORAGE.md` for what a package serves
(original bytes of `.BUN`/`.BIN`; a `.LZC` compressed again).

## First start: converting the user's copy

`convert_assets` in `launcher64.cpp`, after nue_gfx exists (the GPU decides the variant), before the game starts:

* **What for.** On a GPU without BC (Mali, Adreno, Apple) a package holds the textures the way the GPU samples them (ASTC, ETC2, PVRTC): `nue_pack_variant_for_caps` over
  `nue_gfx_get_tex_caps`. On a BC GPU (Windows, Linux, Mac) nothing is converted: the loose files are read as they are. `--convert-assets auto|on|off` (`convert_packs=`),
  `--pack-variants astc,etc2` (`pack_variants=`, default auto = the GPU's).
* **What is read.** The `.BUN/.LZC/.BIN` files of the user's copy (not `UserFiles`, not `VINYLS.BIN`: 640 MB a car, no GPU format to gain). The folder is only read.
* **Verified.** Each file is checked against `assets/game_manifest.txt` (SHA-256 and size of every resource file of the game the port was made for, compiled into the program;
  `tools/make_game_manifest.py`) before it is converted. A file that differs is reported and not converted (the loose file stays the fallback); a file the manifest does not know
  is left alone; a file the manifest lists and the folder lacks is reported.
* **Resumable.** A package is written as `X.nuepack.part` and renamed when whole; `packs/main/convert_state.txt` records every finished file (size, time, variants). A run that
  is cut short (the phone locked, the app closed) continues with the files that are left; a changed source or another variant set converts that file again; a package that was
  deleted is made again. Workers: `pack_jobs=` (default 2) files at the same time, biggest first.
* **Progress.** The launcher log (`nfsu2_launcher64.log`): every two seconds "N / M files, P% of the bytes (file)". A screen is the NUE UI's job when there is one.
* **Cost, measured** (Windows x64, Release, `nue_pack_real_tests --convert-to`, the user's PC copy, ASTC variant, 2 jobs, quality fast): 768 packages written and 6 non-containers skipped in
  **98.5 s**, 788 MB of source files -> 1187 MB of packages (source variant + ASTC), peak memory of the process **674 MB** working set (the two streaming tracks of 118 and 120 MB
  are the peak: the builder holds a container and its package), a second run finds all 768 done in 1.3 s, and 721 of them rebuild the original files byte for byte (the other 47
  are the exporter problem of `docs/NUEPACK_STORAGE.md`; they are read from the user's copy). A phone will take several times longer: not measured.

## The expansion file (OBB) made on a PC

`tools/make_obb.py` makes the precompiled package from the user's PC files, in one file, so a device can be tried without waiting for the conversion:

```
python tools/make_obb.py --package <package> --version 1 --game "<game folder>" --nue-pack <nue_pack.exe> --platform mali --out out/      # converts (ASTC for Mali) and stores
python tools/make_obb.py --package <package> --version 1 --packs "<folder of .nuepack>" --out out/                                    # from packages made already (make_nuepack.py)
python tools/make_obb.py --package <package> --version 2 --kind patch --packs "<new packs>" --base "<main packs>" --out out/         # a patch: only what differs
adb shell mkdir -p /sdcard/Android/obb/<package>
adb push out/main.1.<package>.obb /sdcard/Android/obb/<package>/
adb push out/patch.2.<package>.obb /sdcard/Android/obb/<package>/                       # optional
adb push my_file.BIN /sdcard/Android/data/<package>/files/<game>/mods/GLOBAL/          # one changed file in mods/: no rebuild of anything
```

`--platform` takes `mali` (ASTC), `android` (ASTC + ETC2), `apple`, `pc`, `all` (`tools/make_nuepack.py`). The output is `main.<version>.<package>.obb` / `patch.<version>.<package>.obb`
(the Android convention), the version being the number you give.

Format: **a zip whose entries are stored, not compressed**, one `.nuepack` per entry named as in the game's folder (`GLOBAL/GLOBALA.BUN.nuepack`), no zip64 (under 4 GB: the packages for
one GPU family are 1.2 GB). Why: any tool can make and list a zip, and Android's own OBB convention is a zip; the packages inside already compress where it pays (their chunks are
JDLZ) and hold texture data that the GPU takes as it is; and the program does not extract anything: `PackStorage` reads the central directory once, then maps each package's range out
of the file (`nue_file_map`, an `mmap`/`MapViewOfFile` of the entry) and opens it from memory (`nue_pack_open_memory`), so the operating system pages in only what a rebuild reads.
Compressing the zip would force an extraction into memory. Reading is tested with a synthetic file (`nue_storage_tests`) and with the file `tools/make_obb.py` makes
(`nue_pack_real_tests --obb`).

## Android and iOS: how the user's copy is read (design; nothing here ran on a device)

* Android 11 and later: an app cannot read `Documents/NUE Recomp/<game>` by path unless it holds all-files access; the supported way is the Storage Access Framework. First
  start: NUE's `nue_import_start` with `NUE_IMPORT_SOURCE_PICKER` (the user picks the folder once; NUE keeps the persistent grant) copies the files (`NUE_IMPORT_SKIP_EXISTING |
  NUE_IMPORT_VERIFY`, with the manifest: resumable and verified) into a staging folder of the app, `convert_assets` converts from there, and the staging folder is deleted when
  the packages are complete. The user's files in Documents are only read by the copy. Staging needs the free space of the PC copy (1.9 GB) until the conversion ends; the
  alternative of reading through file descriptors needs a descriptor-based reading API in NUE's assets module.
* `packs/main` can also be an OBB (`Android/obb/<package>/`) mounted as a package root; `PackStorage` takes any NUE-readable folder.
* iOS: the user copies the PC files into the app's `Documents/NUE Recomp/<game>` with Files or Finder (`UIFileSharingEnabled`, `LSSupportsOpeningDocumentsInPlace`); the app reads
  them directly, no picker. macOS builds run only on GitHub Actions: nothing of the macOS or iOS paths has been run.
