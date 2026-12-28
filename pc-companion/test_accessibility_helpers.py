"""Unit tests for accessibility helper functions in pc-companion/app.py."""

from __future__ import annotations

import importlib
import os
import sys
import types
import unittest


def _load_app_module():
    """Import pc-companion/app.py with lightweight stubs for Windows-only dependencies."""
    companion_dir = os.path.dirname(os.path.abspath(__file__))
    if companion_dir not in sys.path:
        sys.path.insert(0, companion_dir)

    stubs = {}
    if "winreg" not in sys.modules:
        try:
            importlib.import_module("winreg")
        except ImportError:
            winreg_stub = types.ModuleType("winreg")
            winreg_stub.HKEY_CURRENT_USER = 0
            winreg_stub.KEY_READ = 0
            winreg_stub.KEY_SET_VALUE = 0
            winreg_stub.REG_SZ = 1
            stubs["winreg"] = winreg_stub

    if "pystray" not in sys.modules:
        try:
            importlib.import_module("pystray")
        except ImportError:
            pystray_stub = types.ModuleType("pystray")
            pystray_stub.Icon = object
            pystray_stub.Menu = object
            pystray_stub.MenuItem = object
            stubs["pystray"] = pystray_stub

    if "audio_engine" not in sys.modules:
        try:
            importlib.import_module("audio_engine")
        except ImportError:
            ae_stub = types.ModuleType("audio_engine")
            ae_stub.AudioDevice = object
            ae_stub.EngineStatus = object
            ae_stub.NomiAudioEngine = object
            ae_stub.list_paired_bt_devices = lambda: []
            stubs["audio_engine"] = ae_stub

    for name, mod in stubs.items():
        sys.modules[name] = mod

    return importlib.import_module("app")


app = _load_app_module()


class TestFormatMeterPercent(unittest.TestCase):
    def test_zero_and_one(self):
        self.assertEqual(app.format_meter_percent(0.0), "0%")
        self.assertEqual(app.format_meter_percent(1.0), "100%")

    def test_clamps_out_of_range_values(self):
        self.assertEqual(app.format_meter_percent(-0.5), "0%")
        self.assertEqual(app.format_meter_percent(-100.0), "0%")
        self.assertEqual(app.format_meter_percent(1.5), "100%")
        self.assertEqual(app.format_meter_percent(float("inf")), "100%")
        self.assertEqual(app.format_meter_percent(float("-inf")), "0%")

    def test_handles_nan(self):
        self.assertEqual(app.format_meter_percent(float("nan")), "0%")

    def test_rounds_intermediate_values(self):
        self.assertEqual(app.format_meter_percent(0.25), "25%")
        self.assertEqual(app.format_meter_percent(0.57), "57%")
        self.assertEqual(app.format_meter_percent(0.996), "100%")
        self.assertEqual(app.format_meter_percent(0.004), "0%")


class TestDescribeNomiState(unittest.TestCase):
    def test_all_five_states(self):
        self.assertEqual(app.describe_nomi_state(True, True, 0.0, 0.0), "状态: 已静音")
        self.assertEqual(app.describe_nomi_state(False, False, 0.0, 0.0), "状态: 未连接")
        self.assertEqual(app.describe_nomi_state(True, False, 0.0, 0.5), "状态: 发声中")
        self.assertEqual(app.describe_nomi_state(True, False, 0.5, 0.0), "状态: 收音中")
        self.assertEqual(app.describe_nomi_state(True, False, 0.0, 0.0), "状态: 待机中")

    def test_mute_overrides_all_other_states(self):
        self.assertEqual(app.describe_nomi_state(False, True, 0.8, 0.8), "状态: 已静音")
        self.assertEqual(app.describe_nomi_state(True, True, 0.9, 0.0), "状态: 已静音")
        self.assertEqual(app.describe_nomi_state(True, True, 0.0, 0.9), "状态: 已静音")
        self.assertEqual(app.describe_nomi_state(True, True, 0.9, 0.9), "状态: 已静音")

    def test_speaking_takes_precedence_over_listening(self):
        self.assertEqual(app.describe_nomi_state(True, False, 0.8, 0.8), "状态: 发声中")

    def test_disconnected_overrides_audio_levels_when_unmuted(self):
        self.assertEqual(app.describe_nomi_state(False, False, 0.8, 0.8), "状态: 未连接")

    def test_activity_threshold_boundary(self):
        self.assertEqual(app.describe_nomi_state(True, False, 0.06, 0.06), "状态: 待机中")
        self.assertEqual(app.describe_nomi_state(True, False, 0.061, 0.06), "状态: 收音中")
        self.assertEqual(app.describe_nomi_state(True, False, 0.06, 0.061), "状态: 发声中")


if __name__ == "__main__":
    unittest.main()
