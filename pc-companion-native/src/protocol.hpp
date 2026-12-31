#pragma once

#include "i18n.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nomi {

constexpr const char* USB_SOCKET_NAME = "nomi_watchmic_usb";
constexpr uint16_t UDP_DISCOVERY_PORT = 19678;
constexpr uint16_t UDP_UPLINK_PORT = 19679;
constexpr uint16_t UDP_DOWNLINK_PORT = 19680;
constexpr uint16_t ADB_SERVER_PORT = 5037;

constexpr uint8_t MAGIC_0 = 0x4E; // 'N'
constexpr uint8_t MAGIC_1 = 0x4D; // 'M'

constexpr uint8_t TYPE_MIC_AUDIO = 0x01;
constexpr uint8_t TYPE_SPK_AUDIO = 0x02;
constexpr uint8_t TYPE_CTRL = 0x03;
constexpr uint8_t TYPE_HEARTBEAT = 0x04;
constexpr uint8_t TYPE_KEY_SYNC = 0x05;
constexpr uint8_t TYPE_TELEMETRY = 0x06;
constexpr uint8_t TYPE_PRESENCE_WAKE = 0x07;
constexpr uint8_t TYPE_DOOR_EVENT = 0x08;
constexpr uint8_t TYPE_DESK_ALERT = 0x09;
constexpr uint8_t TYPE_ACOUSTIC_CMD = 0x0A;
constexpr uint8_t TYPE_SENSOR_LIVE = 0x0B;

constexpr uint8_t PRESENCE_WAKE_VERSION = 0x01;
constexpr size_t PRESENCE_WAKE_PAYLOAD_LEN = 6;
constexpr uint8_t PRESENCE_REASON_LIGHT_DROP = 0x01;
constexpr uint8_t PRESENCE_REASON_LIGHT_RISE = 0x02;

constexpr uint8_t DOOR_EVENT_VERSION = 0x01;
constexpr size_t DOOR_EVENT_PAYLOAD_LEN = 8;
constexpr uint8_t DOOR_KIND_OPEN_DROP = 0x01;
constexpr uint8_t DOOR_KIND_CLOSE_RISE = 0x02;
constexpr uint8_t DOOR_KIND_SURGE = 0x03;

constexpr uint8_t DESK_ALERT_VERSION = 0x01;
constexpr size_t DESK_ALERT_HEADER_LEN = 3;
constexpr size_t DESK_ALERT_MAX_LABEL_BYTES = 64;
constexpr uint8_t DESK_ALERT_SUCCESS = 0x01;
constexpr uint8_t DESK_ALERT_ERROR = 0x02;
constexpr uint8_t DESK_ALERT_INFO = 0x03;
constexpr uint8_t DESK_ALERT_DOOR = 0x04;

constexpr uint8_t ACOUSTIC_CMD_VERSION = 0x01;
constexpr size_t ACOUSTIC_CMD_PAYLOAD_LEN = 4;
constexpr uint8_t ACOUSTIC_CMD_START_RIR_SWEEP = 0x01;
constexpr uint8_t ACOUSTIC_CMD_CANCEL_RIR_SWEEP = 0x02;
constexpr uint8_t ACOUSTIC_CMD_SET_DOOR_SENTINEL = 0x03;
constexpr uint8_t ACOUSTIC_CMD_SET_SENSOR_LIVE = 0x04;
constexpr uint8_t ACOUSTIC_CMD_SET_PRESENCE_WAKE = 0x05;

constexpr uint8_t DOOR_SENSITIVITY_MEDIUM = 0x00; // 3.2 Pa (default, wire-compatible with arg1=0)
constexpr uint8_t DOOR_SENSITIVITY_LOW = 0x01;    // 5.0 Pa
constexpr uint8_t DOOR_SENSITIVITY_HIGH = 0x02;   // 2.0 Pa

constexpr uint8_t ACOUSTIC_CANCEL_REASON_USER = 0x00;
constexpr uint8_t ACOUSTIC_CANCEL_REASON_MIC_MUTED = 0x01;
constexpr uint8_t ACOUSTIC_CANCEL_REASON_SPEAKER_MUTED = 0x02;
constexpr uint8_t ACOUSTIC_CANCEL_REASON_NOT_USB = 0x03;

