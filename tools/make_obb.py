#!/usr/bin/env python3
"""Makes the expansion file of the Android app (and its patch) from the game's files on a PC, so a device can be tried without waiting for the first-start conversion.

    # main file: converts the game's files into packages for Mali GPUs (ASTC) and stores them in one file
    python tools/make_obb.py --package org.nue.recomp --version 1 --game "<game folder>" --nue-pack <nue_pack.exe> --platform mali --out out/
    # the same from packages made earlier with tools/make_nuepack.py
    python tools/make_obb.py --package org.nue.recomp --version 1 --packs "<folder of .nuepack>" --out out/
    # a patch: only the packages that differ from (or are not in) the packages of the main file
    python tools/make_obb.py --package org.nue.recomp --version 2 --kind patch --packs "<new packages>" --base "<main packages>" --out out/

Writes <kind>.<version>.<package>.obb (main.1.org.nue.recomp.obb). Format: a zip whose entries are STORED (not compressed), one per .nuepack, named as in the game's folder
layout (GLOBAL/GLOBALA.BUN.nuepack); with --loose-root/--loose-list also the game's other files as they are (SOUND/..., named by their own path), so one file holds the whole game. Why a stored zip: any tool can make and list it (and the OBB convention of Android games is a zip), the packages inside are already
compressed where it pays (JDLZ in their chunks) and hold texture data that the GPU takes as it is, and the program maps each package straight out of the file
(nue_file_map + nue_pack_open_memory, platform/nue/nue_pack_storage.cpp) so nothing is extracted or copied: compressing the zip would force exactly that. Limit: no zip64
(4 GB); the packages of the game for one GPU family are about 1.2 GB.

Android finds it in Android/obb/<package>/ or in the app's packs/ folder (the launcher's --obb-dir does the same anywhere); the loose packs/main and packs/patch folders of
packages work the same way. Order of loading: mods/ > patch > main (platform/app_folders.hpp)."""
import argparse
import hashlib
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

