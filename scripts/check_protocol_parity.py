#!/usr/bin/env python3
"""Verify cross-platform protocol parity between pc-companion-native and watch-app.

Checks enforced (Python 3 standard library only):
  1. Shared wire protocol constants between pc-companion-native/src/protocol.hpp
     and watch-app/src/com/nomi/watchmic/Protocol.java (plus explicit single-side allowlists),
     including the 800.0 hPa SENSOR_LIVE_BARO_BASE_HPA offset.
  2. Wi-Fi handshake labels, version, HKDF info strings, PBKDF2 salt/iterations/min length,
     anti-replay window size, zero scattered handshake version literals in wifi_crypto.hpp,
     and isValidWifiPacketType directional allowlists between wifi_crypto.hpp and WifiCrypto.java.
  3. Telemetry enum explicit wireCode mappings (Mode.java & BridgeError.java vs
     pc-companion-native/src/telemetry.hpp) and zero Enum.ordinal() usage in
     watch-app/src/com/nomi/watchmic/AudioBridgeService.java.
  4. RIR room calibration sweep parameters between room_eq.hpp and AudioBridgeService.java.
  5. Barometer door sentinel sensitivity thresholds between door_sentinel.hpp and
     BarometerDoorDetector.java.
  6. Custom door alert audio filename contract between door_music.hpp and
     StrongAlertSound.java.
"""

from __future__ import annotations

import argparse
import ast
import re
import sys
from dataclasses import dataclass
from pathlib import Path

CPP_ONLY_PROTOCOL_CONSTANTS: frozenset[str] = frozenset({"ADB_SERVER_PORT"})
JAVA_ONLY_PROTOCOL_CONSTANTS: frozenset[str] = frozenset(
    {
        "USB_SHELL_UID",
        "BT_SPP_UUID",
        "SR_USB",
        "SR_WIFI",
        "SR_BT",
        "USB_FRAME_MS",
        "WIRELESS_FRAME_MS",
    }
)

# Canonical name -> (C++ constant name in wifi_crypto.hpp, Java constant name in WifiCrypto.java)
WIFI_CRYPTO_PARAM_MAP: tuple[tuple[str, str, str], ...] = (
    ("HANDSHAKE_VERSION", "WIFI_HANDSHAKE_VERSION", "HANDSHAKE_VERSION"),
    ("HS_LABEL_W2P", "WIFI_HS_LABEL_W2P", "HS_LABEL_W2P"),
    ("HS_LABEL_P2W", "WIFI_HS_LABEL_P2W", "HS_LABEL_P2W"),
    ("HS_LABEL_PAIR", "WIFI_HS_LABEL_PAIR", "HS_LABEL_PAIR"),
    ("INFO_W2P_KEY", "WIFI_INFO_W2P_KEY", "INFO_W2P_KEY"),
    ("INFO_P2W_KEY", "WIFI_INFO_P2W_KEY", "INFO_P2W_KEY"),
    ("INFO_W2P_IV", "WIFI_INFO_W2P_IV", "INFO_W2P_IV"),
    ("INFO_P2W_IV", "WIFI_INFO_P2W_IV", "INFO_P2W_IV"),
    ("PAIR_CODE_SALT", "WIFI_PAIR_CODE_SALT", "PAIR_CODE_SALT"),
    ("PAIR_CODE_ITERATIONS", "WIFI_PAIR_CODE_ITERATIONS", "PAIR_CODE_ITERATIONS"),
    ("PAIR_CODE_MIN_LEN", "WIFI_PAIR_CODE_MIN_LEN", "PAIR_CODE_MIN_LEN"),
    ("REPLAY_WINDOW_SIZE", "WIFI_REPLAY_WINDOW_SIZE", "REPLAY_WINDOW_SIZE"),
)

# Canonical name -> (C++ RoomSweepCalibrator constant in room_eq.hpp, Java constant in AudioBridgeService.java)
RIR_SWEEP_PARAM_MAP: tuple[tuple[str, str, str], ...] = (
    ("RIR_SWEEP_MARKER_HZ", "kMarkerHz", "RIR_SWEEP_MARKER_HZ"),
    ("RIR_SWEEP_MARKER_SEC", "kMarkerSec", "RIR_SWEEP_MARKER_SEC"),
    ("RIR_SWEEP_GAP_SEC", "kGapSec", "RIR_SWEEP_GAP_SEC"),
    ("RIR_SWEEP_DURATION_SEC", "kSweepSec", "RIR_SWEEP_DURATION_SEC"),
    ("RIR_SWEEP_START_HZ", "kSweepStartHz", "RIR_SWEEP_START_HZ"),
    ("RIR_SWEEP_END_HZ", "kSweepEndHz", "RIR_SWEEP_END_HZ"),
)

# Canonical name -> (C++ constant in door_sentinel.hpp, Java constant in BarometerDoorDetector.java)
DOOR_SENTINEL_THRESHOLD_MAP: tuple[tuple[str, str, str], ...] = (
    (
        "LOW_SENSITIVITY_PA",
        "DOOR_SENSITIVITY_LOW_THRESHOLD_PA",
        "THRESHOLD_LOW_SENSITIVITY_PA",
    ),
    (
        "MEDIUM_SENSITIVITY_PA",
        "DOOR_SENSITIVITY_MEDIUM_THRESHOLD_PA",
        "THRESHOLD_MEDIUM_SENSITIVITY_PA",
    ),
    (
        "HIGH_SENSITIVITY_PA",
        "DOOR_SENSITIVITY_HIGH_THRESHOLD_PA",
        "THRESHOLD_HIGH_SENSITIVITY_PA",
    ),
)

BARO_BASE_HPA_CONSTANT = "SENSOR_LIVE_BARO_BASE_HPA"

DOOR_MUSIC_FILENAME_CPP_CONSTANT = "kDoorMusicFileName"
DOOR_MUSIC_DEVICE_PATH_CPP_CONSTANT = "kDoorMusicDevicePath"
DOOR_MUSIC_FILENAME_JAVA_CONSTANT = "DOOR_ALERT_AUDIO_FILENAME"

UPPER_SNAKE_RE = re.compile(r"^[A-Z][A-Z0-9_]+$")

# Preserves string/char literals while stripping // and /* ... */ comments.
_COMMENT_OR_STRING_RE = re.compile(
    r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|//[^\n]*|/\*[\s\S]*?\*/'
)

_CPP_CONSTEXPR_RE = re.compile(
    r"\b(?:inline\s+)?constexpr\s+[^;=]+?\b([A-Za-z_][A-Za-z0-9_]*)\s*(?:\[\s*\])?\s*=\s*([^;]+);"
)

_JAVA_PUBLIC_CONST_RE = re.compile(
    r"\bpublic\s+static\s+final\s+[A-Za-z0-9_<>\[\].]+\s+([A-Za-z_][A-Za-z0-9_]*)\s*=\s*([^;]+);"
)

