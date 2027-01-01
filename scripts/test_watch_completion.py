"""Exercise completion handling without contacting a watch or starting a companion."""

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
            watch_completion.notify("Codex", self.event, self.exe, self.state)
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


if __name__ == "__main__":
    unittest.main()
