#!/usr/bin/env python3
"""Prepares, on the PC, what the Android app needs so that it plays without converting anything: the expansion file (OBB) and the loose files the OBB does not hold.

    python tools/prepare_android_data.py --package org.nue.nfsu2 --game "<game folder>" --packs "<folder of .nuepack>" --out "<output folder>"
                                         [--version 1] [--game-id nfsu2] [--unrebuildable list.txt]

Writes, in the layout of the phone (copy each folder to the same place on the device):
    <out>/Android/obb/<package>/main.<version>.<package>.obb       the packages (tools/make_obb.py)
    <out>/Documents/NUE Recomp/<game-id>/...                         the loose files: what the OBB does not serve and the game needs
    <out>/LEEME.txt                                                  where each thing goes

The loose folder holds every file of the game folder that is not (a) served by a package in the OBB (b) a developer's leftover (logs, executables, dumps, installer, saves). It is
only COPIED from the game folder: nothing there is modified. --unrebuildable names the game files whose packages the program cannot rebuild yet (nue_pack_real_tests prints them
as NOREB): their packages stay out of the OBB and their loose files go in the loose folder.

Checked at the end, against assets/game_manifest.txt (SHA-256 and size of every resource file): each of those files is either a package of the OBB or a loose file whose SHA-256
is the expected one, and the six data folders the launcher looks for exist in the loose folder. Game data: never commit the output."""
import argparse
import hashlib
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
# What of the game folder never goes to the phone: the developer's leftovers and the installer's, the program (the port holds its own image), the saves.
SKIP_TOP_LEVEL_DIRS = {"#jimbo", "uninstall", "userfiles", "support", "nfsu2_widescreen_test_files", "nfs underground 2"}
SKIP_SUFFIXES = {".log", ".exe", ".dll", ".pdb"}
SKIP_NAMES = {"foobar", "ps_active.bin", "vs_active.bin"}      # an empty file, and two dumps a diagnostic build wrote
KEEP_EXTRA = {"support/ereg.bin"}                                 # the one file of Support/ that is a game file (a non-container .bin)
REQUIRED_DIRS = ("GLOBAL", "FRONTEND", "CARS", "TRACKS", "SOUND", "LANGUAGES")   # launcher64.cpp: the folders that identify a game folder


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def read_manifest(path: Path):
    entries = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        sha, size, rel = line.split(" ", 2)
        entries[rel.lower()] = (sha, int(size), rel)
    return entries


