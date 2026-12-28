"""Hardened ADB discovery and path trust validation for NomiWatchMic."""

from __future__ import annotations

import glob
import ntpath
import os
import posixpath
import sys
from typing import Iterable, List, Optional, Sequence


def _path_mod(is_windows: bool):
    return ntpath if is_windows else posixpath


def _clean_entry(raw: str) -> str:
    return raw.strip().strip('"').strip()


def _normalize_win_abs_path(raw: str) -> Optional[str]:
    """Normalize a Windows drive-rooted absolute path; reject relative, UNC, device, or '..' paths."""
    s = _clean_entry(raw)
    if len(s) < 3:
        return None
    # Reject UNC (\\server\share) and device paths (\\?\ or \\.\)
    if s[0] in ("\\", "/") and s[1] in ("\\", "/"):
        return None
    if not (s[0].isalpha() and s[1] == ":" and s[2] in ("\\", "/")):
        return None

    parts = [p for p in s[3:].replace("/", "\\").split("\\") if p]
    for seg in parts:
        if seg in (".", ".."):
            return None
    drive = s[0].upper() + ":\\"
    return drive + "\\".join(parts)


def _normalize_posix_abs_path(raw: str) -> Optional[str]:
    s = _clean_entry(raw)
    if not s or not s.startswith("/"):
        return None
    parts = [p for p in s.split("/") if p]
    for seg in parts:
        if seg in (".", ".."):
            return None
    return "/" + "/".join(parts)


def normalize_abs_path(raw: str, *, is_windows: bool) -> Optional[str]:
    if is_windows:
        return _normalize_win_abs_path(raw)
    return _normalize_posix_abs_path(raw)


def _is_drive_or_fs_root(norm_dir: str, *, is_windows: bool) -> bool:
    if is_windows:
        return len(norm_dir) == 3 and norm_dir[0].isalpha() and norm_dir[1:] == ":\\"
    return norm_dir == "/"


def _is_equal_or_under(norm_path: str, norm_dir: str, *, is_windows: bool) -> bool:
    if not norm_path or not norm_dir:
        return False
    if is_windows:
        lp = norm_path.lower().rstrip("\\")
        ld = norm_dir.lower().rstrip("\\")
        return lp == ld or lp.startswith(ld + "\\")
    lp = norm_path.rstrip("/") or "/"
    ld = norm_dir.rstrip("/") or "/"
    if ld == "/":
        return lp.startswith("/")
    return lp == ld or lp.startswith(ld + "/")


def _is_winget_platform_tools_dir(norm_dir: str, norm_local_appdata: Optional[str]) -> bool:
    if not norm_dir or not norm_local_appdata:
        return False
    prefix = norm_local_appdata.lower().rstrip("\\") + "\\microsoft\\winget\\packages\\google.platformtools"
    lower_dir = norm_dir.lower().rstrip("\\")
    if not lower_dir.startswith(prefix):
        return False
    rest = lower_dir[len(prefix) :]
    idx = rest.find("\\")
    if idx == -1:
        return False
    return rest[idx:] == "\\platform-tools"


def _is_expected_adb_filename(norm_path: str, *, is_windows: bool) -> bool:
    base = _path_mod(is_windows).basename(norm_path)
    if is_windows:
        return base.lower() == "adb.exe"
    return base in ("adb", "adb.exe")


def _default_app_dirs(is_windows: bool) -> List[str]:
    dirs: List[str] = []
    try:
        dirs.append(os.path.dirname(os.path.abspath(__file__)))
    except Exception:
        pass
    try:
        if getattr(sys, "executable", None):
            dirs.append(os.path.dirname(os.path.abspath(sys.executable)))
    except Exception:
        pass
    out: List[str] = []
    for d in dirs:
        nd = normalize_abs_path(d, is_windows=is_windows)
        if nd and nd not in out:
            out.append(nd)
    return out


def _is_untrusted_automatic_dir(
    norm_dir: str,
    *,
    is_windows: bool,
    cwd: Optional[str],
    app_dirs: Sequence[str],
    temp_dirs: Sequence[str],
) -> bool:
    if not norm_dir or _is_drive_or_fs_root(norm_dir, is_windows=is_windows):
        return True

    if is_windows:
        lower = norm_dir.lower().rstrip("\\")
        without_drive = lower[2:] if len(lower) >= 3 and lower[1:3] == ":\\" else lower
        for blocked in ("\\platform-tools", "\\temp", "\\tmp", "\\users\\public"):
            if without_drive == blocked or without_drive.startswith(blocked + "\\"):
                return True
    else:
        for blocked in ("/tmp", "/var/tmp"):
            if _is_equal_or_under(norm_dir, blocked, is_windows=False):
                return True

    if cwd:
        norm_cwd = normalize_abs_path(cwd, is_windows=is_windows)
        if norm_cwd and (
            norm_dir.lower() == norm_cwd.lower() if is_windows else norm_dir == norm_cwd
        ):
            return True

    for app_dir in app_dirs:
        norm_app = normalize_abs_path(app_dir, is_windows=is_windows)
        if norm_app and (
            norm_dir.lower() == norm_app.lower() if is_windows else norm_dir == norm_app
        ):
            return True

    for td in temp_dirs:
        norm_td = normalize_abs_path(td, is_windows=is_windows)
        if norm_td and _is_equal_or_under(norm_dir, norm_td, is_windows=is_windows):
            return True

    return False


