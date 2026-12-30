# AGENTS.md

Guidance and exact verification commands for contributors and coding agents working in `sanwecn/Micwatch`.

## Repository Layout

- `pc-companion-native/`: Native C++20 Windows companion (`build.ps1` -> `pc-companion-native/dist/NomiWatchMic.exe`) and portable C++20 unit tests (`tests/*_test.cpp`).
- `watch-app/`: Native Wear OS / Android (API 26+, target API 28) Java watch app (`AndroidManifest.xml`, `src/`, `res/`, `build.ps1` -> `watch-app/build/NomiWatchMic.apk`) and standalone JVM unit tests (`test.sh` / `test.ps1`, `test/com/nomi/watchmic/`, `test/stubs/`).
- `.github/workflows/ci.yml`: Multi-OS CI matrix (`native-unit-tests`, `pc-companion-native-build`, `watch-app-build-and-test`).
- `.github/workflows/lint.yml`: Pre-commit, LF line-ending, `clang-format`, and `cppcheck` static analysis guardrails.
- `.github/workflows/release.yml`: Automated tag-triggered (`v*`) signed release pipeline with `SHA256SUMS.txt` and SLSA provenance attestations.

## Local Build & Verification Commands

### 1. Native C++20 Unit Tests (Linux / Windows)

Linux (`g++` or `clang++`):

```bash
for src in pc-companion-native/tests/*_test.cpp; do
  name=$(basename "$src" .cpp)
  g++ -std=c++20 -O2 -Wall -Wextra -Werror -pthread "$src" -o "/tmp/$name"
  "/tmp/$name"
done
```

Windows PowerShell (LLVM-MinGW UCRT):

```powershell
Get-ChildItem -Path "pc-companion-native/tests" -Filter "*_test.cpp" | ForEach-Object {
  $out = Join-Path $env:TEMP "$($_.BaseName).exe"
  clang++ -std=c++20 -O2 -Wall -Wextra -Werror $_.FullName -o $out -lws2_32 -lbcrypt -lcrypt32
  if ($LASTEXITCODE -ne 0) { throw "Failed to compile $($_.Name)" }
  & $out
  if ($LASTEXITCODE -ne 0) { throw "Test failed: $($_.Name)" }
}
```

### 2. Native Windows PC Companion (`pc-companion-native/dist/NomiWatchMic.exe`)

Requires [LLVM-MinGW UCRT](https://github.com/mstorsjo/llvm-mingw) (`winget install --id MartinStorsjo.LLVM-MinGW.UCRT --exact`):

```powershell
powershell -ExecutionPolicy Bypass -File pc-companion-native/build.ps1
```

### 3. Watch App Standalone JVM Unit Tests (No Android SDK Required)

Linux / macOS:

```bash
./watch-app/test.sh
```

Windows PowerShell:

```powershell
powershell -ExecutionPolicy Bypass -File watch-app/test.ps1
```

### 4. Watch App APK (`watch-app/build/NomiWatchMic.apk`)

Requires JDK 17+ (`javac --release 8`, `jar`, `keytool`) and Android SDK (`platforms/android-28` and `build-tools`).

- **Local debug build** (signs with local `watch-app/debug.keystore`, generated automatically if absent):
  ```powershell
  powershell -ExecutionPolicy Bypass -File watch-app/build.ps1
  ```
- **Release build** (signs with a production keystore via environment variables; fails fast if any variable is missing):
  ```powershell
  $env:ANDROID_KEYSTORE_PATH = "C:\path\to\release.keystore"
  $env:ANDROID_KEYSTORE_PASSWORD = "<keystore-password>"
  $env:ANDROID_KEY_ALIAS = "<key-alias>"
  $env:ANDROID_KEY_PASSWORD = "<key-password>"
  powershell -ExecutionPolicy Bypass -File watch-app/build.ps1 -Release
  ```

### 5. Lint & Static Analysis

Run all repository hooks (formatting, LF line endings, YAML/XML/TOML validation, GitHub Actions SHA pinning, `clang-format`, and `cppcheck`) with `pre-commit` (requires `cppcheck` installed on your system):

```bash
pre-commit run --all-files --show-diff-on-failure
```

To run the C++ formatting or static analysis checks standalone (matching `.pre-commit-config.yaml`):

```bash
clang-format --dry-run --Werror --style=file pc-companion-native/src/*.cpp pc-companion-native/src/*.hpp pc-companion-native/tests/*.cpp
cppcheck --enable=warning,style,performance,portability --std=c++20 --error-exitcode=1 pc-companion-native/src/
```

## Release Process

`watch-app/AndroidManifest.xml` is the single source of truth for `android:versionCode` and `android:versionName`. Pushing a git tag `vX.Y.Z` matching `android:versionName` triggers `.github/workflows/release.yml`, which builds, signs, generates `SHA256SUMS.txt`, attests SLSA provenance, and publishes the GitHub Release.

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