_JAVA_PRIVATE_CONST_RE = re.compile(
    r"\bprivate\s+static\s+final\s+[A-Za-z0-9_<>\[\].]+\s+([A-Za-z_][A-Za-z0-9_]*)\s*=\s*([^;]+);"
)

_JAVA_STATIC_FINAL_CONST_RE = re.compile(
    r"\b(?:(?:public|private|protected)\s+)?static\s+final\s+[A-Za-z0-9_<>\[\].]+\s+([A-Za-z_][A-Za-z0-9_]*)\s*=\s*([^;]+);"
)

_JAVA_GET_BYTES_RE = re.compile(
    r'^("(?:\\.|[^"\\])*")\s*\.getBytes\s*\(\s*StandardCharsets\.US_ASCII\s*\)$'
)

_FLOAT_LITERAL_RE = re.compile(
    r"^[+-]?(?:\d[\d_]*\.\d[\d_]*|\d[\d_]*\.|\.\d[\d_]*)(?:[eE][+-]?\d[\d_]*)?[fFdD]?$"
    r"|^[+-]?\d[\d_]*[eE][+-]?\d[\d_]*[fFdD]?$"
    r"|^[+-]?\d[\d_]*[fFdD]$"
)

_INT_LITERAL_TOKEN_RE = re.compile(r"\b(0[xX][0-9a-fA-F_]+|\d[\d_]*)(?:[uUlL]{1,3})?\b")

_ORDINAL_CALL_RE = re.compile(r"\.\s*(ordinal)\s*\(")

_CPP_DEFINE_RE = re.compile(
    r"^\s*#\s*define\s+([A-Za-z_][A-Za-z0-9_]*)\s+(.+?)\s*$", re.MULTILINE
)

_CPP_STRING_TOKEN_RE = re.compile(r'"(?:\\.|[^"\\])*"(?:sv)?|[A-Za-z_][A-Za-z0-9_]*')


@dataclass(frozen=True)
class RawExpr:
    expr: str

    def __str__(self) -> str:
        return self.expr


ConstantValue = int | float | str | RawExpr


@dataclass(frozen=True)
class PacketTypeWhitelist:
    both: frozenset[str]
    p2w: frozenset[str]
    w2p: frozenset[str]

    @property
    def total_types(self) -> int:
        return len(self.both | self.p2w | self.w2p)


@dataclass(frozen=True)
class SwitchMapping:
    cases: dict[int, str]
    default_value: str | None


@dataclass(frozen=True)
class ParitySummary:
    shared_protocol_constants: int
    cpp_only_protocol_constants: int
    java_only_protocol_constants: int
    wifi_crypto_params: int
    wifi_packet_types: int
    wifi_packet_direction_rules: int
    mode_enum_entries: int
    bridge_error_enum_entries: int
    rir_sweep_params: int
    door_sentinel_thresholds: int
    door_music_audio_contracts: int


def _read_text(path: Path) -> str:
    try:
        return path.read_text(encoding="utf-8")
    except OSError as exc:
        raise ValueError(f"Failed to read {path}: {exc}") from exc


def _strip_comments(text: str) -> str:
    def _repl(match: re.Match[str]) -> str:
        tok = match.group(0)
        if tok.startswith(("//", "/*")):
            return "\n" * tok.count("\n")
        return tok

    return _COMMENT_OR_STRING_RE.sub(_repl, text)


def _strip_comments_and_strings(text: str) -> str:
    def _repl(match: re.Match[str]) -> str:
        tok = match.group(0)
        nl_count = tok.count("\n")
        return "\n" * nl_count if nl_count else " "

    return _COMMENT_OR_STRING_RE.sub(_repl, text)


def _extract_paren_block(text: str, open_paren_idx: int) -> tuple[str, int]:
    """Return (inner_text, index_after_close_paren) for balanced '(...)'."""
    if open_paren_idx < 0 or open_paren_idx >= len(text) or text[open_paren_idx] != "(":
        raise ValueError("Expected '(' at start of parenthesized expression.")
    depth = 0
    i = open_paren_idx
    n = len(text)
    in_str: str | None = None
    while i < n:
        ch = text[i]
        if in_str is not None:
            if ch == "\\":
                i += 2
                continue
            if ch == in_str:
                in_str = None
        else:
            if ch in ('"', "'"):
                in_str = ch
            elif ch == "(":
                depth += 1
            elif ch == ")":
                depth -= 1
                if depth == 0:
                    return text[open_paren_idx + 1 : i], i + 1
        i += 1
    raise ValueError("Unclosed '(' while parsing expression.")


def _strip_outer_parens(expr: str) -> str:
    """Strip redundant outer balanced parentheses around an entire expression."""
    s = expr.strip()
    while s.startswith("(") and s.endswith(")"):
        try:
            inner, end_idx = _extract_paren_block(s, 0)
        except ValueError:
            break
        if end_idx == len(s):
            s = inner.strip()
        else:
            break
    return s


def _split_top_level_or(expr: str, path: Path, branch_name: str) -> list[str]:
    """Split expr on top-level '||' operators while checking balanced parentheses."""
    parts: list[str] = []
    depth = 0
    start = 0
    i = 0
    n = len(expr)
    while i < n:
        ch = expr[i]
        if ch == "(":
            depth += 1
            i += 1
        elif ch == ")":
            depth -= 1
            if depth < 0:
                raise ValueError(
                    f"{path}: unbalanced ')' in isValidWifiPacketType {branch_name} branch: {expr!r}."
                )
            i += 1
        elif depth == 0 and expr[i : i + 2] == "||":
            parts.append(expr[start:i])
            i += 2
            start = i
        else:
            i += 1
    if depth != 0:
        raise ValueError(
            f"{path}: unbalanced '(' in isValidWifiPacketType {branch_name} branch: {expr!r}."
        )
    parts.append(expr[start:])
    return parts


def _parse_packet_type_disjunction(
    expr: str,
    path: Path,
    branch_name: str,
    type_param: str,
) -> frozenset[str]:
    """Parse a strict disjunction ('||') of '<type_param> == [Protocol.]TYPE_*' clauses."""
    s = _strip_outer_parens(expr)
    if not s:
        raise ValueError(
            f"{path}: empty condition in isValidWifiPacketType {branch_name} branch."
        )

    parts = _split_top_level_or(s, path, branch_name)
    if len(parts) > 1:
        result: set[str] = set()
        for part in parts:
            result.update(
                _parse_packet_type_disjunction(part, path, branch_name, type_param)
            )
        return frozenset(result)

    clause = parts[0].strip()
    escaped_param = re.escape(type_param)
    lhs_match = re.fullmatch(
        rf"{escaped_param}\s*==\s*(?:Protocol\.)?(TYPE_[A-Z0-9_]+)",
        clause,
    )
    if lhs_match:
        return frozenset({lhs_match.group(1)})
    rhs_match = re.fullmatch(
        rf"(?:Protocol\.)?(TYPE_[A-Z0-9_]+)\s*==\s*{escaped_param}",
        clause,
    )
    if rhs_match:
        return frozenset({rhs_match.group(1)})

    raise ValueError(
        f"{path}: unsupported condition in isValidWifiPacketType {branch_name} branch: {clause!r}; "
        f"expected disjunction ('||') of '{type_param} == TYPE_*' equality checks."
    )


