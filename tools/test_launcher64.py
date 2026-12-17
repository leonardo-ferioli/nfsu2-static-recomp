"""Console tests for nfsu2_launcher64.exe (plan H6): identity, options, launcher.ini, the game folder and the image held in the program.

    python tools/test_launcher64.py <nfsu2_launcher64.exe> <game-dir>

No window is created: every run here ends before the launcher opens one (--info, --help, a usage error, a missing game folder, --verify-only).
"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

LAUNCHER, GAME = (Path(a).resolve() for a in sys.argv[1:3])
del sys.argv[1:3]


def run(args, cwd=None, timeout=240):
    return subprocess.run([str(LAUNCHER), *args], cwd=cwd, capture_output=True, text=True, timeout=timeout)


class Launcher64(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="launcher64_"))
        self.logs = self.tmp / "logs"

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def log(self):
        return (self.logs / "nfsu2_launcher64.log").read_text(encoding="utf-8", errors="replace")

    def test_identity_commands(self):
        info = run(["--info"])
        self.assertEqual(info.returncode, 0, info.stderr)
        self.assertIn("f9dd86c054878ce6276beb07c1fd61874f7a1e4bf1f241b084c65b73e24168a7", info.stdout)
        self.assertIn("Guest image blocks held in the program:", info.stdout)
        self.assertEqual(run(["--version"]).returncode, 0)
        self.assertIn("--verify-only", run(["--help"]).stdout)

    def test_unknown_option_is_a_usage_error(self):
        result = run(["--bogus"])
        self.assertEqual(result.returncode, 2)
        self.assertIn("--bogus", result.stderr)

    def test_verify_only_checks_the_image_held_in_the_program(self):
        result = run(["--verify-only", "--game-dir", str(GAME), "--log-dir", str(self.logs)])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("every block verified", self.log())
        self.assertIn("verification passed", self.log())

    def test_missing_game_directory(self):
        result = run(["--verify-only", "--game-dir", str(self.tmp), "--log-dir", str(self.logs)])
        self.assertEqual(result.returncode, 3)
        self.assertIn("GLOBAL", self.log())

    def test_missing_data_folders_are_listed(self):
        game = self.tmp / "game"
        (game / "GLOBAL").mkdir(parents=True)
        result = run(["--verify-only", "--game-dir", str(game), "--log-dir", str(self.logs)])
        self.assertEqual(result.returncode, 3)
        for folder in ("FRONTEND", "CARS", "TRACKS", "SOUND", "LANGUAGES"):
            self.assertIn(folder, self.log())

    def test_defaults_without_a_launcher_ini(self):
        result = run(["--verify-only", "--config", str(self.write_ini("")), "--game-dir", str(GAME), "--log-dir", str(self.logs)])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("settings: scenery original, cars max, streamer look-ahead 0 s, widescreen on, fps limit 60", self.log())

    def write_ini(self, text):
        ini = self.tmp / "launcher.ini"
        ini.write_text(text, encoding="utf-8")
        return ini

    def test_the_32_bit_launcher_ini_is_read_and_the_command_line_wins(self):
        ini = self.write_ini(
            "[launcher]\nlog_dir=ignored_logs\nfps_limit=30\nstate_cache=on\nvsync=off\n"
            "[detail]\nworld_detail=high\ncar_detail=original\n"
            "[speed]\nenabled=on\n"
            "[MAIN]\nFEScale = 0.90 ; the mod's comment\n"
            "[MISC]\nWindowedMode = 1\n")
        result = run(["--verify-only", "--config", str(ini), "--game-dir", str(GAME), "--log-dir", str(self.logs),
                      "--fps-limit", "45", "--streamer-lookahead", "2.5"])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        log = self.log()
        self.assertIn("settings: scenery high, cars original, streamer look-ahead 2.5 s, widescreen on, fps limit 45, window mode 1, FEScale 0.9", log)
        self.assertIn("state_cache is a setting of the 32-bit launcher", log)
        self.assertIn("[speed] is a section of the 32-bit launcher", log)
        self.assertFalse((self.tmp / "ignored_logs").exists(), "--log-dir wins over log_dir=")

    def test_invalid_configuration_is_a_usage_error(self):
        for text in ("[launcher]\nno_such_key=1\n", "[detail]\nworld_detail=insane\n", "[MAIN]\nFEScale=big\n", "not a key value line\n"):
            with self.subTest(text=text):
                result = run(["--verify-only", "--config", str(self.write_ini(text)), "--game-dir", str(GAME), "--log-dir", str(self.logs)])
                self.assertEqual(result.returncode, 2, result.stdout + result.stderr)

    def test_a_missing_explicit_configuration_file_is_a_usage_error(self):
        result = run(["--verify-only", "--config", str(self.tmp / "nope.ini"), "--game-dir", str(GAME)])
        self.assertEqual(result.returncode, 2)

    def test_game_files_come_from_nue_and_packages_are_checked(self):
        # NUE's virtual file system is the default; a package folder is listed (a .nuepack is only opened when its file is), a missing one is a verification failure
        result = run(["--verify-only", "--config", str(self.write_ini("")), "--game-dir", str(GAME), "--log-dir", str(self.logs)])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("game files through NUE's file system", self.log())
        packs = self.tmp / "packs"
        (packs / "GLOBAL").mkdir(parents=True)
        (packs / "GLOBAL" / "GLOBALA.BUN.nuepack").write_bytes(b"not read at this point")
        (packs / "readme.txt").write_text("not a package")
        result = run(["--verify-only", "--config", str(self.write_ini("[launcher]\npack_policy=pack\npack_cache_mb=64\n")), "--game-dir", str(GAME), "--log-dir", str(self.logs),
                      "--pack-dir", str(packs)])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("packages: 1 in 1 folder(s)", self.log())
        self.assertIn("(package first, cache 64 MB)", self.log())
        missing = run(["--verify-only", "--game-dir", str(GAME), "--log-dir", str(self.logs), "--pack-dir", str(self.tmp / "no_packs")])
        self.assertEqual(missing.returncode, 4)
        self.assertIn("cannot be used", self.log())

    def test_the_data_folders_may_be_the_packages(self):
        # started from packages: GLOBAL, FRONTEND, CARS, TRACKS, LANGUAGES come from the package folder; SOUND (not packaged) is still loose
        packs = self.tmp / "packs"
        for folder in ("GLOBAL", "FRONTEND", "CARS", "TRACKS", "LANGUAGES"):
            (packs / folder).mkdir(parents=True)
        game = self.tmp / "game"
        (game / "SOUND").mkdir(parents=True)
        result = run(["--verify-only", "--config", str(self.write_ini("")), "--game-dir", str(game), "--log-dir", str(self.logs), "--pack-dir", str(packs)])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("cannot be used", self.log())
        # without the package folder the same game folder is not a game folder
        self.assertEqual(run(["--verify-only", "--config", str(self.write_ini("")), "--game-dir", str(game), "--log-dir", str(self.logs)]).returncode, 3)
        # the packages cover everything but SOUND: that folder is still reported
        shutil.rmtree(game / "SOUND")
        result = run(["--verify-only", "--config", str(self.write_ini("")), "--game-dir", str(game), "--log-dir", str(self.logs), "--pack-dir", str(packs)])
        self.assertEqual(result.returncode, 3)
        self.assertIn("SOUND", self.log())

    def test_the_apps_folders_are_made_and_the_users_copy_is_the_game_folder(self):
        app = self.tmp / "app"
        result = run(["--verify-only", "--config", str(self.write_ini("")), "--layout", "app", "--source-dir", str(GAME), "--app-data-dir", str(app), "--log-dir", str(self.logs)], cwd=self.tmp)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for folder in ("saves", "mods", "packs/main", "packs/patch"):
            self.assertTrue((app / folder).is_dir(), folder)
        log = self.log()
        self.assertIn("app folders (command line / launcher.ini)", log)
        self.assertIn("game directory:", log)
        self.assertIn("asset mods folder:", log)
        self.assertEqual(sorted(p.name for p in GAME.iterdir() if p.name in ("saves", "mods", "packs")), [], "nothing is made in the user's copy")

    def test_the_system_layout_makes_no_app_folders(self):
        # Windows and Linux x86_64: the usual folders, none of the NUE Recomp tree (the default of this build, or --layout system anywhere)
        app = self.tmp / "app"
        result = run(["--verify-only", "--config", str(self.write_ini("")), "--layout", "system", "--app-data-dir", str(app), "--source-dir", str(self.tmp / "docs"), "--game-dir", str(GAME),
                      "--log-dir", str(self.logs)])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("folders: system", self.log())
        self.assertFalse(app.exists(), "no tree is made")
        self.assertEqual(run(["--layout", "both"]).returncode, 2)

    def test_the_whole_game_in_an_expansion_file_needs_no_game_folder(self):
        # one OBB with the six data folders (stored files) and nothing else anywhere: no --game-dir, no Documents copy, no conversion
        import zipfile
        obb = self.tmp / "obb"
        obb.mkdir()
        with zipfile.ZipFile(obb / "main.1.org.nue.test.obb", "w", zipfile.ZIP_STORED) as zf:
            for folder in ("GLOBAL", "FRONTEND", "CARS", "TRACKS", "SOUND", "LANGUAGES"):
                zf.writestr(f"{folder}/file.dat", b"x" * 10)
        app = self.tmp / "app"
        result = run(["--verify-only", "--config", str(self.write_ini("")), "--layout", "app", "--app-data-dir", str(app), "--source-dir", str(self.tmp / "no_copy"), "--obb-dir", str(obb),
                      "--log-dir", str(self.logs)], cwd=self.tmp)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        log = self.log()
        self.assertIn("0 patch, 1 main", log)
        self.assertIn("game directory:", log)
        self.assertNotIn("Faltan carpetas", log)

    def test_expansion_files_are_looked_for_in_obb_dir(self):
        obb = self.tmp / "obb"
        obb.mkdir()
        (obb / "main.1.org.nue.test.obb").write_bytes(b"not a zip")
        (obb / "patch.2.org.nue.test.obb").write_bytes(b"not a zip")
        result = run(["--verify-only", "--config", str(self.write_ini("")), "--layout", "app", "--app-data-dir", str(self.tmp / "app"), "--source-dir", str(GAME), "--obb-dir", str(obb),
                      "--log-dir", str(self.logs)])
        self.assertIn("expansion files in", self.log())
        self.assertIn("1 patch, 1 main", self.log())

    def test_conversion_options_are_validated(self):
        self.assertEqual(run(["--convert-assets", "maybe"]).returncode, 2)
        self.assertEqual(run(["--app-data-dir"]).returncode, 2)
        self.assertEqual(run(["--verify-only", "--config", str(self.write_ini("[launcher]\ngame_id=../x\n")), "--game-dir", str(GAME)]).returncode, 2)
        self.assertIn("--convert-assets", run(["--help"]).stdout)

    def test_package_options_are_validated(self):
        self.assertEqual(run(["--pack-policy", "both"]).returncode, 2)
        self.assertEqual(run(["--file-backend", "ntfs"]).returncode, 2)
        self.assertEqual(run(["--pack-dir", str(self.tmp), "--file-backend", "std"]).returncode, 2)
        self.assertIn("--pack-dir", run(["--help"]).stdout)

    def test_the_hud_setting(self):
        result = run(["--verify-only", "--config", str(self.write_ini("")), "--game-dir", str(GAME), "--log-dir", str(self.logs)])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(", hud auto", self.log())
        ini = self.write_ini("[touch]\nhud = touch ; the touch HUD always\n")
        result = run(["--verify-only", "--config", str(ini), "--game-dir", str(GAME), "--log-dir", str(self.logs)])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(", hud touch", self.log())
        result = run(["--verify-only", "--config", str(ini), "--game-dir", str(GAME), "--log-dir", str(self.logs), "--hud", "classic"])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(", hud classic", self.log(), "--hud wins over [touch] hud")
        for text in ("[touch]\nhud=on\n", "[touch]\nbuttons=big\n"):
            with self.subTest(text=text):
                result = run(["--verify-only", "--config", str(self.write_ini(text)), "--game-dir", str(GAME), "--log-dir", str(self.logs)])
                self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
        self.assertEqual(run(["--hud", "mouse"]).returncode, 2)

    def test_detail_options_are_checked(self):
        self.assertEqual(run(["--world-detail", "insane"]).returncode, 2)
        self.assertEqual(run(["--streamer-lookahead", "11"]).returncode, 2)
        self.assertEqual(run(["--fog", "maybe"]).returncode, 2)

    def test_the_games_own_softening_effects_can_be_chosen(self):
        result = run(["--verify-only", "--config", str(self.write_ini("[detail]\nmotion_blur=off\nfog=on\n")), "--game-dir", str(GAME), "--log-dir", str(self.logs),
                      "--depth-of-field", "off", "--fog", "game"])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("motion blur off, depth of field off, fog game", self.log())   # the file's motion_blur, the command line's other two

    def test_ultra_scenery_detail(self):
        result = run(["--verify-only", "--config", str(self.write_ini("")), "--game-dir", str(GAME), "--log-dir", str(self.logs), "--world-detail", "ultra"])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("settings: scenery ultra,", self.log())

    def test_full_map_is_off_unless_asked(self):
        result = run(["--verify-only", "--config", str(self.write_ini("")), "--game-dir", str(GAME), "--log-dir", str(self.logs)])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(", full map off", self.log())
        result = run(["--verify-only", "--config", str(self.write_ini("[detail]\nfull_map = on ; ForceLOD 2's full map\n")), "--game-dir", str(GAME),
                      "--log-dir", str(self.logs)])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(", full map on", self.log())
        result = run(["--verify-only", "--config", str(self.write_ini("[detail]\nfull_map=on\n")), "--game-dir", str(GAME), "--log-dir", str(self.logs),
                      "--full-map", "off"])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(", full map off", self.log())   # the command line wins over the file
        result = run(["--verify-only", "--config", str(self.write_ini("")), "--game-dir", str(GAME), "--log-dir", str(self.logs), "--full-map", "on"])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(", full map on", self.log())
        self.assertEqual(run(["--full-map", "maybe"]).returncode, 2)
        result = run(["--verify-only", "--config", str(self.write_ini("[detail]\nfull_map=yes\n")), "--game-dir", str(GAME), "--log-dir", str(self.logs)])
        self.assertEqual(result.returncode, 2, result.stdout + result.stderr)

    def test_vertical_sync_follows_the_game_unless_forced(self):
        result = run(["--verify-only", "--config", str(self.write_ini("[launcher]\nvsync=off\n")), "--game-dir", str(GAME), "--log-dir", str(self.logs)])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(", vsync game", self.log())
        self.assertNotIn("vsync is a setting of the 32-bit launcher", self.log())
        result = run(["--verify-only", "--config", str(self.write_ini("[launcher]\nvsync=off\n")), "--game-dir", str(GAME), "--log-dir", str(self.logs), "--vsync"])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(", vsync on", self.log())   # the command line wins over the file
        run(["--verify-only", "--config", str(self.write_ini("")), "--game-dir", str(GAME), "--log-dir", str(self.logs)])
        self.assertIn("motion blur game, depth of field game, fog game", self.log())

    def test_power_request_defaults_to_performance(self):
        result = run(["--verify-only", "--config", str(self.write_ini("")), "--game-dir", str(GAME), "--log-dir", str(self.logs)])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(", power performance,", self.log())
        result = run(["--verify-only", "--config", str(self.write_ini("[launcher]\npower=sustained\n")), "--game-dir", str(GAME), "--log-dir", str(self.logs)])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(", power sustained,", self.log())
        result = run(["--verify-only", "--config", str(self.write_ini("[launcher]\npower=sustained\n")), "--game-dir", str(GAME), "--log-dir", str(self.logs), "--power", "off"])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(", power off,", self.log())   # the command line wins over the file
        self.assertEqual(run(["--power", "turbo"]).returncode, 2)

    def test_the_folder_of_the_saves(self):
        """The log names the folder of the profiles; --verify-only makes no backup and writes nothing there (save_location.hpp)."""
        saves = self.tmp / "my saves"
        profiles = saves / "NFS Underground 2"
        result = run(["--verify-only", "--config", str(self.write_ini("")), "--game-dir", str(GAME), "--log-dir", str(self.logs), "--save-dir", str(saves)])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(f"saves: {profiles} (--save-dir)", self.log())
        ini = self.write_ini(f"[launcher]\nsave_dir = {profiles}\n")   # naming the profiles folder itself is the same
        result = run(["--verify-only", "--config", str(ini), "--game-dir", str(GAME), "--log-dir", str(self.logs)])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(f"saves: {profiles} (launcher.ini save_dir)", self.log())
        result = run(["--verify-only", "--config", str(ini), "--game-dir", str(GAME), "--log-dir", str(self.logs), "--save-dir", str(self.tmp / "cli")])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(f"saves: {self.tmp / 'cli' / 'NFS Underground 2'} (--save-dir)", self.log(), "--save-dir wins over save_dir=")
        self.assertFalse(saves.exists(), "--verify-only writes nothing")
        if sys.platform == "win32":
            result = run(["--verify-only", "--config", str(self.write_ini("")), "--game-dir", str(GAME), "--log-dir", str(self.logs)])
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            local = Path(os.environ["LOCALAPPDATA"]) / "NFS Underground 2"
            self.assertIn(f"saves: {local} (the user's Local AppData, as the original game)", self.log())

    def test_the_saves_in_the_app_layout(self):
        """--layout app: the game's local application data is <app data>/saves, so its profiles are saves/NFS Underground 2; --save-dir still wins."""
        app = self.tmp / "app"
        args = ["--verify-only", "--config", str(self.write_ini("")), "--layout", "app", "--app-data-dir", str(app), "--source-dir", str(self.tmp / "docs"),
                "--game-dir", str(GAME), "--log-dir", str(self.logs), "--convert-assets", "off"]
        result = run(args)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(f"saves: {app / 'saves' / 'NFS Underground 2'} (the app's saves folder)", self.log())
        self.assertFalse((app / "saves" / "NFS Underground 2").exists(), "--verify-only writes nothing there")
        result = run(args + ["--save-dir", str(self.tmp / "cli")])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(f"saves: {self.tmp / 'cli' / 'NFS Underground 2'} (--save-dir)", self.log())

    def test_frame_wait_defaults_to_sleep(self):
        result = run(["--verify-only", "--config", str(self.write_ini("")), "--game-dir", str(GAME), "--log-dir", str(self.logs)])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(", frame wait sleep,", self.log())
        result = run(["--verify-only", "--config", str(self.write_ini("[launcher]\nframe_wait=spin\n")), "--game-dir", str(GAME), "--log-dir", str(self.logs)])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(", frame wait spin,", self.log())
        result = run(["--verify-only", "--config", str(self.write_ini("[launcher]\nframe_wait=spin\n")), "--game-dir", str(GAME), "--log-dir", str(self.logs), "--frame-wait", "sleep"])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(", frame wait sleep,", self.log())
        self.assertEqual(run(["--frame-wait", "nap"]).returncode, 2)


if __name__ == "__main__":
    unittest.main(verbosity=1)
