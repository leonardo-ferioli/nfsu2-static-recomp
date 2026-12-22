"""The game boots with the console hub, is played from the boot into a race with a keyboard, and shows what the profile calls for; no window.

    python tools/test_console_hub_boot.py <speed_fast64> <export dir> <game dir> <hubs folder> [--console xbox|ps2|pc|all]
                                          [--seconds 80] [--runs 1] [--switch SECONDS]

Runs `speed_fast64 --boot64` (the headless runner: no window, the null renderer, no sound card) with the mods and the console hub of
<hubs folder> (console hubs, holding xbox/ and playstation/ as tools/console_frontend_port.py and tools/console_hub_bundle.py build
them), with a new, empty folder for the game's saves, and presses Enter every few seconds (NFSU2_BOOT64_INPUT), which takes the game
from its first screen through the main menu and the quick race's screens into a race. The game reads its own files whatever the
profile; the hub's are the module's. It passes when, in every run:

  * the hub's bundles went in ("the hub's bundle is loaded", "screens of set ... kept"),
  * the game opened, in this order, its profile screen, the main menu, the quick race's car screen and the race's HUD ("the game opens
    ...", NFSU2_CONSOLE_HUB_TRACE): a screen that opens and then stands still fails here, which "still running" alone never showed
    (the first version of the screens' hand-over passed that and froze on the boot's first screen),
  * with a console's profile, the main menu opened as that console's ("... opens as set N's") and the console's loading screen came up
    in place of the PC's with everything the module fills ("loading screen up ... labels found 14 of 14"),
  * with the PC's profile, neither happened: the game as it is,
  * the game was still running when it was stopped (a crash ends it sooner, with its exit code).

--switch makes the profile go round pc, xbox, ps2 every so many seconds while the game is played the same way; the run then has to load
the bundles, reach the race and keep running. The hubs folder is the user's own data, so this is a ctest only where
NFSU2_CONSOLE_HUB_TEST_DIR names one (CMakeLists.txt)."""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

WAY = ("MC_Main.fng", "UI_Main.fng", "UI_QRCarSelect.fng", "HUD_SingleRace.fng")
SETS = {"ps2": "1", "xbox": "2"}


def run_once(args, console: str) -> list[str]:
    saves = tempfile.mkdtemp(prefix="nfsu2_hub_test_")
    keys = ";".join(f"{at}:key=enter" for at in range(6, max(7, args.seconds - 4), 4))
    env = dict(os.environ, NFSU2_BOOT64_MODS="1", NFSU2_BOOT64_CONSOLE_HUB=console, NFSU2_BOOT64_CONSOLE_HUB_DIR=args.hubs,
               NFSU2_BOOT64_APPDATA=saves, NFSU2_BOOT64_INPUT=keys, NFSU2_CONSOLE_HUB_TRACE="1")
    if args.switch:
        env["NFSU2_BOOT64_CONSOLE_HUB_SWITCH"] = str(args.switch)
    process = subprocess.Popen([args.runner, "--boot64", args.export, args.game, "400000000000", "all"], stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT, text=True, errors="replace", env=env)
    problems = []
    try:
        output, _ = process.communicate(timeout=args.seconds)
        problems.append(f"ended by itself with exit code {process.returncode:#x}")
    except subprocess.TimeoutExpired:
        process.kill()
        output, _ = process.communicate()
    shutil.rmtree(saves, ignore_errors=True)
    if "console hub: the hub's bundle is loaded" not in output:
        problems.append("no bundle of the hub went through the game's loader")
    if not re.search(r"console hub: \d+ screens of set \d+ kept", output):
        problems.append("the module kept no screens")
    opened = [name.lower() for name in re.findall(r"console hub: the game opens (\S+)", output)]
    at = 0
    for name in WAY:
        if name.lower() not in opened[at:]:
            problems.append(f"the game never got to {name} (it opened: {' '.join(dict.fromkeys(opened))})")
            break
        at = opened.index(name.lower(), at) + 1
    as_set = re.findall(r"console hub: (\S+) opens as set (\d+)'s", output)
    up = re.findall(r"console hub: loading screen up .*object 0x[0-9a-f]+ -> (0x[0-9a-f]+|0), labels found (\d+) of (\d+)", output)
    if not args.switch:
        if console == "pc":
            if as_set:
                problems.append(f"with the PC's profile a screen opened as a console's: {as_set[:3]}")
            if up:
                problems.append("with the PC's profile a console's loading screen came up")
        else:
            if ("UI_Main.fng", SETS[console]) not in as_set:
                problems.append(f"the main menu did not open as the console's (opened as a set's: {as_set[:6]})")
            if not up:
                problems.append("the console's loading screen never came up")
            elif any(image in ("0", "0x0") or found != wanted for image, found, wanted in up):
                problems.append(f"the loading screen came up short of its objects: {up}")
    if problems:
        problems.append("last lines:\n" + "\n".join(output.splitlines()[-25:]))
    else:
        print(f"  {console}: bundles in, {len(dict.fromkeys(opened))} screens opened on the way into the race, {len(as_set)} as a console's, "
              f"loading screen up {len(up)} time(s), running after {args.seconds} s")
    return problems


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("runner")
    parser.add_argument("export")
    parser.add_argument("game")
    parser.add_argument("hubs")
    parser.add_argument("--console", default="all", choices=("xbox", "ps2", "pc", "all"))
    parser.add_argument("--seconds", type=int, default=80)
    parser.add_argument("--runs", type=int, default=1)
    parser.add_argument("--switch", type=int, default=0)
    args = parser.parse_args()
    # Absolute paths: Windows does not start a program given as a relative path with forward slashes (build/speed_fast64.exe).
    args.runner, args.export, args.game, args.hubs = (os.path.abspath(path) for path in (args.runner, args.export, args.game, args.hubs))
    os.makedirs(os.path.join(os.path.dirname(args.export), "logs"), exist_ok=True)   # the runner's trace goes there
    failed = 0
    for run in range(1, args.runs + 1):
        for console in (("xbox", "ps2", "pc") if args.console == "all" else (args.console,)):
            problems = run_once(args, console)
            if problems:
                failed += 1
                print(f"run {run}, {console}: " + "; ".join(problems))
    print("ok" if not failed else f"{failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
