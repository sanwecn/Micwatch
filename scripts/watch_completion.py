"""Windows Stop hook for Codex and Antigravity. Never forward conversation text."""

import argparse
import contextlib
import ctypes
import hashlib
import io
import json
import locale
import os
import re
import subprocess
import sys
import time
from collections.abc import Mapping
from pathlib import Path

SUPPORTED_APPS = ("Codex", "Antigravity")
ENV_HOOK_LANG = "MICWATCH_HOOK_LANG"
CONFIG_DIR_NAME = "NomiWatchMic"
CONFIG_FILE_NAME = "config.ini"
MAX_CONFIG_BYTES = 1024 * 1024
MAX_CLOCK_SKEW_SECONDS = 1.0
WINDOWS_DRIVE_RE = re.compile(r"^[A-Za-z]:[\\/]")


def parse_language(raw: str | None) -> str | None:
    """Parse language preference matching pc-companion-native/src/config.hpp (authoritative contract)."""
    if not isinstance(raw, str):
        return None
    value = raw.strip().lower()
    if not value:
        return None
    if value in ("auto", "0"):
        return "auto"
    if value in ("en", "en-us", "en_us", "english", "1") or value.startswith(
        ("en-", "en_")
    ):
        return "en"
    if value in ("zh", "zh-cn", "zh_cn", "chinese", "2") or value.startswith(
        ("zh-", "zh_")
    ):
        return "zh"
    return None


def default_config_ini_path(env: Mapping[str, str] | None = None) -> Path | None:
    """Return %APPDATA%\\NomiWatchMic\\config.ini when APPDATA is configured."""
    source = os.environ if env is None else env
    appdata = source.get("APPDATA", "").strip()
    if not appdata:
        return None
    return Path(appdata) / CONFIG_DIR_NAME / CONFIG_FILE_NAME


def _decode_ini_bytes(data: bytes) -> str:
    """Decode config.ini bytes following pc-companion-native/src/config.hpp.

    Handles UTF-16LE BOM, UTF-8 BOM, and strict UTF-8; falls back to latin-1 on
    invalid UTF-8 bytes (whereas Windows native uses CP_ACP) to stay stdlib-only
    and cross-platform.
    """
    if not data:
        return ""
    if data.startswith(b"\xff\xfe"):
        return data[2:].decode("utf-16-le", errors="replace")
    if data.startswith(b"\xef\xbb\xbf"):
        data = data[3:]
    try:
        return data.decode("utf-8")
    except UnicodeDecodeError:
        return data.decode("latin-1", errors="replace")


def read_config_language(
    config_path: Path | None = None,
    env: Mapping[str, str] | None = None,
) -> str | None:
    """Read [Settings] language from NomiWatchMic config.ini, returning None on error.

    Follows the [Settings] section scope and last-value-wins duplicate key
    contract defined in pc-companion-native/src/config.hpp.
    """
    path = default_config_ini_path(env) if config_path is None else config_path
    if path is None:
        return None
    try:
        if not path.is_file() or path.stat().st_size > MAX_CONFIG_BYTES:
            return None
        text = _decode_ini_bytes(path.read_bytes())
    except OSError:
        return None

    text = text.removeprefix("\ufeff")
    in_settings = False
    found: str | None = None
    for raw_line in text.splitlines():
        line = raw_line.strip()
        if not line or line[0] in (";", "#"):
            continue
        if line.startswith("[") and "]" in line:
            section = line[1 : line.index("]")].strip().lower()
            in_settings = section == "settings"
            continue
        if not in_settings or "=" not in line:
            continue
        key, val = line.split("=", 1)
        if key.strip().lower() == "language":
            found = parse_language(val)
    return found


