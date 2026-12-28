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

enum class AdbState : int {
    Unknown = 0,
    Ready = 1,
    Starting = 2,
    Missing = 3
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
    AdbState adbState = AdbState::Unknown;
    bool outputStandby = false;
    std::wstring udpBindError;
    std::wstring wasapiRenderError;
    std::wstring wasapiLoopbackError;
};

} // namespace nomi