def _extract_brace_block(text: str, open_brace_idx: int) -> str:
    if open_brace_idx < 0 or open_brace_idx >= len(text) or text[open_brace_idx] != "{":
        raise ValueError("Expected '{' at start of block.")
    depth = 0
    i = open_brace_idx
    n = len(text)
    in_str: str | None = None
    while i < n:
        ch = text[i]
        if in_str is not None:
            if ch == "\\":
                i += 2
                continue
            if ch == in_str:
                in_str = None
        else:
            if ch in ('"', "'"):
                in_str = ch
            elif ch == "{":
                depth += 1
            elif ch == "}":
                depth -= 1
                if depth == 0:
                    return text[open_brace_idx + 1 : i]
        i += 1
    raise ValueError("Unclosed '{' block while parsing source.")


def _extract_top_level_of_block(block_body: str) -> str:
    """Return block_body with any nested { ... } sub-blocks collapsed to {}."""
    out: list[str] = []
    depth = 0
    i = 0
    n = len(block_body)
    in_str: str | None = None
    while i < n:
        ch = block_body[i]
        if in_str is not None:
            if depth == 0:
                out.append(ch)
            if ch == "\\":
                if i + 1 < n and depth == 0:
                    out.append(block_body[i + 1])
                i += 2
                continue
            if ch == in_str:
                in_str = None
        else:
            if ch in ('"', "'"):
                in_str = ch
                if depth == 0:
                    out.append(ch)
            elif ch == "{":
                if depth == 0:
                    out.append("{}")
                depth += 1
            elif ch == "}":
                if depth > 0:
                    depth -= 1
            else:
                if depth == 0:
                    out.append(ch)
        i += 1
    return "".join(out)


def _eval_int_ast(node: ast.AST, env: dict[str, ConstantValue]) -> int:
    if isinstance(node, ast.Expression):
        return _eval_int_ast(node.body, env)
    if (
        isinstance(node, ast.Constant)
        and isinstance(node.value, int)
        and not isinstance(node.value, bool)
    ):
        return int(node.value)
    if isinstance(node, ast.Name):
        val = env.get(node.id)
        if isinstance(val, int):
            return val
        raise ValueError(f"Unknown integer constant reference: {node.id}")
    if isinstance(node, ast.UnaryOp):
        operand = _eval_int_ast(node.operand, env)
        if isinstance(node.op, ast.UAdd):
            return +operand
        if isinstance(node.op, ast.USub):
            return -operand
        if isinstance(node.op, ast.Invert):
            return ~operand
        raise ValueError(f"Unsupported unary operator: {type(node.op).__name__}")
    if isinstance(node, ast.BinOp):
        left = _eval_int_ast(node.left, env)
        right = _eval_int_ast(node.right, env)
        if isinstance(node.op, ast.Add):
            return left + right
        if isinstance(node.op, ast.Sub):
            return left - right
        if isinstance(node.op, ast.Mult):
            return left * right
        if isinstance(node.op, ast.FloorDiv):
            return left // right
        if isinstance(node.op, ast.BitOr):
            return left | right
        if isinstance(node.op, ast.BitAnd):
            return left & right
        if isinstance(node.op, ast.BitXor):
            return left ^ right
        if isinstance(node.op, ast.LShift):
            return left << right
        if isinstance(node.op, ast.RShift):
            return left >> right
        raise ValueError(f"Unsupported binary operator: {type(node.op).__name__}")
    raise ValueError(f"Unsupported AST node: {type(node).__name__}")


def _normalize_constant_value(
    raw_expr: str, resolved: dict[str, ConstantValue]
) -> ConstantValue:
    expr = " ".join(raw_expr.strip().split())

    # Java "<str>".getBytes(StandardCharsets.US_ASCII)
    get_bytes_match = _JAVA_GET_BYTES_RE.fullmatch(expr)
    if get_bytes_match:
        expr = get_bytes_match.group(1)

    # Single string literal
    if len(expr) >= 2 and expr[0] == '"' and expr[-1] == '"':
        try:
            parsed = ast.literal_eval(expr)
        except (SyntaxError, ValueError):
            parsed = None
        if isinstance(parsed, str):
            return parsed

    # Floating-point literal (supports C++ 'f'/'F' and Java 'f'/'F'/'d'/'D' suffixes and '_' separators)
    if _FLOAT_LITERAL_RE.fullmatch(expr):
        cleaned_float = expr.replace("_", "").rstrip("fFdD")
        try:
            return float(cleaned_float)
        except ValueError:
            pass

    # Integer literal or arithmetic expression referencing previously resolved constants
    sanitized = _INT_LITERAL_TOKEN_RE.sub(
        lambda m: m.group(1).replace("_", ""),
        expr,
    )
    try:
        tree = ast.parse(sanitized, mode="eval")
        return _eval_int_ast(tree, resolved)
    except (SyntaxError, ValueError):
        return RawExpr(expr)


def _format_value(value: ConstantValue) -> str:
    if isinstance(value, int):
        if value >= 16:
            return f"{value} (0x{value:X})"
        return str(value)
    if isinstance(value, float):
        return str(value)
    if isinstance(value, str):
        return repr(value)
    return str(value)


def parse_cpp_protocol_constants(path: Path) -> dict[str, ConstantValue]:
    cleaned = _strip_comments(_read_text(path))
    ns_match = re.search(r"\bnamespace\s+nomi\s*\{", cleaned)
    if not ns_match:
        raise ValueError(f"{path}: could not find 'namespace nomi {{' block.")
    body = _extract_brace_block(cleaned, ns_match.end() - 1)
    top_level = _extract_top_level_of_block(body)

    constants: dict[str, ConstantValue] = {}
    for match in _CPP_CONSTEXPR_RE.finditer(top_level):
        name, raw_expr = match.group(1), match.group(2)
        if not UPPER_SNAKE_RE.fullmatch(name):
            continue
        if name in constants:
            raise ValueError(
                f"{path}: duplicate protocol constant declaration '{name}'."
            )
        constants[name] = _normalize_constant_value(raw_expr, constants)
    return constants


def parse_java_protocol_constants(path: Path) -> dict[str, ConstantValue]:
    cleaned = _strip_comments(_read_text(path))
    cls_match = re.search(r"\bclass\s+Protocol\b[^{]*\{", cleaned)
    if not cls_match:
        raise ValueError(f"{path}: could not find 'class Protocol {{' block.")
    body = _extract_brace_block(cleaned, cls_match.end() - 1)
    top_level = _extract_top_level_of_block(body)

    constants: dict[str, ConstantValue] = {}
    for match in _JAVA_PUBLIC_CONST_RE.finditer(top_level):
        name, raw_expr = match.group(1), match.group(2)
        if not UPPER_SNAKE_RE.fullmatch(name):
            continue
        if name in constants:
            raise ValueError(
                f"{path}: duplicate protocol constant declaration '{name}'."
            )
        constants[name] = _normalize_constant_value(raw_expr, constants)
    return constants


