"""Assemble dist/NFSU2-x64 (plan H6): the 64-bit launcher for Windows x64, its launcher.ini, a README, the third-party notices and checksums.

    python tools/package_launcher64.py [--build-dir build] [--out dist]

As the 32-bit package (tools/package_launcher.py): no game files, the user's launcher.ini is never overwritten (the template goes to
launcher.default.ini), and the zip carries the template. Before copying, the executable is audited: a 64-bit (x86-64) Windows GUI program.
The program holds the image of the supported SPEED2.EXE build as data, so the package needs neither SPEED2.EXE nor the export folder.
"""
from datetime import datetime, timezone
from pathlib import Path
import argparse
import json
import mmap
import shutil
import struct
import subprocess
import zipfile

from package_launcher import INI as INI32, sha256   # the mod sections of the template and the checksum helper are the 32-bit package's

ROOT = Path(__file__).resolve().parents[1]
NAME = "NFSU2-x64"
EXE = "nfsu2_launcher64.exe"

LAUNCHER_SECTION = """; NFS Underground 2 - NUE (64-bit) - launcher configuration. Every line is optional; lines starting with ';' are ignored.
; Relative paths are relative to this file. The 32-bit launcher reads the same file: its own keys (state_cache, vsync, profile, audio,
; win32_layer, [speed], ...) are accepted here and noted in the log, not used.
[launcher]
; Folder with the game's data folders (GLOBAL, FRONTEND, CARS, TRACKS, SOUND, LANGUAGES). SPEED2.EXE is not needed.
; If omitted, the launcher's own folder and then the current folder are tried.
;game_dir=C:\\Games\\Need for Speed Underground 2
; Where nfsu2_launcher64.log (rotating) and native_trace.log are written. Default: "logs" next to the launcher.
;log_dir=logs
;log_max_kb=1024
;log_keep=3
; Diagnostics: trace=off disables native_trace.log; max_instructions stops the game after that many translated instructions (0 = never).
;trace=on
;max_instructions=0
; Frame-rate cap in frames per second (0 = none, -1 = the monitor's refresh rate, -2 = twice that). Default 60.
;fps_limit=60
; What the game asks of the system's power management: performance (default: fast cores, no power throttling, 1 ms timer, the fast GPU on a
; laptop with two), sustained (steady clocks for long sessions on a hot laptop) or off (left to the system).
;power=performance
; The wait at the end of each frame: sleep (default: the same wait, sleeping most of it) or spin (the game's own loop, which keeps one
; core busy).
;frame_wait=sleep

[detail]
; How far away the game keeps its detailed models. original = the game as it is; high = detailed models twice as far and smaller objects
; drawn; max = the detailed model whenever it is loaded, objects down to 4 px; ultra = as max, objects down to 2 px (twice as far). The game
; counts pixels on a 512-wide virtual screen at any resolution: at 2496 wide its own 17 px limit is about 83 real pixels. high cost about
; 10 fps in a race and did not change when the map loads (that is the game's own streamer), so this file keeps original.
world_detail=original
; Cars and tyres (traffic included): original = the game's own choice, max = always the detailed model.
car_detail=max
; Experimental: the track streamer also loads the map sections that many seconds ahead of the car (0 = off, at most 10).
;streamer_lookahead=0
; Full map (a port of the full map of NFSU2 ForceLOD 2 by LUCENT, MIT License: see third-party/forcelod2/): on = the whole region is
; streamed in and activated in the loading screen, the real sections are drawn instead of the far stand-ins, and the scenery always uses its
; detailed model (LOD A). Off (default) = the game as it is. More memory, a longer loading screen and more to draw.
;full_map=off
; The game's own picture treatments, which soften the image on purpose (they are also in the game's options menu). game = what the game has
; saved; on / off = forced at every start. motion_blur: the blur of speed. depth_of_field: the blurred distance of the races. fog: the fog and
; the horizon fog (off shows everything the streamer has loaded, pop-in included).
;motion_blur=game
;depth_of_field=game
;fog=game

[touch]
; The race HUD. auto = the classic HUD (the game's own) while a keyboard or a gamepad is connected, the touch HUD while neither is; it
; changes when one is connected or disconnected (a laptop's built-in keyboard counts). classic or touch keep that HUD for the whole run.
;hud=auto

"""
# The widescreen fix's sections ([widescreen], [MAIN], [MISC], ...) are the 32-bit template's, unchanged.
INI = LAUNCHER_SECTION + INI32[INI32.index("[widescreen]"):]