constexpr uint8_t SENSOR_LIVE_VERSION = 0x01;
constexpr size_t SENSOR_LIVE_PAYLOAD_LEN = 12;
constexpr uint8_t SENSOR_LIVE_HAS_LIGHT = 0x01;
constexpr uint8_t SENSOR_LIVE_HAS_BARO = 0x02;
constexpr uint8_t SENSOR_LIVE_CAP_KNOWN = 0x04;
constexpr uint8_t SENSOR_LIVE_HW_HAS_LIGHT = 0x08;
constexpr uint8_t SENSOR_LIVE_HW_HAS_PRESSURE = 0x10;
constexpr uint8_t SENSOR_LIVE_PAUSED_ON_WATCH = 0x20;

constexpr uint8_t TELEMETRY_VERSION = 0x01;
constexpr size_t TELEMETRY_PAYLOAD_LEN = 24;
constexpr uint16_t MIN_COMPATIBLE_WATCH_VERSION_CODE = 8; // v1.8.0 extension protocol baseline
constexpr uint16_t EXPECTED_WATCH_VERSION_CODE = 9;       // v1.8.1 current companion target
constexpr uint8_t TELEMETRY_FLAG_MUTED = 0x01;
constexpr uint8_t TELEMETRY_FLAG_DUPLEX = 0x02;
constexpr uint8_t TELEMETRY_FLAG_LOW_LATENCY_TRACK = 0x04;
constexpr uint8_t TELEMETRY_FLAG_ECHO_SUPPRESSED = 0x08;
constexpr uint8_t TELEMETRY_FLAG_PRESENCE_LIGHT_ACTIVE = 0x10;
constexpr uint8_t TELEMETRY_FLAG_HAS_LIGHT = 0x20;
constexpr uint8_t TELEMETRY_FLAG_HAS_PRESSURE = 0x40;
constexpr uint8_t TELEMETRY_FLAG_PAUSED_ON_WATCH = 0x80;

constexpr uint8_t FLAG_MUTED = 0x01;
constexpr uint8_t FLAG_DUPLEX = 0x02;

constexpr uint8_t WIFI_CRYPTO_VERSION = 0x01;
constexpr size_t WIFI_CRYPTO_HEADER_LEN = 10;      // version(1) + type(1) + counter(8) [AAD]
constexpr size_t WIFI_CRYPTO_INNER_HEADER_LEN = 5; // flags(1) + batt(1) + srKhz(1) + seq(2)
constexpr size_t WIFI_CRYPTO_TAG_LEN = 16;         // 128-bit GCM authentication tag
constexpr size_t WIFI_CRYPTO_NONCE_LEN = 12;       // 4-byte direction salt + 8-byte counter BE
constexpr size_t WIFI_CRYPTO_KEY_LEN = 32;         // 256-bit AES / PSK
constexpr size_t WIFI_CRYPTO_SALT_LEN = 4;         // 32-bit per-direction nonce prefix
constexpr size_t WIFI_CRYPTO_HS_NONCE_LEN = 16;    // 128-bit random session handshake nonce
constexpr size_t WIFI_CRYPTO_HS_AUTH_LEN = 16;     // 128-bit truncated HMAC-SHA256 authenticator
constexpr size_t WIFI_CRYPTO_MIN_PACKET_LEN =
    WIFI_CRYPTO_HEADER_LEN + WIFI_CRYPTO_INNER_HEADER_LEN + WIFI_CRYPTO_TAG_LEN; // 31 bytes
constexpr uint64_t WIFI_CRYPTO_MAX_COUNTER = 0xFFFFFF00ULL;                      // Rekey well before wrap

constexpr const char* DISCOVER_WATCH_PREFIX = "NOMI_WATCH_HELLO:";
constexpr const char* DISCOVER_PC_PREFIX = "NOMI_PC_HERE:";

enum class ModePref : int {
    Auto = 0, // USB priority + Wi-Fi auto (follows watch duplex flag)
    Usb = 1,
    Wifi = 2,    // Wi-Fi duplex necklace
    WifiMic = 3, // Wi-Fi mic-only (no speaker playback / zero loopback)
    Bluetooth = 4
};

enum class BufferPreset : int { Low = 0, Balanced = 1, Stable = 2 };

enum class NoiseSuppressionMode : int {
    Off = 0,
    LegacyGate = 1,
    Rnnoise = 2,
};

