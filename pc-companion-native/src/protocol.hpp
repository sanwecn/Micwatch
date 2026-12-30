#pragma once

#include "i18n.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>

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

constexpr uint8_t PRESENCE_WAKE_VERSION = 0x01;
constexpr size_t PRESENCE_WAKE_PAYLOAD_LEN = 6;
constexpr uint8_t PRESENCE_REASON_LIGHT_DROP = 0x01;
constexpr uint8_t PRESENCE_REASON_LIGHT_RISE = 0x02;

constexpr uint8_t TELEMETRY_VERSION = 0x01;
constexpr size_t TELEMETRY_PAYLOAD_LEN = 24;
constexpr uint8_t TELEMETRY_FLAG_MUTED = 0x01;
constexpr uint8_t TELEMETRY_FLAG_DUPLEX = 0x02;
constexpr uint8_t TELEMETRY_FLAG_LOW_LATENCY_TRACK = 0x04;
constexpr uint8_t TELEMETRY_FLAG_ECHO_SUPPRESSED = 0x08;
constexpr uint8_t TELEMETRY_FLAG_PRESENCE_LIGHT_ACTIVE = 0x10;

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

// SPAKE2-P256 PAKE Wi-Fi pairing protocol (UDP 19678)
constexpr const char* PAIR_M1_PREFIX = "NOMI_PAIR_M1:";
constexpr const char* PAIR_M2_PREFIX = "NOMI_PAIR_M2:";
constexpr const char* PAIR_M3_PREFIX = "NOMI_PAIR_M3:";
constexpr const char* PAIR_M4_PREFIX = "NOMI_PAIR_M4:";
constexpr const char* PAIR_ERR_PREFIX = "NOMI_PAIR_ERR:";
constexpr const char* PAIR_PROTOCOL_VERSION = "v1";
constexpr size_t WIFI_PAKE_SESSION_ID_LEN = 16;
constexpr uint64_t WIFI_PAKE_WINDOW_MS = 120000ULL; // 120-second pairing window
constexpr uint32_t WIFI_PAKE_MAX_ATTEMPTS = 5u;     // Strict online attempt limit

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

inline size_t computeMaxLatencySamples(BufferPreset preset, uint32_t srcRate, bool isWirelessMode) {
    if (preset == BufferPreset::Balanced) {
        size_t maxLat = isWirelessMode ? (static_cast<size_t>(srcRate) / 5u) : (static_cast<size_t>(srcRate) / 12u);
        return std::max<size_t>(1024u, maxLat);
    }
    BufferPresetTuning t = getBufferPresetTuning(preset, isWirelessMode);
    size_t maxLat = (static_cast<size_t>(srcRate) * t.maxLatencyMs) / 1000u;
    return std::max<size_t>(1024u, maxLat);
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

struct LiveMeters {
    float micLevel = 0.0f;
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

struct EngineStatus {
    bool connected = false;
    ActiveTransport activeTransport = ActiveTransport::None;
    bool duplexActive = false;
    std::wstring transport = tr(StrId::StatusDisconnected);
    std::wstring detail = tr(StrId::StatusWaitingForWatch);
    std::wstring diagnosticDetail;
    std::wstring wifiError;
    uint16_t wifiUplinkPort = UDP_UPLINK_PORT;
    bool wifiPaired = false;
    bool wifiPairingActive = false;
    bool wifiPairingLockedOut = false;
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
    bool watchAppMissing = false;
    bool watchAppInstalling = false;
    std::wstring watchAppInstallError;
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

} // namespace nomi