README = """NFS Underground 2 - NUE, 64-bit (experimental)
==============================================

What it is
  A 64-bit Windows program that runs a static recompilation of Need for Speed: Underground 2's SPEED2.EXE: the game's code was
  translated to C++ and compiled into nfsu2_launcher64.exe. The original machine code is not executed. The program also holds,
  as data, the image of that executable build (its sections), so SPEED2.EXE itself is not read. Windows, Direct3D 9, DirectSound
  and DirectInput are answered by this program's own layers on the NUE engine (SDL3 window and input, bgfx on Direct3D 11, its
  own audio mixer): the system's Direct3D 9 and DirectSound are not used. The cars, tracks, sound and other data files are not
  included: you need your own copy of the game.

What you need
  * 64-bit Windows 10 or 11 with a Direct3D 11 graphics card.
  * The Microsoft Visual C++ 2015-2022 Redistributable (x64), which most systems already have
    (https://aka.ms/vs/17/release/vc_redist.x64.exe).
  * The game folder of the PC release (the one with GLOBAL, FRONTEND, CARS, TRACKS, SOUND and LANGUAGES). The release is the one
    whose SPEED2.EXE has this SHA-256, which is the image the launcher holds:
      f9dd86c054878ce6276beb07c1fd61874f7a1e4bf1f241b084c65b73e24168a7
    SPEED2.EXE does not have to be in that folder.

How to run
  1. Put this folder anywhere. Either set game_dir= in launcher.ini, or put the folder's files in the game folder, or pass
     --game-dir "C:\\path\\to\\game".
  2. Check without starting the game:   nfsu2_launcher64.exe --verify-only --game-dir "C:\\path\\to\\game"
  3. Start the game:                   nfsu2_launcher64.exe --game-dir "C:\\path\\to\\game"
  Run with --help for all options (from a console: the program has no console window of its own). Logs are written to the "logs"
  folder next to the launcher; if the game does not start, the reason is in logs/nfsu2_launcher64.log.
  The game's saves and settings go to UserFiles inside the game folder (registry64.txt holds its settings).

Exit codes
  0 normal; 2 usage or configuration; 3 game folder missing or incomplete; 4 verification failed; 5 the translated program stopped
  (see the log).

Widescreen fix (built in)
  As in the 32-bit package: a port of the open-source NFSU2 Widescreen Fix of ThirteenAG's WidescreenFixesPack (MIT License; see
  third-party/widescreen-fix/). Its options are in launcher.ini under the mod's own section names.

Full map (built in, off by default)
  [detail] full_map=on or --full-map on: a port of the full map and LOD A parts of NFSU2 ForceLOD 2 by LUCENT
  (https://github.com/Lucent-Mods/NFSU2_ForceLOD2, MIT License; see third-party/forcelod2/), against the late pop-in of the game's
  own zone streaming. Its per-region rule tables are compiled into the program.

Status
  Experimental. Menu, loading and races have been played on Windows x64 (about 55 fps in a race on the test laptop, on AC power).

Third-party code in the program
  SDL3 (zlib), bgfx, bx and bimg (BSD-2-Clause), SPIRV-Cross (Apache-2.0), DirectX-Headers (MIT): their licences are in third-party/.

Legal
  nfsu2_launcher64.exe contains code derived from the game's executable and the executable's image as data (including its original
  code bytes, which are never executed). Do not redistribute it unless you have the right to do so. The package contains no other game
  files (no cars, tracks, sound or videos).
"""

