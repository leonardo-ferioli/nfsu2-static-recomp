"""The game is played with the console hub, with no window, along a few set ways through its screens, and every screen has to lead to the next.

    python tools/test_console_hub_boot.py <speed_fast64> <export dir> <game dir> <hubs folder> [--console xbox|ps2|pc|auto|all]
                                          [--tour NAME|all] [--jobs 3] [--runs 1] [--tries 3] [--saves FOLDER] [--list]

Runs `speed_fast64 --boot64` (the headless runner: no window, the null renderer, no sound card) with the mods and the console hub of
<hubs folder> (console hubs, holding xbox/ and playstation/ as tools/console_frontend_port.py and tools/console_hub_bundle.py build
them), a new, empty folder for the game's saves, and a keyboard and a pad played from a script (runner.cpp, NFSU2_BOOT64_INPUT: each
step waits for the screen it acts on, so a slow machine only makes the run longer). The game reads its own files whatever the profile;
the hub's are the module's. A tour is a script and the screens the game has to open along it, in order (NFSU2_CONSOLE_HUB_TRACE logs
every package the game fetches); it passes when:

  * the hub's bundles went in ("the hub's bundle is loaded", "screens of set ... kept"),
  * the game opened the tour's screens in order: a screen that opens and then stands still fails here. ("Still running", all this test
    asked at first, was true of a game frozen on the boot's first screen with any console's profile),
  * with a console's profile, the main menu opened as that console's ("... opens as set N's") and the console's loading screen came
    up with everything the module fills ("loading screen up ... labels found 14 of 14"); with the PC's profile, neither happened;
    with `auto` (the front end follows the device in use, here the scripted ones) the tour says what it expects,
  * the game was still running when the script ended.

The tours (--list prints them): from the boot through the quick race's screens into a race, the pause menu, out of the race and into
the main menu again, by keyboard and by pad; the options; the garage's customize screens and their shops; the profile manager; the
career's first screen; and, for `auto`, changes of device in the menu, during a load and in the race. With --saves (the game's own save
folder, "NFS Underground 2" of the user's local application data, holding one profile whose career is in the free roam) also the free
roam: the career's statistics, the map, the messages and the pause menu, by the pad as the console drives it, or by keyboard with the
PC's profile. Each run plays on a copy of that folder, deleted afterwards; saves are never part of the repository. Not covered: a race run to its
end and the results' screens (nobody drives), anything drawn, and the on-screen look of any of it.

A run that ends by itself is tried again (--tries, three in all): the port still has an open crash in the game's audio that ends about
one run in sixteen on a busy machine, with any profile and without the hub (modules/console_hub/DETAILS.md). Such endings are counted
in the result, and a tour fails only when every try ends that way. The hubs folder is the user's own data, so this is a ctest only
where NFSU2_CONSOLE_HUB_TEST_DIR names one (CMakeLists.txt)."""
import argparse
import concurrent.futures
import os
import queue
import re
import shutil
import subprocess
import tempfile
import threading
import time

SETS = {"ps2": "1", "xbox": "2"}


def presses(key: str, times: int, first: str = "+1") -> str:
    return ";".join(f"{first if i == 0 else '+0.6'}:key={key}" for i in range(times))


# From the boot to the main menu: the title screen takes Enter once its prompt is up, then the profile screen.
MAIN = "UG_LS_Splash.fng+3:key=enter>MC_Main.fng;MC_Main.fng+2:key=enter>UI_Main.fng"
MAIN_PAD = "0:pad=xbox;UG_LS_Splash.fng+3:button=1,0>MC_Main.fng;MC_Main.fng+2:button=1,0>UI_Main.fng"
# From the main menu (Quick Race is the entry in hand) into a race, taking what each screen offers first.
RACE = ("UI_Main.fng+4:key=enter>UI_QRModeSelect.fng;UI_QRModeSelect.fng+2:key=enter>UI_QRTrackSelect.fng;"
        "UI_QRTrackSelect.fng+2:key=enter>UI_QRModeOptions.fng;UI_QRModeOptions.fng+2:key=enter>UI_QRCarSelect.fng;"
        "UI_QRCarSelect.fng+2:key=enter>GenericDialog_SMALL.fng;GenericDialog_SMALL.fng+2:key=enter>HUD_SingleRace.fng")