struct BufferPresetTuning {
    float targetMs = 14.0f;
    uint32_t maxLatencyMs = 83u;
};

inline BufferPresetTuning getBufferPresetTuning(BufferPreset preset, bool isWirelessMode) {
    if (isWirelessMode) {
        switch (preset) {
        case BufferPreset::Low:
            return {25.0f, 120u};
        case BufferPreset::Balanced:
            return {45.0f, 200u};
        case BufferPreset::Stable:
            return {100.0f, 320u};
        }
        return {45.0f, 200u};
    }
    switch (preset) {
    case BufferPreset::Low:
        return {10.0f, 60u};
    case BufferPreset::Balanced:
        return {14.0f, 83u};
    case BufferPreset::Stable:
        return {24.0f, 120u};
    }
    return {14.0f, 83u};
}

inline size_t computeMaxLatencySamples(BufferPreset preset, uint32_t srcRate, bool isWirelessMode,
                                       bool batchedUsb = false) {
    // Allow room above the jitter target for a late batch and the next
    // render quantum. This is a hard ceiling, not a prefill requirement.
    if (batchedUsb && preset == BufferPreset::Balanced && !isWirelessMode) {
        return std::max<size_t>(1024u, static_cast<size_t>(srcRate) * 140u / 1000u);
    }
    if (preset == BufferPreset::Balanced) {
        size_t maxLat = isWirelessMode ? (static_cast<size_t>(srcRate) / 5u) : (static_cast<size_t>(srcRate) / 12u);
        return std::max<size_t>(1024u, maxLat);
    }
    BufferPresetTuning t = getBufferPresetTuning(preset, isWirelessMode);
    size_t maxLat = (static_cast<size_t>(srcRate) * t.maxLatencyMs) / 1000u;
    return std::max<size_t>(1024u, maxLat);
}

// Some USB audio HALs deliver two 10 ms reads back-to-back every 20 ms.
// Size the reserve for the delivery batch, keeping the wire frame size unchanged.
class UsbPacketCadence {
public:
    void reset() { *this = {}; }

    size_t observe(size_t samples, uint32_t rate, uint64_t nowUs) {
        if (rate == 0 || samples == 0 || samples * 1000u > 12u * rate) {
            reset();
            return samples;
        }
        const uint64_t frameUs = samples * 1000000ULL / rate;
        const uint64_t gap = nowUs - lastUs_;
        if (samples != samples_ || rate != rate_ || gap > 100000) {
            reset();
            samples_ = samples;
            rate_ = rate;
        } else if (gap < frameUs / 3) {
            // Ignore scheduling jitter within a burst. Require sustained regular
            // delivery before returning to the lower latency single-frame target.
            pairedUntilUs_ = nowUs + 2000000;
        }
        lastUs_ = nowUs;
        return nowUs < pairedUntilUs_ ? 2 * samples : samples;
    }

private:
    size_t samples_ = 0;
    uint32_t rate_ = 0;
    uint64_t lastUs_ = 0;
    uint64_t pairedUntilUs_ = 0;
};

// Balanced Wi-Fi packets and paired USB reads deliver 20 ms. Prime with four batches so a
// 60-70 ms stall can be absorbed before the drift controller catches up.
// A missed render period renews the reserve. Decay by 1 ms/s on clean links.
class PacketJitterReserve {
public:
    void reset() { *this = {}; }

    float observe(float baseMs, uint64_t nowUs) {
        const uint64_t gap = nowUs - lastUs_;
        if (!lastUs_ || gap > 200000) {
            reserveMs_ = 80.0f;
        } else {
            const float gapMs = static_cast<float>(gap) * 0.001f;
            if (gapMs > 30.0f) {
                reserveMs_ = std::clamp(gapMs + 10.0f, 80.0f, 85.0f);
            } else {
                reserveMs_ = std::max(baseMs, reserveMs_ - gapMs * 0.001f);
            }
        }
        lastUs_ = nowUs;
        return std::max(baseMs, reserveMs_);
    }

private:
    uint64_t lastUs_ = 0;
    float reserveMs_ = 0;
};

/**
 * Computes the effective DriftResampler target fill (ms) for incoming watch mic packets.
 * Guarantees at least one full packet duration plus preset jitter headroom so 20 ms USB/HAL
 * frames never starve between 10 ms WASAPI render pulls, while capping safely below the
 * ring overflow threshold (maxLatencyMs).
 */
