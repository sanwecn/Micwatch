<p align="center">
  <img src="docs/images/hero-banner.jpg" alt="Micwatch Hero Banner" width="100%" />
</p>

<h1 align="center">Micwatch</h1>

<p align="center">
  <a href="README.md">简体中文</a> | <strong>English</strong>
</p>

<p align="center">
  <strong>Turn a Wear OS / Mi Watch into a quad-mode ultra-low-latency Windows microphone & dual-skin desk companion (NOMI / Bloub Cloud)</strong>
</p>

<p align="center">
  <a href="https://github.com/sanwecn/Micwatch/releases/latest">
    <img src="https://img.shields.io/badge/Version-v1.8.1%20(APK%20%2B%20EXE)-111827?style=flat-square&logo=github" alt="Latest Release v1.8.1" />
  </a>
  <img src="https://img.shields.io/badge/PC%20Companion-Native%20C%2B%2B20-0f172a?style=flat-square" alt="Native C++20" />
  <img src="https://img.shields.io/badge/Wear%20OS-NOMI%20%26%20Bloub%20Cloud-1f87fc?style=flat-square" alt="Wear OS Dual Skins" />
  <img src="https://img.shields.io/badge/License-MIT-334155?style=flat-square" alt="MIT License" />
</p>

---

## Real-Device Preview

<table>
  <tr>
    <td align="center" width="28%">
      <img src="docs/images/watch-cloud.png" alt="Mi Watch Bloub Cloud Skin" width="210" /><br />
      <sub><strong>Bloub Cloud Skin (368×448)</strong><br />Inspired by <a href="https://github.com/meowsora/bloub">meowsora/bloub</a>: deep blue cloud <code>#1F87FC</code> + 3D tangent-plane eyes + soft squash-and-stretch breathing</sub>
    </td>
    <td align="center" width="28%">
      <img src="docs/images/watch-nomi.png" alt="Mi Watch Restrained NOMI Companion" width="210" /><br />
      <sub><strong>NOMI Skin (368×448)</strong><br />Pure black borderless monochrome companion with subtle acoustic halo above ambient noise floor</sub>
    </td>
    <td align="center" width="44%">
      <img src="docs/images/pc-companion.png" alt="Native C++20 PC Companion" width="360" /><br />
      <sub><strong>Native C++20 Windows Companion (Single EXE)</strong><br />PerMonitorV2 dark GDI+ UI · Bilingual EN/ZH · AES-256-GCM Wi-Fi · RNNoise AI denoiser · Zero-wakeup tray</sub>
    </td>
  </tr>
</table>

---

## Quick Start (Prebuilt Release — v1.8.1)