def load_configured_adb_path(appdata: Optional[str] = None) -> Optional[str]:
    """Read an explicit user-configured ADB path from %APPDATA%\\NomiWatchMic\\adb_path.txt."""
    base = appdata if appdata is not None else os.environ.get("APPDATA")
    if not base:
        return None
    cfg_path = os.path.join(base, "NomiWatchMic", "adb_path.txt")
    try:
        with open(cfg_path, "r", encoding="utf-8-sig") as f:
            first_line = f.readline().strip()
            return _clean_entry(first_line) or None
    except OSError:
        return None


def is_valid_configured_adb_path(path: str, *, is_windows: Optional[bool] = None) -> bool:
    win = (os.name == "nt") if is_windows is None else is_windows
    norm = normalize_abs_path(path, is_windows=win)
    if not norm or not _is_expected_adb_filename(norm, is_windows=win):
        return False
    parent = _path_mod(win).dirname(norm)
    if not parent or _is_drive_or_fs_root(parent, is_windows=win):
        return False
    return True


def is_trusted_adb_path(
    path: Optional[str],
    *,
    configured_path: Optional[str] = None,
    local_appdata: Optional[str] = None,
    program_files: Optional[str] = None,
    program_files_x86: Optional[str] = None,
    cwd: Optional[str] = None,
    app_dirs: Optional[Sequence[str]] = None,
    temp_dirs: Optional[Sequence[str]] = None,
    is_windows: Optional[bool] = None,
    check_exists: bool = False,
) -> bool:
    """Validate that `path` is an absolute adb binary in a trusted or explicitly configured location."""
    if not path:
        return False

    win = (os.name == "nt") if is_windows is None else is_windows
    norm = normalize_abs_path(path, is_windows=win)
    if not norm or not _is_expected_adb_filename(norm, is_windows=win):
        return False

    if check_exists:
        if not os.path.isfile(norm):
            return False
        real = normalize_abs_path(os.path.realpath(norm), is_windows=win)
        if not real or not _is_expected_adb_filename(real, is_windows=win):
            return False
        norm = real

    # Check explicit configured path first
    cfg = configured_path if configured_path is not None else load_configured_adb_path()
    if cfg and is_valid_configured_adb_path(cfg, is_windows=win):
        norm_cfg = normalize_abs_path(cfg, is_windows=win)
        if norm_cfg:
            if check_exists and os.path.isfile(norm_cfg):
                norm_cfg = normalize_abs_path(os.path.realpath(norm_cfg), is_windows=win) or norm_cfg
            if (norm.lower() == norm_cfg.lower()) if win else (norm == norm_cfg):
                return True

    parent = _path_mod(win).dirname(norm)
    eff_cwd = cwd if cwd is not None else os.getcwd()
    eff_app_dirs = list(app_dirs) if app_dirs is not None else _default_app_dirs(win)
    eff_temp_dirs = (
        list(temp_dirs)
        if temp_dirs is not None
        else [d for d in (os.environ.get("TEMP"), os.environ.get("TMP")) if d]
    )

    if _is_untrusted_automatic_dir(
        parent,
        is_windows=win,
        cwd=eff_cwd,
        app_dirs=eff_app_dirs,
        temp_dirs=eff_temp_dirs,
    ):
        return False

    if win:
        lad = local_appdata if local_appdata is not None else os.environ.get("LOCALAPPDATA")
        norm_lad = normalize_abs_path(lad, is_windows=True) if lad else None
        if norm_lad:
            sdk_dir = norm_lad.rstrip("\\") + "\\Android\\Sdk\\platform-tools"
            if parent.lower().rstrip("\\") == sdk_dir.lower():
                return True
            if _is_winget_platform_tools_dir(parent, norm_lad):
                return True

        pf = program_files if program_files is not None else os.environ.get("ProgramFiles")
        if pf:
            norm_pf = normalize_abs_path(pf, is_windows=True)
            if norm_pf and _is_equal_or_under(parent, norm_pf, is_windows=True):
                return True

        pf86 = program_files_x86 if program_files_x86 is not None else os.environ.get("ProgramFiles(x86)")
        if pf86:
            norm_pf86 = normalize_abs_path(pf86, is_windows=True)
            if norm_pf86 and _is_equal_or_under(parent, norm_pf86, is_windows=True):
                return True

        return False

    # POSIX trusted roots (primarily for cross-platform development/tests)
    lad = local_appdata if local_appdata is not None else os.environ.get("LOCALAPPDATA")
    if lad:
        norm_lad = normalize_abs_path(lad, is_windows=False)
        if norm_lad:
            sdk_dir = norm_lad.rstrip("/") + "/Android/Sdk/platform-tools"
            if _is_equal_or_under(parent, sdk_dir, is_windows=False) and parent.rstrip("/") == sdk_dir:
                return True
            winget_prefix = norm_lad.rstrip("/") + "/Microsoft/WinGet/Packages/Google.PlatformTools"
            if parent.startswith(winget_prefix) and parent.rstrip("/").endswith("/platform-tools"):
                return True

    for trusted_root in ("/usr/bin", "/usr/local/bin", "/opt/android-sdk/platform-tools"):
        if _is_equal_or_under(parent, trusted_root, is_windows=False):
            return True
    return False


