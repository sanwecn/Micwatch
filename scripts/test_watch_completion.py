"""Exercise completion handling without contacting a watch or starting a companion."""

import io
import json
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

        # --send-test succeeds when companion exits 0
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
        self.assertIn("test_alert: sent", stdout.getvalue())
        self.assertEqual(
            run.call_args.args[0], [str(self.exe), "--alert", "strong", "Ready now"]
        )

    def test_print_config_generates_valid_json_for_codex_and_antigravity(self):
        script = self.state / "hooks" / "watch_completion.py"
        script.parent.mkdir(parents=True)
        script.write_text("", encoding="utf-8")
        self.exe.write_bytes(b"MZ")

        for app in ("Codex", "Antigravity"):
            stdout = io.StringIO()
            stderr = io.StringIO()
            rc = watch_completion.main(
                [app, "--print-config", "--lang", "en", "--message", "All\tdone"],
                stdout=stdout,
                stderr=stderr,
                script_path=script,
            )
            self.assertEqual(rc, 0)
            self.assertEqual(stderr.getvalue(), "")
            parsed = json.loads(stdout.getvalue())
            stop_hooks = parsed["hooks"]["Stop"][0]["hooks"]
            self.assertEqual(len(stop_hooks), 1)
            hook = stop_hooks[0]
            self.assertEqual(hook["type"], "command")
            self.assertEqual(hook["timeout"], 5)
            cmd = hook["command"]
            self.assertIn(sys.executable, cmd)
            self.assertIn(str(script.resolve()), cmd)
            self.assertIn(str(self.exe.resolve()), cmd)
            self.assertIn(f" {app} ", cmd)
            self.assertIn("--lang en", cmd)
            self.assertIn('--message "All done"', cmd)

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