RACE_PAD = RACE.replace("key=enter", "button=1,0")
RACE_WAY = ["MC_Main.fng", "UI_Main.fng", "UI_QRModeSelect.fng", "UI_QRTrackSelect.fng", "UI_QRModeOptions.fng", "UI_QRCarSelect.fng",
            "HUD_SingleRace.fng"]
# The pause menu lies left to right: Resume, Restart, Options, Quit, and opens on Resume (also when its options are left). Quit asks;
# its answer in hand is No, Yes is to its left.
QUIT = ("HUD_SingleRace.fng+10:key=esc>UI_Pause.fng;UI_Pause.fng+3:key=right;+0.6:key=right;+1.5:key=enter>UI_PauseOptionsMain.fng;"
        "UI_PauseOptionsMain.fng+3:key=esc>UI_Pause.fng;UI_Pause.fng+3:key=right;+0.6:key=right;+0.6:key=right;"
        "+1.5:key=enter>UI_InGameDialog.fng;UI_InGameDialog.fng+3:key=left;+1:key=enter;UI_Main.fng+5:key=enter>UI_QRModeSelect.fng")
QUIT_WAY = ["UI_Pause.fng", "UI_PauseOptionsMain.fng", "UI_Pause.fng", "UI_InGameDialog.fng", "UI_Main.fng", "UI_QRModeSelect.fng"]
# With a save: into the career's free roam (Career is one to the left of Quick Race).
ROAM = ("0:pad=xbox;UG_LS_Splash.fng+3:button=1,0>UI_Main.fng;UI_Main.fng+4:hat=1,8;+1.5:button=1,0>UI_StartCareer.fng;"
        "UI_StartCareer.fng+3:button=1,0>HUD_SingleRace.fng")
ROAM_WAY = ["UI_Main.fng", "UI_StartCareer.fng", "HUD_SingleRace.fng"]

