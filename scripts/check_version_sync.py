#!/usr/bin/env python3
"""Verify version parity across watch-app and pc-companion-native metadata.

watch-app/AndroidManifest.xml is the single source of truth for:
  - android:versionName (X.Y.Z) -> pc-companion-native/src/app.manifest (<assemblyIdentity version="X.Y.Z.0">)
  - android:versionCode (integer) -> watch-app/src/com/nomi/watchmic/AudioBridgeService.java (appVersionCode)
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ET

ANDROID_NS = "http://schemas.android.com/apk/res/android"
VERSION_NAME_RE = re.compile(r"^[0-9]+\.[0-9]+\.[0-9]+$")
VERSION_CODE_RE = re.compile(r"^[0-9]+$")
APP_VERSION_CODE_RE = re.compile(
    r"\bprivate\s+volatile\s+int\s+appVersionCode\s*=\s*([0-9]+)\s*;"
)


@dataclass(frozen=True)
class AndroidVersion:
    version_name: str
    version_code: int

    @property
    def windows_manifest_version(self) -> str:
        return f"{self.version_name}.0"


def parse_android_manifest(path: Path) -> AndroidVersion:
    try:
        tree = ET.parse(path)
    except (OSError, ET.ParseError) as exc:
        raise ValueError(f"Failed to parse {path}: {exc}") from exc

    root = tree.getroot()
    version_name = root.attrib.get(f"{{{ANDROID_NS}}}versionName")
    version_code_raw = root.attrib.get(f"{{{ANDROID_NS}}}versionCode")

    if not version_name:
        raise ValueError(f"{path} is missing android:versionName.")
    if not VERSION_NAME_RE.fullmatch(version_name):
        raise ValueError(
            f"{path} android:versionName must match 'X.Y.Z' (three numeric segments), "
            f"got {version_name!r}."
        )

    if not version_code_raw:
        raise ValueError(f"{path} is missing android:versionCode.")
    if not VERSION_CODE_RE.fullmatch(version_code_raw) or int(version_code_raw) <= 0:
        raise ValueError(
            f"{path} android:versionCode must be a positive integer, "
            f"got {version_code_raw!r}."
        )

    return AndroidVersion(
        version_name=version_name,
        version_code=int(version_code_raw),
    )


def parse_app_manifest_version(path: Path) -> str:
    try:
        tree = ET.parse(path)
    except (OSError, ET.ParseError) as exc:
        raise ValueError(f"Failed to parse {path}: {exc}") from exc

    root = tree.getroot()
    identities = [
        child for child in root if child.tag.rsplit("}", 1)[-1] == "assemblyIdentity"
    ]
    if len(identities) != 1:
        raise ValueError(
            f"{path} must contain exactly one top-level <assemblyIdentity> element, "
            f"found {len(identities)}."
        )

    version = identities[0].attrib.get("version")
    if not version:
        raise ValueError(
            f"{path} top-level <assemblyIdentity> is missing a non-empty 'version' attribute."
        )
    return version


def parse_audio_bridge_version_code(path: Path) -> int:
    try:
        text = path.read_text(encoding="utf-8")
    except OSError as exc:
        raise ValueError(f"Failed to read {path}: {exc}") from exc

    matches = APP_VERSION_CODE_RE.findall(text)
    if len(matches) != 1:
        raise ValueError(
            f"{path} must declare exactly one 'private volatile int appVersionCode = <N>;' field, "
            f"found {len(matches)}."
        )
    return int(matches[0])


def check_version_sync(
    android_manifest: Path,
    app_manifest: Path,
    audio_bridge_service: Path,
) -> tuple[AndroidVersion, list[str]]:
    android_version = parse_android_manifest(android_manifest)
    errors: list[str] = []

    try:
        actual_app_manifest_version = parse_app_manifest_version(app_manifest)
    except ValueError as exc:
        errors.append(str(exc))
    else:
        expected_manifest_version = android_version.windows_manifest_version
        if actual_app_manifest_version != expected_manifest_version:
            errors.append(
                f"{app_manifest}: <assemblyIdentity version> drift:\n"
                f"  expected: {expected_manifest_version} (from {android_manifest} android:versionName={android_version.version_name})\n"
                f"  actual:   {actual_app_manifest_version}"
            )

    try:
        actual_service_version_code = parse_audio_bridge_version_code(
            audio_bridge_service
        )
    except ValueError as exc:
        errors.append(str(exc))
    else:
        if actual_service_version_code != android_version.version_code:
            errors.append(
                f"{audio_bridge_service}: appVersionCode drift:\n"
                f"  expected: {android_version.version_code} (from {android_manifest} android:versionCode={android_version.version_code})\n"
                f"  actual:   {actual_service_version_code}"
            )

    return android_version, errors


def main(argv: list[str] | None = None) -> int:
    repo_root = Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(
        description="Verify version parity against watch-app/AndroidManifest.xml."
    )
    parser.add_argument(
        "--android-manifest",
        type=Path,
        default=repo_root / "watch-app" / "AndroidManifest.xml",
    )
    parser.add_argument(
        "--app-manifest",
        type=Path,
        default=repo_root / "pc-companion-native" / "src" / "app.manifest",
    )
    parser.add_argument(
        "--audio-bridge-service",
        type=Path,
        default=repo_root
        / "watch-app"
        / "src"
        / "com"
        / "nomi"
        / "watchmic"
        / "AudioBridgeService.java",
    )
    args = parser.parse_args(argv)

    try:
        android_version, errors = check_version_sync(
            android_manifest=args.android_manifest,
            app_manifest=args.app_manifest,
            audio_bridge_service=args.audio_bridge_service,
        )
    except ValueError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1

    if errors:
        print("Version parity check failed:", file=sys.stderr)
        for error in errors:
            print(f"- {error}", file=sys.stderr)
        return 1

    print(
        "Version parity OK: "
        f"versionName={android_version.version_name} "
        f"(app.manifest={android_version.windows_manifest_version}), "
        f"versionCode={android_version.version_code} "
        f"(appVersionCode={android_version.version_code})."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
