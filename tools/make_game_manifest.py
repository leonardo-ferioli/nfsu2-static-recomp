#!/usr/bin/env python3
"""Writes assets/game_manifest.txt: the SHA-256, size and relative path of every resource file (.BUN, .LZC, .BIN, not VINYLS.BIN, not UserFiles) of the game folder.

    python tools/make_game_manifest.py --game "<game folder>" [--out assets/game_manifest.txt]

The launcher checks the user's copy of the game against it before it converts a file into a .nuepack (platform/nue/pack_convert.hpp). The manifest holds hashes and
names only, nothing of the game's data; it is compiled into the program (CMakeLists.txt, game_manifest_data.cpp)."""
import argparse
import hashlib
import sys
from pathlib import Path

EXTENSIONS = {".bun", ".lzc", ".bin"}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--game", required=True)
    parser.add_argument("--out", default=str(Path(__file__).resolve().parent.parent / "assets" / "game_manifest.txt"))
    args = parser.parse_args()
    game = Path(args.game).resolve()
    if not (game / "SPEED2.EXE").exists():
        sys.exit(f"{game} is not the game folder (no SPEED2.EXE)")
    lines = []
    for path in sorted(game.rglob("*")):
        if not path.is_file() or path.suffix.lower() not in EXTENSIONS:
            continue
        rel = path.relative_to(game)
        if rel.parts[0].lower() == "userfiles" or rel.name.upper() == "VINYLS.BIN":
            continue
        if len(rel.parts) == 1 and rel.name.lower() in ("ps_active.bin", "vs_active.bin"):   # dumps a diagnostic build wrote next to the game: not part of the game
            continue
        digest = hashlib.sha256()
        with path.open("rb") as f:
            for block in iter(lambda: f.read(1 << 20), b""):
                digest.update(block)
        lines.append(f"{digest.hexdigest()} {path.stat().st_size} {rel.as_posix()}")
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text("# sha256 size relative-path of the resource files of the game this port was made for (tools/make_game_manifest.py)\n" + "\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    print(f"{len(lines)} files -> {out}")


if __name__ == "__main__":
    main()
