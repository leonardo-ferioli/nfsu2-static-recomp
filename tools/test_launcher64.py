"""Console tests for nfsu2_launcher64.exe (plan H6): identity, options, launcher.ini, the game folder and the image held in the program.

    python tools/test_launcher64.py <nfsu2_launcher64.exe> <game-dir>

No window is created: every run here ends before the launcher opens one (--info, --help, a usage error, a missing game folder, --verify-only).
"""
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
        for text in ("[launcher]\nno_such_key=1\n", "[detail]\nworld_detail=ultra\n", "[MAIN]\nFEScale=big\n", "not a key value line\n"):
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
        self.assertIn("packages: 1 found in", self.log())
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
        self.assertIn("packages: 0 found in", self.log())
        # without the package folder the same game folder is not a game folder
        self.assertEqual(run(["--verify-only", "--config", str(self.write_ini("")), "--game-dir", str(game), "--log-dir", str(self.logs)]).returncode, 3)
        # the packages cover everything but SOUND: that folder is still reported
        shutil.rmtree(game / "SOUND")
        result = run(["--verify-only", "--config", str(self.write_ini("")), "--game-dir", str(game), "--log-dir", str(self.logs), "--pack-dir", str(packs)])
        self.assertEqual(result.returncode, 3)
        self.assertIn("SOUND", self.log())

    def test_package_options_are_validated(self):
        self.assertEqual(run(["--pack-policy", "both"]).returncode, 2)
        self.assertEqual(run(["--file-backend", "ntfs"]).returncode, 2)
        self.assertEqual(run(["--pack-dir", str(self.tmp), "--file-backend", "std"]).returncode, 2)
        self.assertIn("--pack-dir", run(["--help"]).stdout)

    def test_detail_options_are_checked(self):
        self.assertEqual(run(["--world-detail", "ultra"]).returncode, 2)
        self.assertEqual(run(["--streamer-lookahead", "11"]).returncode, 2)


if __name__ == "__main__":
    unittest.main(verbosity=1)
