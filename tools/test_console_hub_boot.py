"""The game boots with the console hub and shows what the profile calls for, with no window.

    python tools/test_console_hub_boot.py <speed_fast64> <export dir> <game dir> <hubs folder> [--console xbox|ps2|pc|all]
                                          [--seconds 30] [--runs 1] [--switch SECONDS]

Runs `speed_fast64 --boot64` (the headless runner: no window, the null renderer, no sound card) with the mods and the console hub of
<hubs folder> (console hubs, holding xbox/ and playstation/ as tools/console_frontend_port.py and tools/console_hub_bundle.py build
them), lets it run for --seconds and stops it. The game reads its own files whatever the profile; the hub's are the module's. It passes
when, in every run:

  * the hub's bundles went in ("the hub's bundle is loaded", "screens of set ... kept"),
  * with a console's profile, the front end was handed that console's screens by name ("... is set N's") and the console's loading
    screen came up in place of the PC's with everything the module fills ("loading screen up ... labels found 14 of 14"),
  * with the PC's profile, neither happened: the game as it is,
  * the game was still running when it was stopped (a crash ends it sooner, with its exit code).

--switch makes the profile go round pc, xbox, ps2 every so many seconds while the game runs (a pad plugged in and out); the run then
only has to load the bundles and keep running. The hubs folder is the user's own data, so this is a ctest only where
NFSU2_CONSOLE_HUB_TEST_DIR names one (CMakeLists.txt)."""
import argparse
import os
import re
import subprocess
import sys


def run_once(args, console: str) -> list[str]:
    env = dict(os.environ, NFSU2_BOOT64_MODS="1", NFSU2_BOOT64_CONSOLE_HUB=console, NFSU2_BOOT64_CONSOLE_HUB_DIR=args.hubs)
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
    if "console hub: the hub's bundle is loaded" not in output:
        problems.append("no bundle of the hub went through the game's loader")
    if not re.search(r"console hub: \d+ screens of set \d+ kept", output):
        problems.append("the module kept no screens")
    handed = re.findall(r"console hub: (\S+) is set (\d+)'s", output)
    up = re.findall(r"console hub: loading screen up .*object 0x[0-9a-f]+ -> (0x[0-9a-f]+|0), labels found (\d+) of (\d+)", output)
    if not args.switch:
        if console == "pc":
            if handed:
                problems.append(f"with the PC's profile the front end was handed a console's screens: {handed[:3]}")
            if up:
                problems.append("with the PC's profile a console's loading screen came up")
        else:
            if not handed:
                problems.append("the front end was handed none of the console's screens")
            if not up:
                problems.append("the console's loading screen never came up")
            elif any(image in ("0", "0x0") or found != wanted for image, found, wanted in up):
                problems.append(f"the loading screen came up short of its objects: {up}")
    if problems:
        problems.append("last lines:\n" + "\n".join(output.splitlines()[-25:]))
    else:
        print(f"  {console}: bundles in, {len(handed)} screens handed, loading screen up {len(up)} time(s), running after {args.seconds} s")
    return problems


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("runner")
    parser.add_argument("export")
    parser.add_argument("game")
    parser.add_argument("hubs")
    parser.add_argument("--console", default="all", choices=("xbox", "ps2", "pc", "all"))
    parser.add_argument("--seconds", type=int, default=30)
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
