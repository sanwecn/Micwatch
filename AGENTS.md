# AGENTS.md

This file documents the exact local build and verification commands for `sanwecn/Micwatch` matching `.github/workflows/ci.yml`. Run the relevant checks before pushing changes.

## Repository Layout

- `pc-companion-native/`: Native C++20 Windows companion (`build.ps1` -> `pc-companion-native/dist/NomiWatchMic.exe`) and cross-platform C++ unit tests (`tests/bt_connect_cancel_test.cpp`).
- `watch-app/`: Wear OS / Android (API 26+, target API 28) Java watch app (`build.ps1` -> `watch-app/build/NomiWatchMic.apk`) and JVM unit tests (`test/com/nomi/watchmic/` with stubs under `test/stubs/`).
- `pc-companion/`: Legacy Python companion (`app.py`, `audio_engine.py`, `protocol.py`).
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

### 2. Legacy Python Companion Syntax Check (Linux / Windows)

Matches CI job `native-unit-tests` (`ubuntu-latest`):

```bash
python3 -m py_compile \
  pc-companion/app.py \
  pc-companion/audio_engine.py \
  pc-companion/protocol.py
```

On Windows PowerShell (if `python` is used instead of `python3`):

```powershell
python -m py_compile pc-companion/app.py pc-companion/audio_engine.py pc-companion/protocol.py
```

### 3. Native Windows C++20 Companion Build & Windows Test Compilation (Windows)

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

### 4. Wear OS APK Build (Windows)

Matches CI job `watch-app-build-and-test` (`windows-latest`).

Prerequisites:
- JDK 17 (or any JDK supporting `javac --release 8`, `jar`, and `keytool`).
- Android SDK with `platforms;android-28` and `build-tools;34.0.0` placed under `tools/android-sdk/` (or pointed to via `ANDROID_SDK_ROOT` / `ANDROID_HOME` / `-SdkDir`).

Build and debug-sign `watch-app/build/NomiWatchMic.apk`:

```powershell
powershell -ExecutionPolicy Bypass -File watch-app/build.ps1
```

### 5. Wear OS JVM Unit Tests (Windows PowerShell)

Matches CI job `watch-app-build-and-test` (`windows-latest`). Run after `watch-app/build.ps1` has generated `watch-app/build/classes`:

```powershell
$AndroidJar = (Get-ChildItem -Path "tools\android-sdk\platforms" -Filter "android.jar" -Recurse | Select-Object -First 1).FullName
$AppClasses = "watch-app\build\classes"
$TestStubsDir = "watch-app\build\test-stubs"
$TestClassesDir = "watch-app\build\test-classes"

New-Item -ItemType Directory -Force -Path $TestStubsDir, $TestClassesDir | Out-Null

$StubFiles = @(Get-ChildItem -Path "watch-app/test/stubs" -Filter "*.java" -Recurse | ForEach-Object { $_.FullName })
javac --release 8 -encoding UTF-8 -d $TestStubsDir $StubFiles

javac --release 8 -encoding UTF-8 -classpath "$TestStubsDir;$AppClasses;$AndroidJar" -d $TestClassesDir `
  watch-app/test/com/nomi/watchmic/AudioBridgeServiceTeardownTest.java `
  watch-app/test/com/nomi/watchmic/BatteryPercentTest.java

java -cp "$TestClassesDir;$TestStubsDir;$AppClasses;$AndroidJar" com.nomi.watchmic.AudioBridgeServiceTeardownTest
java -cp "$TestClassesDir;$TestStubsDir;$AppClasses;$AndroidJar" com.nomi.watchmic.BatteryPercentTest
```

### 6. Wear OS JVM Unit Tests (Linux)

If Android SDK (`aapt2` and `android.jar`) and JDK are available on Linux (for example under `/opt/android-sdk`):

```bash
ANDROID_JAR=/opt/android-sdk/platforms/android-28/android.jar
AAPT2=/opt/android-sdk/build-tools/34.0.0/aapt2
OUT=/tmp/micwatch-watch-test

rm -rf "$OUT" && mkdir -p "$OUT/res" "$OUT/gen" "$OUT/classes" "$OUT/stubs" "$OUT/tests"

"$AAPT2" compile --dir watch-app/res -o "$OUT/res/res.zip"
"$AAPT2" link -o "$OUT/unaligned.apk" -I "$ANDROID_JAR" \
  --manifest watch-app/AndroidManifest.xml --java "$OUT/gen" \
  --min-sdk-version 26 --target-sdk-version 28 --version-code 4 --version-name "1.4.0" \
  "$OUT/res/res.zip"

javac --release 8 -encoding UTF-8 -classpath "$ANDROID_JAR" -d "$OUT/classes" \
  $(find watch-app/src "$OUT/gen" -name "*.java")
javac --release 8 -encoding UTF-8 -d "$OUT/stubs" \
  $(find watch-app/test/stubs -name "*.java")
javac --release 8 -encoding UTF-8 -classpath "$OUT/stubs:$OUT/classes:$ANDROID_JAR" -d "$OUT/tests" \
  watch-app/test/com/nomi/watchmic/AudioBridgeServiceTeardownTest.java \
  watch-app/test/com/nomi/watchmic/BatteryPercentTest.java

java -cp "$OUT/tests:$OUT/stubs:$OUT/classes:$ANDROID_JAR" com.nomi.watchmic.AudioBridgeServiceTeardownTest
java -cp "$OUT/tests:$OUT/stubs:$OUT/classes:$ANDROID_JAR" com.nomi.watchmic.BatteryPercentTest
```

## Guardrails

- Never commit downloaded SDKs (`tools/`), compiled binaries (`pc-companion-native/dist/`, `watch-app/build/`), or signing keystores (`watch-app/*.keystore`).
- Do not modify existing test assertions to hide failures.
- Keep `.github/workflows/ci.yml` least-privilege (`permissions: contents: read`) and never interpolate untrusted pull request metadata directly into shell commands.
