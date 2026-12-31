# AGENTS.md

Guidance and exact verification commands for contributors and coding agents working in `sanwecn/Micwatch`.

## Repository Layout

- `pc-companion-native/`: Native C++20 Windows companion (`build.ps1` -> `pc-companion-native/dist/NomiWatchMic.exe`) and portable C++20 unit tests (`tests/*_test.cpp`).
- `watch-app/`: Native Wear OS / Android (API 26+, target API 28) Java watch app (`AndroidManifest.xml`, `src/`, `res/`, `build.ps1` -> `watch-app/build/NomiWatchMic.apk`) and standalone JVM unit tests (`test.sh` / `test.ps1`, `test/com/nomi/watchmic/`, `test/stubs/`).
- `scripts/`: Helper scripts including the Node.js telemetry uploader (`push-telemetry-to-stitch.mjs`), its `node:test` unit test suite (`push-telemetry-to-stitch.test.mjs`), and `watch-alert.ps1`.
- `.github/workflows/ci.yml`: Multi-OS CI matrix (`native-unit-tests` via `unit-tests.yml`, `pc-companion-native-build`, `watch-app-build-and-test`).
- `.github/workflows/unit-tests.yml`: Reusable Linux unit test workflow (`workflow_call`) running all native C++20 tests, Wear OS JVM test suites, and Node.js telemetry tests for both CI and releases.
- `.github/workflows/lint.yml`: Pre-commit, LF line-ending, `actionlint` (with `shellcheck`), GitHub Actions SHA pinning, `clang-format`, and `cppcheck` static analysis guardrails.
- `.github/workflows/release.yml`: Automated tag-triggered (`v*`) signed release pipeline gated by the shared Linux unit test workflow, with `SHA256SUMS.txt` and SLSA provenance attestations.

## Local Build & Verification Commands

### 1. Native C++20 Unit Tests (Linux / Windows)

Both `pc-companion-native/test.sh` and `pc-companion-native/test.ps1` read the shared RNNoise source manifest (`pc-companion-native/rnnoise-sources.txt`) and compile all `pc-companion-native/tests/*_test.cpp` suites with `-std=c++20 -O2 -Wall -Wextra -Werror`.

Linux / macOS (`gcc` / `g++`):

```bash
./pc-companion-native/test.sh
```

Windows PowerShell (LLVM-MinGW UCRT):

```powershell
powershell -ExecutionPolicy Bypass -File pc-companion-native/test.ps1
```

### 2. Native Windows PC Companion (`pc-companion-native/dist/NomiWatchMic.exe`)

