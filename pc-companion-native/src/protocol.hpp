#pragma once

#include "version.hpp"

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
constexpr uint8_t TYPE_VERSION_HELLO = 0x06;

constexpr size_t VERSION_HELLO_MAX_APP_LEN = 32;

struct VersionHelloInfo {
    uint8_t protocolVersion = 0;
    uint8_t minProtocolVersion = 0;
    std::string appVersion;
};

inline std::vector<uint8_t> buildVersionHelloPayload(uint8_t protocolVersion = STREAM_PROTOCOL_VERSION,
                                                     uint8_t minProtocolVersion = STREAM_PROTOCOL_MIN_VERSION,
                                                     const std::string& appVersion = NOMI_VERSION_STR) {
    size_t verLen = std::min(appVersion.size(), VERSION_HELLO_MAX_APP_LEN);
    std::vector<uint8_t> payload;
    payload.reserve(3u + verLen);
    payload.push_back(protocolVersion);
    payload.push_back(minProtocolVersion);
    payload.push_back(static_cast<uint8_t>(verLen));
    for (size_t i = 0; i < verLen; ++i) {
        payload.push_back(static_cast<uint8_t>(appVersion[i]));
    }
    return payload;
}

inline bool parseVersionHelloPayload(const uint8_t* data, size_t len, VersionHelloInfo& out) {
    if (!data || len < 3u) return false;
    uint8_t protoVer = data[0];
    uint8_t minProtoVer = data[1];
    uint8_t appLen = data[2];
    if (protoVer == 0 || minProtoVer == 0 || minProtoVer > protoVer) return false;
    if (appLen > VERSION_HELLO_MAX_APP_LEN || len != static_cast<size_t>(3u + appLen)) return false;
    std::string ver;
    ver.reserve(appLen);
    for (size_t i = 0; i < appLen; ++i) {
        uint8_t c = data[3u + i];
        if (c < 0x20u || c > 0x7Eu) return false;
        ver.push_back(static_cast<char>(c));
    }
    out.protocolVersion = protoVer;
    out.minProtocolVersion = minProtoVer;
    out.appVersion = std::move(ver);
    return true;
}

inline bool isStreamProtocolCompatible(uint8_t localProto, uint8_t localMinProto, uint8_t peerProto,
                                       uint8_t peerMinProto) {
    if (localProto == 0 || localMinProto == 0 || peerProto == 0 || peerMinProto == 0) return false;
    return peerProto >= localMinProto && localProto >= peerMinProto;
}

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

struct LiveMeters {
    float micLevel = 0.0f;
    float spkLevel = 0.0f;
    bool connected = false;
    bool muted = false;
    float bufferMs = 0.0f;
    int battery = -1;
};

struct EngineStatus {
    bool connected = false;
    ActiveTransport activeTransport = ActiveTransport::None;
    bool duplexActive = false;
    std::wstring transport = L"未连接";
    std::wstring detail = L"等待手表连接...";
    std::wstring diagnosticDetail;
    std::wstring wifiError;
    uint16_t wifiUplinkPort = UDP_UPLINK_PORT;
    bool wifiPaired = false;
    std::wstring wifiKeyIdHex;
    bool wifiKeySyncPending = false;
    bool wifiKeyMismatch = false;
    bool protocolMismatch = false;
    std::wstring protocolMismatchDetail;
    std::wstring peerAppVersion;
    std::wstring peerProtocolVersion;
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
    bool adbReachable = false;
    bool adbMissing = false;
    bool usbHardwarePresent = false;
    bool outputPaused = false;
    bool localMonitorActive = false;
    bool localMonitorSuppressed = false;
    bool lastDisconnectExpected = false;
};

} // namespace nomi
