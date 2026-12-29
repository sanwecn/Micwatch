# AGENTS.md

Repository-wide conventions and local verification commands for contributors and coding agents working on `sanwecn/Micwatch`. Every command below matches `.github/workflows/lint.yml` and must exit with code `0` before pushing or opening a pull request.

## Repository Standards

- **Line endings & encoding**: All tracked text files must use UTF-8 encoding, LF (`\n`) line endings, a single trailing newline, and no trailing whitespace (enforced by `.gitattributes`, `.editorconfig`, and `pre-commit`).
- **Python (`pc-companion/`)**: Configured in `pyproject.toml` (Python 3.10+, Ruff lint + format). Preserve Windows audio device probing and tray UI shutdown fallback behavior when editing exception handlers.
- **C++20 (`pc-companion-native/`)**: Configured in `.clang-format` and checked with `cppcheck`. Do not weaken `-std=c++20`, `-Wall`, or `-Wextra` in `pc-companion-native/build.ps1`.
- **Android Watch App (`watch-app/`)**: Compiled with Java 8 (`javac --release 8 -encoding UTF-8`). Do not weaken compilation flags in `watch-app/build.ps1`.
- **Strict checks**: Never mask lint or static analysis failures with `|| true`, `continue-on-error`, or blanket rule suppressions.

## Setup

Install the required local tools:

```bash
# Python lint & pre-commit tools
python3 -m pip install --upgrade pre-commit ruff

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

# 2. Run all pre-commit hooks (file hygiene, Ruff, clang-format, cppcheck)
pre-commit run --all-files

# 3. Python lint and formatting checks
ruff check pc-companion/
ruff format --check pc-companion/

# 4. C++20 formatting check
clang-format --dry-run --Werror pc-companion-native/src/*.cpp pc-companion-native/src/*.hpp pc-companion-native/tests/*.cpp

# 5. C++20 static analysis
cppcheck --enable=warning,style,performance,portability --std=c++20 --error-exitcode=1 pc-companion-native/src/
```