def detect_system_language(env: Mapping[str, str] | None = None) -> str:
    """Detect system UI language ('zh' or 'en'), matching pc-companion-native/src/i18n.hpp."""
    if env is None and sys.platform == "win32":
        try:
            lang_id = ctypes.windll.kernel32.GetUserDefaultUILanguage()
            return "zh" if (lang_id & 0x03FF) == 0x0004 else "en"
        except (AttributeError, OSError):
            pass

    candidates: list[str] = []
    if env is not None:
        for var in ("LC_ALL", "LC_MESSAGES", "LANG"):
            val = env.get(var, "").strip()
            if val:
                candidates.append(val)
    else:
        try:
            loc = locale.getlocale()[0]
        except ValueError:
            loc = None
        if loc:
            candidates.append(loc)
        for var in ("LC_ALL", "LC_MESSAGES", "LANG"):
            val = os.environ.get(var, "").strip()
            if val:
                candidates.append(val)

    for candidate in candidates:
        lower = candidate.lower()
        if lower.startswith("zh") or "chinese" in lower:
            return "zh"
        if lower in ("c", "posix") or lower.startswith(("c.", "posix.")):
            continue
        return "en"
    return "en"


def resolve_language(
    lang: str | None = "auto",
    env: Mapping[str, str] | None = None,
    config_path: Path | None = None,
) -> str:
    """Resolve alert language: CLI --lang > MICWATCH_HOOK_LANG > config.ini > system locale."""
    cli_lang = parse_language(lang)
    if cli_lang in ("zh", "en"):
        return cli_lang

    source = os.environ if env is None else env
    env_lang = parse_language(source.get(ENV_HOOK_LANG))
    if env_lang in ("zh", "en"):
        return env_lang

    cfg_lang = read_config_language(config_path=config_path, env=source)
    if cfg_lang in ("zh", "en"):
        return cfg_lang

    return detect_system_language(env=env)


def sanitize_message(message: str | None) -> str:
    """Collapse control whitespace (newlines, tabs) so custom alerts stay single-line."""
    if not isinstance(message, str):
        return ""
    return " ".join(message.split())


def format_message(
    app: str,
    lang: str | None = "auto",
    message: str | None = None,
    env: Mapping[str, str] | None = None,
    config_path: Path | None = None,
) -> str:
    """Build the watch alert text without forwarding conversation content."""
    custom = sanitize_message(message)
    if custom:
        return custom
    resolved = resolve_language(lang=lang, env=env, config_path=config_path)
    if resolved == "zh":
        return f"{app} 任务完成"
    return f"{app} task complete"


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


def notify(
    app,
    event,
    companion,
    state_dir,
    lang="auto",
    message=None,
    config_path=None,
):
    result = completion(app, event)
    if not result:
        return
    key, ttl = result
    token = hashlib.sha256(key.encode("utf-8")).hexdigest()
    state = state_dir / (app + ".last")
    now = time.time()
    if (
        state.exists()
        and -MAX_CLOCK_SKEW_SECONDS <= now - state.stat().st_mtime < ttl
        and state.read_text("ascii") == token
    ):
        return
    alert_text = format_message(
        app, lang=lang, message=message, config_path=config_path
    )
    sent = subprocess.run(
        [str(companion), "--alert", "strong", alert_text],
        stdin=subprocess.DEVNULL,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        timeout=2.5,
        check=False,
    )
    if sent.returncode == 0:
        state.write_text(token, encoding="ascii")


def detect_companion_path(executable: str | None, script_path: Path) -> Path:
    """Resolve the companion executable path or probe common locations near the script."""
    if executable:
        if WINDOWS_DRIVE_RE.match(executable) or Path(executable).is_absolute():
            return Path(executable)
        return Path(executable).resolve()

    candidates = (
        script_path.parent / "NomiWatchMic.exe",
        script_path.parent.parent / "NomiWatchMic.exe",
        script_path.parent.parent / "pc-companion-native" / "dist" / "NomiWatchMic.exe",
    )
    for candidate in candidates:
        if candidate.is_file():
            return candidate
    return candidates[0]


def _validate_cmdline_arg(
    value: str,
    label: str,
    *,
    allow_quotes: bool = True,
    allow_leading_hyphen: bool = True,
) -> None:
    if not value:
        raise ValueError(f"{label} must not be empty.")
    if any(ord(ch) < 0x20 or ord(ch) == 0x7F for ch in value):
        raise ValueError(f"{label} contains unsupported control characters.")
    if not allow_quotes and '"' in value:
        raise ValueError(
            f"{label} cannot contain double quotes in a Windows command line."
        )
    if not allow_leading_hyphen and value.startswith("-"):
        raise ValueError(f"{label} cannot start with '-' as a positional argument.")