def parse_cpp_wifi_crypto_params(
    path: Path,
) -> tuple[dict[str, ConstantValue], int, int]:
    cleaned = _strip_comments(_read_text(path))
    ns_match = re.search(r"\bnamespace\s+nomi\s*\{", cleaned)
    if not ns_match:
        raise ValueError(f"{path}: could not find 'namespace nomi {{' block.")
    body = _extract_brace_block(cleaned, ns_match.end() - 1)
    top_level = _extract_top_level_of_block(body)

    constants: dict[str, ConstantValue] = {}
    for match in _CPP_CONSTEXPR_RE.finditer(top_level):
        name, raw_expr = match.group(1), match.group(2)
        if not UPPER_SNAKE_RE.fullmatch(name):
            continue
        if name in constants:
            raise ValueError(f"{path}: duplicate constexpr declaration '{name}'.")
        constants[name] = _normalize_constant_value(raw_expr, constants)

    w2p_literal_count = len(re.findall(r'"NOMI_HS_W2P_V1"', cleaned))
    hs_ver = constants.get("WIFI_HANDSHAKE_VERSION")
    if isinstance(hs_ver, str) and hs_ver:
        escaped_ver = re.escape(hs_ver)
        hs_ver_literal_count = len(
            re.findall(rf'(?:"{escaped_ver}"|:{escaped_ver}:)', cleaned)
        )
    else:
        hs_ver_literal_count = len(re.findall(r'(?:"v2"|:v2:)', cleaned))
    return constants, w2p_literal_count, hs_ver_literal_count


def parse_java_wifi_crypto_params(path: Path) -> dict[str, ConstantValue]:
    cleaned = _strip_comments(_read_text(path))
    cls_match = re.search(r"\bclass\s+WifiCrypto\b[^{]*\{", cleaned)
    if not cls_match:
        raise ValueError(f"{path}: could not find 'class WifiCrypto {{' block.")
    body = _extract_brace_block(cleaned, cls_match.end() - 1)
    top_level = _extract_top_level_of_block(body)

    constants: dict[str, ConstantValue] = {}
    for match in _JAVA_PRIVATE_CONST_RE.finditer(top_level):
        name, raw_expr = match.group(1), match.group(2)
        if not UPPER_SNAKE_RE.fullmatch(name):
            continue
        if name in constants:
            raise ValueError(f"{path}: duplicate constant declaration '{name}'.")
        constants[name] = _normalize_constant_value(raw_expr, constants)
    return constants


def parse_wifi_packet_type_whitelist(path: Path) -> PacketTypeWhitelist:
    cleaned = _strip_comments(_read_text(path))
    fn_match = re.search(r"\bisValidWifiPacketType\s*\(([^)]*)\)\s*\{", cleaned)
    if not fn_match:
        raise ValueError(f"{path}: could not find isValidWifiPacketType(...) function.")

    params = [p.strip() for p in fn_match.group(1).split(",") if p.strip()]
    if len(params) != 2:
        raise ValueError(
            f"{path}: isValidWifiPacketType must take 2 parameters (type, watchToPc), got {fn_match.group(1)!r}."
        )
    param_names: list[str] = []
    for param in params:
        name_match = re.search(r"([A-Za-z_][A-Za-z0-9_]*)\s*$", param)
        if not name_match:
            raise ValueError(
                f"{path}: could not parse parameter name from {param!r} in isValidWifiPacketType."
            )
        param_names.append(name_match.group(1))
    type_param, dir_param = param_names

    body = _extract_brace_block(cleaned, fn_match.end() - 1).strip()

    # Branch 1: bidirectional 'if (<cond>) { return true; }' (or without braces)
    both_if = re.match(r"if\s*\(", body)
    if not both_if:
        raise ValueError(
            f"{path}: isValidWifiPacketType must start with bidirectional 'if (...) {{ return true; }}' branch."
        )
    both_cond, pos = _extract_paren_block(body, both_if.end() - 1)
    both_ret = re.match(
        r"\s*(?:\{\s*return\s+true\s*;\s*\}|return\s+true\s*;)", body[pos:]
    )
    if not both_ret:
        raise ValueError(
            f"{path}: isValidWifiPacketType bidirectional branch must return true."
        )
    both_types = _parse_packet_type_disjunction(
        both_cond, path, "bidirectional", type_param
    )

    # Branch 2: PC->Watch 'if (!watchToPc) return <cond>;' (or with braces)
    remainder = body[pos + both_ret.end() :].lstrip()
    p2w_if = re.match(r"if\s*\(", remainder)
    if not p2w_if:
        raise ValueError(
            f"{path}: isValidWifiPacketType is missing PC->Watch 'if (!{dir_param}) return ...;' branch."
        )
    dir_cond, pos2 = _extract_paren_block(remainder, p2w_if.end() - 1)
    if not re.fullmatch(rf"!\s*{re.escape(dir_param)}", _strip_outer_parens(dir_cond)):
        raise ValueError(
            f"{path}: isValidWifiPacketType PC->Watch branch condition must be '!{dir_param}', got {dir_cond!r}."
        )
    p2w_ret = re.match(
        r"\s*(?:\{\s*return\s+([^;]+);\s*\}|return\s+([^;]+);)",
        remainder[pos2:],
    )
    if not p2w_ret:
        raise ValueError(
            f"{path}: isValidWifiPacketType PC->Watch branch must return a packet-type condition."
        )
    p2w_cond = p2w_ret.group(1) if p2w_ret.group(1) is not None else p2w_ret.group(2)
    p2w_types = _parse_packet_type_disjunction(
        p2w_cond, path, f"PC->Watch (!{dir_param})", type_param
    )

    # Branch 3: Watch->PC 'return <cond>;' with no unexpected trailing statements
    tail = remainder[pos2 + p2w_ret.end() :].strip()
    w2p_match = re.fullmatch(r"return\s+([^;]+);", tail)
    if not w2p_match:
        raise ValueError(
            f"{path}: isValidWifiPacketType must end with Watch->PC 'return ...;' branch, got {tail!r}."
        )
    w2p_types = _parse_packet_type_disjunction(
        w2p_match.group(1), path, f"Watch->PC ({dir_param})", type_param
    )

    return PacketTypeWhitelist(both=both_types, p2w=p2w_types, w2p=w2p_types)


