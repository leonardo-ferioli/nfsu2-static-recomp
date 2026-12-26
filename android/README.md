# The Android APK of the port

An APK that runs `nfsu2_launcher64` on an arm64 phone: NUE's activity (SDL3 underneath, `org.nue.engine.NueActivity`) around `libmain.so`, which holds the port, NUE's
Android layer and SDL3 (target `nfsu2_launcher64` of the root CMake, `ANDROID` branch). `PortActivity` loads only `main` (there is no separate `libnue.so`).

**Status.** Built by the CI (workflow `port64`, job `android-arm64`). **Nothing of it has run on a device yet.** arm64-v8a only, the guest's x87 in `double`, 16 KB pages,
minSdk 29 / targetSdk 35, debug key (debuggable: `adb shell run-as org.nue.nfsu2 ...` works).

## What is in the APK, and what is not

| in the APK | not in the APK (public repository, public CI artifacts) |
|---|---|
| `libmain.so` (the port; the guest image is inside), the Java of NUE and SDL3, the manifest, `launcher.ini.in` | the game's data (GLOBAL, CARS, TRACKS...) |
| the touch assets (`android/app/src/main/assets/touch/`: `touch_layout.ini`, `touch_layout_drag.ini`, `tactil_v1.ini`, `hud_aaa/`, 7.9 MB), committed by the user's decision | |

## Get the APK

1. GitHub, repository `nfsu2-static-recomp`, tab Actions, workflow `port64`, the run of the branch you want: artifact **`nfsu2-android-apk`** (zip with `app-debug.apk`).
   Or with the GitHub CLI: `gh run download <run id> -n nfsu2-android-apk -D apk`.
2. Nothing else: the touch assets are already inside. (`tools/add_touch_assets.py` is only for trying other assets: it replaces `assets/touch/` of a built APK and signs it again with this PC's debug key.)

## Install and first start

```
adb install -r nfsu2-touch.apk
adb shell am start -n org.nue.nfsu2/.PortActivity
```

The first start makes the app's files folder and fills it (without the expansion file the launcher stops saying where it looked for it). The files folder is
`/sdcard/Android/data/org.nue.nfsu2/files/` (adb can read and write it; the app does not need any permission for it; **uninstalling the app deletes it**: pull what you want to keep first, and
install new APKs over the old one with `adb install -r`, never uninstall first).

```
files/
  launcher.ini        made once from the APK's template: [launcher] game_dir, log_dir, [touch] hud=touch, hud_layout=tactil_v1, assets=<files>/touch. Edit it, adb push it back.
                      `[launcher] orientation=portrait` starts the game upright (or hold the app's icon and choose the portrait shortcut); it is chosen at the start, not while playing.
  launcher_args.txt   optional: command-line words, separated by spaces (e.g. --hud classic)
  touch/              the touch assets, copied out of the APK on the first start of each installed APK (writable: the HUD lab writes its layouts here).
  touch.bak/          what `touch/` was before the last APK replaced it
  game/               the game's own folder (see below)
  logs/               nfsu2_launcher64.log, console.log
  nfsu2/              the app's data: saves/, mods/, packs/ (converted textures), made by the launcher
```

## The game's data (not in the APK): one expansion file

The phone plays from **one expansion file made on a PC**, nothing else: `main.1.org.nue.nfsu2.obb`, the whole game (772 files: the textures already
converted to ASTC for Mali and the other ASTC GPUs, every other file stored as it is; a zip with stored entries, read in place, nothing extracted). No
Documents folder, no permission, no conversion on the phone. `PortActivity` tells the launcher where Android's OBB folder is (`--obb-dir`); without the file
the launcher stops and says where it looked.

On the PC (game data: never commit it, never put it in a CI artifact):

```
python tools/prepare_android_data.py --package org.nue.nfsu2 --version 1 --game "<the PC game folder>" --packs "<the ASTC .nuepack folder>" --out "<output>" --unrebuildable <NOREB list>
```

checks every one of the manifest's 772 files against its SHA-256 and writes `<output>/Android/obb/org.nue.nfsu2/main.1.org.nue.nfsu2.obb`. On the phone:

```
adb shell mkdir -p /sdcard/Android/obb/org.nue.nfsu2
adb push "<output>/Android/obb/org.nue.nfsu2/main.1.org.nue.nfsu2.obb" /sdcard/Android/obb/org.nue.nfsu2/
```

The saves and the game's settings go to the app's data folder (`nfsu2/saves`). Big files rebuilt from a package or mapped from the OBB are written to
`logs/nfsu2_launcher64.log` with their time and the process' memory (`pack: rebuilt ...`, `pack: mapped ...`).

Files `adb push` puts in `Android/data/org.nue.nfsu2/` belong to the shell user and the app cannot read them on Android 16 (tested on a Nothing A015):
the game never goes there.

## Touch assets without the APK

If the APK has none inside, push them to the folder the launcher reads (`[touch] assets=` in `launcher.ini`, by default `files/touch`):

```
adb push "<new assets touch>/touch_layout.ini" "<new assets touch>/touch_layout_drag.ini" "<new assets touch>/tactil_v1.ini" /sdcard/Android/data/org.nue.nfsu2/files/touch/
adb push "<new assets touch>/hud_aaa" /sdcard/Android/data/org.nue.nfsu2/files/touch/
```

## Reading the logs

```
adb logcat -c
adb logcat -s NFSU2:V NUE:V SDL:V SDL/APP:V DEBUG:V AndroidRuntime:E
adb logcat -b crash
adb pull /sdcard/Android/data/org.nue.nfsu2/files/logs
```

`NFSU2` is `PortActivity` (the files folder and the launcher arguments it chose), `NUE` the engine's Android layer, `SDL`/`SDL/APP` SDL3. The launcher's own log is
`logs/nfsu2_launcher64.log` (what it found, the HUD it chose, the touch layout) and `logs/console.log` (what the guest layers print).

## Building by hand

The CI is the build. The steps it runs (Linux, NDK r28c, JDK 21, Gradle 9.8.2, SDK platform 36 and build tools 36.0.0):

1. `python tools/generate_fast.py --host aarch64 --export-only --out generated_fast64`
2. CMake with the NDK toolchain (`-DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29`), target `nfsu2_launcher64` -> `build/libmain.so`
3. copy it to `android/build/native/arm64-v8a/` and run `gradle :app:assembleDebug -Pnfsu2.libs=build/native` in `android/`.

Local builds of other targets than Windows are not made on this project's PC.
