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

The first start makes the app's files folder and fills it (the game is not there yet, so the launcher stops saying where it looked). The files folder is
`/sdcard/Android/data/org.nue.nfsu2/files/` (adb can read and write it; the app does not need any permission for it; **uninstalling the app deletes it**: pull what you want to keep first, and
install new APKs over the old one with `adb install -r`, never uninstall first).

```
files/
  launcher.ini        made once from the APK's template: [launcher] game_dir, log_dir, [touch] hud=touch, hud_layout=tactil_v1, assets=<files>/touch. Edit it, adb push it back.
  launcher_args.txt   optional: command-line words, separated by spaces (e.g. --hud classic)
  touch/              the touch assets, copied out of the APK on the first start of each installed APK (writable: the HUD lab writes its layouts here).
  touch.bak/          what `touch/` was before the last APK replaced it
  game/               the game's own folder (see below)
  logs/               nfsu2_launcher64.log, console.log
  nfsu2/              the app's data: saves/, mods/, packs/ (converted textures), made by the launcher
```

## The game's data (not in the APK)

**Not with `adb push` into `files/game`.** What `adb push` writes under `/sdcard/Android/data/<package>/` belongs to the `shell` user, and on Android 16 (Nothing A015, tested) the
app cannot see it: the launcher says it does not find the folder with `GLOBAL`. The data goes into the app's private storage instead, with `run-as` (the APK is debuggable),
streamed from the PC, no permission and no root. The launcher recognises the game folder by its `GLOBAL` folder, reads it, and on a GPU without BC textures converts it on the
first start into `nfsu2/packs/main` (needs about the size of the copy again in free space). `launcher.ini` (made on the first start) points `game_dir` at
`/data/user/0/org.nue.nfsu2/files/game`.

PowerShell, from the PC's game folder (the one that holds `GLOBAL`), one folder at a time (`adb exec-in` is in platform-tools 35 or later):

```
adb exec-in "run-as org.nue.nfsu2 sh -c 'mkdir -p files/game'"
tar -cf - GLOBAL FRONTEND LANGUAGES SUBTITLES CREDITS NIS SOUND SDATA CARS TRACKS MOVIES | adb exec-in "run-as org.nue.nfsu2 sh -c 'tar -xf - -C files/game'"
```

(1.7 GB; about 4-6 MB/s over wifi. `.log` files, executables and dumps of a developer's folder are not needed.) The other ways exist in the code (`docs/APP_FOLDERS.md`): the
precompiled OBB (`tools/make_obb.py`, `adb push main.1.org.nue.nfsu2.obb /sdcard/Android/obb/org.nue.nfsu2/`: the OBB folder is the app's to read, whether the
shell-owned file is readable there is not tested) and the user's copy through the Storage Access Framework (a design, not wired to a picker yet).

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
2. CMake with the NDK toolchain (`-DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26`), target `nfsu2_launcher64` -> `build/libmain.so`
3. copy it to `android/build/native/arm64-v8a/` and run `gradle :app:assembleDebug -Pnfsu2.libs=build/native` in `android/`.

Local builds of other targets than Windows are not made on this project's PC.
