#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>

namespace nomi {

constexpr uint16_t TCP_USB_PORT = 19681;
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
constexpr uint8_t TYPE_PAIR_KEY = 0x05; // USB-only provisioning: keyId[8] || key[32]

constexpr uint8_t FLAG_MUTED = 0x01;
constexpr uint8_t FLAG_DUPLEX = 0x02;

// Authenticated Wi-Fi UDP wire protocol v1 (AES-256-GCM)
// Header (20 bytes, used as AAD):
//   [0..1]   Magic ('N', 'M')
//   [2]      Version (WIFI_AUTH_VERSION = 0x01)
//   [3]      Direction/Channel domain (WIFI_DIR_*)
//   [4..11]  Key ID (8 bytes)
//   [12..19] Strictly increasing 64-bit big-endian counter (>= 1)
// Body:
//   [20..20+N-1]   Ciphertext (N bytes)
//   [20+N..36+N-1] AES-256-GCM authentication tag (16 bytes)
constexpr uint8_t WIFI_AUTH_VERSION = 0x01;
constexpr uint8_t WIFI_DIR_WATCH_TO_PC = 0x01;
constexpr uint8_t WIFI_DIR_PC_TO_WATCH = 0x02;
constexpr uint8_t WIFI_DIR_DISCOVERY_WATCH = 0x03;
constexpr uint8_t WIFI_DIR_DISCOVERY_PC = 0x04;

constexpr size_t WIFI_KEY_BYTES = 32;
constexpr size_t WIFI_KEY_ID_BYTES = 8;
constexpr size_t WIFI_PAIR_PAYLOAD_BYTES = WIFI_KEY_ID_BYTES + WIFI_KEY_BYTES;
constexpr size_t WIFI_AUTH_NONCE_BYTES = 12;
constexpr size_t WIFI_AUTH_HEADER_BYTES = 20;
constexpr size_t WIFI_AUTH_TAG_BYTES = 16;
constexpr size_t WIFI_AUTH_OVERHEAD_BYTES = WIFI_AUTH_HEADER_BYTES + WIFI_AUTH_TAG_BYTES;
constexpr size_t WIFI_MAX_UDP_PACKET_BYTES = 1200;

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