def parse_java_enum_wire_codes(path: Path, enum_name: str) -> dict[int, str]:
    cleaned = _strip_comments(_read_text(path))
    enum_match = re.search(
        rf"\bpublic\s+enum\s+{re.escape(enum_name)}\b[^{{]*\{{", cleaned
    )
    if not enum_match:
        raise ValueError(f"{path}: could not find 'public enum {enum_name} {{'.")
    body = _extract_brace_block(cleaned, enum_match.end() - 1)

    if not re.search(r"\bpublic\s+final\s+int\s+wireCode\s*;", body):
        raise ValueError(
            f"{path}: enum {enum_name} must declare 'public final int wireCode;'."
        )

    semi_idx = body.find(";")
    if semi_idx < 0:
        raise ValueError(
            f"{path}: enum {enum_name} is missing ';' terminating constant list."
        )
    entries_block = body[:semi_idx]

    mapping: dict[int, str] = {}
    for entry_match in re.finditer(
        r"\b([A-Z][A-Z0-9_]*)\s*\(\s*([^,)\s]+)",
        entries_block,
    ):
        name = entry_match.group(1)
        code_raw = entry_match.group(2).replace("_", "")
        try:
            code = int(code_raw, 0)
        except ValueError as exc:
            raise ValueError(
                f"{path}: enum {enum_name}.{name} first constructor argument must be an integer wireCode, "
                f"got {entry_match.group(2)!r}."
            ) from exc
        if code in mapping:
            raise ValueError(
                f"{path}: enum {enum_name} has duplicate wireCode {code} "
                f"for {mapping[code]} and {name}."
            )
        mapping[code] = name

    if not mapping:
        raise ValueError(f"{path}: enum {enum_name} declared no wireCode entries.")
    return mapping


def parse_cpp_telemetry_switch(path: Path, func_name: str) -> SwitchMapping:
    cleaned = _strip_comments(_read_text(path))
    fn_match = re.search(rf"\b{re.escape(func_name)}\s*\([^)]*\)\s*\{{", cleaned)
    if not fn_match:
        raise ValueError(f"{path}: could not find function '{func_name}(...)'.")
    body = _extract_brace_block(cleaned, fn_match.end() - 1)

    cases: dict[int, str] = {}
    for case_match in re.finditer(
        r"\bcase\s+(0[xX][0-9a-fA-F]+|\d+)\s*:\s*return\s+(\"[^\"]*\")\s*;",
        body,
    ):
        code = int(case_match.group(1), 0)
        val = ast.literal_eval(case_match.group(2))
        if code in cases:
            raise ValueError(f"{path}: duplicate case {code} in {func_name}.")
        cases[code] = val

    default_match = re.search(r"\bdefault\s*:\s*return\s+(\"[^\"]*\")\s*;", body)
    default_value = ast.literal_eval(default_match.group(1)) if default_match else None
    return SwitchMapping(cases=cases, default_value=default_value)


def find_ordinal_calls(path: Path) -> list[int]:
    stripped = _strip_comments_and_strings(_read_text(path))
    lines: list[int] = []
    for match in _ORDINAL_CALL_RE.finditer(stripped):
        lineno = stripped.count("\n", 0, match.start(1)) + 1
        if lineno not in lines:
            lines.append(lineno)
    return lines


def parse_cpp_rir_sweep_params(path: Path) -> dict[str, ConstantValue]:
    cleaned = _strip_comments(_read_text(path))
    cls_match = re.search(r"\bclass\s+RoomSweepCalibrator\b[^{]*\{", cleaned)
    if not cls_match:
        raise ValueError(
            f"{path}: could not find 'class RoomSweepCalibrator {{' block."
        )
    body = _extract_brace_block(cleaned, cls_match.end() - 1)
    top_level = _extract_top_level_of_block(body)

    constants: dict[str, ConstantValue] = {}
    for match in _CPP_CONSTEXPR_RE.finditer(top_level):
        name, raw_expr = match.group(1), match.group(2)
        if name in constants:
            raise ValueError(
                f"{path}: duplicate RoomSweepCalibrator constexpr '{name}'."
            )
        constants[name] = _normalize_constant_value(raw_expr, constants)
    return constants


def parse_java_rir_sweep_params(path: Path) -> dict[str, ConstantValue]:
    cleaned = _strip_comments(_read_text(path))
    cls_match = re.search(r"\bclass\s+AudioBridgeService\b[^{]*\{", cleaned)
    if not cls_match:
        raise ValueError(f"{path}: could not find 'class AudioBridgeService {{' block.")
    body = _extract_brace_block(cleaned, cls_match.end() - 1)
    top_level = _extract_top_level_of_block(body)

    constants: dict[str, ConstantValue] = {}
    for match in _JAVA_STATIC_FINAL_CONST_RE.finditer(top_level):
        name, raw_expr = match.group(1), match.group(2)
        if not UPPER_SNAKE_RE.fullmatch(name):
            continue
        if name in constants:
            raise ValueError(f"{path}: duplicate AudioBridgeService constant '{name}'.")
        constants[name] = _normalize_constant_value(raw_expr, constants)
    return constants


def parse_cpp_door_sentinel_thresholds(path: Path) -> dict[str, ConstantValue]:
    cleaned = _strip_comments(_read_text(path))
    ns_match = re.search(r"\bnamespace\s+nomi\s*\{", cleaned)
    if not ns_match:
        raise ValueError(f"{path}: could not find 'namespace nomi {{' block.")
    body = _extract_brace_block(cleaned, ns_match.end() - 1)
    top_level = _extract_top_level_of_block(body)

    constants: dict[str, ConstantValue] = {}
    for match in _CPP_CONSTEXPR_RE.finditer(top_level):
        name, raw_expr = match.group(1), match.group(2)
        if not UPPER_SNAKE_RE.fullmatch(name):
            continue
        if name in constants:
            raise ValueError(f"{path}: duplicate door sentinel constexpr '{name}'.")
        constants[name] = _normalize_constant_value(raw_expr, constants)
    return constants


def parse_java_barometer_door_thresholds(path: Path) -> dict[str, ConstantValue]:
    cleaned = _strip_comments(_read_text(path))
    cls_match = re.search(r"\bclass\s+BarometerDoorDetector\b[^{]*\{", cleaned)
    if not cls_match:
        raise ValueError(
            f"{path}: could not find 'class BarometerDoorDetector {{' block."
        )
    body = _extract_brace_block(cleaned, cls_match.end() - 1)
    top_level = _extract_top_level_of_block(body)

    constants: dict[str, ConstantValue] = {}
    for match in _JAVA_PUBLIC_CONST_RE.finditer(top_level):
        name, raw_expr = match.group(1), match.group(2)
        if not UPPER_SNAKE_RE.fullmatch(name):
            continue
        if name in constants:
            raise ValueError(
                f"{path}: duplicate BarometerDoorDetector constant '{name}'."
            )
        constants[name] = _normalize_constant_value(raw_expr, constants)
    return constants