LEEME = """NFS Underground 2 - NUE, 64 bits: paquete de prueba
=====================================================

Este paquete no contiene archivos del juego. Hace falta tu carpeta del juego (la que tiene GLOBAL, FRONTEND, CARS, TRACKS...).
No hace falta SPEED2.EXE: el programa lleva dentro la imagen de esa version del juego.

Arranque
  nfsu2_launcher64.exe --game-dir "C:\\ruta\\al\\juego"
  o pon game_dir= en launcher.ini y abre nfsu2_launcher64.exe con doble clic.
  Comprobar sin abrir el juego:  nfsu2_launcher64.exe --verify-only --game-dir "C:\\ruta\\al\\juego"

Si no arranca
  El motivo esta en logs\\nfsu2_launcher64.log (el programa no tiene consola propia; desde una consola los mensajes salen ahi).
  Hace falta el Visual C++ 2015-2022 x64 (https://aka.ms/vs/17/release/vc_redist.x64.exe), que casi todos los equipos ya tienen.

Tu configuracion
  launcher.ini es el mismo formato que el del paquete de 32 bits: si ya tienes uno, sirve. Las claves que solo usa el de 32 bits
  (state_cache, vsync, profile, audio, win32_layer, [speed]...) se aceptan y el registro dice que aqui no se usan.
  Este paquete trae world_detail=original (high costaba unos 10 fps) y car_detail=max.
  Las partidas y los ajustes del juego van a UserFiles dentro de la carpeta del juego (registry64.txt).

Opciones utiles
  --windowed                 ventana con borde de 1280x720 (o --width/--height)
  --fps-limit N              limite de fotogramas (0 = sin limite; por defecto 60)
  --world-detail original|high|max, --car-detail original|max   (high/max = mayor distancia de dibujo del escenario)
  --motion-blur game|on|off, --depth-of-field game|on|off, --fog game|on|off   los efectos del propio juego que suavizan la imagen
  --streamer-lookahead S     experimental: el cargador de la pista carga lo que hay S segundos por delante del coche
  --full-map on|off          mapa completo (port de NFSU2 ForceLOD 2 de LUCENT, MIT): toda la region cargada antes de salir, sin
                             decorados lejanos y siempre el modelo detallado; contra los objetos que aparecen tarde
  --help                     todas las opciones

Que mandar si algo falla
  logs\\nfsu2_launcher64.log y logs\\native_trace.log.
"""

# The licence files of the third-party code linked into the program (NUE's submodules; docs/THIRD_PARTY_GFX.md of NUE lists them).
NUE = ROOT / "third_party/nue-engine/third_party"
NOTICES = {
    "SDL3/LICENSE.txt": NUE / "SDL/LICENSE.txt",
    "bgfx/LICENSE": NUE / "bgfx.cmake/bgfx/LICENSE",
    "bx/LICENSE": NUE / "bgfx.cmake/bx/LICENSE",
    "bimg/LICENSE": NUE / "bgfx.cmake/bimg/LICENSE",
    "SPIRV-Cross/LICENSE": NUE / "bgfx.cmake/bgfx/3rdparty/spirv-cross/LICENSE",
    "DirectX-Headers/LICENSE": NUE / "bgfx.cmake/bgfx/3rdparty/directx-headers/LICENSE",
    "widescreen-fix/PROVENANCE.txt": ROOT / "third_party/widescreen/PROVENANCE.txt",
    "widescreen-fix/LICENSE-MIT.txt": ROOT / "third_party/widescreen/LICENSE-MIT.txt",
    "forcelod2/PROVENANCE.txt": ROOT / "third_party/forcelod2/PROVENANCE.txt",
    "forcelod2/LICENSE": ROOT / "third_party/forcelod2/LICENSE",
}