Requires [LLVM-MinGW UCRT](https://github.com/mstorsjo/llvm-mingw) (`winget install --id MartinStorsjo.LLVM-MinGW.UCRT --exact`). `pc-companion-native/build.ps1` compiles with `-Wall -Wextra -Wno-unused-parameter -Werror` and fails on warnings:

```powershell
powershell -ExecutionPolicy Bypass -File pc-companion-native/build.ps1
```

### 3. Watch App Standalone JVM Unit Tests (No Android SDK Required)

Both `watch-app/test.sh` and `watch-app/test.ps1` compile with `-Xlint:all,-options` (appending `,-this-escape` when supported by `javac`) and `-Werror`, failing on `javac` warnings.

Linux / macOS:

```bash
./watch-app/test.sh
```

Windows PowerShell:

```powershell
powershell -ExecutionPolicy Bypass -File watch-app/test.ps1
```

### 4. Watch App APK (`watch-app/build/NomiWatchMic.apk`)

Requires JDK 17+ (`javac --release 8`, `jar`, `keytool`) and Android SDK (`platforms/android-28` and `build-tools`, pinned to `34.0.0` in CI and release workflows). `watch-app/build.ps1` compiles with `-Xlint:all,-options` (appending `,-this-escape` when supported by `javac`) and `-Werror`, failing on `javac` warnings.

- **Local debug build** (signs with local `watch-app/debug.keystore`, generated automatically if absent):
  ```powershell
  powershell -ExecutionPolicy Bypass -File watch-app/build.ps1
  ```
  To pin a specific `build-tools` version locally (failing fast if absent), pass `-BuildToolsVersion 34.0.0` or set `$env:ANDROID_BUILD_TOOLS_VERSION = "34.0.0"`. When unset, `build.ps1` prefers `34.0.0` and otherwise selects the highest installed version deterministically.
- **Release build** (signs with a production keystore via environment variables; fails fast if any variable is missing):
  ```powershell
  $env:ANDROID_KEYSTORE_PATH = "C:\path\to\release.keystore"
  $env:ANDROID_KEYSTORE_PASSWORD = "<keystore-password>"
  $env:ANDROID_KEY_ALIAS = "<key-alias>"
  $env:ANDROID_KEY_PASSWORD = "<key-password>"
  powershell -ExecutionPolicy Bypass -File watch-app/build.ps1 -Release
  ```

### 5. Lint & Static Analysis

Run all repository hooks (formatting, LF line endings, YAML/XML/TOML validation, GitHub Actions SHA pinning under both `.github/workflows/` and `.github/actions/`, `actionlint`, `clang-format`, and `cppcheck`) with `pre-commit` (requires `cppcheck`, and `shellcheck` for inline workflow shell checks, installed on your system):

```bash
pre-commit run --all-files --show-diff-on-failure
```

To run the GitHub Actions workflow linter standalone (or run `actionlint` directly if installed locally):

```bash
pre-commit run actionlint --all-files
```

To run the C++ formatting or static analysis checks standalone (matching `.pre-commit-config.yaml`):

```bash
clang-format --dry-run --Werror --style=file pc-companion-native/src/*.cpp pc-companion-native/src/*.hpp pc-companion-native/tests/*.cpp
cppcheck --enable=warning,style,performance,portability --std=c++20 --error-exitcode=1 pc-companion-native/src/
```

### 6. Node.js Telemetry Script Unit Tests

Requires Node.js 22+ (no external npm dependencies):

```bash
node --test scripts/push-telemetry-to-stitch.test.mjs
```

### 7. Reproducible Builds & Double-Build Verification

Both `pc-companion-native/build.ps1` and `watch-app/build.ps1` produce bit-for-bit reproducible binaries when invoked with identical inputs and signing keys:

- **`SOURCE_DATE_EPOCH` resolution**: Both scripts resolve `SOURCE_DATE_EPOCH` from the environment variable first, then from the checked-out Git commit timestamp (`git log -1 --format=%ct`), and finally from the fixed UTC fallback `1704067200` (`2024-01-01T00:00:00Z`). Both `.github/workflows/ci.yml` and `.github/workflows/release.yml` export `SOURCE_DATE_EPOCH` from the checked-out Git commit.
- **Native Windows (`pc-companion-native/build.ps1`)**: Compiles C and C++ sources with `-ffile-prefix-map` to strip host/runner paths, links with `-Wl,--no-insert-timestamp` to zero PE/COFF link timestamps, and zeroes the COFF header `TimeDateStamp` in the `llvm-windres` resource object.
- **Watch App APK (`watch-app/build.ps1`)**: Sorts collected `.java` source paths with ordinal comparison before `javac`, normalizes file modification times to `SOURCE_DATE_EPOCH` (clamped to DOS ZIP minimum `1980-01-01T00:00:00Z`), sorts `classes.jar` inputs via an `@argfile`, and invokes `jar -J-Duser.timezone=UTC cfM` and `jar -J-Duser.timezone=UTC uf`.
- **CI double-build gate**: `pc-companion-native-build` and `watch-app-build-and-test` in `.github/workflows/ci.yml` (as well as `dry_run: true` runs of `.github/workflows/release.yml`) build each binary twice with a 3-second delay and fail if the SHA-256 digests differ. Both watch builds reuse the same local `watch-app/debug.keystore` without uploading it.

To verify determinism locally on Windows PowerShell:

```powershell
# Verify NomiWatchMic.exe determinism
powershell -ExecutionPolicy Bypass -File pc-companion-native/build.ps1
$h1 = (Get-FileHash -Algorithm SHA256 pc-companion-native/dist/NomiWatchMic.exe).Hash
Start-Sleep -Seconds 3
Remove-Item -Recurse -Force pc-companion-native/dist
powershell -ExecutionPolicy Bypass -File pc-companion-native/build.ps1
$h2 = (Get-FileHash -Algorithm SHA256 pc-companion-native/dist/NomiWatchMic.exe).Hash
if ($h1 -ne $h2) { throw "EXE mismatch: $h1 != $h2" }

# Verify NomiWatchMic.apk determinism (reuses watch-app/debug.keystore across both builds)
powershell -ExecutionPolicy Bypass -File watch-app/build.ps1
$a1 = (Get-FileHash -Algorithm SHA256 watch-app/build/NomiWatchMic.apk).Hash
Start-Sleep -Seconds 3
Remove-Item -Recurse -Force watch-app/build
powershell -ExecutionPolicy Bypass -File watch-app/build.ps1
$a2 = (Get-FileHash -Algorithm SHA256 watch-app/build/NomiWatchMic.apk).Hash
if ($a1 -ne $a2) { throw "APK mismatch: $a1 != $a2" }
```

## Release Process

`watch-app/AndroidManifest.xml` is the single source of truth for `android:versionCode` and `android:versionName`. Pushing a git tag `vX.Y.Z` matching `android:versionName` triggers `.github/workflows/release.yml`, which runs a fast `ubuntu-latest` `preflight` job before running the shared Linux unit test gate (`test` via `.github/workflows/unit-tests.yml`) in parallel with `build-watch` and `build-pc`, then generating `SHA256SUMS.txt`, attesting SLSA provenance, and publishing the GitHub Release.

- **Preflight checks**: The `preflight` job validates the target tag against `android:versionName` (and verifies `android:versionCode`) once before `test`, `build-watch`, and `build-pc` start. For non-dry-run releases, it checks all four `ANDROID_KEYSTORE_*` secrets up front and fails fast with the exact missing secret names instead of wasting runner minutes.
- **Shared unit test gate**: After `preflight` succeeds, the `test` job calls `./.github/workflows/unit-tests.yml` (without release signing secrets) to run all native C++20 unit tests, Wear OS JVM test suites, and Node.js telemetry tests on `ubuntu-latest` in parallel with `build-watch` and `build-pc`. `publish-release` requires `[preflight, test, build-watch, build-pc]`, so any failing unit test blocks release publication and SLSA attestation.
- **Manual dispatch and dry runs**: `.github/workflows/release.yml` supports `workflow_dispatch` with an optional `tag` input and a boolean `dry_run` input (default `false`). Running with `dry_run: true` on `main` verifies the shared `test` suite, `build-pc`, debug-signed `build-watch` compilation, artifact uploads, and `SHA256SUMS.txt` generation without requiring production signing secrets, SLSA attestations, or GitHub Release mutation. Non-dry-run `workflow_dispatch` must be dispatched directly on the target git tag ref (for example, `gh workflow run release.yml --ref vX.Y.Z`) to preserve tag-to-commit and SLSA provenance integrity, never allows `debug.keystore` artifacts, and enforces `apksigner verify`.
- **Idempotent publishing**: `publish-release` checks `gh release view` for the target tag first. If the release already exists (for example, created in the GitHub UI or during a re-run), it uploads `NomiWatchMic.exe`, `NomiWatchMic.apk`, and `SHA256SUMS.txt` with `gh release upload --clobber`; otherwise it creates the release with `gh release create --verify-tag`.

Required GitHub Actions secrets for releases:
- `ANDROID_KEYSTORE_BASE64`
- `ANDROID_KEYSTORE_PASSWORD`
- `ANDROID_KEY_ALIAS`
- `ANDROID_KEY_PASSWORD`

## Guardrails

- Never commit downloaded SDKs (`tools/`), compiled binaries (`pc-companion-native/dist/`, `watch-app/build/`), or signing keystores (`watch-app/*.keystore`, `*.jks`).
- Never mutate `WindowManager.LayoutParams` (`FLAG_KEEP_SCREEN_ON`) at runtime in `MainActivity.java` (Android 9 Wear OS SurfaceFlinger BufferQueue leak).
- Do not modify existing test assertions to hide failures.
- Keep GitHub Actions workflows least-privilege (`permissions: contents: read`) and never interpolate untrusted pull request metadata directly into shell commands.
