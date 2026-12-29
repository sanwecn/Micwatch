# AGENTS.md

Repository-wide conventions and local verification commands for contributors and coding agents working on `sanwecn/Micwatch`. Every lint command below matches `.github/workflows/lint.yml` and must exit with code `0` before pushing or opening a pull request.

## Repository Standards

- **Line endings & encoding**: All tracked text files must use UTF-8 encoding, LF (`\n`) line endings, a single trailing newline, and no trailing whitespace (enforced by `.gitattributes`, `.editorconfig`, and `pre-commit`).
- **C++20 (`pc-companion-native/`)**: Configured in `.clang-format` and checked with `cppcheck`. Do not weaken `-std=c++20`, `-Wall`, or `-Wextra` in `pc-companion-native/build.ps1`.
- **Android Watch App (`watch-app/`)**: Compiled with Java 8 (`javac --release 8 -encoding UTF-8`). Do not weaken compilation flags in `watch-app/build.ps1`.
- **Strict checks**: Never mask lint or static analysis failures with `|| true`, `continue-on-error`, or blanket rule suppressions.

## Setup

Install the required local tools:

```bash
# Pre-commit tool
python3 -m pip install --upgrade pre-commit

# Native C++ formatting & static analysis (Ubuntu / Debian)
sudo apt-get update && sudo apt-get install -y clang-format cppcheck

# Enable git pre-commit hooks locally
pre-commit install
```

## Verification Commands (CI Parity)

Run these commands from the repository root before committing or pushing:

```bash
# 1. Verify consistent LF line endings across all tracked text files
git ls-files --eol

# 2. Run all pre-commit hooks (file hygiene, clang-format, cppcheck)
pre-commit run --all-files

# 3. C++20 formatting check
clang-format --dry-run --Werror pc-companion-native/src/*.cpp pc-companion-native/src/*.hpp pc-companion-native/tests/*.cpp

# 4. C++20 static analysis
cppcheck --enable=warning,style,performance,portability --std=c++20 --error-exitcode=1 pc-companion-native/src/
```

## Watch App JVM Unit Tests

The watch app includes standalone JVM unit tests (`BatteryPercentTest` and `AudioBridgeServiceTeardownTest`) under `watch-app/test/`. They compile against minimal Android stubs in `watch-app/test/stubs/` using `javac --release 8 -encoding UTF-8` and require only a JDK (no Android SDK or `android.jar`).

### Linux / macOS

```bash
./watch-app/test.sh
```

### Windows (PowerShell)

```powershell
powershell -ExecutionPolicy Bypass -File watch-app/test.ps1
```

Both scripts clean `watch-app/build/test-classes`, compile the stubs, `Mode.java`, `Protocol.java`, `AudioBridgeService.java`, and test classes, and run `com.nomi.watchmic.BatteryPercentTest` and `com.nomi.watchmic.AudioBridgeServiceTeardownTest` in strict mode.
