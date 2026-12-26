#!/usr/bin/env python3
"""Puts the touch assets inside a built APK (assets/touch/...), aligns it for 16 KB pages and signs it again.

The assets are already in the APK the CI builds (android/app/src/main/assets/touch). This replaces them with another set, in an APK downloaded from the CI:

    python android/tools/add_touch_assets.py --apk app-debug.apk --assets "C:/.../new assets touch" --out nfsu2-touch.apk

What goes in (from the assets folder): touch_layout.ini, touch_layout_drag.ini, tactil_v1.ini and the folder hud_aaa/ (--include changes the list).
The app copies them out of the APK on its first start (PortActivity), where the native code and the HUD lab read and write them as ordinary files.

Signing: with the debug key of this machine (~/.android/debug.keystore, made by Android's tools; --keystore names another), always the same, so a new APK installs over the
old one (adb install -r) and keeps the game's data. Needs the Android SDK build tools (zipalign, apksigner) and a Java runtime for apksigner.
"""
import argparse
import os
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

DEFAULT_INCLUDE = ["touch_layout.ini", "touch_layout_drag.ini", "tactil_v1.ini",
                   "touch_layout_portrait.ini", "touch_layout_drag_portrait.ini", "tactil_v1_portrait.ini", "hud_aaa", "portrait"]


def find_build_tools(explicit):
    if explicit:
        return Path(explicit)
    roots = [os.environ.get("ANDROID_HOME"), os.environ.get("ANDROID_SDK_ROOT")]
    local = os.environ.get("LOCALAPPDATA")
    if local:
        roots.append(str(Path(local) / "Android" / "Sdk"))
    roots.append(str(Path.home() / "Android" / "Sdk"))
    for root in roots:
        if not root:
            continue
        tools = Path(root) / "build-tools"
        if tools.is_dir():
            versions = sorted((p for p in tools.iterdir() if p.is_dir()), key=lambda p: [int(x) if x.isdigit() else 0 for x in p.name.split(".")])
            if versions:
                return versions[-1]
    sys.exit("Android build tools not found: pass --build-tools <SDK>/build-tools/<version> or set ANDROID_HOME")


def tool(build_tools, name):
    for suffix in ("", ".exe", ".bat"):
        candidate = build_tools / (name + suffix)
        if candidate.is_file():
            return str(candidate)
    sys.exit(f"{name} not found in {build_tools}")


def is_signature(name):
    if not name.startswith("META-INF/"):
        return False
    base = name.rsplit("/", 1)[-1].upper()
    return base == "MANIFEST.MF" or base.endswith((".SF", ".RSA", ".DSA", ".EC"))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--apk", required=True, help="the APK built by the CI (app-debug.apk)")
    ap.add_argument("--assets", required=True, help="the folder with the touch assets")
    ap.add_argument("--out", required=True, help="the APK to write")
    ap.add_argument("--include", nargs="*", default=DEFAULT_INCLUDE, help="files and folders of the assets folder to put in (default: %(default)s)")
    ap.add_argument("--keystore", default=str(Path.home() / ".android" / "debug.keystore"))
    ap.add_argument("--ks-pass", default="android")
    ap.add_argument("--key-alias", default="androiddebugkey")
    ap.add_argument("--build-tools", default=None)
    args = ap.parse_args()

    src, assets, out = Path(args.apk), Path(args.assets), Path(args.out)
    if not src.is_file():
        sys.exit(f"APK not found: {src}")
    if not assets.is_dir():
        sys.exit(f"assets folder not found: {assets}")
    keystore = Path(args.keystore)
    if not keystore.is_file():
        sys.exit(f"keystore not found: {keystore} (it is made by Android's tools; or pass --keystore)")

    files = []   # (path on disk, name inside the APK)
    for item in args.include:
        path = assets / item
        if path.is_file():
            files.append((path, "assets/touch/" + item.replace("\\", "/")))
        elif path.is_dir():
            for file in sorted(p for p in path.rglob("*") if p.is_file()):
                files.append((file, "assets/touch/" + file.relative_to(assets).as_posix()))
        else:
            sys.exit(f"{path} is not there")
    if not files:
        sys.exit("nothing to add")

    build_tools = find_build_tools(args.build_tools)
    zipalign, apksigner = tool(build_tools, "zipalign"), tool(build_tools, "apksigner")

    tmp = out.with_suffix(".unaligned.apk")
    with zipfile.ZipFile(src) as zin, zipfile.ZipFile(tmp, "w") as zout:
        taken = set()
        for info in zin.infolist():
            if is_signature(info.filename) or info.filename.startswith("assets/touch/"):
                continue   # the old signature goes; an older copy of the assets goes
            zout.writestr(info, zin.read(info.filename), compress_type=info.compress_type)
            taken.add(info.filename)
        for path, name in files:
            zout.write(path, name, compress_type=zipfile.ZIP_DEFLATED)
    print(f"{len(files)} files added under assets/touch/")

    aligned = out.with_suffix(".aligned.apk")
    subprocess.run([zipalign, "-f", "-P", "16", "4", str(tmp), str(aligned)], check=True)
    tmp.unlink()
    subprocess.run([apksigner, "sign", "--ks", str(keystore), "--ks-pass", "pass:" + args.ks_pass, "--ks-key-alias", args.key_alias,
                    "--key-pass", "pass:" + args.ks_pass, "--out", str(out), str(aligned)], check=True)
    aligned.unlink()
    for leftover in (out.with_name(out.name + ".idsig"),):
        if leftover.exists():
            leftover.unlink()
    subprocess.run([zipalign, "-c", "-P", "16", "4", str(out)], check=True)
    subprocess.run([apksigner, "verify", "--verbose", str(out)], check=True)
    print(f"wrote {out} ({out.stat().st_size / 1e6:.1f} MB)")


if __name__ == "__main__":
    main()
