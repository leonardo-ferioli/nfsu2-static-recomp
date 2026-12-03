#!/usr/bin/env python3
"""Turns the game's resource files (.BUN, .LZC, .BIN) into .nuepack packages whose textures exist in the formats of every kind of GPU.

    python tools/make_nuepack.py --nue-pack <path to nue_pack.exe> --game "<game folder>" --out <output folder> [options]

nue_pack is NUE's resource tool (nue-engine, src/assets/nue_pack). One .nuepack is written per game file, in the same folder layout under --out
(TRACKS/STREAML4RA.BUN -> TRACKS/STREAML4RA.BUN.nuepack). Each pack holds, besides the source pixels (the game's own DXT, so the original file can be
rebuilt), one variant of every texture per kind of GPU:

    variant  GPUs                                         format
    bc       Windows, Linux, Apple silicon Macs           BC1..BC7 (DXT is BC1/2/3: the game's own blocks are reused as they are)
    astc     Android (almost all), iPhone/iPad (A8+)      ASTC 4x4..
    etc2     Android (every OpenGL ES 3 / Vulkan GPU)     ETC2 / EAC
    pvrtc    old Apple GPUs                               PVRTC1
    rgba8    anything                                     uncompressed fallback (4 to 8 times the memory)

The engine picks the variant of the device it runs on (nue_pack_variant_for_caps) and falls back to the others, so one pack serves all of them.

--platform picks the variants for a family of devices instead of all of them (a build ships one family, so the others only cost disk space):
    mali     astc           Mali GPUs only (MediaTek Dimensity/Helio, Samsung Exynos, Google Tensor; ASTC LDR is the format they sample natively)
    android  astc,etc2      ARM phones and tablets: Mali (MediaTek Dimensity/Helio, Samsung Exynos, Google Tensor), Adreno (Qualcomm), PowerVR
    apple    astc,pvrtc     iPhone / iPad
    pc       bc             Windows, Linux, Macs
    all      bc,astc,etc2,pvrtc,rgba8 (default)
Every pack also keeps the source pixels, so the original game file can be rebuilt from it.

VINYLS.BIN (the vinyl masks of each car: 1786 palettised 8-bit 512x512 images) is left out unless --include-vinyls: even in its source form a pack of it
is 640 MB per car (18 GB for the 63 cars, 300 GB with every GPU variant) for a feature that does not need GPU formats.

The packs are game data: they stay out of the repository (the game folder and the output are never committed). Files already converted are skipped
(same input size and time, same options) unless --force. Writes <out>/nuepack_manifest.json with what was done.
"""
import argparse
import json
import os
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

EXTENSIONS = {".bun", ".lzc", ".bin"}
SKIP_DIRS = {"userfiles"}
PLATFORMS = {"mali": "astc", "android": "astc,etc2", "apple": "astc,pvrtc", "pc": "bc", "all": "bc,astc,etc2,pvrtc,rgba8"}
QUALITIES = ("fastest", "fast", "normal", "high", "best")


def find_inputs(game: Path, only: str, include_vinyls: bool):
    found = []
    for path in sorted(game.rglob("*")):
        if not path.is_file() or path.suffix.lower() not in EXTENSIONS:
            continue
        relative = path.relative_to(game)
        if relative.parts[0].lower() in SKIP_DIRS:
            continue
        if relative.name.upper() == "VINYLS.BIN" and not include_vinyls:
            continue
        if only and only.lower() not in relative.as_posix().lower():
            continue
        found.append(relative)
    return found


def settings(args):
    return {"target": args.target, "include_vinyls": args.include_vinyls, "quality": args.quality, "max_dim": args.max_dim}


def up_to_date(source: Path, target: Path, note: dict, options: dict):
    if not target.exists() or note.get("options") != options:
        return False
    stat = source.stat()
    return note.get("size") == stat.st_size and note.get("mtime") == int(stat.st_mtime)