def _resolve_cpp_string_expr(
    raw_expr: str,
    macros: dict[str, str],
    visiting: frozenset[str] = frozenset(),
) -> str | None:
    expr = _strip_outer_parens(raw_expr)
    sv_ctor = re.fullmatch(r"(?:std::)?string_view\s*[\({](.*)[\)}]", expr, re.DOTALL)
    if sv_ctor:
        expr = sv_ctor.group(1).strip()
    if not expr:
        return None

    parts: list[str] = []
    pos = 0
    n = len(expr)
    while pos < n:
        while pos < n and expr[pos].isspace():
            pos += 1
        if pos >= n:
            break
        match = _CPP_STRING_TOKEN_RE.match(expr, pos)
        if not match:
            return None
        tok = match.group(0)
        pos = match.end()
        if tok.startswith('"'):
            lit = tok[:-2] if tok.endswith('"sv') else tok
            try:
                parsed = ast.literal_eval(lit)
            except (SyntaxError, ValueError):
                return None
            if not isinstance(parsed, str):
                return None
            parts.append(parsed)
        else:
            if tok in visiting or tok not in macros:
                return None
            resolved = _resolve_cpp_string_expr(macros[tok], macros, visiting | {tok})
            if resolved is None:
                return None
            parts.append(resolved)

    return "".join(parts) if parts else None


def parse_cpp_door_music_constants(path: Path) -> dict[str, str]:
    cleaned = _strip_comments(_read_text(path))
    macros = {
        match.group(1): match.group(2) for match in _CPP_DEFINE_RE.finditer(cleaned)
    }
    ns_match = re.search(r"\bnamespace\s+nomi\s*\{", cleaned)
    if not ns_match:
        raise ValueError(f"{path}: could not find 'namespace nomi {{' block.")
    body = _extract_brace_block(cleaned, ns_match.end() - 1)
    top_level = _extract_top_level_of_block(body)

    target_names = {
        DOOR_MUSIC_FILENAME_CPP_CONSTANT,
        DOOR_MUSIC_DEVICE_PATH_CPP_CONSTANT,
    }
    constants: dict[str, str] = {}
    for match in _CPP_CONSTEXPR_RE.finditer(top_level):
        name, raw_expr = match.group(1), match.group(2)
        if name not in target_names:
            continue
        if name in constants:
            raise ValueError(f"{path}: duplicate door music constexpr '{name}'.")
        resolved = _resolve_cpp_string_expr(raw_expr, macros)
        if resolved is not None:
            constants[name] = resolved
    return constants


def parse_java_strong_alert_sound_constants(path: Path) -> dict[str, ConstantValue]:
    cleaned = _strip_comments(_read_text(path))
    cls_match = re.search(r"\bclass\s+StrongAlertSound\b[^{]*\{", cleaned)
    if not cls_match:
        raise ValueError(f"{path}: could not find 'class StrongAlertSound {{' block.")
    body = _extract_brace_block(cleaned, cls_match.end() - 1)
    top_level = _extract_top_level_of_block(body)

    constants: dict[str, ConstantValue] = {}
    for match in _JAVA_STATIC_FINAL_CONST_RE.finditer(top_level):
        name, raw_expr = match.group(1), match.group(2)
        if not UPPER_SNAKE_RE.fullmatch(name):
            continue
        if name in constants:
            raise ValueError(f"{path}: duplicate StrongAlertSound constant '{name}'.")
        constants[name] = _normalize_constant_value(raw_expr, constants)
    return constants