Download `NomiWatchMic.exe` and `NomiWatchMic.apk` (with `SHA256SUMS.txt`) from **[GitHub Releases](https://github.com/sanwecn/Micwatch/releases/latest)**.

> **Upgrading to v1.8.1**: Update both the watch APK and Windows EXE together so sensor sync, desk alerts, Barometer Door Sentinel, and USB Room EQ calibration stay in sync.

### 1. Windows Prerequisites

1. **VB-Cable Virtual Audio Device (Required)**: Install [VB-Cable](https://vb-audio.com/Cable/) (extract and run `VBCABLE_Setup_x64.exe` as Administrator). Micwatch routes your watch microphone to **`CABLE Output (VB-Audio Virtual Cable)`**, which you can select as the microphone in Discord, Teams, Zoom, OBS, or voice apps. If VB-Cable is missing, `NomiWatchMic.exe` pauses speaker output to prevent feedback and shows a one-click setup banner.
2. **Android Platform-Tools / `adb.exe` (For USB mode & one-click APK install)**: Install [Android Platform-Tools](https://developer.android.com/tools/releases/platform-tools) or run `winget install Google.PlatformTools`. Wi-Fi 6-digit pairing and Bluetooth modes do not require ADB once the APK is installed.

### 2. Install on Your Wear OS Watch

- **One-click via PC Companion**: Place `NomiWatchMic.apk` next to `NomiWatchMic.exe`, dock your watch via USB with ADB debugging enabled, and click **Install Watch App** in the top banner. This installs the APK, grants `RECORD_AUDIO`, and launches the app.
- **Manual ADB install**:
  ```powershell
  adb install -r NomiWatchMic.apk
  adb shell pm grant com.nomi.watchmic android.permission.RECORD_AUDIO
  ```

### 3. Connect & Pair

- **USB Wired (48 kHz · 10 ms frames)**: Dock the watch on USB and launch Micwatch. It connects automatically over an authenticated abstract socket (`localabstract:nomi_watchmic_usb` with `SO_PEERCRED` UID verification) and automatically syncs a 256-bit Wi-Fi pairing key for future wireless use.
- **Wi-Fi (16 kHz Duplex or Mic-Only · AES-256-GCM)**:
  - If you already connected over USB once, simply select **Wi-Fi** or **Wi-Fi Mic** on the watch.
  - Otherwise, switch the PC companion to **Wi-Fi** to view the 6-digit pairing code and enter the same 6 digits on the watch keypad. Both sides display a verifiable 8-character pairing fingerprint (short ID) so you can confirm they match or unpair independently from the Mode Picker.
  - In the prebuilt **v1.8.1** release (`e203f58`), a Wi-Fi key mismatch shows a status banner on the watch face (unpair/re-pair from the Mode Picker if needed). On the **`main` branch** (unreleased), mismatch handling is upgraded to an interactive, non-destructive **Re-pair** recovery screen that shows the watch's current short pairing ID and keeps the existing pairing intact until a valid new 6-digit code is committed.
- **Bluetooth (Offline Mic-Only)**: Pair your watch with Windows Bluetooth, then select **Bluetooth** on both sides.

---

## Core Features

### 1. Four Connection Modes
- **USB Wired (48 kHz · 10 ms)**: Ultra-low latency, zero `adb.exe` polling subprocesses (direct ADB server `127.0.0.1:5037` event tracking), charges while streaming, and auto-syncs the Wi-Fi key.
- **Wi-Fi Duplex (16 kHz 2-way talk)**: Encrypted per-packet AES-256-GCM + HKDF-SHA256 with 64-packet anti-replay protection. Streams watch mic to Windows and plays Windows audio back to the watch speaker with built-in echo control.
- **Wi-Fi Mic-Only (16 kHz battery saver)**: Disables watch speaker output and PC WASAPI Loopback capture for lower battery usage and uninterrupted voice when using desk speakers or headphones.
- **Bluetooth SPP (Offline Mic-Only)**: Direct Classic Bluetooth RFCOMM link with cached-channel fast reconnect and concurrent non-blocking probing.

### 2. Dual Skins & Bilingual Watch UI
- **NOMI** and **Bloub Cloud** skins with round and square Wear OS display support, adaptive low frame rates while idle, and automatic SurfaceView self-healing.
- **Full English & Simplified Chinese UI** (`WatchStrings` on watch, `i18n.hpp` on PC) with automatic OS locale detection and instant in-app switching (`Auto / English / 中文`).
- **Structured Error Recovery (`RecoveryOverlayView`)**: Actionable on-watch recovery for permanent mic permission denial, Bluetooth off/unavailable, and audio/network failures. *(Enhanced on `main`, unreleased)*: first-time mic permission retry, Bluetooth permission error recovery, manual settings guidance when a watch ROM lacks system settings intents, and non-destructive Wi-Fi mismatch re-pairing with verifiable short pairing ID display.

### 3. Watch Lab & Audio Enhancements
- **Optional Embedded RNNoise AI Denoiser**: Static C99 RNNoise built into `NomiWatchMic.exe` (default Off for 0 ms extra latency; switchable to RNNoise AI or classic noise gate).
- **Room EQ Calibration (USB)**: Measures watch speaker/mic response over USB with a live progress overlay on the watch.
- **Barometer Door Sentinel & Custom Alert Music**: Uses the watch barometer to detect door-open pressure pulses, triggers a flashing alert screen with vibration and optional custom alert audio (uploaded via USB, up to 20 MiB; MP3/M4A/AAC/WAV/OGG/FLAC).
- **Presence Wake & Desk Alerts**: Ambient light presence wake and customizable desk alerts pushed from Windows to the watch face.

### 4. Watch Controls & Anti-Accidental-Touch
- **Single tap**: Ignored on the active face (prevents accidental triggers while worn or docked).
- **Double tap / Side stem button**: Mute / unmute with distinct haptic feedback and top pill confirmation.
- **Long press (~0.7s)**: Return to the Mode Picker (switch skins, modes, keep-screen-on, language, sensors pause, or Wi-Fi pairing).
- **Rotary crown**: Navigates the Mode Picker, Wi-Fi pairing keypad, and recovery buttons; adjusts speaker volume in Wi-Fi Duplex mode or mic gain in all other modes.

---

## Repository Layout

```text
Micwatch/
├── .github/workflows/          # Multi-OS CI (Linux/Windows tests + APK/EXE), Lint/Cppcheck, signed Releases
├── docs/images/                # Hero banner and real-device screenshots
├── AGENTS.md                   # Exact local build, test, and guardrail instructions
├── watch-app/                  # Zero-dependency Wear OS / Android (API 26+) Java app (main branch)
│   ├── src/com/nomi/watchmic/  # MainActivity, AudioBridgeService, WifiCrypto, WifiKeyStore, WatchStrings,
│   │                           # NomiFaceView, BloubCloudRenderer, ModePickerView, WifiPairingView,
│   │                           # RecoveryOverlayView, CalibrationOverlayView, DoorAlertActivity, sensors
│   ├── test/                   # 27 standalone JVM test suites (no Android SDK required)
│   ├── test.sh / test.ps1      # Cross-platform watch-app JVM test runner (driven by test/test-manifest.txt)
│   └── build.ps1               # Command-line APK build & signing script
├── pc-companion-native/        # Native C++20 Windows companion (single-file .exe, main branch)
│   ├── src/                    # GDI+ UI, transports, AES-256-GCM crypto, WASAPI, DSP, RNNoise, Room EQ, Watch Lab, i18n
│   ├── tests/                  # 29 portable C++20 unit test suites
│   ├── test.sh / test.ps1      # Cross-platform native C++20 test runner
│   └── build.ps1               # LLVM-MinGW clang++ LTO static build script
└── scripts/                    # Protocol parity check, version sync check, telemetry & desk alert scripts
```

---

## Building & Testing from Source

### Watch App Unit Tests (No Android SDK Required)
```bash
# Linux / macOS
./watch-app/test.sh

# Windows PowerShell
powershell -ExecutionPolicy Bypass -File watch-app/test.ps1
```

### Native C++20 Unit Tests
```bash
# Linux / macOS (g++)
./pc-companion-native/test.sh

# Windows PowerShell (LLVM-MinGW UCRT)
powershell -ExecutionPolicy Bypass -File pc-companion-native/test.ps1
```

### Build Watch APK & Windows EXE (Windows)
```powershell
# Watch APK (requires JDK 17+ and Android SDK android-28 + build-tools 34.0.0)
powershell -ExecutionPolicy Bypass -File watch-app/build.ps1

# Windows PC Companion (requires LLVM-MinGW UCRT: winget install MartinStorsjo.LLVM-MinGW.UCRT)
powershell -ExecutionPolicy Bypass -File pc-companion-native/build.ps1
.\pc-companion-native\dist\NomiWatchMic.exe
```

---

## USB Stability Tips

- **Prefer native USB 2.0 ports**: Some USB 3.1/3.2 host controllers have power-limiting or transaction issues with older Wear OS magnetic USB 2.0 docks. Switch to a native USB 2.0 port or powered USB 2.0 hub if you see frequent disconnects.
- **Disable Windows USB Selective Suspend** to prevent drops during long idle sessions:
  ```powershell
  powercfg /SETACVALUEINDEX SCHEME_CURRENT 2a737441-1930-4402-8d77-b2bebba308a3 48e6b7a6-50f5-4782-a5d4-53bb8f07e226 0
  powercfg /SETDCVALUEINDEX SCHEME_CURRENT 2a737441-1930-4402-8d77-b2bebba308a3 48e6b7a6-50f5-4782-a5d4-53bb8f07e226 0
  powercfg /SETACTIVE SCHEME_CURRENT
  ```
- **Clean dock contacts**: Keep the 4 magnetic pogo pins on both the watch back and charging puck clean and aligned.

---

## Credits & License

- **Bloub Cloud skin inspiration**: [meowsora/bloub](https://github.com/meowsora/bloub) (MIT License)
- **Embedded PC AI noise suppression**: [Xiph.Org RNNoise](https://github.com/xiph/rnnoise) (BSD-3-Clause License; see `pc-companion-native/third_party/rnnoise/COPYING`)
- **License**: **MIT License**
