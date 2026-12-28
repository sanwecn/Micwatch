"""Regression tests for hardened ADB discovery and path trust validation."""

from __future__ import annotations

import importlib
import os
import sys
import tempfile
import types
import unittest
from unittest import mock

PC_COMPANION_DIR = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
if PC_COMPANION_DIR not in sys.path:
    sys.path.insert(0, PC_COMPANION_DIR)

import adb_discovery


class TestWindowsAdbDiscovery(unittest.TestCase):
    def setUp(self):
        self.local_appdata = r"C:\Users\Alice\AppData\Local"
        self.program_files = r"C:\Program Files"
        self.program_files_x86 = r"C:\Program Files (x86)"
        self.cwd = r"C:\Users\Alice\Downloads"
        self.app_dirs = [r"C:\Users\Alice\Desktop\NomiWatchMic"]
        self.temp_dirs = [r"C:\Users\Alice\AppData\Local\Temp"]

    def _run_find(self, existing_files, *, path_env="", configured_path="", glob_matches=None):
        existing_lower = {p.lower() for p in existing_files}
        glob_list = list(glob_matches or [])

        return adb_discovery.find_adb(
            configured_path=configured_path,
            local_appdata=self.local_appdata,
            program_files=self.program_files,
            program_files_x86=self.program_files_x86,
            path_env=path_env,
            cwd=self.cwd,
            app_dirs=self.app_dirs,
            temp_dirs=self.temp_dirs,
            is_windows=True,
            isfile_fn=lambda p: p.lower() in existing_lower,
            realpath_fn=lambda p: p,
            glob_fn=lambda _pat: glob_list,
        )

    def test_rejects_app_dir_cwd_and_c_platform_tools(self):
        evil_files = {
            r"C:\Users\Alice\Desktop\NomiWatchMic\adb.exe",
            r"C:\Users\Alice\Downloads\adb.exe",
            r"C:\platform-tools\adb.exe",
            r"C:\Users\Alice\AppData\Local\Temp\adb.exe",
            r"C:\Users\Public\adb.exe",
        }
        path_env = ";".join(
            [
                "",
                ".",
                r"..\tools\platform-tools",
                self.cwd,
                self.app_dirs[0],
                r"C:\platform-tools",
                r"C:\Users\Alice\AppData\Local\Temp",
                r"C:\Users\Public",
                r"\\evil-server\share",
            ]
        )
        found = self._run_find(evil_files, path_env=path_env)
        self.assertIsNone(found)

    def test_accepts_localappdata_android_sdk(self):
        sdk_adb = r"C:\Users\Alice\AppData\Local\Android\Sdk\platform-tools\adb.exe"
        evil_files = {
            r"C:\Users\Alice\Desktop\NomiWatchMic\adb.exe",
            r"C:\Users\Alice\Downloads\adb.exe",
            r"C:\platform-tools\adb.exe",
            sdk_adb,
        }
        found = self._run_find(
            evil_files,
            path_env=f".;{self.cwd};{self.app_dirs[0]};C:\\platform-tools",
        )
        self.assertEqual(found, sdk_adb)

    def test_accepts_localappdata_winget_platform_tools(self):
        winget_adb = (
            r"C:\Users\Alice\AppData\Local\Microsoft\WinGet\Packages"
            r"\Google.PlatformTools_8wekyb3d8bbwe\platform-tools\adb.exe"
        )
        found = self._run_find(
            {winget_adb, r"C:\platform-tools\adb.exe"},
            path_env=r".;C:\platform-tools",
            glob_matches=[winget_adb],
        )
        self.assertEqual(found, winget_adb)

    def test_accepts_program_files_from_path(self):
        pf_adb = r"C:\Program Files\Android\platform-tools\adb.exe"
        found = self._run_find(
            {pf_adb, r"C:\platform-tools\adb.exe"},
            path_env=r";.;C:\platform-tools;C:\Program Files\Android\platform-tools",
        )
        self.assertEqual(found, pf_adb)

    def test_accepts_valid_explicit_configured_path_and_rejects_invalid(self):
        custom_adb = r"D:\Tools\Android\platform-tools\adb.exe"
        found = self._run_find(
            {custom_adb},
            configured_path=custom_adb,
        )
        self.assertEqual(found, custom_adb)

        # Relative, traversal, UNC, and non-adb configured paths must be rejected
        for bad_cfg in (
            r"adb.exe",
            r".\adb.exe",
            r"C:\Users\Alice\..\platform-tools\adb.exe",
            r"\\server\share\adb.exe",
            r"C:\adb.exe",
            r"D:\Tools\evil.exe",
        ):
            self.assertIsNone(
                self._run_find({bad_cfg}, configured_path=bad_cfg),
                f"Expected invalid configured path to be rejected: {bad_cfg}",
            )

    def test_rejects_symlink_pointing_outside_trusted_dir(self):
        sdk_adb = r"C:\Users\Alice\AppData\Local\Android\Sdk\platform-tools\adb.exe"
        evil_target = r"C:\Users\Alice\Downloads\adb.exe"
        found = adb_discovery.find_adb(
            configured_path="",
            local_appdata=self.local_appdata,
            program_files=self.program_files,
            program_files_x86=self.program_files_x86,
            path_env="",
            cwd=self.cwd,
            app_dirs=self.app_dirs,
            temp_dirs=self.temp_dirs,
            is_windows=True,
            isfile_fn=lambda p: p.lower() in {sdk_adb.lower(), evil_target.lower()},
            realpath_fn=lambda p: evil_target if p.lower() == sdk_adb.lower() else p,
            glob_fn=lambda _pat: [],
        )
        self.assertIsNone(found)

    def test_load_configured_adb_path_from_appdata(self):
        with tempfile.TemporaryDirectory() as tmp:
            cfg_dir = os.path.join(tmp, "NomiWatchMic")
            os.makedirs(cfg_dir)
            cfg_file = os.path.join(cfg_dir, "adb_path.txt")
            with open(cfg_file, "w", encoding="utf-8-sig") as f:
                f.write('  "D:\\Android\\platform-tools\\adb.exe"  \n# comment\n')
            loaded = adb_discovery.load_configured_adb_path(appdata=tmp)
            self.assertEqual(loaded, r"D:\Android\platform-tools\adb.exe")


class TestAudioEngineIntegration(unittest.TestCase):
    def test_usb_worker_refuses_untrusted_adb_before_subprocess(self):
        fake_winreg = types.ModuleType("winreg")
        fake_pyaudio = types.ModuleType("pyaudiowpatch")
        fake_pyaudio.PyAudio = object
        fake_np = types.ModuleType("numpy")
        fake_np.ndarray = object

        with mock.patch.dict(
            sys.modules,
            {
                "winreg": fake_winreg,
                "pyaudiowpatch": fake_pyaudio,
                "numpy": fake_np,
            },
        ):
            if "audio_engine" in sys.modules:
                del sys.modules["audio_engine"]
            audio_engine = importlib.import_module("audio_engine")

            engine = audio_engine.NomiAudioEngine()
            engine.mode_preference = "USB"
            engine._running = True

            def stop_on_sleep(_sec):
                engine._running = False

            with (
                mock.patch.object(audio_engine, "find_adb", return_value=r"C:\platform-tools\adb.exe"),
                mock.patch.object(audio_engine.subprocess, "run") as mock_run,
                mock.patch.object(audio_engine.time, "sleep", side_effect=stop_on_sleep),
            ):
                engine._usb_worker()
                mock_run.assert_not_called()
                self.assertIn("受信任的 adb.exe", engine.status.detail)


if __name__ == "__main__":
    unittest.main()