def check_protocol_parity(
    cpp_protocol: Path,
    java_protocol: Path,
    cpp_wifi_crypto: Path,
    java_wifi_crypto: Path,
    java_mode: Path,
    java_bridge_error: Path,
    cpp_telemetry: Path,
    java_audio_bridge_service: Path,
    cpp_room_eq: Path,
    cpp_door_sentinel: Path,
    java_barometer_door_detector: Path,
    cpp_door_music: Path,
    java_strong_alert_sound: Path,
) -> tuple[ParitySummary, list[str]]:
    errors: list[str] = []

    # 1. Shared wire protocol constants
    cpp_consts = parse_cpp_protocol_constants(cpp_protocol)
    java_consts = parse_java_protocol_constants(java_protocol)

    cpp_keys = set(cpp_consts)
    java_keys = set(java_consts)
    shared_keys = sorted(cpp_keys & java_keys)

    cpp_only_actual = cpp_keys - java_keys
    java_only_actual = java_keys - cpp_keys

    unexpected_cpp_only = sorted(cpp_only_actual - CPP_ONLY_PROTOCOL_CONSTANTS)
    missing_cpp_only = sorted(CPP_ONLY_PROTOCOL_CONSTANTS - cpp_only_actual)
    unexpected_java_only = sorted(java_only_actual - JAVA_ONLY_PROTOCOL_CONSTANTS)
    missing_java_only = sorted(JAVA_ONLY_PROTOCOL_CONSTANTS - java_only_actual)

    for name in unexpected_cpp_only:
        errors.append(
            f"Unregistered C++-only protocol constant '{name}' in {cpp_protocol} "
            f"(value={_format_value(cpp_consts[name])}); mirror it in {java_protocol} "
            "or register it in CPP_ONLY_PROTOCOL_CONSTANTS."
        )
    for name in missing_cpp_only:
        errors.append(
            f"Allowlisted C++-only constant '{name}' was not found exclusively in {cpp_protocol}."
        )
    for name in unexpected_java_only:
        errors.append(
            f"Unregistered Java-only protocol constant '{name}' in {java_protocol} "
            f"(value={_format_value(java_consts[name])}); mirror it in {cpp_protocol} "
            "or register it in JAVA_ONLY_PROTOCOL_CONSTANTS."
        )
    for name in missing_java_only:
        errors.append(
            f"Allowlisted Java-only constant '{name}' was not found exclusively in {java_protocol}."
        )

    for name in shared_keys:
        cpp_val = cpp_consts[name]
        java_val = java_consts[name]
        if cpp_val != java_val:
            errors.append(
                f"Protocol constant '{name}' drift:\n"
                f"  {cpp_protocol}: {_format_value(cpp_val)}\n"
                f"  {java_protocol}: {_format_value(java_val)}"
            )

    if BARO_BASE_HPA_CONSTANT not in cpp_consts:
        errors.append(
            f"Missing barometer base offset constant '{BARO_BASE_HPA_CONSTANT}' in {cpp_protocol}."
        )
    if BARO_BASE_HPA_CONSTANT not in java_consts:
        errors.append(
            f"Missing barometer base offset constant '{BARO_BASE_HPA_CONSTANT}' in {java_protocol}."
        )

    # 2. Wi-Fi crypto parameters (12 handshake / KDF / PBKDF2 / replay constants)
    cpp_crypto, w2p_literal_count, hs_ver_literal_count = parse_cpp_wifi_crypto_params(
        cpp_wifi_crypto
    )
    java_crypto = parse_java_wifi_crypto_params(java_wifi_crypto)

    if w2p_literal_count != 1:
        errors.append(
            f'{cpp_wifi_crypto}: expected string literal "NOMI_HS_W2P_V1" to be defined exactly once, '
            f"found {w2p_literal_count} occurrences."
        )

    if hs_ver_literal_count != 1:
        hs_ver_label = (
            cpp_crypto["WIFI_HANDSHAKE_VERSION"]
            if isinstance(cpp_crypto.get("WIFI_HANDSHAKE_VERSION"), str)
            else "v2"
        )
        errors.append(
            f'{cpp_wifi_crypto}: expected handshake version literal "{hs_ver_label}" to be defined '
            f"exactly once (via WIFI_HANDSHAKE_VERSION), found {hs_ver_literal_count} occurrences."
        )

    for canonical, cpp_name, java_name in WIFI_CRYPTO_PARAM_MAP:
        has_cpp = cpp_name in cpp_crypto
        has_java = java_name in java_crypto
        if not has_cpp:
            errors.append(
                f"Missing Wi-Fi crypto constant '{cpp_name}' ({canonical}) in {cpp_wifi_crypto}."
            )
        if not has_java:
            errors.append(
                f"Missing Wi-Fi crypto constant '{java_name}' ({canonical}) in {java_wifi_crypto}."
            )
        if has_cpp and has_java and cpp_crypto[cpp_name] != java_crypto[java_name]:
            errors.append(
                f"Wi-Fi crypto parameter '{canonical}' drift:\n"
                f"  {cpp_wifi_crypto} ({cpp_name}): {_format_value(cpp_crypto[cpp_name])}\n"
                f"  {java_wifi_crypto} ({java_name}): {_format_value(java_crypto[java_name])}"
            )

    # 3. isValidWifiPacketType directional whitelist parity
    cpp_wl = parse_wifi_packet_type_whitelist(cpp_wifi_crypto)
    java_wl = parse_wifi_packet_type_whitelist(java_wifi_crypto)
    for branch_label, cpp_set, java_set in (
        ("bidirectional", cpp_wl.both, java_wl.both),
        ("PC->Watch (!watchToPc)", cpp_wl.p2w, java_wl.p2w),
        ("Watch->PC (watchToPc)", cpp_wl.w2p, java_wl.w2p),
    ):
        if cpp_set != java_set:
            errors.append(
                f"isValidWifiPacketType {branch_label} whitelist drift:\n"
                f"  {cpp_wifi_crypto}: {sorted(cpp_set)}\n"
                f"  {java_wifi_crypto}: {sorted(java_set)}"
            )

    # 4. Telemetry enum wireCode parity (Mode & BridgeError vs telemetry.hpp)
    mode_map = parse_java_enum_wire_codes(java_mode, "Mode")
    bridge_error_map = parse_java_enum_wire_codes(java_bridge_error, "BridgeError")
    cpp_mode_switch = parse_cpp_telemetry_switch(
        cpp_telemetry, "watchModeTelemetryName"
    )
    cpp_error_switch = parse_cpp_telemetry_switch(cpp_telemetry, "watchBridgeErrorName")

    # Mode: NONE maps to wireCode 0 (handled by default: "none" or explicit case 0: "none")
    expected_mode_cases: dict[int, str] = {}
    none_code: int | None = None
    for code, name in mode_map.items():
        if name == "NONE":
            none_code = code
        else:
            expected_mode_cases[code] = name.lower()

    if none_code != 0:
        errors.append(
            f"{java_mode}: Mode.NONE must have wireCode 0, got {none_code!r}."
        )
    if cpp_mode_switch.default_value != "none":
        errors.append(
            f"{cpp_telemetry}: watchModeTelemetryName default branch must return 'none', "
            f"got {cpp_mode_switch.default_value!r}."
        )
    actual_mode_cases = dict(cpp_mode_switch.cases)
    if actual_mode_cases.get(0) == "none":
        actual_mode_cases.pop(0)
    if actual_mode_cases != expected_mode_cases:
        errors.append(
            f"Telemetry Mode wireCode drift:\n"
            f"  {java_mode}: {expected_mode_cases}\n"
            f"  {cpp_telemetry} (watchModeTelemetryName): {actual_mode_cases}"
        )

    # BridgeError: exact 1:1 mapping for all enum entries + default "NONE"
    if cpp_error_switch.default_value != "NONE":
        errors.append(
            f"{cpp_telemetry}: watchBridgeErrorName default branch must return 'NONE', "
            f"got {cpp_error_switch.default_value!r}."
        )
    if cpp_error_switch.cases != bridge_error_map:
        errors.append(
            f"Telemetry BridgeError wireCode drift:\n"
            f"  {java_bridge_error}: {bridge_error_map}\n"
            f"  {cpp_telemetry} (watchBridgeErrorName): {cpp_error_switch.cases}"
        )

    # 5. Guard against Enum.ordinal() regressions in AudioBridgeService.java
    ordinal_lines = find_ordinal_calls(java_audio_bridge_service)
    if ordinal_lines:
        line_list = ", ".join(f"L{ln}" for ln in ordinal_lines)
        errors.append(
            f"{java_audio_bridge_service}: forbidden Enum.ordinal() call(s) found at {line_list}; "
            "use explicit .wireCode fields instead."
        )

    # 6. RIR room calibration sweep parameters (room_eq.hpp vs AudioBridgeService.java)
    cpp_rir = parse_cpp_rir_sweep_params(cpp_room_eq)
    java_rir = parse_java_rir_sweep_params(java_audio_bridge_service)
    for canonical, cpp_name, java_name in RIR_SWEEP_PARAM_MAP:
        has_cpp = cpp_name in cpp_rir
        has_java = java_name in java_rir
        if not has_cpp:
            errors.append(
                f"Missing RIR sweep constant '{cpp_name}' ({canonical}) in {cpp_room_eq}."
            )
        if not has_java:
            errors.append(
                f"Missing RIR sweep constant '{java_name}' ({canonical}) in {java_audio_bridge_service}."
            )
        if has_cpp and has_java and cpp_rir[cpp_name] != java_rir[java_name]:
            errors.append(
                f"RIR sweep parameter '{canonical}' drift:\n"
                f"  {cpp_room_eq} ({cpp_name}): {_format_value(cpp_rir[cpp_name])}\n"
                f"  {java_audio_bridge_service} ({java_name}): {_format_value(java_rir[java_name])}"
            )

    # 7. Barometer door sentinel sensitivity thresholds (door_sentinel.hpp vs BarometerDoorDetector.java)
    cpp_door = parse_cpp_door_sentinel_thresholds(cpp_door_sentinel)
    java_door = parse_java_barometer_door_thresholds(java_barometer_door_detector)
    for canonical, cpp_name, java_name in DOOR_SENTINEL_THRESHOLD_MAP:
        has_cpp = cpp_name in cpp_door
        has_java = java_name in java_door
        if not has_cpp:
            errors.append(
                f"Missing door sentinel threshold '{cpp_name}' ({canonical}) in {cpp_door_sentinel}."
            )
        if not has_java:
            errors.append(
                f"Missing door sentinel threshold '{java_name}' ({canonical}) in {java_barometer_door_detector}."
            )
        if has_cpp and has_java and cpp_door[cpp_name] != java_door[java_name]:
            errors.append(
                f"Door sentinel threshold '{canonical}' drift:\n"
                f"  {cpp_door_sentinel} ({cpp_name}): {_format_value(cpp_door[cpp_name])}\n"
                f"  {java_barometer_door_detector} ({java_name}): {_format_value(java_door[java_name])}"
            )

    # 8. Custom door alert audio filename contract (door_music.hpp vs StrongAlertSound.java)
    cpp_door_music_consts = parse_cpp_door_music_constants(cpp_door_music)
    java_strong_alert_consts = parse_java_strong_alert_sound_constants(
        java_strong_alert_sound
    )
    cpp_door_filename = cpp_door_music_consts.get(DOOR_MUSIC_FILENAME_CPP_CONSTANT)
    cpp_door_device_path = cpp_door_music_consts.get(
        DOOR_MUSIC_DEVICE_PATH_CPP_CONSTANT
    )
    java_door_filename_raw = java_strong_alert_consts.get(
        DOOR_MUSIC_FILENAME_JAVA_CONSTANT
    )
    java_door_filename = (
        java_door_filename_raw if isinstance(java_door_filename_raw, str) else None
    )

    if not cpp_door_filename:
        errors.append(
            f"Missing door music filename constant '{DOOR_MUSIC_FILENAME_CPP_CONSTANT}' "
            f"in {cpp_door_music}."
        )
    if not cpp_door_device_path:
        errors.append(
            f"Missing door music device path constant '{DOOR_MUSIC_DEVICE_PATH_CPP_CONSTANT}' "
            f"in {cpp_door_music}."
        )
    if (
        cpp_door_filename
        and cpp_door_device_path
        and not cpp_door_device_path.endswith(f"/{cpp_door_filename}")
    ):
        errors.append(
            f"{cpp_door_music}: '{DOOR_MUSIC_DEVICE_PATH_CPP_CONSTANT}' "
            f"({_format_value(cpp_door_device_path)}) must end with '/{cpp_door_filename}' "
            f"(from '{DOOR_MUSIC_FILENAME_CPP_CONSTANT}')."
        )
    if not java_door_filename:
        errors.append(
            f"Missing door alert audio filename constant '{DOOR_MUSIC_FILENAME_JAVA_CONSTANT}' "
            f"in {java_strong_alert_sound}."
        )
    if (
        cpp_door_filename
        and java_door_filename
        and cpp_door_filename != java_door_filename
    ):
        errors.append(
            "Door alert audio filename drift:\n"
            f"  {cpp_door_music} ({DOOR_MUSIC_FILENAME_CPP_CONSTANT}): {_format_value(cpp_door_filename)}\n"
            f"  {java_strong_alert_sound} ({DOOR_MUSIC_FILENAME_JAVA_CONSTANT}): {_format_value(java_door_filename)}"
        )

    summary = ParitySummary(
        shared_protocol_constants=len(shared_keys),
        cpp_only_protocol_constants=len(cpp_only_actual),
        java_only_protocol_constants=len(java_only_actual),
        wifi_crypto_params=len(WIFI_CRYPTO_PARAM_MAP),
        wifi_packet_types=cpp_wl.total_types,
        wifi_packet_direction_rules=3,
        mode_enum_entries=len(mode_map),
        bridge_error_enum_entries=len(bridge_error_map),
        rir_sweep_params=len(RIR_SWEEP_PARAM_MAP),
        door_sentinel_thresholds=len(DOOR_SENTINEL_THRESHOLD_MAP),
        door_music_audio_contracts=1,
    )
    return summary, errors