TOURS = {
    # name: (script, the screens it has to open in order, seconds at most, what `auto` has to show: "console", "pc", "both" or None)
    "race": (f"{MAIN};{RACE};{QUIT}", RACE_WAY + QUIT_WAY, 240, "pc"),
    # By pad: A accepts, the d-pad moves. None of the scripted pad's buttons 1 to 15 pauses a race, with the PC's profile either (not
    # looked into; a real pad may differ), so the pause is the keyboard's Esc.
    "race_pad": (f"{MAIN_PAD};{RACE_PAD};HUD_SingleRace.fng+10:key=esc>UI_Pause.fng;UI_Pause.fng+3:hat=1,2;+0.6:hat=1,2;+0.6:hat=1,2;"
                 "+1.5:button=1,0>UI_InGameDialog.fng;UI_InGameDialog.fng+3:hat=1,8;+1:button=1,0;UI_Main.fng+5:button=1,0>UI_QRModeSelect.fng",
                 RACE_WAY + ["UI_Pause.fng", "UI_InGameDialog.fng", "UI_Main.fng", "UI_QRModeSelect.fng"], 240, "console"),
    # Options is five entries to the right of Quick Race; each of its seven entries is opened and left again.
    "options": (f"{MAIN};UI_Main.fng+4:key=right;{presses('right', 4, '+0.6')};+1.5:key=enter>UI_OptionsMain.fng;"
                "UI_OptionsMain.fng+3:key=enter;+5:key=esc>UI_OptionsMain.fng;"
                + ";".join("UI_OptionsMain.fng+2:key=right;+1:key=enter;+5:key=esc>UI_OptionsMain.fng" for _ in range(6)),
                ["UI_Main.fng", "UI_OptionsMain.fng", "UI_Options.fng", "UI_Options_PC_Controller.fng", "EA_Trax_Jukebox.fng", "Credits.fng",
                 "UI_OptionsMain.fng"], 300, "pc"),
    # Customize is three to the right: the car, the kinds of parts, and the shop of each of the first four kinds.
    "garage": (f"{MAIN};UI_Main.fng+4:key=right;{presses('right', 2, '+0.6')};+1.5:key=enter>UI_QRCarSelect.fng;"
               "UI_QRCarSelect.fng+4:key=enter>UI_ChooseCustomizeCategory.fng;UI_ChooseCustomizeCategory.fng+4:key=enter;"
               "+6:key=esc>UI_ChooseCustomizeCategory.fng;"
               + ";".join("UI_ChooseCustomizeCategory.fng+3:key=right;+1:key=enter;+6:key=esc>UI_ChooseCustomizeCategory.fng" for _ in range(3)),
               ["UI_Main.fng", "UI_QRCarSelect.fng", "UI_ChooseCustomizeCategory.fng", "UI_GenericParts_Browser.fng",
                "UI_ChooseCustomizeCategory.fng", "UI_ChooseCustomizeCategory.fng", "UI_ChooseCustomizeCategory.fng"], 300, "pc"),
    # The profile manager is four to the right; Career is one to the left.
    "profiles": (f"{MAIN};UI_Main.fng+4:key=right;{presses('right', 3, '+0.6')};+1.5:key=enter>UI_ProfileManager.fng;"
                 "UI_ProfileManager.fng+4:key=enter>MC_Main.fng;MC_Main.fng+4:key=esc",
                 ["UI_Main.fng", "UI_ProfileManager.fng", "MC_Main.fng"], 200, "pc"),
    "career": (f"{MAIN};UI_Main.fng+4:key=left;+1.5:key=enter>UI_StartCareer.fng;UI_StartCareer.fng+4:key=esc>UI_Main.fng;"
               "UI_Main.fng+4:key=enter",
               ["UI_Main.fng", "UI_StartCareer.fng", "UI_Main.fng"], 200, "pc"),
    # Changes of device: the menus by keyboard, then the pad in the menu, the keyboard again, the pad while the race loads and in the
    # race, the keyboard in the pause menu and out to the menu. (The car moves here, and then the pause menu has a replay entry before
    # Quit: one more step to the right.)
    "devices": (f"0:pad=xbox;{MAIN};UI_Main.fng+4:button=1,0>UI_QRModeSelect.fng;UI_QRModeSelect.fng+3:button=1,1>UI_Main.fng;"
                "UI_Main.fng+4:key=enter>UI_QRModeSelect.fng;UI_QRModeSelect.fng+4:button=1,0>UI_QRTrackSelect.fng;"
                "UI_QRTrackSelect.fng+3:key=enter>UI_QRModeOptions.fng;UI_QRModeOptions.fng+3:button=1,0>UI_QRCarSelect.fng;"
                "UI_QRCarSelect.fng+3:key=enter>GenericDialog_SMALL.fng;GenericDialog_SMALL.fng+2:key=enter>HUD_SingleRace.fng;"
                "+0.5:button=1,2;+1:button=1,3;HUD_SingleRace.fng+6:button=1,2;+3:key=up;+3:button=1,2;+2:key=esc>UI_Pause.fng;"
                "UI_Pause.fng+3:key=right;+0.6:key=right;+0.6:key=right;+0.6:key=right;+1.5:key=enter>UI_InGameDialog.fng;"
                "UI_InGameDialog.fng+3:key=left;+1:key=enter;UI_Main.fng+5:button=1,0>UI_QRModeSelect.fng",
                RACE_WAY + ["UI_Pause.fng", "UI_InGameDialog.fng", "UI_Main.fng", "UI_QRModeSelect.fng"], 260, "both"),
    # The free roam, from a save (--saves): the profile loads by itself, so the title leads to the main menu. By pad, the d-pad opens the
    # statistics (down), the map (left) and the messages (right), B leaves them and Start pauses, on either console.
    "roam": (f"{ROAM};HUD_SingleRace.fng+8:hat=1,4>UI_Status_Career.fng;+4:hat=1,2;+3:button=1,1;+4:button=1,1;"
             "+4:hat=1,8>UI_InGame_WorldMap.fng;+4:button=1,1;+6:hat=1,2>UI_SMS_Mailbox.fng;+4:button=1,1;+4:button=1,1;"
             "+5:button=1,7>UI_Pause.fng",
             ROAM_WAY + ["UI_Status_Career.fng", "UI_Status_Region.fng", "UI_InGame_WorldMap.fng", "UI_SMS_Mailbox.fng", "UI_Pause.fng"],
             200, None),
    # The same by keyboard, for the PC's profile: I the statistics (one Esc leaves them), Q the map.
    "roam_pc": (f"{ROAM};HUD_SingleRace.fng+8:key=0x17>UI_Status_Career.fng;+4:key=right;+3:key=esc;"
                "+5:key=0x10>UI_InGame_WorldMap.fng;+4:key=esc;+5:key=esc>UI_Pause.fng",
                ROAM_WAY + ["UI_Status_Career.fng", "UI_InGame_WorldMap.fng", "UI_Pause.fng"], 200, None),
}
# The tours that need a save, and the profiles each is for.
FROM_A_SAVE = {"roam": ("xbox", "ps2"), "roam_pc": ("pc",)}


