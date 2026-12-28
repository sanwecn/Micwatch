#pragma once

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

constexpr uint8_t FLAG_MUTED = 0x01;
constexpr uint8_t FLAG_DUPLEX = 0x02;
constexpr uint8_t FLAG_SET_MUTE = 0x04;
constexpr uint8_t FLAG_SET_DUPLEX = 0x08;
constexpr uint8_t FLAG_SET_MIC_GAIN = 0x10;
constexpr uint8_t FLAG_CTRL_ACK = 0x20;
constexpr uint8_t FLAG_TELEMETRY = 0x40;

constexpr uint8_t TELEMETRY_PAYLOAD_LEN = 3; // [ctrlAckSeq, micGainX2, spkVolPct]
constexpr uint8_t SPK_VOL_UNKNOWN = 0xFF;

constexpr uint8_t encodeWatchMicGain(float gain) {
    float clamped = gain < 6.0f ? 6.0f : (gain > 50.0f ? 50.0f : gain);
    return static_cast<uint8_t>(static_cast<int>(clamped * 2.0f + 0.5f) & 0xFF);
}

constexpr float decodeWatchMicGain(uint8_t encoded) {
    if (encoded < 12 || encoded > 100) return -1.0f;
    return static_cast<float>(encoded) * 0.5f;
}

constexpr const char* DISCOVER_WATCH_PREFIX = "NOMI_WATCH_HELLO:";
constexpr const char* DISCOVER_PC_PREFIX = "NOMI_PC_HERE:";

enum class ModePref : int {
    Auto = 0,     // USB priority + Wi-Fi auto (follows watch duplex flag)
    Usb = 1,
    Wifi = 2,     // Wi-Fi duplex necklace
    WifiMic = 3,  // Wi-Fi mic-only (no speaker playback / zero loopback)
    Bluetooth = 4
};

struct AudioDeviceInfo {
    std::wstring id;
    std::wstring name;
    uint32_t sampleRate = 48000;
    uint16_t channels = 2;
    bool isDefault = false;
};

struct BtDeviceInfo {
    std::wstring name;
    std::wstring macStr;
    uint64_t btAddr = 0;
};

struct EngineStatus {
    bool connected = false;
    std::wstring transport = L"未连接";
    std::wstring detail = L"等待手表连接...";
    int battery = -1;
    bool muted = false;
    bool mutePending = false;
    float watchMicGain = -1.0f;
    int watchSpkVolPct = -1;
    float micLevel = 0.0f;
    float spkLevel = 0.0f;
    int sampleRate = 0;
    float bufferMs = 0.0f;
    bool vbcableFound = false;
};

} // namespace nomi
