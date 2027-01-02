"""Exercise completion handling without contacting a watch or starting a companion."""

import io
import json
import math
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

SCRIPTS_DIR = Path(__file__).resolve().parent
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import watch_completion  # noqa: E402


class CompletionTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.state = Path(directory.name)
        self.exe = self.state / "NomiWatchMic.exe"
        self.event = {
            "hook_event_name": "Stop",
            "session_id": "same-session",
            "turn_id": "first-turn",
            "last_assistant_message": "private reply",
        }

    @patch("watch_completion.subprocess.run")
    def test_each_turn_alerts_once_in_the_same_session(self, run):
        run.return_value.returncode = 0
        for turn in ("first-turn", "first-turn", "second-turn", "second-turn"):
            self.event["turn_id"] = turn
            watch_completion.notify(
                "Codex", self.event, self.exe, self.state, lang="zh"
            )
        self.assertEqual(run.call_count, 2)
        for call in run.call_args_list:
            self.assertEqual(
                call.args[0], [str(self.exe), "--alert", "strong", "Codex 任务完成"]
            )
        token = (self.state / "Codex.last").read_text("ascii")
        self.assertNotIn("private reply", token)
        self.assertNotIn("second-turn", token)

    @patch("watch_completion.time.time")
    @patch("watch_completion.subprocess.run")
    def test_deduplication_handles_clock_skew_and_ttl_expiry(self, run, mock_time):
        run.return_value.returncode = 0
        state_file = self.state / "Codex.last"
        base_time = 1_700_000_000.0

        mock_time.return_value = base_time
        watch_completion.notify("Codex", self.event, self.exe, self.state, lang="zh")
        self.assertEqual(run.call_count, 1)

        # Sub-microsecond negative skew (e.g. ~-0.24us float64 rounding between
        # time.time() and NTFS st_mtime) still deduplicates the repeated Stop event.
        actual_mtime = state_file.stat().st_mtime
        tiny_negative = math.nextafter(actual_mtime, -math.inf)
        self.assertLess(tiny_negative - actual_mtime, 0.0)
        mock_time.return_value = tiny_negative
        watch_completion.notify("Codex", self.event, self.exe, self.state, lang="zh")
        self.assertEqual(run.call_count, 1)

        # Small millisecond negative skew (e.g. Windows NTFS st_mtime slightly ahead
        # of time.time()) also deduplicates the repeated Stop event.
        os.utime(state_file, (base_time + 0.05, base_time + 0.05))
        mock_time.return_value = base_time
        watch_completion.notify("Codex", self.event, self.exe, self.state, lang="zh")
        self.assertEqual(run.call_count, 1)

        # Large backward clock jump (st_mtime far in the future beyond tolerance)
        # does not suppress alerts indefinitely.
        far_future = base_time + watch_completion.MAX_CLOCK_SKEW_SECONDS + 5.0
        os.utime(state_file, (far_future, far_future))
        mock_time.return_value = base_time
        watch_completion.notify("Codex", self.event, self.exe, self.state, lang="zh")
        self.assertEqual(run.call_count, 2)

        # Within TTL deduplicates; once TTL elapses, a new alert is sent.
        os.utime(state_file, (base_time, base_time))
        mock_time.return_value = base_time + 3599.0
        watch_completion.notify("Codex", self.event, self.exe, self.state, lang="zh")
        self.assertEqual(run.call_count, 2)

        mock_time.return_value = base_time + 3600.0
        watch_completion.notify("Codex", self.event, self.exe, self.state, lang="zh")
        self.assertEqual(run.call_count, 3)

    @patch("watch_completion.subprocess.run")
    def test_failed_delivery_can_retry(self, run):
        run.return_value.returncode = 1
        watch_completion.notify("Codex", self.event, self.exe, self.state)
        self.assertFalse((self.state / "Codex.last").exists())
        run.return_value.returncode = 0
        watch_completion.notify("Codex", self.event, self.exe, self.state)
        self.assertEqual(run.call_count, 2)

    def test_ignore_other_events_and_incomplete_turns(self):
        for change in (
            {"hook_event_name": "Interrupt"},
            {"hook_event_name": "SubagentStop"},
            {"agent_id": "child"},
            {"status": "cancelled"},
            {"status": "failed"},
            {"error": "test error"},
        ):
            self.assertIsNone(watch_completion.completion("Codex", self.event | change))
        self.assertIsNone(watch_completion.completion("unknown", self.event))

    def test_only_idle_top_level_antigravity_completion_is_eligible(self):
        event = {
            "hookEventName": "Stop",
            "conversationId": "root",
            "rootConversationId": "root",
            "terminationReason": "NO_TOOL_CALL",
            "fullyIdle": True,
        }
        self.assertIsNotNone(watch_completion.completion("Antigravity", event))
        for change in (
            {"conversationId": "child"},
            {"fullyIdle": False},
            {"terminationReason": "USER_CANCELED"},
            {"terminationReason": "ERROR"},
        ):
            self.assertIsNone(
                watch_completion.completion("Antigravity", event | change)
            )

    def test_language_resolution_precedence_and_config_ini_encodings(self):
        appdata = self.state / "appdata"
        cfg_dir = appdata / "NomiWatchMic"
        cfg_dir.mkdir(parents=True)
        cfg_file = cfg_dir / "config.ini"
        cfg_file.write_text("[Settings]\nlanguage=en\n", encoding="utf-8")

        base_env = {"APPDATA": str(appdata), "LANG": "zh_CN.UTF-8"}

        # CLI --lang overrides env, config.ini, and system locale
        self.assertEqual(
            watch_completion.resolve_language(
                lang="zh", env=base_env | {"MICWATCH_HOOK_LANG": "en"}
            ),
            "zh",
        )
        self.assertEqual(
            watch_completion.resolve_language(
                lang="en", env=base_env | {"MICWATCH_HOOK_LANG": "zh"}
            ),
            "en",
        )

        # MICWATCH_HOOK_LANG overrides config.ini when CLI is auto
        self.assertEqual(
            watch_completion.resolve_language(
                lang="auto", env=base_env | {"MICWATCH_HOOK_LANG": "zh"}
            ),
            "zh",
        )

        # config.ini overrides system locale when CLI and env are auto/unset
        self.assertEqual(
            watch_completion.resolve_language(lang="auto", env=base_env),
            "en",
        )

        # UTF-8 BOM and UTF-16LE BOM config.ini are decoded safely
        cfg_file.write_bytes(b"\xef\xbb\xbf[Settings]\r\nlanguage = zh_CN\r\n")
        self.assertEqual(
            watch_completion.resolve_language(
                lang="auto", env={"APPDATA": str(appdata), "LANG": "en_US.UTF-8"}
            ),
            "zh",
        )
        cfg_file.write_bytes(
            b"\xff\xfe" + "[Settings]\r\nlanguage=english\r\n".encode("utf-16-le")
        )
        self.assertEqual(
            watch_completion.resolve_language(lang="auto", env=base_env),
            "en",
        )

        # config.ini set to auto falls back to system locale
        cfg_file.write_text("[Settings]\nlanguage=auto\n", encoding="utf-8")
        self.assertEqual(
            watch_completion.resolve_language(lang="auto", env=base_env),
            "zh",
        )
        self.assertEqual(
            watch_completion.resolve_language(
                lang="auto", env={"APPDATA": str(appdata), "LANG": "en_US.UTF-8"}
            ),
            "en",
        )

        # Missing/corrupt config.ini or missing language key safely falls back
        cfg_file.write_bytes(b"\x80\xff\xfe[Other]\nlanguage=zh\n")
        self.assertEqual(
            watch_completion.resolve_language(
                lang="auto", env={"APPDATA": str(appdata), "LANG": "C.UTF-8"}
            ),
            "en",
        )
        cfg_file.unlink()
        self.assertEqual(
            watch_completion.resolve_language(
                lang="auto", env={"APPDATA": str(appdata), "LANG": "zh_TW.UTF-8"}
            ),
            "zh",
        )

    def test_language_and_ini_interop_contract(self):
        # Shared cross-language tag matrix (aligned with pc-companion-native/tests/config_helpers_test.cpp)
        language_matrix = [
            ("zh-CN", "zh"),
            ("zh-TW", "zh"),
            ("zh_HK", "zh"),
            ("  ZH-hant-tw ", "zh"),
            ("zh", "zh"),
            ("chinese", "zh"),
            ("2", "zh"),
            ("en-US", "en"),
            ("en-GB", "en"),
            ("en_AU", "en"),
            (" EN_gb ", "en"),
            ("en", "en"),
            ("english", "en"),
            ("1", "en"),
            ("0", "auto"),
            ("auto", "auto"),
            (" AUTO ", "auto"),
            ("fr-FR", None),
            ("jp", None),
            ("invalid", None),
            ("", None),
            ("   ", None),
        ]
        for raw, expected in language_matrix:
            with self.subTest(raw=raw):
                self.assertEqual(watch_completion.parse_language(raw), expected)

        cfg_file = self.state / "interop_config.ini"
        body = (
            "[Other]\r\n"
            "language=en-GB\r\n"
            "; semicolon comment\r\n"
            "# hash comment\r\n"
            "  [sEtTiNgS]  \r\n"
            "; in-section comment\r\n"
            "# in-section hash comment\r\n"
            "language=en-US\r\n"
            "language=zh-TW\r\n"
            "[Trailing]\r\n"
            "language=en_AU\r\n"
        )

        # UTF-16LE BOM
        cfg_file.write_bytes(b"\xff\xfe" + body.encode("utf-16-le"))
        self.assertEqual(watch_completion.read_config_language(cfg_file), "zh")

        # UTF-8 BOM
        cfg_file.write_bytes(b"\xef\xbb\xbf" + body.encode("utf-8"))
        self.assertEqual(watch_completion.read_config_language(cfg_file), "zh")

        # Duplicate key in [Settings] overwritten with English regional tag
        en_body = (
            "[Other]\nlanguage=zh_HK\n"
            "[sEtTiNgS]\nlanguage=zh-CN\nlanguage=en-GB\n"
            "[Trailing]\nlanguage=zh-TW\n"
        )
        cfg_file.write_bytes(en_body.encode("utf-8"))
        self.assertEqual(watch_completion.read_config_language(cfg_file), "en")

        # Non-UTF-8 bytes fall back safely via latin-1 without throwing
        cfg_file.write_bytes(
            b"[Settings]\r\n; non-utf8 comment \x80\xfe\r\nlanguage=en_AU\r\n"
        )
        self.assertEqual(watch_completion.read_config_language(cfg_file), "en")

    def test_format_message_bilingual_and_sanitization(self):
        self.assertEqual(
            watch_completion.format_message("Codex", lang="zh"),
            "Codex 任务完成",
        )
        self.assertEqual(
            watch_completion.format_message("Antigravity", lang="en"),
            "Antigravity task complete",
        )
        self.assertEqual(
            watch_completion.format_message(
                "Codex", lang="en", message="  Build\tdone\r\nready  "
            ),
            "Build done ready",
        )
        # Whitespace-only or empty --message falls back to localized default
        self.assertEqual(
            watch_completion.format_message("Codex", lang="en", message=" \t\n "),
            "Codex task complete",
        )

    @patch("watch_completion.subprocess.run")
    def test_legacy_two_positional_args_hook_mode_compatibility(self, run):
        run.return_value.returncode = 0
        stdout = io.StringIO()
        stderr = io.StringIO()
        script = self.state / "watch_completion.py"
        with patch.dict(os.environ, {"MICWATCH_HOOK_LANG": "en"}, clear=False):
            rc = watch_completion.main(
                ["Codex", str(self.exe)],
                stdin=io.BytesIO(json.dumps(self.event).encode("utf-8")),
                stdout=stdout,
                stderr=stderr,
                script_path=script,
            )
        self.assertEqual(rc, 0)
        self.assertEqual(stdout.getvalue().strip(), "{}")
        self.assertEqual(stderr.getvalue(), "")
        run.assert_called_once()
        self.assertEqual(
            run.call_args.args[0],
            [str(self.exe), "--alert", "strong", "Codex task complete"],
        )

        # Invalid JSON or bad args in normal hook mode still exit 0 with "{}"
        stdout = io.StringIO()
        stderr = io.StringIO()
        rc = watch_completion.main(
            ["Codex", str(self.exe)],
            stdin=io.BytesIO(b"not-json"),
            stdout=stdout,
            stderr=stderr,
            script_path=script,
        )
        self.assertEqual(rc, 0)
        self.assertEqual(stdout.getvalue().strip(), "{}")
        self.assertEqual(stderr.getvalue(), "")

        stdout = io.StringIO()
        stderr = io.StringIO()
        rc = watch_completion.main(
            ["only-one-arg"],
            stdin=io.BytesIO(b"{}"),
            stdout=stdout,
            stderr=stderr,
            script_path=script,
        )
        self.assertEqual(rc, 0)
        self.assertEqual(stdout.getvalue().strip(), "{}")
        self.assertEqual(stderr.getvalue(), "")

    @patch("watch_completion.subprocess.run")
    def test_check_mode_validation_and_send_test(self, run):
        # Missing executable returns non-zero with error on stderr
        stdout = io.StringIO()
        stderr = io.StringIO()
        rc = watch_completion.main(
            ["Codex", str(self.exe), "--check"],
            stdout=stdout,
            stderr=stderr,
        )
        self.assertNotEqual(rc, 0)
        self.assertIn("not found", stderr.getvalue().lower())

        # Create dummy executable for subsequent checks
        self.exe.write_bytes(b"MZ")

        # Unsupported app returns non-zero with error on stderr
        stdout = io.StringIO()
        stderr = io.StringIO()
        rc = watch_completion.main(
            ["UnknownApp", str(self.exe), "--check"],
            stdout=stdout,
            stderr=stderr,
        )
        self.assertNotEqual(rc, 0)
        self.assertIn("Unsupported app", stderr.getvalue())

        # Valid --check prints resolved language and message and exits 0
        stdout = io.StringIO()
        stderr = io.StringIO()
        rc = watch_completion.main(
            ["Antigravity", str(self.exe), "--check", "--lang", "en"],
            stdout=stdout,
            stderr=stderr,
        )
        self.assertEqual(rc, 0)
        self.assertEqual(stderr.getvalue(), "")
        self.assertIn("app: Antigravity", stdout.getvalue())
        self.assertIn("language: en", stdout.getvalue())
        self.assertIn("message: Antigravity task complete", stdout.getvalue())
        run.assert_not_called()

        # --send-test propagates non-zero companion return code with stderr detail
        run.return_value.returncode = 1
        run.return_value.stderr = "pipe offline"
        stdout = io.StringIO()
        stderr = io.StringIO()
        rc = watch_completion.main(
            ["Codex", str(self.exe), "--check", "--send-test", "--lang", "zh"],
            stdout=stdout,
            stderr=stderr,
        )
        self.assertEqual(rc, 1)
        self.assertIn("exit code 1", stderr.getvalue())
        self.assertIn("pipe offline", stderr.getvalue())
        run.assert_called_once()
        self.assertEqual(
            run.call_args.args[0],
            [str(self.exe), "--alert", "strong", "Codex 任务完成"],
        )

        # --send-test succeeds when companion exits 0 (pipe write only)
        run.reset_mock()
        run.return_value.returncode = 0
        run.return_value.stderr = ""
        stdout = io.StringIO()
        stderr = io.StringIO()
        rc = watch_completion.main(
            [
                "Codex",
                str(self.exe),
                "--check",
                "--send-test",
                "--message",
                "Ready\nnow",
            ],
            stdout=stdout,
            stderr=stderr,
        )
        self.assertEqual(rc, 0)
        self.assertEqual(stderr.getvalue(), "")
        self.assertIn("test_alert: written_to_companion_pipe", stdout.getvalue())
        self.assertIn("watch online/receipt not verified", stdout.getvalue())
        self.assertEqual(
            run.call_args.args[0], [str(self.exe), "--alert", "strong", "Ready now"]
        )

    def _win32_command_line_to_argv(self, command: str) -> list[str]:
        """Parse a command string with real Win32 CommandLineToArgvW when on Windows."""
        import ctypes

        shell32 = ctypes.windll.shell32
        kernel32 = ctypes.windll.kernel32
        shell32.CommandLineToArgvW.argtypes = [
            ctypes.c_wchar_p,
            ctypes.POINTER(ctypes.c_int),
        ]
        shell32.CommandLineToArgvW.restype = ctypes.POINTER(ctypes.c_wchar_p)
        kernel32.LocalFree.argtypes = [ctypes.c_void_p]
        kernel32.LocalFree.restype = ctypes.c_void_p

        argc = ctypes.c_int(0)
        argv_ptr = shell32.CommandLineToArgvW(command, ctypes.byref(argc))
        self.assertTrue(argv_ptr, "CommandLineToArgvW returned NULL")
        try:
            return [argv_ptr[i] for i in range(argc.value)]
        finally:
            kernel32.LocalFree(argv_ptr)

    def _echo_command_args(self, command: str) -> list[str]:
        """Round-trip a generated command via host parsing and a side-effect-free echo."""
        parsed_argv = watch_completion.parse_windows_cmdline(command)
        if sys.platform == "win32":
            win32_argv = self._win32_command_line_to_argv(command)
            self.assertEqual(parsed_argv, win32_argv)
            proc = subprocess.run(
                command,
                shell=False,
                capture_output=True,
                text=True,
                check=False,
            )
        else:
            proc = subprocess.run(
                parsed_argv,
                capture_output=True,
                text=True,
                check=False,
            )
        self.assertEqual(proc.returncode, 0, proc.stderr)
        echoed = json.loads(proc.stdout)
        self.assertEqual(echoed, parsed_argv[4:])
        return echoed

    def test_print_config_roundtrip_echo_for_special_messages(self):
        echo_script = self.state / "hooks dir" / "echo_args.py"
        echo_script.parent.mkdir(parents=True)
        echo_script.write_text(
            "import json, sys\nprint(json.dumps(sys.argv[1:]))\n",
            encoding="utf-8",
        )
        exe_with_space = self.state / "app dir" / "NomiWatchMic.exe"
        exe_with_space.parent.mkdir(parents=True)
        exe_with_space.write_bytes(b"MZ")

        cases = [
            ("All\tdone", "All done"),
            ("Build ready now", "Build ready now"),
            ('Say "done"', 'Say "done"'),
            (r"Output C:\build\\", r"Output C:\build\\"),
            (r"Output C:\build" + "\\", r"Output C:\build" + "\\"),
            (r'Path "C:\build\" ok', r'Path "C:\build\" ok'),
            ("--ready", "--ready"),
            ("-r", "-r"),
            ("--check", "--check"),
            ("--help", "--help"),
            ("-", "-"),
            (r'--ready "Output C:\build\"', r'--ready "Output C:\build\"'),
        ]

        for app in ("Codex", "Antigravity"):
            for raw_msg, expected_msg in cases:
                with self.subTest(app=app, message=raw_msg):
                    stdout = io.StringIO()
                    stderr = io.StringIO()
                    rc = watch_completion.main(
                        [
                            app,
                            str(exe_with_space),
                            "--print-config",
                            "--lang",
                            "en",
                            f"--message={raw_msg}",
                        ],
                        stdout=stdout,
                        stderr=stderr,
                        script_path=echo_script,
                    )
                    self.assertEqual(rc, 0, stderr.getvalue())
                    self.assertEqual(stderr.getvalue(), "")
                    parsed = json.loads(stdout.getvalue())
                    stop_hooks = parsed["hooks"]["Stop"][0]["hooks"]
                    self.assertEqual(len(stop_hooks), 1)
                    hook = stop_hooks[0]
                    self.assertEqual(hook["type"], "command")
                    self.assertEqual(hook["timeout"], 5)

                    # Side-effect-free subprocess echo using real subprocess.run
                    echoed_args = self._echo_command_args(hook["command"])

                    cli_args = watch_completion.build_parser().parse_args(echoed_args)
                    self.assertEqual(cli_args.app, app)
                    self.assertEqual(cli_args.executable, str(exe_with_space))
                    self.assertEqual(cli_args.lang, "en")
                    self.assertEqual(cli_args.message, expected_msg)

                    # Verify normal hook mode dispatches the exact recovered message
                    event = (
                        {
                            "hook_event_name": "Stop",
                            "session_id": "s1",
                            "turn_id": f"turn-{expected_msg}",
                        }
                        if app == "Codex"
                        else {
                            "hookEventName": "Stop",
                            "conversationId": f"conv-{expected_msg}",
                            "rootConversationId": f"conv-{expected_msg}",
                            "terminationReason": "NO_TOOL_CALL",
                            "fullyIdle": True,
                        }
                    )
                    hook_out = io.StringIO()
                    hook_err = io.StringIO()
                    with patch("watch_completion.subprocess.run") as mock_run:
                        mock_run.return_value.returncode = 0
                        hook_rc = watch_completion.main(
                            echoed_args,
                            stdin=io.BytesIO(json.dumps(event).encode("utf-8")),
                            stdout=hook_out,
                            stderr=hook_err,
                            script_path=echo_script,
                        )
                        self.assertEqual(hook_rc, 0)
                        self.assertEqual(hook_out.getvalue().strip(), "{}")
                        self.assertEqual(hook_err.getvalue(), "")
                        mock_run.assert_called_once()
                        self.assertEqual(
                            mock_run.call_args.args[0],
                            [
                                str(exe_with_space),
                                "--alert",
                                "strong",
                                expected_msg,
                            ],
                        )

    def test_print_config_windows_paths_and_rejects_unrepresentable_values(self):
        # Windows paths with spaces round-trip cleanly under CommandLineToArgvW rules
        snippet = watch_completion.build_hook_config(
            "Codex",
            Path(r"C:\Program Files\Micwatch\NomiWatchMic.exe"),
            python_exe=r"C:\Program Files\Python312\python.exe",
            script_path=Path(r"C:\My Hooks\watch_completion.py"),
            lang="zh",
            message=r'Output C:\build\\ "--ready"',
        )
        cmd = snippet["hooks"]["Stop"][0]["hooks"][0]["command"]
        argv = watch_completion.parse_windows_cmdline(cmd)
        self.assertEqual(argv[0], r"C:\Program Files\Python312\python.exe")
        self.assertEqual(argv[3], r"C:\My Hooks\watch_completion.py")
        parsed = watch_completion.build_parser().parse_args(argv[4:])
        self.assertEqual(
            parsed.executable, r"C:\Program Files\Micwatch\NomiWatchMic.exe"
        )
        self.assertEqual(parsed.message, r'Output C:\build\\ "--ready"')

        # Unrepresentable control characters in --message are rejected cleanly
        for bad_msg in ("bad\x00msg", "esc\x1bseq", "bell\x07"):
            with self.subTest(bad_msg=bad_msg):
                stdout = io.StringIO()
                stderr = io.StringIO()
                rc = watch_completion.main(
                    ["Codex", str(self.exe), "--print-config", f"--message={bad_msg}"],
                    stdout=stdout,
                    stderr=stderr,
                )
                self.assertNotEqual(rc, 0)
                self.assertEqual(stdout.getvalue(), "")
                self.assertIn("control characters", stderr.getvalue())

        # Unrepresentable python_exe / script_path / companion values raise ValueError
        with self.assertRaises(ValueError):
            watch_completion.build_hook_config(
                "Codex",
                self.exe,
                python_exe='C:\\bad"quote\\python.exe',
            )
        with self.assertRaises(ValueError):
            watch_completion.build_hook_config(
                "Codex",
                Path("-leading-hyphen.exe"),
            )
        with self.assertRaises(ValueError):
            watch_completion.build_hook_config(
                "Codex",
                Path("bad\npath.exe"),
            )
        with self.assertRaises(ValueError):
            watch_completion.build_hook_config(
                "Codex",
                self.exe,
                script_path=Path("C:\\bad\x00\\watch_completion.py"),
            )

    def test_cli_subprocess_smoke(self):
        script_file = SCRIPTS_DIR / "watch_completion.py"
        proc = subprocess.run(
            [sys.executable, str(script_file), "Codex", "--print-config"],
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(proc.returncode, 0, proc.stderr)
        data = json.loads(proc.stdout)
        self.assertIn("Stop", data["hooks"])


if __name__ == "__main__":
    unittest.main()
