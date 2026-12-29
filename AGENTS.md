# AGENTS.md

This file documents the exact local build and verification commands for `sanwecn/Micwatch` matching `.github/workflows/ci.yml`. Run the relevant checks before pushing changes.

## Repository Layout

- `pc-companion-native/`: Native C++20 Windows companion (`build.ps1` -> `pc-companion-native/dist/NomiWatchMic.exe`) and cross-platform C++ unit tests (`tests/bt_connect_cancel_test.cpp`).
- `watch-app/`: Wear OS / Android (API 26+, target API 28) Java watch app (`build.ps1` -> `watch-app/build/NomiWatchMic.apk`) and standalone JVM unit tests (`test/com/nomi/watchmic/` with stubs under `test/stubs/`, run via `test.sh` / `test.ps1`).
- `.github/workflows/ci.yml`: Multi-OS CI matrix (`native-unit-tests`, `pc-companion-native-build`, `watch-app-build-and-test`).

## Local Verification Commands

### 1. Native C++ Unit Tests (Linux)

Matches CI job `native-unit-tests` (`ubuntu-latest`):

```bash
g++ -std=c++20 -O2 -Wall -Wextra -pthread \
  pc-companion-native/tests/bt_connect_cancel_test.cpp \
  -o /tmp/bt_connect_cancel_test
/tmp/bt_connect_cancel_test
```

### 2. Native Windows C++20 Companion Build & Windows Test Compilation (Windows)

Matches CI job `pc-companion-native-build` (`windows-latest`).

Prerequisites:
- [LLVM-MinGW UCRT](https://github.com/mstorsjo/llvm-mingw) (`winget install MartinStorsjo.LLVM-MinGW.UCRT`). Ensure LLVM-MinGW's `bin` directory precedes any MSVC `clang++` on `PATH`.

Build `pc-companion-native/dist/NomiWatchMic.exe`:

```powershell
powershell -ExecutionPolicy Bypass -File pc-companion-native/build.ps1
```

Compile `pc-companion-native/tests/bt_connect_cancel_test.cpp` on Windows:

```powershell
clang++ -std=c++20 -O2 -Wall -Wextra `
  pc-companion-native/tests/bt_connect_cancel_test.cpp `
  -o "$env:TEMP\bt_connect_cancel_test.exe" -lws2_32
```

### 3. Wear OS APK Build (Windows)

Matches CI job `watch-app-build-and-test` (`windows-latest`).

Prerequisites:
- JDK 17 (or any JDK supporting `javac --release 8`, `jar`, and `keytool`).
- Android SDK with `platforms;android-28` and `build-tools;34.0.0` placed under `tools/android-sdk/` (or pointed to via `ANDROID_SDK_ROOT` / `ANDROID_HOME` / `-SdkDir`).

Build and debug-sign `watch-app/build/NomiWatchMic.apk`:

```powershell
powershell -ExecutionPolicy Bypass -File watch-app/build.ps1
```

### 4. Watch App JVM Unit Tests (Linux / macOS / Windows)

Matches CI job `watch-app-build-and-test` (`windows-latest`).

The watch app includes standalone JVM unit tests (`BatteryPercentTest` and `AudioBridgeServiceTeardownTest`) under `watch-app/test/`. They compile against minimal Android stubs in `watch-app/test/stubs/` using `javac --release 8 -encoding UTF-8` and require only a JDK (no Android SDK or `android.jar`).

#### Linux / macOS

```bash
./watch-app/test.sh
```

#### Windows (PowerShell)

```powershell
powershell -ExecutionPolicy Bypass -File watch-app/test.ps1
```

Both scripts clean `watch-app/build/test-classes`, compile the stubs, `Mode.java`, `Protocol.java`, `AudioBridgeService.java`, and test classes, and run `com.nomi.watchmic.BatteryPercentTest` and `com.nomi.watchmic.AudioBridgeServiceTeardownTest` in strict mode.

## Guardrails

- Never commit downloaded SDKs (`tools/`), compiled binaries (`pc-companion-native/dist/`, `watch-app/build/`), or signing keystores (`watch-app/*.keystore`).
- Do not modify existing test assertions to hide failures.
- Keep `.github/workflows/ci.yml` least-privilege (`permissions: contents: read`) and never interpolate untrusted pull request metadata directly into shell commands.
