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
constexpr uint8_t TYPE_KEY_SYNC = 0x05;
constexpr uint8_t TYPE_HANDSHAKE_INIT = 0x10;
constexpr uint8_t TYPE_HANDSHAKE_RESP = 0x11;

constexpr uint8_t FLAG_MUTED = 0x01;
constexpr uint8_t FLAG_DUPLEX = 0x02;

// Versioned AES-256-GCM UDP packet envelope:
// [0] version (0x01), [1] type, [2] flags, [3] battery, [4] srKhz, [5] reserved (0x00),
// [6..9] sessionId (BE uint32), [10..17] counter (BE uint64),
// [18..18+N-1] ciphertext, [18+N..34+N-1] 16-byte GCM tag.
constexpr uint8_t CRYPTO_VERSION_V1 = 0x01;
constexpr size_t UDP_ENC_HEADER_LEN = 18;
constexpr size_t GCM_NONCE_LEN = 12;
constexpr size_t GCM_TAG_LEN = 16;
constexpr size_t KEY_LEN = 32;
constexpr size_t NONCE_CHALLENGE_LEN = 16;
constexpr size_t HMAC_LEN = 32;
constexpr size_t HANDSHAKE_PACKET_LEN = 2 + 4 + NONCE_CHALLENGE_LEN + HMAC_LEN; // 54 bytes
constexpr uint8_t DIR_UPLINK = 0x01;   // Watch -> PC
constexpr uint8_t DIR_DOWNLINK = 0x02; // PC -> Watch
// Enforce rekey well before 56-bit nonce counter limit (2^56 - 1)
constexpr uint64_t MAX_PACKET_COUNTER = (1ULL << 55);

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
    float micLevel = 0.0f;
    float spkLevel = 0.0f;
    int sampleRate = 0;
    float bufferMs = 0.0f;
    bool vbcableFound = false;
};

} // namespace nomi