def find_adb(
    *,
    configured_path: Optional[str] = None,
    appdata: Optional[str] = None,
    local_appdata: Optional[str] = None,
    program_files: Optional[str] = None,
    program_files_x86: Optional[str] = None,
    path_env: Optional[str] = None,
    cwd: Optional[str] = None,
    app_dirs: Optional[Sequence[str]] = None,
    temp_dirs: Optional[Sequence[str]] = None,
    is_windows: Optional[bool] = None,
    isfile_fn=os.path.isfile,
    realpath_fn=os.path.realpath,
    glob_fn=glob.glob,
) -> Optional[str]:
    """Locate a trusted adb executable without using shutil.which or untrusted directories."""
    win = (os.name == "nt") if is_windows is None else is_windows
    pmod = _path_mod(win)
    exe_name = "adb.exe" if win else "adb"
    sep = ";" if win else os.pathsep

    cfg = configured_path if configured_path is not None else load_configured_adb_path(appdata=appdata)
    lad = local_appdata if local_appdata is not None else os.environ.get("LOCALAPPDATA")
    pf = program_files if program_files is not None else os.environ.get("ProgramFiles")
    pf86 = program_files_x86 if program_files_x86 is not None else os.environ.get("ProgramFiles(x86)")
    eff_cwd = cwd if cwd is not None else os.getcwd()
    eff_app_dirs = list(app_dirs) if app_dirs is not None else _default_app_dirs(win)
    eff_temp_dirs = (
        list(temp_dirs)
        if temp_dirs is not None
        else [d for d in (os.environ.get("TEMP"), os.environ.get("TMP")) if d]
    )
    eff_path = path_env if path_env is not None else os.environ.get("PATH", "")

    candidates: List[str] = []
    seen: set[str] = set()

    def add_candidate(p: str) -> None:
        norm = normalize_abs_path(p, is_windows=win)
        if not norm:
            return
        key = norm.lower() if win else norm
        if key not in seen:
            seen.add(key)
            candidates.append(norm)

    # 1. Explicitly configured path
    if cfg and is_valid_configured_adb_path(cfg, is_windows=win):
        add_candidate(cfg)

    # 2. Trusted %LOCALAPPDATA% SDK locations
    if lad:
        norm_lad = normalize_abs_path(lad, is_windows=win)
        if norm_lad:
            add_candidate(pmod.join(norm_lad, "Android", "Sdk", "platform-tools", exe_name))
            winget_pattern = pmod.join(
                norm_lad, "Microsoft", "WinGet", "Packages", "Google.PlatformTools*", "platform-tools", exe_name
            )
            for match in sorted(glob_fn(winget_pattern)):
                add_candidate(match)

    # 3. Explicit PATH iteration skipping empty, relative, CWD, app dir, and untrusted entries
    for raw_entry in eff_path.split(sep):
        norm_dir = normalize_abs_path(raw_entry, is_windows=win)
        if not norm_dir:
            continue
        if _is_untrusted_automatic_dir(
            norm_dir,
            is_windows=win,
            cwd=eff_cwd,
            app_dirs=eff_app_dirs,
            temp_dirs=eff_temp_dirs,
        ):
            continue
        add_candidate(pmod.join(norm_dir, exe_name))

    for cand in candidates:
        if not isfile_fn(cand):
            continue
        resolved = normalize_abs_path(realpath_fn(cand), is_windows=win)
        if not resolved or not isfile_fn(resolved):
            continue
        if is_trusted_adb_path(
            resolved,
            configured_path=cfg,
            local_appdata=lad,
            program_files=pf,
            program_files_x86=pf86,
            cwd=eff_cwd,
            app_dirs=eff_app_dirs,
            temp_dirs=eff_temp_dirs,
            is_windows=win,
            check_exists=False,
        ):
            return resolved

    return None