inline float effectiveTargetBufferMs(BufferPreset preset, bool isWirelessMode, size_t packetSamples, uint32_t srcRate,
                                     bool pairedUsb = false) {
    const BufferPresetTuning tuning = getBufferPresetTuning(preset, isWirelessMode);
    if (srcRate == 0u || packetSamples == 0u) {
        return tuning.targetMs;
    }
    const float packetMs = (static_cast<float>(packetSamples) * 1000.0f) / static_cast<float>(srcRate);
    if (packetMs <= 12.0f) {
        return tuning.targetMs;
    }
    // When two 10 ms reads arrive together, WASAPI can also coalesce
    // two render periods into a single 20 ms pull under load.
    float headroomMs = pairedUsb && !isWirelessMode ? 20.0f : 10.0f;
    if (preset == BufferPreset::Low) {
        headroomMs = 6.0f;
    } else if (preset == BufferPreset::Stable) {
        headroomMs = 14.0f;
    }
    const float minSafeTargetMs = packetMs + headroomMs;
    const float maxSafeTargetMs = std::max(tuning.targetMs, static_cast<float>(tuning.maxLatencyMs) * 0.65f);
    return std::min(maxSafeTargetMs, std::max(tuning.targetMs, minSafeTargetMs));
}

// The incoming cadence is independent of the 10 ms WASAPI render clock.
// Budget one additional render quantum when the input can arrive in batches.
// Leave clean 10 ms USB and regular 20 ms wireless delivery at their base.
inline float desktopRenderTargetMs(float transportMs, bool pairedUsb, bool wifiMic) {
    if (pairedUsb) return transportMs + 10.0f;
    if (wifiMic) {
        constexpr float base = 45.0f;
        return transportMs + std::clamp(transportMs - base, 0.0f, 10.0f);
    }
    return transportMs;
}

struct AudioDeviceInfo {
    std::wstring id;
    std::wstring name;
    bool isDefault = false;
};

struct BtDeviceInfo {
    std::wstring name;
    std::wstring macStr;
    uint64_t btAddr = 0;
};

struct UsbDeviceInfo {
    std::string serial;
    std::string model;
    bool isWatch = false;

    bool operator==(const UsbDeviceInfo& other) const = default;
};

struct NetAdapterInfo {
    std::wstring name;
    std::wstring ip;
};

enum class ActiveTransport : int { None = 0, Usb = 1, WifiDuplex = 2, WifiMic = 3, Bluetooth = 4 };

constexpr float kVbCableLowVolumeThreshold = 0.05f;

enum class VbCableHealthStatus : uint8_t {
    Healthy = 0,
    MissingDriver = 1,
    InputDisabled = 2,
    InputMutedOrLowVolume = 3,
    OutputDisabledOrMissing = 4,
    OutputMutedOrLowVolume = 5
};

struct VbCableHealth {
    bool probed = false;
    bool inputFound = false;
    bool inputActive = false;
    bool inputMuteKnown = false;
    bool inputMuted = false;
    bool inputVolumeKnown = false;
    float inputVolumeScalar = 1.0f;
    bool outputFound = false;
    bool outputActive = false;
    bool outputMuteKnown = false;
    bool outputMuted = false;
    bool outputVolumeKnown = false;
    float outputVolumeScalar = 1.0f;
    bool outputIsDefaultConsole = false;
    bool outputIsDefaultComm = false;
    VbCableHealthStatus status = VbCableHealthStatus::Healthy;

    bool isDefaultCapture() const { return outputIsDefaultConsole || outputIsDefaultComm; }

    bool needsDefaultCaptureHint() const {
        return probed && status == VbCableHealthStatus::Healthy && !isDefaultCapture();
    }

    bool operator==(const VbCableHealth& other) const = default;
};

inline VbCableHealthStatus classifyVbCableHealth(const VbCableHealth& h) {
    if (!h.inputFound) {
        return VbCableHealthStatus::MissingDriver;
    }
    if (!h.inputActive) {
        return VbCableHealthStatus::InputDisabled;
    }
    if ((h.inputMuteKnown && h.inputMuted) ||
        (h.inputVolumeKnown && h.inputVolumeScalar < kVbCableLowVolumeThreshold)) {
        return VbCableHealthStatus::InputMutedOrLowVolume;
    }
    if (!h.outputFound || !h.outputActive) {
        return VbCableHealthStatus::OutputDisabledOrMissing;
    }
    if ((h.outputMuteKnown && h.outputMuted) ||
        (h.outputVolumeKnown && h.outputVolumeScalar < kVbCableLowVolumeThreshold)) {
        return VbCableHealthStatus::OutputMutedOrLowVolume;
    }
    return VbCableHealthStatus::Healthy;
}