def convert_one(args, game: Path, out: Path, relative: Path, options: dict):
    source, target = game / relative, out / (relative.as_posix() + ".nuepack")
    target.parent.mkdir(parents=True, exist_ok=True)
    temporary = target.with_name(target.name + ".part")
    target_list = "source" if relative.name.upper() == "VINYLS.BIN" else args.target   # GPU variants of the vinyl masks would be 600 MB per car each
    command = [args.nue_pack, "convert", str(source), "-o", str(temporary), "--target", target_list, "--quality", args.quality, "--threads", str(args.threads)]
    if args.max_dim:
        command += ["--max-dim", str(args.max_dim)]
    started = time.monotonic()
    run = subprocess.run(command, capture_output=True, text=True)
    seconds = round(time.monotonic() - started, 1)
    note = {"file": relative.as_posix(), "seconds": seconds, "input_bytes": source.stat().st_size}
    if run.returncode != 0 or not temporary.exists():
        temporary.unlink(missing_ok=True)
        message = (run.stderr or run.stdout).strip().splitlines()
        note.update(status="skipped", reason=message[-1] if message else f"exit {run.returncode}")
        return note
    temporary.replace(target)
    stat = source.stat()
    note.update(status="partial" if "could not be transcoded" in run.stderr else "ok", output_bytes=target.stat().st_size, size=stat.st_size,
                mtime=int(stat.st_mtime), options=options)
    return note


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--nue-pack", required=True, help="path of nue_pack(.exe)")
    parser.add_argument("--game", required=True, help="the game folder (SPEED2.EXE, CARS, TRACKS, ...)")
    parser.add_argument("--out", required=True, help="where the .nuepack files are written (not inside the repository)")
    parser.add_argument("--platform", choices=sorted(PLATFORMS), default="all", help="family of devices to write the variants for, default all")
    parser.add_argument("--target", default="", help="variants to write instead of --platform's (list of: bc astc etc2 pvrtc rgba8)")
    parser.add_argument("--include-vinyls", action="store_true", help="also convert the VINYLS.BIN files (640 MB each, source variant only)")
    parser.add_argument("--quality", default="fast", choices=QUALITIES, help="encoder quality, default fast (best is much slower)")
    parser.add_argument("--max-dim", type=int, default=0, help="drop the top mip levels of the non-source variants above this size (0 keeps all)")
    parser.add_argument("--jobs", type=int, default=2, help="files converted at the same time, default 2")
    parser.add_argument("--threads", type=int, default=4, help="encoder threads of each file, default 4")
    parser.add_argument("--only", default="", help="only files whose path contains this text, e.g. TRACKS/STREAML4RA")
    parser.add_argument("--force", action="store_true", help="convert again even if the output is up to date")
    parser.add_argument("--verify", action="store_true", help="run nue_pack verify on every pack written")
    args = parser.parse_args()
    args.target = args.target or PLATFORMS[args.platform]

    game, out = Path(args.game).resolve(), Path(args.out).resolve()
    if not (game / "SPEED2.EXE").exists():
        sys.exit(f"{game} is not the game folder (no SPEED2.EXE)")
    if not Path(args.nue_pack).exists():
        sys.exit(f"{args.nue_pack} does not exist")
    try:
        out.relative_to(game)
        sys.exit("--out must not be inside the game folder")
    except ValueError:
        pass
    out.mkdir(parents=True, exist_ok=True)
    manifest_path = out / "nuepack_manifest.json"
    previous = {}
    if manifest_path.exists():
        for note in json.loads(manifest_path.read_text()).get("files", []):
            previous[note["file"]] = note
    options = settings(args)
    inputs = find_inputs(game, args.only, args.include_vinyls)
    todo = [r for r in inputs if args.force or not up_to_date(game / r, out / (r.as_posix() + ".nuepack"), previous.get(r.as_posix(), {}), options)]
    print(f"{len(inputs)} game files, {len(inputs) - len(todo)} up to date, {len(todo)} to convert ({args.target}, quality {args.quality})", flush=True)

    results = {r.as_posix(): previous[r.as_posix()] for r in inputs if r not in todo and r.as_posix() in previous}
    started = time.monotonic()
    with ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        futures = {pool.submit(convert_one, args, game, out, r, options): r for r in todo}
        for number, future in enumerate(as_completed(futures), 1):
            note = future.result()
            results[note["file"]] = note
            size = f"{note.get('output_bytes', 0) / 1048576:.1f} MB" if note["status"] != "skipped" else note["reason"]
            print(f"[{number}/{len(todo)}] {note['status']:7} {note['file']}  {size}  ({note['seconds']} s)", flush=True)
            manifest_path.write_text(json.dumps({"options": options, "files": sorted(results.values(), key=lambda n: n["file"])}, indent=1))
    manifest_path.write_text(json.dumps({"options": options, "files": sorted(results.values(), key=lambda n: n["file"])}, indent=1))

    packs = [out / (r.as_posix() + ".nuepack") for r in inputs if results.get(r.as_posix(), {}).get("status") in ("ok", "partial")]
    if args.verify and packs:
        bad = 0
        for pack in packs:
            run = subprocess.run([args.nue_pack, "verify", str(pack)], capture_output=True, text=True)
            if run.returncode != 0:
                bad += 1
                print(f"VERIFY FAILED {pack.relative_to(out)}: {(run.stderr or run.stdout).strip()[:200]}")
        print(f"verify: {len(packs) - bad} of {len(packs)} packs pass")
        if bad:
            sys.exit(1)

    counts = {}
    for note in results.values():
        counts[note["status"]] = counts.get(note["status"], 0) + 1
    total_in = sum(n.get("input_bytes", 0) for n in results.values() if n["status"] != "skipped")
    total_out = sum(n.get("output_bytes", 0) for n in results.values() if n["status"] != "skipped")
    print(f"done in {time.monotonic() - started:.0f} s: {counts}; {total_in / 1048576:.0f} MB of game files -> {total_out / 1048576:.0f} MB of packs")


if __name__ == "__main__":
    main()