def main(argv: list[str] | None = None) -> int:
    repo_root = Path(__file__).resolve().parent.parent
    watch_pkg = repo_root / "watch-app" / "src" / "com" / "nomi" / "watchmic"
    pc_src = repo_root / "pc-companion-native" / "src"

    parser = argparse.ArgumentParser(
        description="Verify cross-platform protocol parity between pc-companion-native and watch-app."
    )
    parser.add_argument("--cpp-protocol", type=Path, default=pc_src / "protocol.hpp")
    parser.add_argument(
        "--java-protocol", type=Path, default=watch_pkg / "Protocol.java"
    )
    parser.add_argument(
        "--cpp-wifi-crypto", type=Path, default=pc_src / "wifi_crypto.hpp"
    )
    parser.add_argument(
        "--java-wifi-crypto", type=Path, default=watch_pkg / "WifiCrypto.java"
    )
    parser.add_argument("--java-mode", type=Path, default=watch_pkg / "Mode.java")
    parser.add_argument(
        "--java-bridge-error", type=Path, default=watch_pkg / "BridgeError.java"
    )
    parser.add_argument("--cpp-telemetry", type=Path, default=pc_src / "telemetry.hpp")
    parser.add_argument(
        "--java-audio-bridge-service",
        type=Path,
        default=watch_pkg / "AudioBridgeService.java",
    )
    parser.add_argument("--cpp-room-eq", type=Path, default=pc_src / "room_eq.hpp")
    parser.add_argument(
        "--cpp-door-sentinel", type=Path, default=pc_src / "door_sentinel.hpp"
    )
    parser.add_argument(
        "--java-barometer-door-detector",
        type=Path,
        default=watch_pkg / "BarometerDoorDetector.java",
    )
    parser.add_argument(
        "--cpp-door-music", type=Path, default=pc_src / "door_music.hpp"
    )
    parser.add_argument(
        "--java-strong-alert-sound",
        type=Path,
        default=watch_pkg / "StrongAlertSound.java",
    )
    args = parser.parse_args(argv)

    try:
        summary, errors = check_protocol_parity(
            cpp_protocol=args.cpp_protocol,
            java_protocol=args.java_protocol,
            cpp_wifi_crypto=args.cpp_wifi_crypto,
            java_wifi_crypto=args.java_wifi_crypto,
            java_mode=args.java_mode,
            java_bridge_error=args.java_bridge_error,
            cpp_telemetry=args.cpp_telemetry,
            java_audio_bridge_service=args.java_audio_bridge_service,
            cpp_room_eq=args.cpp_room_eq,
            cpp_door_sentinel=args.cpp_door_sentinel,
            java_barometer_door_detector=args.java_barometer_door_detector,
            cpp_door_music=args.cpp_door_music,
            java_strong_alert_sound=args.java_strong_alert_sound,
        )
    except ValueError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1

    if errors:
        print("Protocol parity check failed:", file=sys.stderr)
        for error in errors:
            print(f"- {error}", file=sys.stderr)
        return 1

    print(
        "Protocol parity OK: "
        f"{summary.shared_protocol_constants} shared protocol constants "
        f"(+{summary.cpp_only_protocol_constants} C++-only, +{summary.java_only_protocol_constants} Java-only), "
        f"{summary.wifi_crypto_params} Wi-Fi crypto params, "
        f"{summary.wifi_packet_types} packet types across {summary.wifi_packet_direction_rules} direction rules, "
        f"{summary.mode_enum_entries} Mode + {summary.bridge_error_enum_entries} BridgeError telemetry wireCodes, "
        f"{summary.rir_sweep_params} RIR sweep params, "
        f"{summary.door_sentinel_thresholds} door sentinel thresholds, "
        f"{summary.door_music_audio_contracts} door alert audio filename contract, "
        "0 Enum.ordinal() calls."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