constexpr float kMicMeterFloorDbfs = -60.0f;
constexpr float kMicClipThreshold = 0.99f;

struct LiveMeters {
    float micLevel = 0.0f;
    float micPeakDbfs = kMicMeterFloorDbfs;
    uint32_t micClipCount = 0;
    float spkLevel = 0.0f;
    bool connected = false;
    bool muted = false;
    float bufferMs = 0.0f;
    int battery = -1;
};

enum class WifiKeyOpKind : uint8_t { None = 0, SetPairingCode = 1, RotateKey = 2, Unpair = 3 };

struct WifiKeyOpStatus {
    bool inFlight = false;
    WifiKeyOpKind activeKind = WifiKeyOpKind::None;
    uint64_t activeRequestId = 0;

    uint64_t completedRequestId = 0;
    WifiKeyOpKind completedKind = WifiKeyOpKind::None;
    bool completedSuccess = false;
    bool completedUsbSynced = false;

    bool operator==(const WifiKeyOpStatus& other) const = default;
};

enum class WatchVersionCompatibility : uint8_t {
    Compatible = 0,
    WatchTooOld = 1,
    PcTooOld = 2,
    ExtensionVersionMismatch = 3,
};

inline WatchVersionCompatibility evaluateWatchVersionCompatibility(uint16_t watchVersionCode) {
    if (watchVersionCode == 0u || watchVersionCode < MIN_COMPATIBLE_WATCH_VERSION_CODE) {
        return WatchVersionCompatibility::WatchTooOld;
    }
    if (watchVersionCode > EXPECTED_WATCH_VERSION_CODE) {
        return WatchVersionCompatibility::PcTooOld;
    }
    return WatchVersionCompatibility::Compatible;
}

inline bool isVersionIncompatible(WatchVersionCompatibility compat) {
    return compat != WatchVersionCompatibility::Compatible;
}

struct WatchVersionCompatObservation {
    WatchVersionCompatibility compat = WatchVersionCompatibility::Compatible;
    bool newlyReported = false;
    bool stateChanged = false;
};

class WatchVersionCompatibilityTracker {
public:
    void reset() {
        watchVersionCode_ = 0;
        watchVersionKnown_ = false;
        compat_ = WatchVersionCompatibility::Compatible;
        incompatibleExtensionPackets_ = 0;
        telemetryMismatchReported_ = false;
        extensionMismatchReported_ = false;
    }

    WatchVersionCompatObservation observeTelemetryVersion(uint16_t versionCode) {
        WatchVersionCompatObservation obs;
        const WatchVersionCompatibility prevCompat = compat_;
        const bool prevKnown = watchVersionKnown_;
        const uint16_t prevCode = watchVersionCode_;

        watchVersionKnown_ = true;
        watchVersionCode_ = versionCode;
        const WatchVersionCompatibility eval = evaluateWatchVersionCompatibility(versionCode);
        if (eval == WatchVersionCompatibility::WatchTooOld || eval == WatchVersionCompatibility::PcTooOld) {
            compat_ = eval;
            if (!telemetryMismatchReported_) {
                telemetryMismatchReported_ = true;
                obs.newlyReported = true;
            }
        } else if (incompatibleExtensionPackets_ == 0u) {
            compat_ = WatchVersionCompatibility::Compatible;
        }
        obs.compat = compat_;
        obs.stateChanged =
            (compat_ != prevCompat) || (watchVersionKnown_ != prevKnown) || (watchVersionCode_ != prevCode);
        return obs;
    }

    WatchVersionCompatObservation observeIncompatibleExtensionPacket() {
        WatchVersionCompatObservation obs;
        const WatchVersionCompatibility prevCompat = compat_;
        ++incompatibleExtensionPackets_;
        if (compat_ == WatchVersionCompatibility::Compatible) {
            compat_ = WatchVersionCompatibility::ExtensionVersionMismatch;
        }
        if (!extensionMismatchReported_) {
            extensionMismatchReported_ = true;
            obs.newlyReported = true;
        }
        obs.compat = compat_;
        obs.stateChanged = (compat_ != prevCompat) || obs.newlyReported;
        return obs;
    }

