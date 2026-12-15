# The Android APK of the port

An APK that runs `nfsu2_launcher64` on an arm64 phone: NUE's activity (SDL3 underneath, `org.nue.engine.NueActivity`) around `libmain.so`, which holds the port, NUE's
Android layer and SDL3 (target `nfsu2_launcher64` of the root CMake, `ANDROID` branch). `PortActivity` loads only `main` (there is no separate `libnue.so`).

**Status.** Built by the CI (workflow `port64`, job `android-arm64`). **Nothing of it has run on a device yet.** arm64-v8a only, the guest's x87 in `double`, 16 KB pages,
minSdk 29 / targetSdk 35, debug key (debuggable: `adb shell run-as org.nue.nfsu2 ...` works).

## What is in the APK, and what is not

| in the APK | not in the APK (public repository, public CI artifacts) |
|---|---|
| `libmain.so` (the port; the guest image is inside), the Java of NUE and SDL3, the manifest, `launcher.ini.in` | the game's data (GLOBAL, CARS, TRACKS...) |
| the touch assets, **only** when `tools/add_touch_assets.py` put them in on the machine that has them | the touch assets (not published) |

## Get the APK

1. GitHub, repository `nfsu2-static-recomp`, tab Actions, workflow `port64`, the run of the branch you want: artifact **`nfsu2-android-apk`** (zip with `app-debug.apk`).
   Or with the GitHub CLI: `gh run download <run id> -n nfsu2-android-apk -D apk`.
2. Put the touch assets inside (on the PC that has them; re-signs with this PC's debug key, which makes every new APK install over the old one):
   ```
   python android/tools/add_touch_assets.py --apk apk/app-debug.apk --assets "C:\Users\Leonardo\Projects\NFSU2 REINGENIER\new assets touch" --out nfsu2-touch.apk
   ```
   It adds `touch_layout.ini`, `touch_layout_drag.ini`, `tactil_v1.ini` and `hud_aaa/` under `assets/touch/` (7.9 MB), aligns for 16 KB pages, signs, verifies.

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

Shortest way for a first test: the PC copy of the game, as it is, pushed loose into `files/game` (the launcher recognises the game folder by its `GLOBAL` folder, reads it, and on a GPU
without BC textures converts it on the first start into `files/nfsu2/packs/main`; needs about the size of the copy again in free space). No special permission, no PC tool:

```
adb shell mkdir -p /sdcard/Android/data/org.nue.nfsu2/files/game
adb push "<the PC game folder>/." /sdcard/Android/data/org.nue.nfsu2/files/game/
```

(`/.` after the folder pushes its contents; `GLOBAL` has to end up at `files/game/GLOBAL`.) The other ways exist in the code (`docs/APP_FOLDERS.md`): the precompiled OBB
(`tools/make_obb.py`, `adb push main.1.org.nue.nfsu2.obb /sdcard/Android/obb/org.nue.nfsu2/`) and the user's copy through the Storage Access Framework (a design, not wired to a picker yet).
The OBB needs the converter built for Windows and knowing the phone's GPU family; the loose copy needs neither.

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