def play(args, console: str, script: str, seconds: int, export: str, from_a_save: bool) -> tuple[str, int | None]:
    """One run: the output, and the exit code when the game ended by itself."""
    saves = tempfile.mkdtemp(prefix="nfsu2_hub_test_")
    if from_a_save:
        shutil.copytree(args.saves, os.path.join(saves, "NFS Underground 2"))
    script += ";+4:key=0x0"   # the last step: a key that is none, said in the log when the script is through
    env = dict(os.environ, NFSU2_BOOT64_MODS="1", NFSU2_BOOT64_CONSOLE_HUB=console, NFSU2_BOOT64_CONSOLE_HUB_DIR=args.hubs,
               NFSU2_BOOT64_APPDATA=saves, NFSU2_BOOT64_INPUT=script, NFSU2_CONSOLE_HUB_TRACE="1")
    process = subprocess.Popen([args.runner, "--boot64", export, args.game, "400000000000", "all"], stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT, text=True, errors="replace", env=env)
    lines: list[str] = []
    done = threading.Event()

    def read():
        for line in process.stdout:
            lines.append(line.rstrip("\n"))
            if line.startswith("input script: +4:key=0x0"):
                done.set()

    reader = threading.Thread(target=read, daemon=True)
    reader.start()
    until = time.monotonic() + seconds
    while time.monotonic() < until and process.poll() is None and not done.is_set():
        time.sleep(0.2)
    code = process.poll()
    if code is None:
        process.kill()
    process.wait()
    reader.join(5)
    shutil.rmtree(saves, ignore_errors=True)
    return "\n".join(lines), code


def judge(console: str, tour: str, output: str) -> tuple[list[str], str]:
    _, way, _, auto_shows = TOURS[tour]
    problems = []
    if "console hub: the hub's bundle is loaded" not in output:
        problems.append("no bundle of the hub went through the game's loader")
    if not re.search(r"console hub: \d+ screens of set \d+ kept", output):
        problems.append("the module kept no screens")
    opened = re.findall(r"console hub: the game opens (\S+)", output)
    lower = [name.lower() for name in opened]
    at = 0
    for name in way:
        if name.lower() not in lower[at:]:
            problems.append(f"the game never got to {name}" + (f" after {opened[at - 1]}" if at else "") + f"; it opened: {' '.join(opened)}")
            break
        at = lower.index(name.lower(), at) + 1
    if "input script: waited in vain" in output:
        problems.append("a step waited in vain: " + ", ".join(re.findall(r"input script: waited in vain for (\S+)", output)))
    as_set = re.findall(r"console hub: (\S+) opens as set (\d+)'s", output)
    up = re.findall(r"console hub: loading screen up .*object 0x[0-9a-f]+ -> (0x[0-9a-f]+|0), labels found (\d+) of (\d+)", output)
    if any(image in ("0", "0x0") or found != wanted for image, found, wanted in up):
        problems.append(f"a console's loading screen came up short of its objects: {up}")
    if console == "pc" or (console == "auto" and auto_shows == "pc"):
        if as_set:
            problems.append(f"with the PC's front end in force a screen opened as a console's: {as_set[:3]}")
        if up:
            problems.append("with the PC's front end in force a console's loading screen came up")
    elif console in SETS:
        if ("UI_Main.fng", SETS[console]) not in as_set:
            problems.append(f"the main menu did not open as the console's (opened as a set's: {as_set[:6]})")
        if not up:
            problems.append("the console's loading screen never came up")
        if tour in ("race_pad", "roam") and not re.search(rf"console hub: pad \d+ drives as set {SETS[console]}'s", output):
            problems.append("the pad does not drive as the console's own table of controls says (Controls_<console>.txt in the hubs folder?)")
    elif auto_shows in ("console", "both") and not as_set:
        problems.append("with a pad in use no screen opened as a console's")
    return problems, (f"{len(opened)} screens opened, {len(as_set)} as a console's, console's loading screen up {len(up)} time(s)")


