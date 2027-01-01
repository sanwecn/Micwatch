"""Windows Stop hook for Codex and Antigravity. Never forward conversation text."""

import hashlib
import json
import subprocess
import sys
import time
from pathlib import Path


def completion(app, event):
    """Return a deduplication key and lifetime for a finished top-level turn."""
    if not isinstance(event, dict) or event.get("error"):
        return None
    if app == "Codex":
        if event.get("hook_event_name") != "Stop" or event.get("agent_id"):
            return None
        if event.get("status", "completed") != "completed":
            return None
        turn = event.get("turn_id")
        if turn:
            return str(turn), 3600
        return (event["session_id"], 2) if event.get("session_id") else None
    if app == "Antigravity":
        conversation = event.get("conversationId")
        if event.get("hookEventName") != "Stop" or not conversation:
            return None
        if event.get("rootConversationId") not in (None, "", conversation):
            return None
        if event.get("terminationReason") not in (
            "NO_TOOL_CALL",
            "TERMINAL_STEP_TYPE",
            "INJECTED_RESPONSE",
        ):
            return None
        if event.get("fullyIdle") is not True:
            return None
        # Antigravity can emit the same stop again but doesn't supply a turn ID.
        return conversation, 2
    return None


def notify(app, event, companion, state_dir):
    result = completion(app, event)
    if not result:
        return
    key, ttl = result
    token = hashlib.sha256(key.encode("utf-8")).hexdigest()
    state = state_dir / (app + ".last")
    now = time.time()
    if (
        state.exists()
        and 0 <= now - state.stat().st_mtime < ttl
        and state.read_text("ascii") == token
    ):
        return
    sent = subprocess.run(
        [str(companion), "--alert", "strong", app + " 任务完成"],
        stdin=subprocess.DEVNULL,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        timeout=2.5,
        check=False,
    )
    if sent.returncode == 0:
        state.write_text(token, encoding="ascii")


if __name__ == "__main__":
    try:
        app_name, executable = sys.argv[1:]
        payload = json.loads(sys.stdin.buffer.read())
        notify(app_name, payload, Path(executable), Path(__file__).resolve().parent)
    except (OSError, ValueError, TypeError, AttributeError, subprocess.SubprocessError):
        # A missing companion, invalid payload or offline pipe must never stop the host.
        pass
    print("{}")