FIXED_DATE = (2000, 1, 1, 0, 0, 0)   # the same input gives the same file


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def find_packages(folder: Path):
    return sorted(p for p in folder.rglob("*.nuepack") if p.is_file())


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--package", required=True, help="the Android application id, e.g. org.nue.recomp (the folder of Android/obb)")
    parser.add_argument("--version", required=True, type=int, help="the expansion file's version number (main.<version>...)")
    parser.add_argument("--kind", choices=("main", "patch"), default="main")
    parser.add_argument("--out", required=True, help="folder for the .obb file")
    parser.add_argument("--packs", help="folder of .nuepack files already made (tools/make_nuepack.py)")
    parser.add_argument("--game", help="the game folder: the packages are made first (needs --nue-pack)")
    parser.add_argument("--nue-pack", help="path of nue_pack(.exe)")
    parser.add_argument("--platform", default="mali", choices=("mali", "android", "apple", "pc", "all"), help="variants for make_nuepack.py with --game (default mali: ASTC)")
    parser.add_argument("--base", help="patch: the packages of the main file; only packages that differ are stored")
    parser.add_argument("--exclude", help="a text file of game files (one relative path per line, e.g. GLOBAL/DYNTEX.BIN) whose packages are left out, for example the ones the program cannot rebuild yet")
    parser.add_argument("--loose-root", help="the game folder: files of it named in --loose-list are stored in the archive as they are (sound, movies, the vinyls...), so the archive holds the whole game")
    parser.add_argument("--loose-list", help="text file: the relative paths (one per line) of the files of --loose-root to store as they are")
    parser.add_argument("--extra", action="append", default=[], metavar="NAME=FILE", help="store FILE in the archive under NAME as it is (repeatable): the GPU texture store is --extra textures.astc4x4=<file> (tools/make_astc_store.cpp)")
    parser.add_argument("--keep", action="store_true", help="with --game: keep the packages made (in <out>/packs) instead of a temporary folder")
    args = parser.parse_args()
    if args.packs and args.game:
        sys.exit("give --packs (packages made already) or --game (and --nue-pack), not both")
    if not args.packs and not args.game and not args.loose_list:
        sys.exit("give --packs (packages made already), --game (and --nue-pack), or --loose-root and --loose-list (the game's own files, no packages)")
    if args.kind == "patch" and not args.base:
        sys.exit("a patch needs --base: the packages of the main file")
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    temporary = None
    if args.game:
        if not args.nue_pack:
            sys.exit("--game needs --nue-pack")
        packs = out / "packs" if args.keep else Path(tempfile.mkdtemp(prefix="obb_packs_"))
        temporary = None if args.keep else packs
        script = Path(__file__).resolve().parent / "make_nuepack.py"
        command = [sys.executable, str(script), "--nue-pack", args.nue_pack, "--game", args.game, "--out", str(packs), "--platform", args.platform]
        print("converting:", " ".join(command))
        if subprocess.run(command).returncode:
            sys.exit("make_nuepack.py failed")
    else:
        packs = Path(args.packs) if args.packs else None
    try:
        files = find_packages(packs) if packs else []
        if packs and not files:
            sys.exit(f"no .nuepack under {packs}")
        base = Path(args.base) if args.base else None
        chosen = []
        excluded = set()
        if args.exclude:
            excluded = {line.strip().replace("\\", "/").lower() for line in Path(args.exclude).read_text(encoding="utf-8").splitlines() if line.strip() and not line.startswith("#")}
        for f in files:
            rel = f.relative_to(packs).as_posix()
            if rel[:-len(".nuepack")].lower() in excluded:
                continue
            if base is not None:
                old = base / rel
                if old.is_file() and old.stat().st_size == f.stat().st_size and sha256(old) == sha256(f):
                    continue
            chosen.append((f, rel))
        if args.loose_list:
            if not args.loose_root:
                sys.exit("--loose-list needs --loose-root")
            root = Path(args.loose_root)
            names = [l.strip() for l in Path(args.loose_list).read_text(encoding="utf-8").splitlines() if l.strip() and not l.startswith("#")]
            seen = set()
            for rel in names:
                if rel.lower().endswith(".nuepack") or rel.lower() in seen:
                    sys.exit(f"{rel}: not a file to store as it is")
                seen.add(rel.lower())
                f = root / rel
                if not f.is_file():
                    sys.exit(f"{rel}: not found under {root}")
                chosen.append((f, rel))
        for item in args.extra:
            name, _, path = item.partition("=")
            if not name or not path or not Path(path).is_file():
                sys.exit(f"--extra {item}: give NAME=FILE with an existing file")
            if name.lower() in {rel.lower() for _, rel in chosen}:
                sys.exit(f"--extra {name}: already stored")
            chosen.append((Path(path), name))
        if not chosen:
            sys.exit("nothing to store: every package equals the one in --base")
        target = out / f"{args.kind}.{args.version}.{args.package}.obb"
        part = target.with_name(target.name + ".part")
        with zipfile.ZipFile(part, "w", compression=zipfile.ZIP_STORED, allowZip64=True) as zf:
            extra_names = {item.partition("=")[0] for item in args.extra}
            for f, rel in chosen:
                info = zipfile.ZipInfo(rel, FIXED_DATE)
                info.compress_type = zipfile.ZIP_STORED
                info.file_size = f.stat().st_size
                info.external_attr = 0o644 << 16
                if rel in extra_names:
                    # the entry's data starts on a 64 byte boundary of the file (zipalign's extra field, id 0xD935): the GPU texture store is read in place and its levels are 16 byte aligned inside it
                    start = zf.fp.tell() + 30 + len(rel.encode("utf-8"))
                    pad = (-start) % 64
                    if pad:
                        pad = pad if pad >= 4 else pad + 64
                        info.extra = struct.pack("<HH", 0xD935, pad - 4) + bytes(pad - 4)
                with f.open("rb") as src, zf.open(info, "w") as dst:
                    shutil.copyfileobj(src, dst, 1 << 20)
        part.replace(target)
        with zipfile.ZipFile(target) as zf:
            infos = zf.infolist()
            assert all(i.compress_type == zipfile.ZIP_STORED for i in infos)
            if any(i.header_offset >= 0xFFFFFFFF or i.file_size >= 0xFFFFFFFF for i in infos):
                sys.exit("the file passed 4 GB: the app reads only plain zips (no zip64)")
        print(f"{len(chosen)} entries ({sum(f.stat().st_size for f, _ in chosen) / 1048576:.0f} MB) -> {target} ({target.stat().st_size / 1048576:.0f} MB)")
        print("\nput it on a device (adb), then start the app:")
        print(f'  adb shell mkdir -p /sdcard/Android/obb/{args.package}')
        print(f'  adb push "{target}" /sdcard/Android/obb/{args.package}/')
        print("  # or into the app's own packs folder (the same file is read from there; it is made at the first start):")
        print(f'  adb push "{target}" /sdcard/Android/data/{args.package}/files/nfsu2/packs/')
    finally:
        if temporary:
            shutil.rmtree(temporary, ignore_errors=True)


if __name__ == "__main__":
    main()