def audit(exe):
    """A 64-bit Windows GUI program; whether it holds the original .text bytes (the image is held as data, never executed)."""
    # the original .text of SPEED2.EXE, next to the repository (not part of it); in a worktree, next to the main checkout
    candidates = [ROOT.parent / "data/text.bin", ROOT.parents[2] / "data/text.bin", ROOT.parents[3] / "data/text.bin"]
    text_file = next((c for c in candidates if c.exists()), None)
    original_text = text_file.read_bytes() if text_file else None
    with exe.open("rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as mm:
        embeds_text = mm.find(original_text) != -1 if original_text else None   # None: not checked (no text.bin here)
        pe = struct.unpack_from("<I", mm, 0x3c)[0]
        if mm[:2] != b"MZ" or mm[pe:pe + 4] != b"PE\0\0" or struct.unpack_from("<H", mm, pe + 4)[0] != 0x8664:
            raise SystemExit(f"{exe.name} is not an x86-64 PE image")
        if struct.unpack_from("<H", mm, pe + 24)[0] != 0x20b:
            raise SystemExit(f"{exe.name} has no PE32+ optional header")
        subsystem = struct.unpack_from("<H", mm, pe + 24 + 68)[0]
        if subsystem != 2:
            raise SystemExit(f"{exe.name} is not a Windows GUI program (subsystem {subsystem})")
    return subsystem, embeds_text


def git_commit():
    try:
        out = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--short", "HEAD"], capture_output=True, text=True, timeout=30)
        dirty = subprocess.run(["git", "-C", str(ROOT), "status", "--porcelain", "--untracked-files=no"], capture_output=True, text=True, timeout=30)
        return out.stdout.strip() + ("+local changes" if dirty.stdout.strip() else "") if out.returncode == 0 else None
    except OSError:
        return None


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build-dir", type=Path, default=ROOT / "build")
    parser.add_argument("--out", type=Path, default=ROOT / "dist")
    args = parser.parse_args()
    exe = args.build_dir.resolve() / EXE
    if not exe.exists():
        raise SystemExit(f"{exe} not found; build the nfsu2_launcher64 target first")
    subsystem, embeds_text = audit(exe)
    package = args.out.resolve() / NAME
    package.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(exe, package / EXE)
    for name, source in NOTICES.items():
        target = package / "third-party" / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)
    # The user's launcher.ini is never overwritten: the template is always written to launcher.default.ini.
    (package / "launcher.default.ini").write_text(INI, encoding="utf-8", newline="\r\n")
    if not (package / "launcher.ini").exists():
        (package / "launcher.ini").write_text(INI, encoding="utf-8", newline="\r\n")
    (package / "README.txt").write_text(README, encoding="utf-8", newline="\r\n")
    (package / "LEEME.txt").write_text(LEEME, encoding="utf-8", newline="\r\n")
    manifest = json.loads((ROOT / "export/manifest.json").read_text())
    info = {
        "built_utc": datetime.now(timezone.utc).isoformat(),
        "commit": git_commit(),
        "target": "windows-x64",
        "launcher": EXE,
        "launcher_sha256": sha256(package / EXE),
        "supported_speed2_sha256": manifest["input_sha256"],
        "translated_instructions": manifest["instruction_count"],
        "windows_subsystem": subsystem,
        "embedded_guest_image_data": True,
        "contains_original_text_blob": embeds_text,
        "original_code_executed": False,
        "runtime_interpreter": None,
        "contains_game_data_files": False,
        "needs": "Microsoft Visual C++ 2015-2022 Redistributable (x64)",
        "status": "experimental: menu, loading and races played on Windows x64",
    }
    (package / "VERSION.json").write_text(json.dumps(info, indent=2) + "\n", encoding="utf-8")
    listed = [EXE, "launcher.default.ini", "README.txt", "LEEME.txt", "VERSION.json"] + [f"third-party/{name}" for name in NOTICES]
    (package / "SHA256SUMS.txt").write_text("".join(f"{sha256(package / name)}  {name}\n" for name in listed), encoding="utf-8", newline="\n")   # sha256sum -c reads it
    archive = args.out.resolve() / f"{NAME}.zip"
    with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as z:
        for item in sorted(p for p in package.rglob("*") if p.is_file() and p.relative_to(package).parts[0] != "logs"):   # logs are the user's
            name = item.relative_to(package).as_posix()
            if name == "launcher.ini":   # the archive carries the template, not the user's edited copy
                z.write(package / "launcher.default.ini", f"{NAME}/launcher.ini")
                continue
            z.write(item, f"{NAME}/{name}")
    print(json.dumps({"package": str(package), "archive": str(archive), **info}, indent=2))


if __name__ == "__main__":
    main()
