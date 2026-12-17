#!/usr/bin/env python3
"""Puts a libmain.so built on this PC into an APK built by the CI, aligns it for 16 KB pages and signs it with this PC's debug key.

The Java side of the APK (NUE's and SDL3's activity, the manifest, the assets) changes rarely; the port's native code changes all the time. So the APK is made
once by the CI (workflow port64, job android-arm64) and every local build of libmain.so goes into it here, without Gradle:

    cmake -S . -B build_android -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=<ndk>/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26
    cmake --build build_android --target nfsu2_launcher64
    python android/tools/swap_libmain.py --apk app-debug.apk --lib build_android/libmain.so --out nfsu2-local.apk

libmain.so is stored uncompressed (the manifest has extractNativeLibs=false: Android maps it straight out of the APK) and zipalign -P 16 puts it on a 16 KB
boundary. Signing: ~/.android/debug.keystore (made by Android's tools; --keystore names another), always the same key, so the APK installs over the old one
(adb install -r) and keeps the app's data. Needs the Android SDK build tools (zipalign, apksigner) and a Java runtime for apksigner.

Only for a libmain.so of the same sources as the APK's Java side: when PortActivity, NUE's Java, the manifest or the assets change, the base APK must come from
the CI again.
"""
import argparse
import os
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

LIB = "lib/arm64-v8a/libmain.so"


def find_build_tools(explicit):
    if explicit:
        return Path(explicit)
    roots = [os.environ.get("ANDROID_HOME"), os.environ.get("ANDROID_SDK_ROOT")]
    local = os.environ.get("LOCALAPPDATA")
    if local:
        roots.append(str(Path(local) / "Android" / "Sdk"))
    roots.append(str(Path.home() / "Android" / "Sdk"))
    for root in roots:
        if root and (Path(root) / "build-tools").is_dir():
            versions = sorted((Path(root) / "build-tools").iterdir())
            if versions:
                return versions[-1]
    sys.exit("Android SDK build tools not found (set ANDROID_HOME or pass --build-tools)")


def tool(folder, name):
    for candidate in (folder / name, folder / (name + ".exe"), folder / (name + ".bat")):
        if candidate.is_file():
            return str(candidate)
    sys.exit(f"{name} not found in {folder}")


def is_signature(name):
    upper = name.upper()
    return upper.startswith("META-INF/") and (upper.endswith(".SF") or upper.endswith(".RSA") or upper.endswith(".EC") or upper.endswith(".DSA") or upper == "META-INF/MANIFEST.MF")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--apk", required=True, help="the APK built by the CI (app-debug.apk)")
    ap.add_argument("--lib", required=True, help="libmain.so built for arm64-v8a")
    ap.add_argument("--out", required=True, help="the APK to write")
    ap.add_argument("--keystore", default=str(Path.home() / ".android" / "debug.keystore"))
    ap.add_argument("--ks-pass", default="android")
    ap.add_argument("--key-alias", default="androiddebugkey")
    ap.add_argument("--build-tools", default=None)
    args = ap.parse_args()

    src, lib, out = Path(args.apk), Path(args.lib), Path(args.out)
    for path, what in ((src, "APK"), (lib, "libmain.so")):
        if not path.is_file():
            sys.exit(f"{what} not found: {path}")
    keystore = Path(args.keystore)
    if not keystore.is_file():
        sys.exit(f"keystore not found: {keystore} (it is made by Android's tools; or pass --keystore)")
    build_tools = find_build_tools(args.build_tools)
    zipalign, apksigner = tool(build_tools, "zipalign"), tool(build_tools, "apksigner")

    out.parent.mkdir(parents=True, exist_ok=True)
    tmp = out.with_suffix(".unaligned.apk")
    replaced = False
    with zipfile.ZipFile(src) as zin, zipfile.ZipFile(tmp, "w") as zout:
        for info in zin.infolist():
            if is_signature(info.filename):
                continue   # the CI's signature goes
            if info.filename == LIB:
                entry = zipfile.ZipInfo(LIB, date_time=info.date_time)
                entry.compress_type = zipfile.ZIP_STORED   # mapped straight out of the APK
                entry.external_attr = info.external_attr
                with lib.open("rb") as f, zout.open(entry, "w", force_zip64=False) as w:
                    shutil.copyfileobj(f, w, 1 << 20)
                replaced = True
                continue
            zout.writestr(info, zin.read(info.filename), compress_type=info.compress_type)
    if not replaced:
        tmp.unlink()
        sys.exit(f"{LIB} is not in {src}")
    print(f"{LIB} replaced by {lib} ({lib.stat().st_size / 1e6:.1f} MB)")

    aligned = out.with_suffix(".aligned.apk")
    subprocess.run([zipalign, "-f", "-P", "16", "4", str(tmp), str(aligned)], check=True)
    tmp.unlink()
    subprocess.run([apksigner, "sign", "--ks", str(keystore), "--ks-pass", "pass:" + args.ks_pass, "--ks-key-alias", args.key_alias,
                    "--key-pass", "pass:" + args.ks_pass, "--out", str(out), str(aligned)], check=True)
    aligned.unlink()
    idsig = out.with_name(out.name + ".idsig")
    if idsig.exists():
        idsig.unlink()
    subprocess.run([zipalign, "-c", "-P", "16", "4", str(out)], check=True)
    subprocess.run([apksigner, "verify", str(out)], check=True)
    print(f"wrote {out} ({out.stat().st_size / 1e6:.1f} MB)")


if __name__ == "__main__":
    main()
