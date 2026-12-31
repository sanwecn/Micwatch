#!/usr/bin/env python3
"""Unit tests for scripts/check_version_sync.py."""

from __future__ import annotations

import contextlib
import io
from pathlib import Path
import sys
import tempfile
import unittest

SCRIPTS_DIR = Path(__file__).resolve().parent
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import check_version_sync  # noqa: E402


def _android_manifest_xml(version_code: str = "9", version_name: str = "1.8.1") -> str:
    return (
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<manifest xmlns:android="http://schemas.android.com/apk/res/android"\n'
        '    package="com.nomi.watchmic"\n'
        f'    android:versionCode="{version_code}"\n'
        f'    android:versionName="{version_name}">\n'
        "</manifest>\n"
    )


def _app_manifest_xml(version: str | None = "1.8.1.0", include_identity: bool = True) -> str:
    identity = ""
    if include_identity:
        version_attr = f'    version="{version}"\n' if version is not None else ""
        identity = (
            "  <assemblyIdentity\n"
            f"{version_attr}"
            '    processorArchitecture="*"\n'
            '    name="Micwatch.Companion"\n'
            '    type="win32"\n'
            "  />\n"
        )
    return (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n'
        '<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">\n'
        f"{identity}"
        "  <dependency>\n"
        "    <dependentAssembly>\n"
        "      <assemblyIdentity\n"
        '        type="win32"\n'
        '        name="Microsoft.Windows.Common-Controls"\n'
        '        version="6.0.0.0"\n'
        '        processorArchitecture="*"\n'
        '        publicKeyToken="6595b64144ccf1df"\n'
        '        language="*"\n'
        "      />\n"
        "    </dependentAssembly>\n"
        "  </dependency>\n"
        "</assembly>\n"
    )


def _audio_bridge_java(version_code: int | None = 9) -> str:
    field = (
        f"    private volatile int appVersionCode = {version_code};\n"
        if version_code is not None
        else ""
    )
    return (
        "package com.nomi.watchmic;\n"
        "public class AudioBridgeService {\n"
        f"{field}"
        "}\n"
    )


class CheckVersionSyncTests(unittest.TestCase):
    def _write_fixture(
        self,
        tmpdir: str,
        android_xml: str,
        app_xml: str,
        java_src: str,
    ) -> tuple[Path, Path, Path]:
        root = Path(tmpdir)
        android_path = root / "AndroidManifest.xml"
        app_path = root / "app.manifest"
        java_path = root / "AudioBridgeService.java"
        android_path.write_text(android_xml, encoding="utf-8")
        app_path.write_text(app_xml, encoding="utf-8")
        java_path.write_text(java_src, encoding="utf-8")
        return android_path, app_path, java_path

    def test_matching_versions_pass(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            paths = self._write_fixture(
                tmpdir,
                _android_manifest_xml(version_code="9", version_name="1.8.1"),
                _app_manifest_xml(version="1.8.1.0"),
                _audio_bridge_java(version_code=9),
            )
            stdout = io.StringIO()
            stderr = io.StringIO()
            with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
                code = check_version_sync.main(
                    [
                        "--android-manifest",
                        str(paths[0]),
                        "--app-manifest",
                        str(paths[1]),
                        "--audio-bridge-service",
                        str(paths[2]),
                    ]
                )
            self.assertEqual(code, 0)
            self.assertIn("Version parity OK", stdout.getvalue())
            self.assertEqual(stderr.getvalue(), "")

    def test_drifted_app_manifest_fails(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            paths = self._write_fixture(
                tmpdir,
                _android_manifest_xml(version_code="9", version_name="1.8.1"),
                _app_manifest_xml(version="1.0.0.0"),
                _audio_bridge_java(version_code=9),
            )
            _, errors = check_version_sync.check_version_sync(*paths)
            self.assertEqual(len(errors), 1)
            self.assertIn("expected: 1.8.1.0", errors[0])
            self.assertIn("actual:   1.0.0.0", errors[0])

    def test_drifted_app_version_code_fails(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            paths = self._write_fixture(
                tmpdir,
                _android_manifest_xml(version_code="9", version_name="1.8.1"),
                _app_manifest_xml(version="1.8.1.0"),
                _audio_bridge_java(version_code=7),
            )
            _, errors = check_version_sync.check_version_sync(*paths)
            self.assertEqual(len(errors), 1)
            self.assertIn("appVersionCode drift", errors[0])
            self.assertIn("expected: 9", errors[0])
            self.assertIn("actual:   7", errors[0])

    def test_invalid_version_name_formats_rejected(self) -> None:
        invalid_names = ["1.8", "1.8.1.0", "1.8.1-beta", "v1.8.1", " 1.8.1", ""]
        for bad_name in invalid_names:
            with self.subTest(version_name=bad_name):
                with tempfile.TemporaryDirectory() as tmpdir:
                    paths = self._write_fixture(
                        tmpdir,
                        _android_manifest_xml(version_code="9", version_name=bad_name),
                        _app_manifest_xml(version="1.8.1.0"),
                        _audio_bridge_java(version_code=9),
                    )
                    with self.assertRaises(ValueError):
                        check_version_sync.check_version_sync(*paths)

    def test_invalid_version_code_rejected(self) -> None:
        for bad_code in ["0", "abc", ""]:
            with self.subTest(version_code=bad_code):
                with tempfile.TemporaryDirectory() as tmpdir:
                    paths = self._write_fixture(
                        tmpdir,
                        _android_manifest_xml(version_code=bad_code, version_name="1.8.1"),
                        _app_manifest_xml(version="1.8.1.0"),
                        _audio_bridge_java(version_code=9),
                    )
                    with self.assertRaises(ValueError):
                        check_version_sync.check_version_sync(*paths)

    def test_missing_assembly_identity_fails_clearly(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            paths = self._write_fixture(
                tmpdir,
                _android_manifest_xml(),
                _app_manifest_xml(include_identity=False),
                _audio_bridge_java(),
            )
            _, errors = check_version_sync.check_version_sync(*paths)
            self.assertEqual(len(errors), 1)
            self.assertIn("top-level <assemblyIdentity>", errors[0])

    def test_missing_app_version_code_field_fails_clearly(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            paths = self._write_fixture(
                tmpdir,
                _android_manifest_xml(),
                _app_manifest_xml(),
                _audio_bridge_java(version_code=None),
            )
            _, errors = check_version_sync.check_version_sync(*paths)
            self.assertEqual(len(errors), 1)
            self.assertIn("appVersionCode", errors[0])

    def test_repository_files_are_in_sync(self) -> None:
        stdout = io.StringIO()
        stderr = io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            code = check_version_sync.main([])
        self.assertEqual(code, 0, msg=stderr.getvalue())


if __name__ == "__main__":
    unittest.main()
