"""The game boots with a console hub and shows the console's loading screen, with no window.

    python tools/test_console_hub_boot.py <speed_fast64> <export dir> <game dir> <hub folder> [--seconds 30] [--runs 1]

Runs `speed_fast64 --boot64` (the headless runner: no window, the null renderer, no sound card) with the mods and the console hub of
<hub folder> (console hubs/xbox or console hubs/playstation, built by tools/console_frontend_port.py; the console is read off its
CONSOLEHUB/Loading_<console>.bun), lets it run for --seconds and stops it. It passes when, in every run:

  * the hub's bundle went through the game's chunk loader ("the hub's bundle is loaded"),
  * the console's loading screen came up in place of the PC's and the module found everything it fills ("loading screen up ...
    labels found 14 of 14", with the pad drawing's object),
  * the game was still running when it was stopped (a crash ends it sooner, with its exit code).

The hub folder is the user's own data, so this is a ctest only where NFSU2_CONSOLE_HUB_TEST_DIR names one (CMakeLists.txt)."""
import argparse
import os
import re
import subprocess
import sys


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("runner")
    parser.add_argument("export")
    parser.add_argument("game")
    parser.add_argument("hub")
    parser.add_argument("--seconds", type=int, default=30)
    parser.add_argument("--runs", type=int, default=1)
    args = parser.parse_args()
    # Absolute paths: Windows does not start a program given as a relative path with forward slashes (build/speed_fast64.exe).
    args.runner, args.export, args.game, args.hub = (os.path.abspath(path) for path in (args.runner, args.export, args.game, args.hub))
    bundles = [name for name in ("Loading_xbox.bun", "Loading_ps2.bun") if os.path.exists(os.path.join(args.hub, "CONSOLEHUB", name))]
    if len(bundles) != 1:
        sys.exit(f"{args.hub}: expected one CONSOLEHUB/Loading_<console>.bun, found {bundles}")
    console = "ps2" if bundles[0] == "Loading_ps2.bun" else "xbox"
    env = dict(os.environ, NFSU2_BOOT64_MODS="1", NFSU2_BOOT64_CONSOLE_HUB=console, NFSU2_BOOT64_CONSOLE_HUB_DIR=os.path.abspath(args.hub))
    os.makedirs(os.path.join(os.path.dirname(os.path.abspath(args.export)), "logs"), exist_ok=True)   # the runner's trace goes there
    failures = []
    for run in range(1, args.runs + 1):
        process = subprocess.Popen([args.runner, "--boot64", args.export, args.game, "400000000000", "all"], stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT, text=True, errors="replace", env=env)
        try:
            output, _ = process.communicate(timeout=args.seconds)
            ended = f"ended by itself with exit code {process.returncode:#x}"
        except subprocess.TimeoutExpired:
            process.kill()
            output, _ = process.communicate()
            ended = None
        problems = []
        if ended:
            problems.append(ended)
        if "console hub: the hub's bundle is loaded" not in output:
            problems.append("the hub's bundle was not loaded")
        up = re.findall(r"console hub: loading screen up .*object 0x[0-9a-f]+ -> (0x[0-9a-f]+|0), labels found (\d+) of (\d+)", output)
        if not up:
            problems.append("the console's loading screen never came up")
        elif any(image in ("0", "0x0") or found != wanted for image, found, wanted in up):
            problems.append(f"the loading screen came up short of its objects: {up}")
        print(f"run {run} ({console}): " + ("; ".join(problems) if problems else f"bundle loaded, loading screen up {len(up)} time(s), running after {args.seconds} s"))
        if problems:
            failures.append(run)
            print("\n".join(line for line in output.splitlines()[-25:]))
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
