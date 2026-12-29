# AGENTS.md

Guidance for contributors and coding agents working in `sanwecn/Micwatch`.

## Repository Layout

- `watch-app/` — Native Wear OS / Android (API 26+) Java watch app (`AndroidManifest.xml`, `src/`, `res/`, `test/`, `build.ps1`, `test.sh`, `test.ps1`).
- `pc-companion-native/` — Native C++20 Windows companion (`src/`, `build.ps1`).
- `.github/workflows/release.yml` — Automated tag-triggered release pipeline (`build-watch`, `build-pc`, `publish-release`).

## Local Build Commands

All local build commands match `.github/workflows/release.yml` and run on Windows PowerShell:

### Watch App APK (`watch-app/build/NomiWatchMic.apk`)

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
  > Never commit `*.keystore` or `*.jks` files; they are excluded by `.gitignore`.

### Native PC Companion (`pc-companion-native/dist/NomiWatchMic.exe`)

Requires LLVM-MinGW UCRT (`winget install --id MartinStorsjo.LLVM-MinGW.UCRT --exact`):

```powershell
powershell -ExecutionPolicy Bypass -File pc-companion-native/build.ps1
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

## Version Bumping

`watch-app/AndroidManifest.xml` is the single source of truth for the watch app version. `watch-app/build.ps1` reads both attributes directly from `watch-app/AndroidManifest.xml` at build time.

Before cutting a release:

1. Edit `watch-app/AndroidManifest.xml`:
   - Increment `android:versionCode` (integer, e.g. `4` -> `5`).
   - Update `android:versionName` (semantic version `X.Y.Z`, e.g. `1.4.0` -> `1.5.0`).
2. Commit the manifest change on `main`.

## Cutting a Release

Pushing a git tag matching `v*` triggers `.github/workflows/release.yml`, which validates that the tag equals `v<android:versionName>` in `watch-app/AndroidManifest.xml` before building or uploading artifacts.

Required GitHub Actions repository secrets:
- `ANDROID_KEYSTORE_BASE64` — Base64-encoded release keystore file
- `ANDROID_KEYSTORE_PASSWORD` — Keystore password
- `ANDROID_KEY_ALIAS` — Signing key alias
- `ANDROID_KEY_PASSWORD` — Signing key password

Create and push the release tag:

```bash
git tag -a vX.Y.Z -m "Release vX.Y.Z"
git push origin vX.Y.Z
```

The workflow runs `build-watch`, `build-pc`, and `publish-release` to publish a GitHub Release containing:
- `NomiWatchMic.exe`
- `NomiWatchMic.apk`
- `SHA256SUMS.txt`
- SLSA build provenance attestations (`actions/attest-build-provenance`) for all three assets

## Verifying Release Artifacts

```bash
sha256sum -c SHA256SUMS.txt
gh attestation verify NomiWatchMic.exe --repo sanwecn/Micwatch
gh attestation verify NomiWatchMic.apk --repo sanwecn/Micwatch
apksigner verify --verbose --print-certs NomiWatchMic.apk
```
