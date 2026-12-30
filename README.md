<p align="center">
  <img src="docs/images/hero-banner.jpg" alt="Micwatch Hero Banner" width="100%" />
</p>

<h1 align="center">Micwatch</h1>

<p align="center">
  <strong>Turn a Mi Watch / Wear OS smartwatch into an ultra-low-latency 4-mode Windows microphone &amp; dual-skin desk companion (NOMI / Bloub Cloud)</strong>
</p>

<p align="center">
  <a href="https://github.com/sanwecn/Micwatch/releases/latest">
    <img src="https://img.shields.io/github/v/release/sanwecn/Micwatch?style=flat-square&logo=github&label=Release&color=111827" alt="Latest Release" />
  </a>
  <img src="https://img.shields.io/badge/PC%20Companion-Native%20C%2B%2B20-0f172a?style=flat-square" alt="Native C++20 PC Companion" />
  <img src="https://img.shields.io/badge/Wear%20OS-NOMI%20%26%20Bloub%20Cloud-1f87fc?style=flat-square" alt="Wear OS Dual Skins" />
  <img src="https://img.shields.io/badge/Coding%20by-Antigravity-000000?style=flat-square&logo=google" alt="Coding by Antigravity" />
  <img src="https://img.shields.io/badge/License-MIT-334155?style=flat-square" alt="MIT License" />
</p>

<p align="center">
  <strong>English</strong> | <a href="README.zh-CN.md">简体中文</a>
</p>

---

## Hardware & UI Preview

<table>
  <tr>
    <td align="center" width="28%">
      <img src="docs/images/watch-cloud.png" alt="Mi Watch Bloub Cloud Skin" width="210" /><br />
      <sub><strong>Bloub Cloud Skin (368×448 AMOLED)</strong><br />Inspired by <a href="https://github.com/meowsora/bloub">meowsora/bloub</a> <code>cloud</code> contour: deep blue <code>#1F87FC</code> + 3D tangent-plane eyes + squash-and-stretch breathing &amp; pickup halo</sub>
    </td>
    <td align="center" width="28%">
      <img src="docs/images/watch-nomi.png" alt="Mi Watch Restrained NOMI Companion" width="210" /><br />
      <sub><strong>Classic NOMI Skin (368×448 AMOLED)</strong><br />Pure-black frameless monochrome companion: calm when idle, revealing a subtle reactive edge halo only when real audio rises above the noise floor</sub>
    </td>
    <td align="center" width="44%">
      <img src="docs/images/pc-companion.png" alt="Native C++20 PC Companion" width="360" /><br />
      <sub><strong>Native C++20 Windows Companion (Single-File EXE)</strong><br />PerMonitorV2 dark GDI+ panel · 4-mode adaptive layout · <code>IMMNotificationClient</code> hotplug · Wi-Fi AES-256-GCM · Watch Lab sensors &amp; EQ · zero-wake tray/minimized idle</sub>
    </td>
  </tr>
</table>

---

## Quick Download (Prebuilt Release)