    uint16_t watchVersionCode() const noexcept { return watchVersionCode_; }
    bool watchVersionKnown() const noexcept { return watchVersionKnown_; }
    WatchVersionCompatibility compatibility() const noexcept { return compat_; }
    uint32_t incompatibleExtensionPackets() const noexcept { return incompatibleExtensionPackets_; }

private:
    uint16_t watchVersionCode_ = 0;
    bool watchVersionKnown_ = false;
    WatchVersionCompatibility compat_ = WatchVersionCompatibility::Compatible;
    uint32_t incompatibleExtensionPackets_ = 0;
    bool telemetryMismatchReported_ = false;
    bool extensionMismatchReported_ = false;
};

struct EngineStatus {
    bool connected = false;
    bool paused = false;
    ActiveTransport activeTransport = ActiveTransport::None;
    bool duplexActive = false;
    std::wstring transport = tr(StrId::StatusDisconnected);
    std::wstring detail = tr(StrId::StatusWaitingForWatch);
    std::wstring diagnosticDetail;
    std::wstring wifiError;
    uint16_t wifiUplinkPort = UDP_UPLINK_PORT;
    bool wifiPaired = false;
    std::wstring wifiKeyIdHex;
    bool wifiKeySyncPending = false;
    bool wifiKeyMismatch = false;
    WifiKeyOpStatus wifiKeyOp;
    std::wstring errorCode;
    std::wstring errorSummary;
    int battery = -1;
    bool muted = false;
    float micLevel = 0.0f;
    float spkLevel = 0.0f;
    float bufferMs = 0.0f;
    BufferPreset bufferPreset = BufferPreset::Balanced;
    uint32_t overflowDrops = 0;
    uint32_t underruns = 0;
    uint32_t dropouts = 0;
    bool vbcableFound = false;
    VbCableHealth vbCableHealth;
    bool adbReachable = false;
    bool adbMissing = false;
    bool usbHardwarePresent = false;
    bool hasOnlineUsbDevice = false;
    std::vector<UsbDeviceInfo> usbDevices;
    bool watchAppMissing = false;
    bool watchAppInstalling = false;
    std::wstring watchAppInstallError;
    uint16_t watchVersionCode = 0;
    bool watchVersionKnown = false;
    WatchVersionCompatibility watchVersionCompat = WatchVersionCompatibility::Compatible;
    uint32_t incompatibleExtensionPackets = 0;
    bool outputPaused = false;
    bool localMonitorActive = false;
    bool localMonitorSuppressed = false;
    bool lastDisconnectExpected = false;
};

struct WatchTelemetrySnapshot {
    uint8_t version = 0;
    uint8_t modeCode = 0;
    uint8_t flags = 0;
    uint8_t batteryPct = 0;
    uint32_t sampleRateHz = 0;
    uint16_t sessionDurationSec = 0;
    uint16_t audioReadErrors = 0;
    uint16_t audioTrackUnderruns = 0;
    uint16_t dtxPermille = 0;
    uint16_t wifiRehandshakes = 0;
    uint16_t bridgeErrorCount = 0;
    uint8_t lastBridgeErrorOrdinal = 0xFF;
    uint8_t batteryDropPct = 0;
    uint16_t micGainDeci = 0;
    uint16_t watchVersionCode = 0;
};

inline bool parseWatchTelemetryPayload(const uint8_t* data, size_t len, WatchTelemetrySnapshot& out) {
    if (!data || len < TELEMETRY_PAYLOAD_LEN) {
        return false;
    }
    if (data[0] != TELEMETRY_VERSION) {
        return false;
    }
    auto rdU16BE = [](const uint8_t* p) -> uint16_t {
        return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]));
    };
    out.version = data[0];
    out.modeCode = data[1];
    out.flags = data[2];
    out.batteryPct = std::min<uint8_t>(data[3], 100u);
    out.sampleRateHz = static_cast<uint32_t>(rdU16BE(data + 4)) * 100u;
    out.sessionDurationSec = rdU16BE(data + 6);
    out.audioReadErrors = rdU16BE(data + 8);
    out.audioTrackUnderruns = rdU16BE(data + 10);
    out.dtxPermille = std::min<uint16_t>(rdU16BE(data + 12), 1000u);
    out.wifiRehandshakes = rdU16BE(data + 14);
    out.bridgeErrorCount = rdU16BE(data + 16);
    out.lastBridgeErrorOrdinal = data[18];
    out.batteryDropPct = std::min<uint8_t>(data[19], 100u);
    out.micGainDeci = rdU16BE(data + 20);
    out.watchVersionCode = rdU16BE(data + 22);
    return true;
}

