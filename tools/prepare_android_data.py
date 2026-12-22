#!/usr/bin/env python3
"""Prepares, on the PC, what the Android app needs to play with nothing else on the phone: ONE expansion file (OBB) that holds the whole game.

    python tools/prepare_android_data.py --package org.nue.nfsu2 --game "<game folder>" --packs "<folder of .nuepack>" --out "<output folder>"
                                         [--version 1] [--unrebuildable list.txt] [--gpu-store textures.astc4x4]
    python tools/prepare_android_data.py --package org.nue.nfsu2 --game "<game folder>" --gpu-store "<textures.astc4x4>" --out "<output folder>"      (no packages at all)

Writes <out>/Android/obb/<package>/main.<version>.<package>.obb (copy it to /sdcard/Android/obb/<package>/) and <out>/LEEME.txt. The OBB is a zip with its entries stored (tools/make_obb.py)
holding: every package of --packs (ASTC textures: the program rebuilds the game's .BUN/.LZC/.BIN from it) except the ones --unrebuildable names, and every other file the game needs as it
is, named by its own path (SOUND/, MOVIES/, SDATA, the vinyls, the files with no package, the packages the program cannot rebuild yet: their original files). The program serves both from
the archive by mapping them; nothing is extracted, nothing is needed in Documents.

--gpu-store FILE (tools/make_astc_store.cpp) adds the GPU texture store as the entry textures.astc4x4: ready ASTC 4x4 data of every mip level of the game's textures, found by the content of the level
(PackStorage::find_gpu_level; the Direct3D 9 layer asks it for the level it just filled). With --gpu-store and no --packs the OBB is the game's own files (all stored as they are) plus the store: no packages.

By default each game file that has a package is stored too, as it is: the program serves those bytes by mapping them (no rebuild: rebuilding a package on the game thread costs
decompression, CRC checks and, for a .LZC, a recompression), and the package stays for the GPU's own textures. --no-originals drops the stored copies (smaller, but every open of a packaged file
rebuilds it), --no-packages drops the packages (the whole game as it is: the PC copy's size).

Left out (a developer's leftovers, the installer, the program, the saves): logs, .exe/.dll/.pdb, #JIMBO, Uninstall, UserFiles, Support (except ereg.bin), two diagnostic dumps.
The game folder is only read. Checked at the end against assets/game_manifest.txt (SHA-256 and size of every resource file): each is a package of the OBB or a stored entry with the expected
SHA-256, every stored entry equals its source file, and the six folders the launcher looks for (GLOBAL, FRONTEND, CARS, TRACKS, SOUND, LANGUAGES) are in the OBB. Game data: never commit the output."""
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
    parser.add_argument("--packs", help="folder of .nuepack files made from it (tools/make_nuepack.py --platform mali); optional with --gpu-store")
    parser.add_argument("--gpu-store", help="the GPU texture store (tools/make_astc_store.cpp): stored in the OBB as textures.astc4x4")
    parser.add_argument("--out", required=True)
    parser.add_argument("--no-originals", action="store_true", help="do not store the game's own files next to their packages: the program then rebuilds each from its package when the game opens it (decompression, CRC and, for a .LZC, a new compression: a stall of up to a second or more on a phone when a race starts)")
    parser.add_argument("--no-packages", action="store_true", help="store only the game's own files, no packages (the smallest and fastest to read, but without the ASTC textures)")
    parser.add_argument("--unrebuildable", help="text file: game files (relative paths) whose packages are left out of the OBB")
    args = parser.parse_args()
    game, packs, out = Path(args.game), Path(args.packs) if args.packs else None, Path(args.out)
    if not packs and not args.gpu_store:
        sys.exit("give --packs and/or --gpu-store")
    store = Path(args.gpu_store) if args.gpu_store else None
    if store and not store.is_file():
        sys.exit(f"{store}: not a file")
    if not (game / "SPEED2.EXE").exists():
        sys.exit(f"{game} is not the game folder (no SPEED2.EXE)")
    manifest = read_manifest(HERE.parent / "assets" / "game_manifest.txt")
    excluded = set()
    if args.unrebuildable:
        excluded = {l.strip().replace("\\", "/").lower() for l in Path(args.unrebuildable).read_text(encoding="utf-8").splitlines() if l.strip() and not l.startswith("#")}

    obb_dir = out / "Android" / "obb" / args.package
    if (obb_dir / f"main.{args.version}.{args.package}.obb").exists():
        sys.exit(f"{obb_dir / f'main.{args.version}.{args.package}.obb'} exists: remove it or give another --version (this script never overwrites)")
    obb_dir.mkdir(parents=True, exist_ok=True)

    # 1. what goes in: the packages that are not excluded, then every wanted file of the game that no package stands for
    all_packages = {p.relative_to(packs).as_posix()[:-len(".nuepack")].lower() for p in packs.rglob("*.nuepack") if p.is_file()} if packs else set()
    package_names = set() if args.no_packages else all_packages - excluded
    store_originals = not args.no_originals or args.no_packages
    loose = []
    for path in sorted(game.rglob("*")):
        if path.is_file():
            rel = path.relative_to(game).as_posix()
            if wanted(rel) and (rel.lower() not in package_names or store_originals):
                loose.append(rel)
    list_file = out / "loose_list.txt"
    list_file.write_text("\n".join(loose) + "\n", encoding="utf-8")
    command = [sys.executable, str(HERE / "make_obb.py"), "--package", args.package, "--version", str(args.version), "--out", str(obb_dir),
               "--loose-root", str(game), "--loose-list", str(list_file)]
    if packs:
        command += ["--packs", str(packs)]
    if store:
        command += ["--extra", f"textures.astc4x4={store}"]
    exclude_file = None
    if args.no_packages:
        exclude_file = out / "exclude_all.txt"
        exclude_file.write_text("\n".join(sorted(all_packages)) + "\n", encoding="utf-8")
        command += ["--exclude", str(exclude_file)]
    elif args.unrebuildable:
        command += ["--exclude", args.unrebuildable]
    print(" ".join(command))
    code = subprocess.run(command).returncode
    list_file.unlink()
    if exclude_file:
        exclude_file.unlink()
    if code:
        sys.exit("make_obb.py failed")
    obb = obb_dir / f"main.{args.version}.{args.package}.obb"

    # 2. checks, reading the archive back
    problems = []
    import zipfile
    with zipfile.ZipFile(obb) as zf:
        infos = {i.filename: i for i in zf.infolist()}
        if any(i.compress_type != zipfile.ZIP_STORED for i in infos.values()):
            problems.append("an entry is compressed")
        stored_packages = {n[:-len(".nuepack")].lower() for n in infos if n.endswith(".nuepack")}
        stored_raw = {n.lower(): n for n in infos if not n.endswith(".nuepack")}
        for key, (sha, size, rel) in sorted(manifest.items()):
            name = stored_raw.get(key)
            if name is None and key in stored_packages:
                continue
            if name is None:
                problems.append(f"{rel}: in neither form in the OBB")
                continue
            digest = hashlib.sha256()
            with zf.open(name) as f:
                for block in iter(lambda: f.read(1 << 20), b""):
                    digest.update(block)
            if infos[name].file_size != size or digest.hexdigest() != sha:
                problems.append(f"{rel}: the stored file is not the expected one")
        for key, name in sorted(stored_raw.items()):   # every stored entry is its source file (the ones the manifest does not list too)
            src = game / name
            if key in manifest or not src.is_file():
                continue
            if infos[name].file_size != src.stat().st_size:
                problems.append(f"{name}: the stored size differs from the source")
        store_entry = infos.get("textures.astc4x4")
        if store and store_entry is None:
            problems.append("textures.astc4x4: the GPU texture store is not in the OBB")
        elif store_entry is not None:
            import struct
            import zlib
            with zf.open("textures.astc4x4") as f:
                head = f.read(64)
                magic, version, count, block_format, _flags, index_offset, data_offset, total, index_crc, _r0, _r1, header_crc = struct.unpack("<8sIIIIQQQIIII", head)
                f.read(index_offset - 64)
                index = f.read(count * 48)
            if magic != b"NUEGPUS1" or version != 1 or total != store_entry.file_size or header_crc != zlib.crc32(head[:60]) or index_crc != zlib.crc32(index):
                problems.append("textures.astc4x4: the GPU texture store header or index is not valid")
            else:
                print(f"GPU texture store: {count} levels, {store_entry.file_size / 1048576:.1f} MB, header and index checked")
        stored_raw.pop("textures.astc4x4", None)   # not one of the game's files
        tops = {n.split("/")[0] for n in infos if "/" in n}
        for name in REQUIRED_DIRS:
            if name not in tops:
                problems.append(f"{name}/: not in the OBB (the launcher looks for the folder)")
    raw_bytes = sum(infos[n].file_size for n in stored_raw.values())
    print(f"OBB: {len(stored_packages)} packages and {len(stored_raw)} stored files ({raw_bytes / 1048576:.0f} MB), {obb.stat().st_size / 1048576:.0f} MB in all; manifest check: {len(manifest)} resource files, {len(problems)} problem(s)")
    for p in problems:
        print("  PROBLEM:", p)

    (out / "LEEME.txt").write_text(f"""NFS Underground 2 for Android: the whole game in one expansion file (do not commit: game data)

  Android/obb/{args.package}/main.{args.version}.{args.package}.obb   ({obb.stat().st_size / 1048576:.0f} MB)
      -> /storage/emulated/0/Android/obb/{args.package}/

Nothing else goes on the phone: no Documents/NUE Recomp folder, no conversion. The OBB holds {len(stored_packages)} packages (the program rebuilds the game's own files from them when it has no
stored original), {len(stored_raw)} files as they are (sound, movies, SDATA, the vinyls, the game's own .BUN/.LZC/.BIN...){", and the GPU texture store textures.astc4x4 (ASTC 4x4 data of the textures' mip levels, found by content)" if store else ""}.

With adb (from this folder):
  adb shell mkdir -p /sdcard/Android/obb/{args.package}
  adb push Android/obb/{args.package}/main.{args.version}.{args.package}.obb /sdcard/Android/obb/{args.package}/

Made by tools/prepare_android_data.py from the game folder{", the packages of tools/make_nuepack.py --platform mali" if packs else ""}{" and the GPU texture store of tools/make_astc_store.cpp" if store else ""}.
""", encoding="utf-8")
    sys.exit(1 if problems else 0)


if __name__ == "__main__":
    main()