Download the latest prebuilt Windows executable and Wear OS APK (verified with `SHA256SUMS.txt` and SLSA provenance) from **[GitHub Releases (Latest)](https://github.com/sanwecn/Micwatch/releases/latest)**, or build from source using the instructions below.

> **Encrypted Transport & Wi-Fi Pairing (v1.7.0+)**: The USB bridge uses an abstract local socket (`localabstract:nomi_watchmic_usb`) with `SO_PEERCRED` UID authentication, and Wi-Fi UDP uses mutual authentication + HKDF-SHA256 + per-packet AES-256-GCM encryption. **Keep the watch APK and Windows companion updated together.** Before using Wi-Fi mode for the first time, pair your 256-bit Wi-Fi key using either method (both apps let you inspect the key fingerprint, rotate keys, or unpair):
> 1. **ADB-Free 6-Digit Pairing Code**: Switch the Windows companion to Wi-Fi mode to view or enter a 6-digit code, then enter the same code on the watch's Wi-Fi pairing keypad. Both sides derive the matching 256-bit key locally via PBKDF2-HMAC-SHA256 and connect over LAN immediately.
> 2. **One-Time USB Auto-Sync**: Dock the watch over USB once to automatically sync a random 256-bit Wi-Fi key over the authenticated USB channel—no manual code entry needed afterward.

- **`NomiWatchMic.exe`**: Standalone native C++20 Windows executable—no Python or external runtime required. Supports `--minimized` silent tray launch, `--alert` CLI desk notifications, PerMonitorV2 high-DPI dark/High Contrast UI, Auto/English/Chinese language switching, WASAPI hotplug, VB-Cable Quick Fix, Global Mute Hotkey, Room Auto-EQ, Presence Display Wake, Barometer Door Sentinel, live hardware sensor telemetry, Wi-Fi AES-256-GCM encryption with DPAPI key storage, RNNoise AI denoising, local speaker monitor, feedback-loop guard, and one-click diagnostic export.
- **`NomiWatchMic.apk`**: Standalone Mi Watch / Wear OS (API 26+) watch app featuring **NOMI** and **Bloub Cloud** dual skins, square/round watch face adaptation, Auto/English/Chinese localization, ambient-light presence detection, barometric door-pulse detection, acoustic Room Auto-EQ sweep playback, gesture hints and recovery overlay, USB abstract-socket UID auth, Wi-Fi AES-256-GCM encryption with Android Keystore storage, wireless power gating, and a leak-free keep-screen-on policy. Place `NomiWatchMic.apk` next to `NomiWatchMic.exe` (or browse to it), connect the watch via USB dock, and click **Install Watch App** in the top setup banner for one-click install, `RECORD_AUDIO` permission grant, and launch—or install manually with `adb install -r NomiWatchMic.apk`.

### First-Run Prerequisites (Windows)
- **VB-Cable Virtual Audio Driver (Required)**: Download and install the free [VB-Cable](https://vb-audio.com/Cable/) (extract and run `VBCABLE_Setup_x64.exe` as Administrator) so Micwatch can route watch audio cleanly into the system virtual microphone **`CABLE Output (VB-Audio Virtual Cable)`**. If VB-Cable is missing, muted, or disabled, `NomiWatchMic.exe` automatically pauses speaker output to prevent feedback loops and surfaces a guided setup banner with **Quick Fix** and re-check actions.
- **Android Platform-Tools / `adb.exe` (Only for USB mode, USB key auto-sync, and APK install)**: Install [Android Platform-Tools](https://developer.android.com/tools/releases/platform-tools) (or run `winget install Google.PlatformTools`) if you plan to use USB wired mode, USB Wi-Fi key sync, or ADB APK installation. Wi-Fi mode (via 6-digit pairing code) and Bluetooth mode do not require ADB.

---

## System Architecture

```mermaid
flowchart LR
    subgraph Watch["Mi Watch · Wear OS (368×448 AMOLED)"]
        MIC["MEMS Mic (URGENT_AUDIO)<br/>80Hz HPF + Single-Pass AGC + Battery Cache"]
        SPK["Watch Speaker (Low-Latency AudioTrack)<br/>16kHz UDP Reorder Drop + 0.6s EQ Sweep"]
        SENS["Sensors &amp; Dual Skins (NOMI / Bloub Cloud)<br/>Ambient Light Wake · Barometer Door · Desk Alerts"]
    end

    subgraph Link["4-Mode Zero-Overhead Secure Links"]
        USB["USB 48kHz · 10ms<br/>localabstract:nomi_watchmic_usb (UID Auth · 0 Subprocesses)"]
        WIFI["Wi-Fi 16kHz Duplex / Mic-Only<br/>UDP AES-256-GCM + HKDF-SHA256 + DTX Heartbeat"]
        BT["Bluetooth SPP Mic-Only<br/>Non-Blocking Concurrent Probe + Channel Cache"]
    end

    subgraph PC["Windows Native C++20 Companion"]
        DSP["Lock-Free Ring Buffer + ±0.15% PI Resampler<br/>4-Band Room Auto-EQ · Optional RNNoise · Global Mute"]
        WASAPI["Event-Driven Pro Audio WASAPI<br/>(Loopback Enabled Only in Wi-Fi Duplex)"]
        VBC["VB-Cable Virtual Mic (CABLE Output)<br/>Quick Fix · Named Pipe Desk Alerts · Telemetry Strip"]
    end

    MIC --> USB & WIFI & BT
    MIC -. "Pre-AGC Smooth Energy" .-> SENS
    SENS -. "Light / Barometer / Battery" .-> USB & WIFI & BT
    USB & WIFI & BT --> DSP --> WASAPI --> VBC
    WASAPI -- "Wi-Fi Duplex Downlink Only" --> WIFI --> SPK
    SPK -. "Downlink Energy" .-> SENS
```

---

## Core Features

### 1. Four Connection Modes
- **USB Microphone (48 kHz · 10 ms frames · Ultra-Low Latency)**: Dock the watch on its USB cradle and open the app to connect automatically. The PC companion talks directly to the ADB server on `127.0.0.1:5037` (`host:track-devices` push events + `localabstract:nomi_watchmic_usb` audio stream), while the watch enforces `SO_PEERCRED` peer UID verification (allowing only `adbd`). **Zero `adb.exe` polling subprocesses**, no `adb forward`, all-day desk use while charging, and automatic 256-bit Wi-Fi key sync on first dock.
- **Wi-Fi Necklace Mode (16 kHz Duplex Listen + Talk · AES-256-GCM)**: LAN v2 mutual HMAC discovery + remembered watch IP unicast (broadcasts stop immediately after lock-on). Each session derives independent directional keys and 4-byte nonce salts via HKDF-SHA256 with per-packet AES-256-GCM and a 64-packet sliding anti-replay window. Watch mic audio feeds the Windows virtual microphone while Windows WASAPI Loopback + **7-tap half-band anti-aliasing FIR** + lock-free SPSC downlink queue stream PC audio back to the watch speaker, protected by **dual-side echo interlock**.
- **Wi-Fi Mic-Only Mode (16 kHz Wireless Capture · AES-256-GCM)**: Ideal when your desk already has speakers or headphones and you only want a wireless mic. The watch never opens `AudioTrack` or disables your voice via echo interlock; the PC companion recognizes `FLAG_DUPLEX=0` (or manual **Wi-Fi Mic-Only** selection), completely shuts down WASAPI Loopback capture, and keeps the link alive with lightweight 31-byte authenticated DTX heartbeats every 1.2 s.
- **Bluetooth Mic-Only Mode (Offline / No LAN)**: Classic Bluetooth SPP (RFCOMM) direct link to Windows Bluetooth using **cached RFCOMM channel priority + native Windows SDP (`WSALookupServiceBeginW(NS_BTH)`) + 4-way non-blocking concurrent fallback probing**, delivering fast reconnects and `< 200 ms` cancellation on mode switch or exit.

### 2. Dual Desk-Companion Skins (NOMI & Bloub Cloud)
- **Classic NOMI Skin**: Pure-black frameless ice-white monochrome expressions (idle smile, blink, curious, yawn, connect wave, mute shush, and desk-alert reactions). Visual energy is derived from **pre-AGC `rawRms` minus an adaptive noise floor**, illuminating a delicate ~2.5 px monochrome edge halo only when real voice rises above ambient noise.
- **Bloub Cloud Skin**: Built from [meowsora/bloub](https://github.com/meowsora/bloub) (MIT) `cloud` 64-segment cubic Bézier contour and dark-theme blue `#1F87FC`, complete with 3D tangent-plane eye projection, `PorterDuff.Mode.ADD` transitions, mute mic badge, and soft `squash & stretch` physics.
- **One-Tap Switching & Full Watch-Face Support**: Adapts cleanly to square (368×448) and round/chin Wear OS faces. Long-press the screen to return to the mode picker, tap the top-right skin pill (or rotate the crown to cycle skin, modes, keep-screen-on, language, and Wi-Fi key controls) to switch instantly with persistent preferences.

### 3. Smart Desk, Audio & Usability Capabilities (v1.7+)
- **Presence Display Wake** (`presence_wake.hpp` & `PresenceLightDetector.java`): Uses the desk-mounted watch's ambient light sensor to detect sudden illumination drops (approaching the desk / hovering a hand over the watch) or rises (turning on a room lamp) while ignoring slow daylight drift. Wakes the Windows monitor only when the display is confirmed **Off**, guarded by a 6 s post-display-off cooldown and 5 s post-wake refractory cooldown so turning the monitor off never triggers a self-wake loop.
- **Barometer Door Sentinel** (`door_sentinel.hpp` & `BarometerDoorDetector.java`): Monitors the watch's barometric pressure sensor (25 Hz, 0.01 Pa resolution) for indoor room door open/close Helmholtz pressure pulses (typically 3–15 Pa over 0.15–1.5 s) while rejecting slow weather/HVAC drift. Configurable from the tray **Watch Lab** menu to trigger **Notify Only**, **Media Play/Pause**, or **Boss Key (`Win+D` minimize all)** alongside an on-watch alert banner and haptic pulse.
- **Room Auto-EQ** (`room_eq.hpp`): A zero-allocation 4-band parametric desk EQ (350 Hz, 1 kHz, 2.8 kHz, 6.5 kHz, ±6 dB) with one-click acoustic calibration from the tray **Watch Lab** menu. Plays a 0.6 s log-sine sweep (250 Hz → 12 kHz) through the watch speaker over USB, measures desk/wall reflections, and synthesizes a damped zero-mean inverse EQ curve persisted in `config.ini`.
- **Global Mute Hotkey**: Register a system-wide Windows mute/unmute shortcut directly in the PC companion (requires a modifier such as `Ctrl`/`Alt`/`Shift`/`Win` or function keys `F1–F12`), with automatic conflict detection, **Apply** / **Clear** controls, and `config.ini` persistence.
- **VB-Cable Quick Fix** (`setup_logic.hpp`): Continuously inspects VB-Cable playback (`CABLE Input`) and recording (`CABLE Output`) health—detecting missing drivers, disabled endpoints, or muted/low-volume states—and offers a one-click **Quick Fix** button to unmute and restore gain or jump directly to Windows Sound Settings.
- **Live Sensor Telemetry** (`telemetry.hpp`): Displays a real-time hardware telemetry strip in the PC companion showing watch ambient light (lux), barometer `ΔP`, Room Auto-EQ status, battery percentage, and dropped-frame counters. Optionally exports PII-free rolling operational telemetry snapshots to `%APPDATA%\NomiWatchMic\telemetry\latest_snapshot.json` (with helper script `scripts/push-telemetry-to-stitch.mjs`).
- **Auto, English & Chinese UI Language Switching** (`i18n.hpp` & `WatchStrings.java`): Both the Windows PC companion and Wear OS watch app automatically detect the OS UI language / locale and support instant manual switching between **Auto**, **English**, and **简体中文**, persisted across restarts.

### 4. First-Principles Performance & Security Engineering
- **Native C++20 PC Companion (`pc-companion-native/`)**:
  - Single statically compiled `.exe` with zero Python/NumPy/Pillow/Tk dependencies and sub-200 ms cold start; enables `SetSearchPathMode` and `System32`-only DLL loading at startup, plus trusted-path `adb.exe` resolution.
  - **Secure Persistence & Hotplug**: Atomic single-pass `config.ini` persistence in `%APPDATA%\NomiWatchMic\`, Windows **DPAPI**-encrypted 256-bit Wi-Fi PSK in `wifi_psk.bin`, `IMMNotificationClient` audio hotplug, anti-feedback guard, local speaker monitor, and one-click 256-entry ring-buffer diagnostic export.
  - **Built-In Optional AI Denoising (RNNoise)**: Statically embeds BSD-3-Clause C99 RNNoise with no external DLLs. Defaults to **Off (Raw Voice · 0 ms added latency)** to preserve USB 10 ms latency; switchable on the fly to **AI Denoise (RNNoise · +10 ms)** or **Noise Gate (Legacy · 0 ms)**.
  - **Event-Driven Pro Audio WASAPI + SPSC Downlink**: Both render and Wi-Fi Duplex loopback threads run under `Pro Audio` MMCSS with **±0.15% PI crystal-drift resampling** and **7-tap half-band anti-aliasing FIR**; loopback releases its WASAPI buffer immediately and hands frames off via a lock-free SPSC `WifiDownlinkQueue<16>`.
  - **Zero-Wake Idle Threading & Background Control Queue**: ADB, USB, Bluetooth, Wi-Fi, and monitor threads block on OS events/condition variables (`WSAEventSelect` / `WaitForSingleObject` / `condition_variable`); UI timers stop completely when minimized or hidden to tray (**0 Hz idle wakeups**); slow COM/device operations run on a dedicated MTA `ControlWorker`.
- **Wear OS Watch App (`watch-app/`)**:
  - **Real-Time Audio Priority & Low-Latency Output**: Capture/playback threads run at `THREAD_PRIORITY_URGENT_AUDIO` (nice `-19`), lock-free `WifiPeerSnapshot` removes hot-path lock contention, and Wi-Fi duplex playback uses `AudioTrack.Builder` + `PERFORMANCE_MODE_LOW_LATENCY` with automatic fallback.
  - **Hardened USB & Wi-Fi Security**: `localabstract:nomi_watchmic_usb` with `SO_PEERCRED` UID enforcement (`adbd` only), Android Keystore AES-256-GCM PSK wrapping (with Wear OS 9 Keymaster recovery fallback), v2 mutual HMAC handshake, HKDF-SHA256 session keys, and 64-packet anti-replay window.
  - **Power Gating & Structured Recovery**: Releases audio hardware and `WifiLock` while disconnected, uses exponential backoff, provides `BridgeError` + `RecoveryOverlayView` recovery flows, and sets `FLAG_KEEP_SCREEN_ON` once in `onCreate()` to avoid Wear OS 9 SurfaceFlinger BufferQueue leaks.
  - **Adaptive Frame Rate & Thermal Care**: Precomputed 81-point superellipse LUT and cached cloud `Path`; drops frame rate when idle/muted and pauses rendering in `onPause`/`onStop` with a millisecond-level `SurfaceView` self-healing watchdog.

### 5. Real-Device Benchmarks (Windows 11 + Mi Watch Wear 3100)

| Metric | Legacy (Python + PyInstaller) | v1.7+ (Native C++20 + Hardened APK) | Improvement |
| :--- | :--- | :--- | :--- |
| PC Companion Executable Size | 29.9 MB | **Single static native `.exe` (< 1 MB)** | **~30×–50× smaller** |
| PC Companion Cold Start (Tray Ready) | ~2,500–3,500 ms | **< 200 ms** | **~15×–20× faster** |
| PC Tray / Minimized Idle Wakeups | 14.3 Hz UI + ~60 Hz polling | **0 Hz UI / 0 Hz idle worker wakeups** | **Zero idle wakeups** |
| `adb.exe` Polling Subprocesses | 2,400 / hour (every 1.5 s) | **0 (direct port 5037 push)** | **Eliminated** |
| USB Audio Transport & Auth | Plaintext TCP `19681` / 20 ms | **`localabstract` + `SO_PEERCRED` / 10 ms** | **Lower latency + UID auth** |
| Wi-Fi Transport Security | Plaintext UDP broadcast & PCM | **v2 Mutual Auth + HKDF + AES-256-GCM** | **End-to-end encrypted** |
| Muted / Echo-Interlock Traffic | 32–96 KB/s (50 pkt/s zeros) | **~23–90 B/s (DTX heartbeat)** | **> 500×–2,000× lower** |
| Watch Dock Charging Temperature | 34.0°C | **32.0°C** | **-2.0°C cooler** |

### 6. Desk-Companion & Lanyard Controls
- **Single Tap**: Ignored (prevents accidental clothing touches when worn on a lanyard)
- **Double Tap / Side Button**: Toggle mute / unmute (single linear-motor pulse for live mic, double pulse for muted, with top pill indicator)
- **Long Press (~0.7 s)**: Return to the mode picker (switch **NOMI / Bloub Cloud** skin, toggle Keep Screen On, switch UI language, or manage Wi-Fi pairing)
- **Rotating Crown**: Cycles through Skin → 4 Modes → Keep Screen On → Language → Wi-Fi Key on the picker screen; when connected, adjusts watch speaker volume in Wi-Fi Necklace mode or mic gain in all other modes (with haptic detents and a minimal right-edge HUD)

---

## Desk Alerts & CLI Automation

Send instant watch expressions, banners, and linear-motor haptic notifications from build scripts, CI tasks, or AI coding agents whenever `NomiWatchMic.exe` is running and connected to the watch.

### Startup & One-Shot CLI Flags (`NomiWatchMic.exe`)

- **Start silently in the system tray**:
  ```powershell
  .\NomiWatchMic.exe --minimized
  ```
- **Send a one-shot Desk Alert via the local named pipe** (`\\.\pipe\NomiWatchMic_Alert_v1`):
  ```powershell
  .\NomiWatchMic.exe --alert <success|error|info|door> "<text>"
  ```
  Examples:
  ```powershell
  .\NomiWatchMic.exe --alert success "Build OK"
  .\NomiWatchMic.exe --alert error "Unit tests failed"
  .\NomiWatchMic.exe --alert info "AI Agent Done"
  .\NomiWatchMic.exe --alert door "Room door opened"
  ```

### PowerShell Helper (`scripts/watch-alert.ps1`)

For lightweight scripting without invoking the GUI executable, `scripts/watch-alert.ps1` writes directly to `\\.\pipe\NomiWatchMic_Alert_v1` (`<kind>|<message>\n`, UTF-8):

```powershell
.\scripts\watch-alert.ps1 success "Build OK"
.\scripts\watch-alert.ps1 error "Unit tests failed"
.\scripts\watch-alert.ps1 info "AI Agent Done"
.\scripts\watch-alert.ps1 door "Front door pulse"
```

Supported alert kinds: `success`, `error`, `info`, and `door` (optional `-TimeoutMs 1500` parameter controls pipe connection timeout).

---

## Repository Structure

```text
Micwatch/
├── .github/workflows/                 # Multi-OS CI (Linux/Windows tests + APK/EXE), lint/cppcheck & signed Release pipeline
├── docs/images/                       # Hero banner and real-device watch dual-skin / PC companion screenshots
├── AGENTS.md                          # Local build, test verification commands & engineering guardrails
├── scripts/
│   ├── watch-alert.ps1                # PowerShell Desk Alerts helper over \\.\pipe\NomiWatchMic_Alert_v1
│   ├── push-telemetry-to-stitch.mjs   # Optional PII-free rolling telemetry snapshot uploader
│   └── push-telemetry-to-stitch.test.mjs # Node.js unit tests for the telemetry uploader
├── watch-app/                         # Zero-dependency Wear OS / Android (API 26+) Java watch app
│   ├── src/com/nomi/watchmic/
│   │   ├── MainActivity.java          # 4-mode lifecycle, skin/language/keep-screen-on prefs, USB detect, crown & haptics
│   │   ├── AudioBridgeService.java    # USB localabstract (UID auth) / Wi-Fi AES-256-GCM / BT SPP + DSP / power gating
│   │   ├── WifiCrypto.java            # v2 mutual handshake, HKDF-SHA256, per-packet AES-256-GCM & 64-packet anti-replay
│   │   ├── WifiKeyStore.java          # Android Keystore AES-256-GCM PSK wrapper (with Wear OS 9 recovery fallback)
│   │   ├── WifiPairingView.java       # On-watch 6-digit Wi-Fi pairing keypad UI
│   │   ├── NomiFaceView.java          # 368×448 & round dual-skin host, adaptive FPS, gesture pill & SurfaceView watchdog
│   │   ├── BloubCloudRenderer.java    # Bloub Cloud skin renderer (64-segment Bézier + 3D eyes + squash & stretch)
│   │   ├── ModePickerView.java        # Square/round mode picker, skin/language/keep-screen-on & Wi-Fi key management
│   │   ├── RecoveryOverlayView.java   # Structured permission/audio/network/Bluetooth error recovery overlay
│   │   ├── WatchOverlayView.java      # Shared watch overlay rendering helpers (banners, pills & HUD)
│   │   ├── PresenceLightDetector.java # Ambient-light presence detector (light drop/rise vs. slow drift)
│   │   ├── BarometerDoorDetector.java # Barometric pressure-pulse detector for indoor door open/close events
│   │   ├── WatchStrings.java          # Pure-Java Auto / English / Simplified Chinese localization
│   │   ├── MicGainDebouncer.java      # Crown mic-gain debounce & batched IPC/persistence helper
│   │   └── BridgeError.java / WatchPolicy.java / Skin.java / Mode.java / Protocol.java
│   ├── test/                          # Standalone SDK-free JVM unit test suites
│   ├── test.ps1 / test.sh             # Cross-platform watch unit test runners
│   └── build.ps1                      # Command-line APK compile, package & sign script (no Android Studio required)
└── pc-companion-native/               # Native C++20 Windows companion (single-file .exe)
    ├── src/
    │   ├── main.cpp                   # PerMonitorV2 dark/High Contrast GDI+ UI, Watch Lab tray menu, hotkeys & CLI entry
    │   ├── transports.hpp             # Direct ADB 5037 (localabstract) / WinUSB self-heal / Wi-Fi crypto / BT concurrent probe
    │   ├── wifi_crypto.hpp            # Windows CNG AES-256-GCM / HKDF / PBKDF2 / DPAPI & portable Linux test crypto
    │   ├── wifi_key_ops.hpp           # Wi-Fi key pairing, rotation, unpair & mismatch state transitions
    │   ├── wifi_downlink.hpp          # Lock-free SPSC downlink audio queue decoupling WASAPI Loopback callbacks
    │   ├── transport_helpers.hpp      # 15s subnet broadcast cache, exponential backoff & 4-way non-blocking probes
    │   ├── control_worker.hpp         # COM MTA serialized background control & device-enumeration queue
    │   ├── idle_wait_policy.hpp       # Zero-wake OS event/condition-variable thread wait policy
    │   ├── wasapi_audio.hpp           # Dual event-driven Pro Audio WASAPI render, loopback & hotplug listener
    │   ├── dsp.hpp                    # Lock-free ring buffer, PI crystal-drift resampler & 7-tap anti-aliasing FIR
    │   ├── rnnoise_denoiser.hpp       # Embedded C99 RNNoise neural denoiser wrapper
    │   ├── room_eq.hpp                # 4-band desk parametric EQ & 0.6s log-sine acoustic sweep calibrator
    │   ├── presence_wake.hpp          # Ambient-light display wake policy with display-off & post-wake cooldown guards
    │   ├── door_sentinel.hpp          # Barometer door-pulse policy & PC actions (Notify / Media Pause / Boss Key)
    │   ├── desk_alert.hpp             # Named pipe (\\.\pipe\NomiWatchMic_Alert_v1) server & --alert CLI client
    │   ├── telemetry.hpp              # Live sensor telemetry & PII-free rolling operational snapshot collector
    │   ├── i18n.hpp                   # Auto / English / Simplified Chinese PC UI localization table
    │   ├── theme_palette.hpp          # Dark mode & Windows High Contrast color palette resolver
    │   ├── config.hpp / adb_path.hpp / diagnostics.hpp / monitor_logic.hpp / setup_logic.hpp
    │   ├── ui_layout.hpp / ui_timer_policy.hpp / render_cache.hpp / alert_policy.hpp / protocol.hpp
    │   └── win32_text_file_utils.hpp / app.manifest / app.rc
    ├── tests/                         # Cross-platform C++20 unit test suites
    └── build.ps1                      # LLVM-MinGW clang++ LTO static single-file .exe build script
```

> Note: The archived legacy Python 3.12 companion remains available at git tag [`v1.3.0`](https://github.com/sanwecn/Micwatch/releases/tag/v1.3.0) (`git checkout v1.3.0`). Active development maintains only the native C++20 companion in `pc-companion-native/`.

---

## Build from Source

### 1. Verify Prerequisites (VB-Cable & ADB)
- **VB-Cable (Required for Virtual Mic)**: If not already installed, download and install [VB-Cable](https://vb-audio.com/Cable/) (extract and run `VBCABLE_Setup_x64.exe` as Administrator). Once installed, Discord, OBS, Teams, Zoom, games, WeChat, and AI voice tools can select **`CABLE Output (VB-Audio Virtual Cable)`** as a standard microphone.
- **Android Platform-Tools / `adb.exe` (Required for USB Mode & APK Install)**: Install [Android Platform-Tools](https://developer.android.com/tools/releases/platform-tools) or run `winget install Google.PlatformTools`.

### 2. Build & Install the Watch App APK
Prepare Android SDK `platforms/android-28` and `build-tools` (placed under `tools/android-sdk/`) along with JDK 17+ and ADB:

```powershell
powershell -ExecutionPolicy Bypass -File watch-app/build.ps1
```

Connect the watch on its USB dock and launch `NomiWatchMic.exe`. If `com.nomi.watchmic` is not yet installed, the top setup banner displays **Install Watch App**, which detects `NomiWatchMic.apk` in the same folder (or lets you pick an APK), installs it, grants `RECORD_AUDIO`, and launches the app automatically.

Manual ADB installation (optional):

```powershell
adb install -r watch-app/build/NomiWatchMic.apk
adb shell pm grant com.nomi.watchmic android.permission.RECORD_AUDIO
```

### 3. Build & Run the Native C++20 PC Companion
Install [LLVM-MinGW UCRT](https://github.com/mstorsjo/llvm-mingw) (`winget install MartinStorsjo.LLVM-MinGW.UCRT`) and build:

```powershell
powershell -ExecutionPolicy Bypass -File pc-companion-native/build.ps1
.\pc-companion-native\dist\NomiWatchMic.exe
```

---

## USB Stability Troubleshooting

- **Prefer a stable USB 2.0 port**: Some motherboard USB 3.1/3.2 ports have power-limiting or high-speed transaction quirks with older Wear OS USB 2.0 magnetic cradles (symptoms include periodic `Input/output error` / `LIBUSB_ERROR_PIPE` disconnects or low charging current). If you see frequent drops, **switch to a native USB 2.0 port or a powered USB 2.0 hub**.
- **Charge-only after replug / occasional `offline` state**: The PC companion includes a WinUSB bulk-pipe 256 KB drain + `CNXN` sync reset and an event-driven ADB self-healing watchdog that usually recovers within 2–3 seconds; you can also click **Refresh** in the bottom bar to force an immediate reset.
- **Disable Windows USB Selective Suspend** (recommended for all-day desk use and clean display-wake recovery):
  ```powershell
  powercfg /SETACVALUEINDEX SCHEME_CURRENT 2a737441-1930-4402-8d77-b2bebba308a3 48e6b7a6-50f5-4782-a5d4-53bb8f07e226 0
  powercfg /SETDCVALUEINDEX SCHEME_CURRENT 2a737441-1930-4402-8d77-b2bebba308a3 48e6b7a6-50f5-4782-a5d4-53bb8f07e226 0
  powercfg /SETACTIVE SCHEME_CURRENT
  ```
- **Magnetic cradle contacts**: Periodically wipe the 4 pogo-pin contacts on the watch back and magnetic charger (outer 2 pins carry power; inner 2 carry USB data) and make sure the watch seats flush.

---

## Credits & License

- **Coding by Antigravity**
- **Bloub Cloud skin inspiration & `cloud` contour reference**: [meowsora/bloub](https://github.com/meowsora/bloub) (MIT License)
- **Embedded PC real-time speech denoising**: [Xiph.Org RNNoise](https://github.com/xiph/rnnoise) (BSD-3-Clause License; see `pc-companion-native/third_party/rnnoise/COPYING`)
- Project License: **MIT License**