def _quote_windows_argv0(value: str) -> str:
    """Quote argv[0] for Windows CommandLineToArgvW (backslashes are not escapes)."""
    _validate_cmdline_arg(value, "Python executable path", allow_quotes=False)
    if any(ch in value for ch in (" ", "\t")):
        return f'"{value}"'
    return value


def _quote_windows_arg(value: str, always_quote: bool = False) -> str:
    """Quote an argument for Windows CommandLineToArgvW / MSVCRT parsing."""
    need_quote = (
        always_quote or not value or any(ch in value for ch in (" ", "\t", '"'))
    )
    if not need_quote:
        return value
    out = ['"']
    backslashes = 0
    for ch in value:
        if ch == "\\":
            backslashes += 1
        elif ch == '"':
            out.append("\\" * (backslashes * 2 + 1))
            out.append('"')
            backslashes = 0
        else:
            if backslashes:
                out.append("\\" * backslashes)
                backslashes = 0
            out.append(ch)
    if backslashes:
        out.append("\\" * (backslashes * 2))
    out.append('"')
    return "".join(out)


def parse_windows_cmdline(cmdline: str) -> list[str]:
    """Parse a Windows command line following Win32 CommandLineToArgvW rules."""
    length = len(cmdline)
    i = 0
    while i < length and cmdline[i] in (" ", "\t"):
        i += 1
    if i >= length:
        return []

    # argv[0]: quotes delimit the executable name; backslashes are literal.
    argv: list[str] = []
    if cmdline[i] == '"':
        i += 1
        start = i
        while i < length and cmdline[i] != '"':
            i += 1
        argv.append(cmdline[start:i])
        if i < length and cmdline[i] == '"':
            i += 1
    else:
        start = i
        while i < length and cmdline[i] not in (" ", "\t"):
            i += 1
        argv.append(cmdline[start:i])

    # argv[1..N]: MSVCRT / CommandLineToArgvW backslash-quote escaping rules.
    while i < length:
        while i < length and cmdline[i] in (" ", "\t"):
            i += 1
        if i >= length:
            break
        arg: list[str] = []
        in_quotes = False
        while i < length:
            ch = cmdline[i]
            if not in_quotes and ch in (" ", "\t"):
                break
            if ch == "\\":
                backslashes = 0
                while i < length and cmdline[i] == "\\":
                    backslashes += 1
                    i += 1
                if i < length and cmdline[i] == '"':
                    arg.append("\\" * (backslashes // 2))
                    if backslashes % 2 == 1:
                        arg.append('"')
                        i += 1
                    else:
                        if in_quotes and i + 1 < length and cmdline[i + 1] == '"':
                            arg.append('"')
                            i += 2
                        else:
                            in_quotes = not in_quotes
                            i += 1
                else:
                    arg.append("\\" * backslashes)
            elif ch == '"':
                if in_quotes and i + 1 < length and cmdline[i + 1] == '"':
                    arg.append('"')
                    i += 2
                else:
                    in_quotes = not in_quotes
                    i += 1
            else:
                arg.append(ch)
                i += 1
        argv.append("".join(arg))
    return argv


def build_hook_config(
    app: str,
    companion: Path,
    python_exe: str | None = None,
    script_path: Path | None = None,
    lang: str | None = "auto",
    message: str | None = None,
) -> dict:
    """Build a ready-to-paste Stop hook JSON snippet for Codex or Antigravity."""
    if app not in SUPPORTED_APPS:
        supported = ", ".join(SUPPORTED_APPS)
        raise ValueError(f"Unsupported app {app!r}. Expected one of: {supported}")

    py_path = sys.executable if python_exe is None else python_exe
    if script_path is None:
        hook_script = str(Path(__file__).resolve())
    elif WINDOWS_DRIVE_RE.match(str(script_path)):
        hook_script = str(script_path)
    else:
        hook_script = str(script_path.resolve())
    companion_str = str(companion)

    _validate_cmdline_arg(py_path, "Python executable path", allow_quotes=False)
    _validate_cmdline_arg(hook_script, "Hook script path", allow_leading_hyphen=False)
    _validate_cmdline_arg(
        companion_str, "Companion executable path", allow_leading_hyphen=False
    )

    expected_argv = [py_path, "-I", "-B", hook_script, app, companion_str]
    parts = [
        _quote_windows_argv0(py_path),
        "-I",
        "-B",
        _quote_windows_arg(hook_script, always_quote=True),
        app,
        _quote_windows_arg(companion_str, always_quote=True),
    ]
    parsed_lang = parse_language(lang)
    if parsed_lang in ("zh", "en"):
        expected_argv.extend(["--lang", parsed_lang])
        parts.extend(["--lang", parsed_lang])

    cleaned_message = sanitize_message(message)
    if cleaned_message:
        _validate_cmdline_arg(cleaned_message, "Custom --message")
        msg_arg = f"--message={cleaned_message}"
        expected_argv.append(msg_arg)
        parts.append(_quote_windows_arg(msg_arg, always_quote=True))

    command = " ".join(parts)

    # Round-trip verify with Windows CommandLineToArgvW rules and build_parser().
    parsed_argv = parse_windows_cmdline(command)
    if parsed_argv != expected_argv:
        raise ValueError(
            "Generated hook command failed Windows argv round-trip verification."
        )
    hook_args = parsed_argv[4:]
    if _is_utility_invocation(hook_args):
        raise ValueError("Generated hook command triggered utility mode unexpectedly.")
    try:
        with contextlib.redirect_stderr(io.StringIO()):
            parsed = build_parser().parse_args(hook_args)
    except SystemExit as exc:
        raise ValueError(
            "Generated hook command failed CLI parser round-trip verification."
        ) from exc
    expected_lang = parsed_lang if parsed_lang in ("zh", "en") else "auto"
    expected_msg = cleaned_message if cleaned_message else None
    if (
        parsed.app != app
        or parsed.executable != companion_str
        or parsed.lang != expected_lang
        or parsed.message != expected_msg
    ):
        raise ValueError("Generated hook command did not preserve hook arguments.")

    return {
        "hooks": {
            "Stop": [
                {
                    "hooks": [
                        {
                            "type": "command",
                            "command": command,
                            "timeout": 5,
                        }
                    ]
                }
            ]
        }
    }


def run_check(
    app: str,
    companion: Path | None,
    lang: str | None = "auto",
    message: str | None = None,
    send_test: bool = False,
    env: Mapping[str, str] | None = None,
    config_path: Path | None = None,
    stdout=None,
    stderr=None,
) -> int:
    """Validate hook configuration and optionally write a test alert to the companion pipe."""
    out = sys.stdout if stdout is None else stdout
    err = sys.stderr if stderr is None else stderr

    if app not in SUPPORTED_APPS:
        supported = ", ".join(SUPPORTED_APPS)
        print(f"Unsupported app {app!r}. Expected one of: {supported}", file=err)
        return 1

    if companion is None or not str(companion).strip():
        print("Missing path to NomiWatchMic.exe.", file=err)
        return 1

    if not companion.is_file():
        print(f"Companion executable not found: {companion}", file=err)
        return 1

    resolved_lang = resolve_language(lang=lang, env=env, config_path=config_path)
    alert_text = format_message(
        app,
        lang=lang,
        message=message,
        env=env,
        config_path=config_path,
    )
    print(f"app: {app}", file=out)
    print(f"companion: {companion}", file=out)
    print(f"language: {resolved_lang}", file=out)
    print(f"message: {alert_text}", file=out)

    if not send_test:
        return 0

    try:
        sent = subprocess.run(
            [str(companion), "--alert", "strong", alert_text],
            stdin=subprocess.DEVNULL,
            capture_output=True,
            text=True,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
            timeout=5.0,
            check=False,
        )
    except (OSError, subprocess.SubprocessError) as exc:
        print(f"Failed to invoke companion executable: {exc}", file=err)
        return 1

    if sent.returncode != 0:
        detail = (sent.stderr or "").strip()
        suffix = f" ({detail})" if detail else ""
        print(
            f"Test alert failed with exit code {sent.returncode}. "
            f"Ensure NomiWatchMic.exe is running and accepting alert pipe requests.{suffix}",
            file=err,
        )
        return sent.returncode if sent.returncode > 0 else 1

    print(
        "test_alert: written_to_companion_pipe (companion pipe accepted; watch online/receipt not verified)",
        file=out,
    )
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="watch_completion.py",
        description="Windows Stop hook for Codex and Antigravity.",
    )
    parser.add_argument(
        "app",
        help="Host app name (Codex or Antigravity).",
    )
    parser.add_argument(
        "executable",
        nargs="?",
        help="Path to NomiWatchMic.exe (auto-detected for --print-config if omitted).",
    )
    parser.add_argument(
        "--lang",
        type=str.lower,
        choices=("auto", "zh", "en"),
        default="auto",
        help="Alert language (default: auto; falls back to MICWATCH_HOOK_LANG, config.ini, system locale).",
    )
    parser.add_argument(
        "--message",
        default=None,
        help="Override default completion alert text (single-line sanitized).",
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="Validate app name, NomiWatchMic.exe path, and resolved language/message.",
    )
    parser.add_argument(
        "--send-test",
        action="store_true",
        help="Write a test alert to the running NomiWatchMic.exe pipe (implies --check; exit 0 only confirms pipe write, not watch delivery).",
    )
    parser.add_argument(
        "--print-config",
        action="store_true",
        help="Print a ready-to-paste Stop hook JSON snippet for Codex or Antigravity.",
    )
    return parser


def _is_utility_invocation(argv: list[str]) -> bool:
    utility_flags = {"--check", "--send-test", "--print-config", "-h", "--help"}
    return any(arg in utility_flags for arg in argv)


def main(
    argv: list[str] | None = None,
    stdin=None,
    stdout=None,
    stderr=None,
    script_path: Path | None = None,
) -> int:
    raw_args = list(sys.argv[1:] if argv is None else argv)
    out = sys.stdout if stdout is None else stdout
    err = sys.stderr if stderr is None else stderr
    resolved_script = (
        Path(__file__).resolve() if script_path is None else script_path.resolve()
    )
    parser = build_parser()

    if _is_utility_invocation(raw_args):
        args = parser.parse_args(raw_args)
        if args.print_config:
            if args.app not in SUPPORTED_APPS:
                supported = ", ".join(SUPPORTED_APPS)
                print(
                    f"Unsupported app {args.app!r}. Expected one of: {supported}",
                    file=err,
                )
                return 1
            companion = detect_companion_path(args.executable, resolved_script)
            try:
                snippet = build_hook_config(
                    args.app,
                    companion,
                    script_path=resolved_script,
                    lang=args.lang,
                    message=args.message,
                )
            except ValueError as exc:
                print(f"Cannot build hook config: {exc}", file=err)
                return 1
            print(json.dumps(snippet, indent=2, ensure_ascii=False), file=out)
            return 0

        companion = (
            Path(args.executable)
            if args.executable
            else detect_companion_path(None, resolved_script)
        )
        return run_check(
            args.app,
            companion,
            lang=args.lang,
            message=args.message,
            send_test=args.send_test,
            stdout=out,
            stderr=err,
        )

    # Normal hook mode: never block the host session on bad args, missing EXE, or offline pipe.
    try:
        try:
            with contextlib.redirect_stderr(io.StringIO()):
                args = parser.parse_args(raw_args)
        except SystemExit:
            print("{}", file=out)
            return 0
        if not args.executable:
            print("{}", file=out)
            return 0
        raw_input = sys.stdin.buffer.read() if stdin is None else stdin.read()
        payload = json.loads(raw_input)
        notify(
            args.app,
            payload,
            Path(args.executable),
            resolved_script.parent,
            lang=args.lang,
            message=args.message,
        )
    except (OSError, ValueError, TypeError, AttributeError, subprocess.SubprocessError):
        pass
    print("{}", file=out)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