struct PresenceWakeEvent {
    uint8_t version = 0;
    uint8_t reason = 0;
    uint16_t baselineLux = 0;
    uint16_t currentLux = 0;
};

inline bool parsePresenceWakePayload(const uint8_t* data, size_t len, PresenceWakeEvent& out) {
    if (!data || len < PRESENCE_WAKE_PAYLOAD_LEN) {
        return false;
    }
    if (data[0] != PRESENCE_WAKE_VERSION) {
        return false;
    }
    auto rdU16BE = [](const uint8_t* p) -> uint16_t {
        return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]));
    };
    out.version = data[0];
    out.reason = data[1];
    out.baselineLux = rdU16BE(data + 2);
    out.currentLux = rdU16BE(data + 4);
    return true;
}

struct DoorPressureEvent {
    uint8_t version = 0;
    uint8_t kind = 0;
    int16_t deltaDeciPa = 0;
    uint16_t noiseDeciPa = 0;
    uint16_t durationMs = 0;
};

inline bool parseDoorEventPayload(const uint8_t* data, size_t len, DoorPressureEvent& out) {
    if (!data || len < DOOR_EVENT_PAYLOAD_LEN) {
        return false;
    }
    if (data[0] != DOOR_EVENT_VERSION) {
        return false;
    }
    auto rdU16BE = [](const uint8_t* p) -> uint16_t {
        return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]));
    };
    out.version = data[0];
    out.kind = data[1];
    out.deltaDeciPa = static_cast<int16_t>(rdU16BE(data + 2));
    out.noiseDeciPa = rdU16BE(data + 4);
    out.durationMs = rdU16BE(data + 6);
    return (out.kind >= DOOR_KIND_OPEN_DROP && out.kind <= DOOR_KIND_SURGE);
}

inline size_t encodeDeskAlertPayload(uint8_t kind, const std::string& utf8Label, uint8_t* dst, size_t dstCap) {
    if (!dst || dstCap < DESK_ALERT_HEADER_LEN) {
        return 0;
    }
    if (kind < DESK_ALERT_SUCCESS || kind > DESK_ALERT_DOOR) {
        kind = DESK_ALERT_INFO;
    }
    // Sanitize control chars and truncate safely on UTF-8 character boundary <= DESK_ALERT_MAX_LABEL_BYTES
    std::string clean;
    clean.reserve(std::min<size_t>(utf8Label.size(), DESK_ALERT_MAX_LABEL_BYTES));
    for (unsigned char c : utf8Label) {
        if (c >= 0x20u && c != 0x7Fu) {
            clean.push_back(static_cast<char>(c));
        } else if (c == '\t' || c == '\n' || c == '\r') {
            clean.push_back(' ');
        }
    }
    size_t maxBytes = std::min<size_t>(DESK_ALERT_MAX_LABEL_BYTES, dstCap - DESK_ALERT_HEADER_LEN);
    size_t len = std::min<size_t>(clean.size(), maxBytes);
    // Avoid splitting a multi-byte UTF-8 sequence at the end
    while (len > 0 && (static_cast<unsigned char>(clean[len - 1]) & 0xC0u) == 0x80u) {
        // Walk back to leading byte; if the full sequence didn't fit, drop it
        size_t start = len - 1;
        while (start > 0 && (static_cast<unsigned char>(clean[start]) & 0xC0u) == 0x80u) {
            --start;
        }
        unsigned char lead = static_cast<unsigned char>(clean[start]);
        size_t expectedLen = 1;
        if ((lead & 0xE0u) == 0xC0u)
            expectedLen = 2;
        else if ((lead & 0xF0u) == 0xE0u)
            expectedLen = 3;
        else if ((lead & 0xF8u) == 0xF0u)
            expectedLen = 4;
        if (start + expectedLen <= len) {
            break;
        }
        len = start;
    }
    if (len > 0) {
        unsigned char lastLead = static_cast<unsigned char>(clean[len - 1]);
        if ((lastLead & 0x80u) != 0u && (lastLead & 0xC0u) != 0x80u) {
            // Trailing incomplete lead byte
            --len;
        }
    }
    dst[0] = DESK_ALERT_VERSION;
    dst[1] = kind;
    dst[2] = static_cast<uint8_t>(len);
    for (size_t i = 0; i < len; ++i) {
        dst[DESK_ALERT_HEADER_LEN + i] = static_cast<uint8_t>(clean[i]);
    }
    return DESK_ALERT_HEADER_LEN + len;
}

