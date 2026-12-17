"""Builds one HTML file: the touch HUD editor (modules/touch_hud/tools/touch_hud_editor.html) with a scene of the game, the touch assets and
touch_layout.ini inside it, so it opens with everything loaded (a browser cannot open files by itself).

    python modules/touch_hud/tools/make_hud_editor.py --scene <hud_lab>/scene --assets "<touch assets folder>" --out <file.html>

--scene: the folder the HUD lab's "scene" command wrote (scene.ini, layout.ini, clean.png, piece_*.png); optional.
--assets: the touch assets folder (arrows/, pedals/, buttons/ ... and touch_layout.ini); optional. Folders of textures taken from the
game (FrontB, GlobalB, InGame*, LanguageTextures) are left out.
"""
import argparse
import base64
import json
import mimetypes
import struct
import zlib
import sys
from pathlib import Path

SKIP_DIRS = ("FrontB", "GlobalB", "InGame", "LanguageTextures", ".git")
IMAGE_TYPES = {".png": "image/png", ".webp": "image/webp", ".svg": "image/svg+xml"}


def recompress_png(data: bytes) -> bytes:
    """The same PNG with its image data deflated at level 9 (the HUD lab writes stored, uncompressed blocks)."""
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        return data
    chunks, pos = [], 8
    while pos + 8 <= len(data):
        length = struct.unpack(">I", data[pos:pos + 4])[0]
        kind = data[pos + 4:pos + 8]
        chunks.append((kind, data[pos + 8:pos + 8 + length]))
        pos += 12 + length
    idat = b"".join(body for kind, body in chunks if kind == b"IDAT")
    try:
        packed = zlib.compress(zlib.decompress(idat), 9)
    except zlib.error:
        return data
    if len(packed) >= len(idat):
        return data

    def chunk(kind: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    out, wrote_idat = [data[:8]], False
    for kind, body in chunks:
        if kind == b"IDAT":
            if not wrote_idat:
                out.append(chunk(b"IDAT", packed))
                wrote_idat = True
            continue
        out.append(chunk(kind, body))
    return b"".join(out)


def data_url(path: Path) -> str:
    kind = IMAGE_TYPES.get(path.suffix.lower()) or mimetypes.guess_type(path.name)[0] or "application/octet-stream"
    data = path.read_bytes()
    if kind == "image/png":
        data = recompress_png(data)
    return f"data:{kind};base64," + base64.b64encode(data).decode("ascii")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--scene", type=Path)
    parser.add_argument("--assets", type=Path)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--variant", default="", help="drag: touch_layout_drag.ini is bundled (the general one when it does not exist) and the "
                                                     "page saves to that file; empty: the general mode (touch_layout.ini)")
    args = parser.parse_args()

    editor = (Path(__file__).resolve().parent / "touch_hud_editor.html").read_text(encoding="utf-8")
    preload = {}
    if args.scene:
        ini = args.scene / "scene.ini"
        if not ini.is_file():
            print(f"error: {ini} does not exist (run the lab's scene command first)", file=sys.stderr)
            return 2
        layout = args.scene / "layout.ini"
        files = {p.name: data_url(p) for p in sorted(args.scene.glob("*.png"))}
        preload["scene"] = {"ini": ini.read_text(encoding="utf-8"), "layout": layout.read_text(encoding="utf-8") if layout.is_file() else "", "files": files}
    if args.assets:
        assets = {}
        for p in sorted(args.assets.rglob("*")):
            rel = p.relative_to(args.assets)
            if not p.is_file() or p.suffix.lower() not in IMAGE_TYPES or any(part.startswith(SKIP_DIRS) for part in rel.parts[:-1]):
                continue
            if p.stat().st_size > 8 << 20:
                continue
            assets[rel.as_posix()] = data_url(p)
        preload["assets"] = assets
        touch = args.assets / (f"touch_layout_{args.variant}.ini" if args.variant else "touch_layout.ini")
        if not touch.is_file():
            touch = args.assets / "touch_layout.ini"
        if touch.is_file():
            preload["touchLayout"] = touch.read_text(encoding="utf-8")
    if args.variant:
        preload["variant"] = args.variant

    # </script> inside the data would end the script early; JSON escapes '/' only on request.
    blob = json.dumps(preload, ensure_ascii=True).replace("</", "<\\/")
    marker = "<script>\n{"
    if marker not in editor:
        print("error: the editor's script was not found", file=sys.stderr)
        return 3
    page = editor.replace(marker, "<script>window.EDITOR_PRELOAD = " + blob + ";</script>\n" + marker, 1)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(page, encoding="utf-8")
    scene_pieces = len(preload.get("scene", {}).get("files", {}))
    print(f"{args.out}: {scene_pieces} scene pictures, {len(preload.get('assets', {}))} assets, "
          f"touch_layout.ini {'included' if 'touchLayout' in preload else 'not found'}, {args.out.stat().st_size // 1024} KB")
    return 0


if __name__ == "__main__":
    sys.exit(main())