def run_tour(args, console: str, tour: str, exports: "queue.Queue[str]") -> tuple[str, str, list[str], str]:
    script, _, seconds, _ = TOURS[tour]
    export = exports.get()
    try:
        endings = []
        for _ in range(args.tries):
            output, code = play(args, console, script, seconds, export, tour in FROM_A_SAVE)
            if code is None:
                break
            endings.append(f"{code & 0xffffffff:#x}")
        if code is not None:
            return console, tour, [f"ended by itself in every one of {args.tries} tries (exit codes {', '.join(endings)}); last lines:\n"
                                   + "\n".join(output.splitlines()[-12:])], ""
        problems, summary = judge(console, tour, output)
        if endings:
            summary += f"; ended by itself {len(endings)} time(s) before ({', '.join(endings)})"
        if problems:
            problems.append("the script's steps and the screens, in order:\n  " + "\n  ".join(
                line for line in output.splitlines() if line.startswith(("input script:", "console hub: the game opens", "console hub: loading"))
                or "opens as set" in line))
        return console, tour, problems, summary
    finally:
        exports.put(export)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("runner", nargs="?")
    parser.add_argument("export", nargs="?")
    parser.add_argument("game", nargs="?")
    parser.add_argument("hubs", nargs="?")
    parser.add_argument("--console", default="all", choices=("xbox", "ps2", "pc", "auto", "all"))
    parser.add_argument("--tour", default="all", choices=tuple(TOURS) + ("all",))
    parser.add_argument("--jobs", type=int, default=3, help="runs at a time, each on its own copy of the export folder")
    parser.add_argument("--runs", type=int, default=1)
    parser.add_argument("--tries", type=int, default=3, help="a run that ends by itself is tried again, this many times in all")
    parser.add_argument("--saves", help="the game's save folder, copied for the tours of the free roam; without it they are left out")
    parser.add_argument("--list", action="store_true")
    args = parser.parse_args()
    if args.list:
        for name, (script, way, seconds, _) in TOURS.items():
            print(f"{name} ({seconds} s at most)\n  script: {script}\n  screens: {' '.join(way)}")
        return 0
    if args.tour in FROM_A_SAVE and not args.saves:
        parser.error(f"the tour {args.tour} starts from a save: --saves")
    if args.saves and not os.path.isdir(args.saves):
        parser.error(f"no such folder: {args.saves}")
    if not args.hubs:
        parser.error("the runner, the export folder, the game folder and the hubs folder are needed")
    # Absolute paths: Windows does not start a program given as a relative path with forward slashes (build/speed_fast64.exe).
    args.runner, args.export, args.game, args.hubs = (os.path.abspath(path) for path in (args.runner, args.export, args.game, args.hubs))
    consoles = ("xbox", "ps2", "pc", "auto") if args.console == "all" else (args.console,)
    tours = tuple(TOURS) if args.tour == "all" else (args.tour,)
    jobs = [(console, tour) for _ in range(args.runs) for console in consoles for tour in tours
            if (tour != "devices" or console == "auto")   # a fixed profile does not follow the devices
            and (tour not in FROM_A_SAVE or (args.saves and console in FROM_A_SAVE[tour]))]
    if not jobs:
        parser.error(f"the tour {args.tour} is not for the profile {args.console}")
    work = tempfile.mkdtemp(prefix="nfsu2_hub_exports_")
    exports: "queue.Queue[str]" = queue.Queue()
    for slot in range(max(1, min(args.jobs, len(jobs)))):   # each run writes its trace next to its export folder
        shutil.copytree(args.export, os.path.join(work, str(slot), "export"))
        os.makedirs(os.path.join(work, str(slot), "logs"), exist_ok=True)
        exports.put(os.path.join(work, str(slot), "export"))
    failed = []
    try:
        with concurrent.futures.ThreadPoolExecutor(max(1, args.jobs)) as pool:
            for console, tour, problems, summary in pool.map(lambda job: run_tour(args, *job, exports), jobs):
                if problems:
                    failed.append(f"{console}/{tour}")
                    print(f"FAILED {console}/{tour}: " + "; ".join(problems), flush=True)
                else:
                    print(f"  {console}/{tour}: {summary}", flush=True)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("ok" if not failed else f"{len(failed)} failed: {' '.join(failed)}")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