inline size_t encodeAcousticCmdPayload(uint8_t cmd, uint8_t arg0, uint8_t arg1, uint8_t* dst, size_t dstCap) {
    if (!dst || dstCap < ACOUSTIC_CMD_PAYLOAD_LEN) {
        return 0;
    }
    dst[0] = ACOUSTIC_CMD_VERSION;
    dst[1] = cmd;
    dst[2] = arg0;
    dst[3] = arg1;
    return ACOUSTIC_CMD_PAYLOAD_LEN;
}

struct AcousticCmdPacket {
    uint8_t version = 0;
    uint8_t cmd = 0;
    uint8_t arg0 = 0;
    uint8_t arg1 = 0;
};

inline bool parseAcousticCmdPayload(const uint8_t* data, size_t len, AcousticCmdPacket& out) {
    if (!data || len < ACOUSTIC_CMD_PAYLOAD_LEN) {
        return false;
    }
    if (data[0] != ACOUSTIC_CMD_VERSION) {
        return false;
    }
    out.version = data[0];
    out.cmd = data[1];
    out.arg0 = data[2];
    out.arg1 = data[3];
    return true;
}

struct SensorLivePacket {
    uint8_t version = 0;
    uint8_t flags = 0;
    uint16_t currentLux = 0;
    uint16_t baselineLux = 0;
    int16_t baroDeltaDeciPa = 0;
    uint16_t baroThresholdDeciPa = 32;
    uint16_t baroBaseCentiHpaOffset = 0; // baseHpa = 800.0 + offset / 100.0

    bool hasLight() const { return (flags & SENSOR_LIVE_HAS_LIGHT) != 0u; }
    bool hasBaro() const { return (flags & SENSOR_LIVE_HAS_BARO) != 0u; }
    bool capabilitiesKnown() const { return (flags & SENSOR_LIVE_CAP_KNOWN) != 0u; }
    bool hwHasLight() const { return (flags & SENSOR_LIVE_HW_HAS_LIGHT) != 0u; }
    bool hwHasPressure() const { return (flags & SENSOR_LIVE_HW_HAS_PRESSURE) != 0u; }
    bool pausedOnWatch() const { return (flags & SENSOR_LIVE_PAUSED_ON_WATCH) != 0u; }
    double baroBaseHpa() const { return 800.0 + static_cast<double>(baroBaseCentiHpaOffset) / 100.0; }
};

inline bool parseSensorLivePayload(const uint8_t* data, size_t len, SensorLivePacket& out) {
    if (!data || len < SENSOR_LIVE_PAYLOAD_LEN) {
        return false;
    }
    if (data[0] != SENSOR_LIVE_VERSION) {
        return false;
    }
    auto rdU16BE = [](const uint8_t* p) -> uint16_t {
        return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]));
    };
    out.version = data[0];
    out.flags = data[1];
    out.currentLux = rdU16BE(data + 2);
    out.baselineLux = rdU16BE(data + 4);
    out.baroDeltaDeciPa = static_cast<int16_t>(rdU16BE(data + 6));
    out.baroThresholdDeciPa = rdU16BE(data + 8);
    out.baroBaseCentiHpaOffset = rdU16BE(data + 10);
    return true;
}

struct SensorLiveSnapshot {
    bool lightValid = false;
    uint16_t currentLux = 0;
    uint16_t baselineLux = 0;

    bool baroValid = false;
    float baroDeltaPa = 0.0f;
    float baroThresholdPa = 3.2f;
    float baroBaseHpa = 0.0f;

    bool capabilitiesKnown = false;
    bool lightSupported = true;
    bool baroSupported = true;
    bool pausedOnWatch = false;
};

} // namespace nomi