def wanted(rel: str) -> bool:
    low = rel.lower()
    parts = low.split("/")
    if low in KEEP_EXTRA:
        return True
    if len(parts) > 1 and parts[0] in SKIP_TOP_LEVEL_DIRS:
        return False
    if parts[-1] in SKIP_NAMES:
        return False
    if any(low.endswith(s) for s in SKIP_SUFFIXES):
        return False
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--package", required=True)
    parser.add_argument("--version", type=int, default=1)
    parser.add_argument("--game", required=True, help="the game folder (the PC copy)")
    parser.add_argument("--packs", required=True, help="folder of .nuepack files made from it (tools/make_nuepack.py --platform mali)")
    parser.add_argument("--out", required=True)
    parser.add_argument("--game-id", default="nfsu2")
    parser.add_argument("--unrebuildable", help="text file: game files (relative paths) whose packages are left out of the OBB")
    args = parser.parse_args()
    game, packs, out = Path(args.game), Path(args.packs), Path(args.out)
    if not (game / "SPEED2.EXE").exists():
        sys.exit(f"{game} is not the game folder (no SPEED2.EXE)")
    manifest = read_manifest(HERE.parent / "assets" / "game_manifest.txt")
    excluded = set()
    if args.unrebuildable:
        excluded = {l.strip().replace("\\", "/").lower() for l in Path(args.unrebuildable).read_text(encoding="utf-8").splitlines() if l.strip() and not l.startswith("#")}

    obb_dir = out / "Android" / "obb" / args.package
    loose_dir = out / "Documents" / "NUE Recomp" / args.game_id
    for folder in (obb_dir, loose_dir):
        if folder.exists():
            sys.exit(f"{folder} exists: remove it first (this script never overwrites)")
    obb_dir.mkdir(parents=True)

    # 1. the expansion file
    command = [sys.executable, str(HERE / "make_obb.py"), "--package", args.package, "--version", str(args.version), "--packs", str(packs), "--out", str(obb_dir)]
    if args.unrebuildable:
        command += ["--exclude", args.unrebuildable]
    print(" ".join(command))
    if subprocess.run(command).returncode:
        sys.exit("make_obb.py failed")
    obb = obb_dir / f"main.{args.version}.{args.package}.obb"
    import zipfile
    with zipfile.ZipFile(obb) as zf:
        in_obb = {i.filename[:-len(".nuepack")].lower() for i in zf.infolist() if i.filename.endswith(".nuepack")}

    # 2. the loose files: everything wanted that the OBB does not serve
    copied, skipped_served, total = 0, 0, 0
    for path in sorted(game.rglob("*")):
        if not path.is_file():
            continue
        rel = path.relative_to(game).as_posix()
        if not wanted(rel):
            continue
        if rel.lower() in in_obb:
            skipped_served += 1
            continue
        target = loose_dir / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(path, target)
        copied += 1
        total += path.stat().st_size
    print(f"loose files: {copied} ({total / 1048576:.0f} MB); {skipped_served} game files are served by the OBB instead")

    # 3. checks
    problems = []
    for key, (sha, size, rel) in sorted(manifest.items()):
        if key in in_obb:
            continue
        loose = loose_dir / rel
        if not loose.is_file():
            problems.append(f"{rel}: neither in the OBB nor in the loose files")
        elif loose.stat().st_size != size or sha256(loose) != sha:
            problems.append(f"{rel}: the loose file is not the expected one")
    for name in REQUIRED_DIRS:
        folder = loose_dir / name
        if not folder.is_dir() or not any(p.is_file() for p in folder.rglob("*")):
            problems.append(f"{name}/: the loose folder has no file in it (the launcher looks for the folder)")
    print(f"manifest check: {len(manifest)} resource files, {len(in_obb)} in the OBB, {len(manifest) - len(in_obb)} loose, {len(problems)} problem(s)")
    for p in problems:
        print("  PROBLEM:", p)

    (out / "LEEME.txt").write_text(f"""NFS Underground 2 for Android: data prepared on the PC (do not commit: game data)

Copy each folder to the same place on the phone (internal storage, /storage/emulated/0/):

  Android/obb/{args.package}/main.{args.version}.{args.package}.obb
      -> /storage/emulated/0/Android/obb/{args.package}/      the packages (textures for ASTC GPUs, Mali). One file, {obb.stat().st_size / 1048576:.0f} MB.
  Documents/NUE Recomp/{args.game_id}/
      -> /storage/emulated/0/Documents/NUE Recomp/{args.game_id}/   the files the OBB does not hold: sound, movies, SDATA, vinyls, the files with no package
         and the {len(excluded)} packages the program cannot rebuild yet. {copied} files, {total / 1048576:.0f} MB.

With adb (from this folder):
  adb shell mkdir -p /sdcard/Android/obb/{args.package}
  adb push Android/obb/{args.package}/main.{args.version}.{args.package}.obb /sdcard/Android/obb/{args.package}/
  adb shell mkdir -p "/sdcard/Documents/NUE Recomp"
  adb push "Documents/NUE Recomp/{args.game_id}" "/sdcard/Documents/NUE Recomp/"

The first start of the app asks for access to all files (the loose folder is read from Documents). With the OBB present the app converts nothing.
Made by tools/prepare_android_data.py from the game folder and the packages of tools/make_nuepack.py --platform mali.
""", encoding="utf-8")
    sys.exit(1 if problems else 0)


if __name__ == "__main__":
    main()
