#pragma once

#include "protocol.hpp"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <aclapi.h>
#else
#include <arpa/inet.h>
#endif

namespace nomi {

constexpr int kMicSliderMin = 5;
constexpr int kMicSliderMax = 40;
constexpr float kMicGainMin = 0.5f;
constexpr float kMicGainMax = 4.0f;

constexpr int kSpkSliderMin = 2;
constexpr int kSpkSliderMax = 20;
constexpr float kSpkGainMin = 0.2f;
constexpr float kSpkGainMax = 2.0f;

constexpr uint16_t kWifiPortMin = 1024;
constexpr uint16_t kWifiPortMax = 65535;

struct AppConfig {
    ModePref mode = ModePref::Auto;
    BufferPreset bufferPreset = BufferPreset::Balanced;
    std::wstring outputDeviceId;
    std::wstring loopbackDeviceId;
    std::wstring btMac;
    std::wstring wifiManualIp;
    uint16_t wifiUplinkPort = UDP_UPLINK_PORT;
    std::wstring wifiBindIp;
    std::wstring wifiPskHex;
    float micGain = 1.0f;
    float speakerGain = 1.0f;
    bool noiseGate = false;
    bool echoInterlock = true;
    bool trayNoticeShown = false;
    bool flashOnDisconnect = true;
};

namespace detail {

inline std::wstring trimWhitespace(const std::wstring& s) {
    size_t start = 0;
    while (start < s.size() && std::iswspace(s[start])) ++start;
    size_t end = s.size();
    while (end > start && std::iswspace(s[end - 1])) --end;
    return s.substr(start, end - start);
}

inline bool equalsInsensitive(const std::wstring& a, const std::wstring& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::towlower(a[i]) != std::towlower(b[i])) return false;
    }
    return true;
}

inline int gainToSliderPos(float gain, float minGain, float maxGain, int minSlider, int maxSlider) {
    float clamped = std::clamp(gain, minGain, maxGain);
    return std::clamp(static_cast<int>(std::lround(clamped * 10.0f)), minSlider, maxSlider);
}

} // namespace detail

inline bool containsInsensitive(const std::wstring& hay, const std::wstring& needle) {
    if (needle.empty()) return true;
    auto it = std::search(hay.begin(), hay.end(), needle.begin(), needle.end(),
                          [](wchar_t a, wchar_t b) { return std::towlower(a) == std::towlower(b); });
    return it != hay.end();
}

inline const wchar_t* modePrefToString(ModePref mode) {
    switch (mode) {
    case ModePref::Auto:
        return L"auto";
    case ModePref::Usb:
        return L"usb";
    case ModePref::Wifi:
        return L"wifi";
    case ModePref::WifiMic:
        return L"wifi_mic";
    case ModePref::Bluetooth:
        return L"bt";
    }
    return L"auto";
}

inline ModePref parseModePref(const std::wstring& raw) {
    std::wstring s = detail::trimWhitespace(raw);
    if (detail::equalsInsensitive(s, L"auto") || s == L"0") return ModePref::Auto;
    if (detail::equalsInsensitive(s, L"usb") || s == L"1") return ModePref::Usb;
    if (detail::equalsInsensitive(s, L"wifi") || s == L"2") return ModePref::Wifi;
    if (detail::equalsInsensitive(s, L"wifi_mic") || detail::equalsInsensitive(s, L"wifimic") || s == L"3") {
        return ModePref::WifiMic;
    }
    if (detail::equalsInsensitive(s, L"bt") || detail::equalsInsensitive(s, L"bluetooth") || s == L"4") {
        return ModePref::Bluetooth;
    }
    return ModePref::Auto;
}

inline const wchar_t* bufferPresetToString(BufferPreset preset) {
    switch (preset) {
    case BufferPreset::Low:
        return L"low";
    case BufferPreset::Balanced:
        return L"balanced";
    case BufferPreset::Stable:
        return L"stable";
    }
    return L"balanced";
}

inline BufferPreset parseBufferPreset(const std::wstring& raw) {
    std::wstring s = detail::trimWhitespace(raw);
    if (detail::equalsInsensitive(s, L"low") || s == L"0") return BufferPreset::Low;
    if (detail::equalsInsensitive(s, L"balanced") || s == L"1") return BufferPreset::Balanced;
    if (detail::equalsInsensitive(s, L"stable") || s == L"2") return BufferPreset::Stable;
    return BufferPreset::Balanced;
}

inline bool parseBoolOrDefault(const std::wstring& raw, bool defaultVal) {
    std::wstring s = detail::trimWhitespace(raw);
    if (s == L"1" || detail::equalsInsensitive(s, L"true") || detail::equalsInsensitive(s, L"yes") ||
        detail::equalsInsensitive(s, L"on")) {
        return true;
    }
    if (s == L"0" || detail::equalsInsensitive(s, L"false") || detail::equalsInsensitive(s, L"no") ||
        detail::equalsInsensitive(s, L"off")) {
        return false;
    }
    return defaultVal;
}

inline float parseFloatClamped(const std::wstring& raw, float defaultVal, float minVal, float maxVal) {
    std::wstring s = detail::trimWhitespace(raw);
    if (s.empty()) return std::clamp(defaultVal, minVal, maxVal);
    wchar_t* endPtr = nullptr;
    float v = std::wcstof(s.c_str(), &endPtr);
    if (endPtr == s.c_str() || !std::isfinite(v)) {
        return std::clamp(defaultVal, minVal, maxVal);
    }
    // Reject trailing non-whitespace garbage (e.g. "1.5abc")
    while (*endPtr != L'\0') {
        if (!std::iswspace(*endPtr)) {
            return std::clamp(defaultVal, minVal, maxVal);
        }
        ++endPtr;
    }
    return std::clamp(v, minVal, maxVal);
}

inline int micGainToSliderPos(float gain) {
    return detail::gainToSliderPos(gain, kMicGainMin, kMicGainMax, kMicSliderMin, kMicSliderMax);
}

inline int speakerGainToSliderPos(float gain) {
    return detail::gainToSliderPos(gain, kSpkGainMin, kSpkGainMax, kSpkSliderMin, kSpkSliderMax);
}

inline std::wstring formatGainValue(float gain) {
    wchar_t buf[32]{};
    std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%.1f", gain);
    return std::wstring(buf);
}

inline bool isValidIpv4String(const std::string& ip) {
    if (ip.empty()) return false;
    in_addr addr{};
    return inet_pton(AF_INET, ip.c_str(), &addr) == 1;
}

inline bool parseOptionalIpv4(const std::wstring& raw, std::wstring& outNormalized) {
    std::wstring s = detail::trimWhitespace(raw);
    if (s.empty()) {
        outNormalized.clear();
        return true;
    }
    std::string ascii;
    ascii.reserve(s.size());
    for (wchar_t c : s) {
        if (c < 0x20 || c > 0x7E) {
            return false;
        }
        ascii.push_back(static_cast<char>(c));
    }
    in_addr addr{};
    if (inet_pton(AF_INET, ascii.c_str(), &addr) != 1) {
        return false;
    }
    char normBuf[INET_ADDRSTRLEN]{};
    if (!inet_ntop(AF_INET, &addr, normBuf, sizeof(normBuf))) {
        return false;
    }
    outNormalized.assign(normBuf, normBuf + std::char_traits<char>::length(normBuf));
    return true;
}

inline std::wstring parseOptionalIpv4OrDefault(const std::wstring& raw) {
    std::wstring normalized;
    if (parseOptionalIpv4(raw, normalized)) {
        return normalized;
    }
    return L"";
}

inline bool parseWifiPort(const std::wstring& raw, uint16_t defaultPort, uint16_t& outPort) {
    std::wstring s = detail::trimWhitespace(raw);
    if (s.empty()) {
        outPort = defaultPort;
        return true;
    }
    uint32_t value = 0;
    for (wchar_t c : s) {
        if (c < L'0' || c > L'9') {
            return false;
        }
        value = value * 10u + static_cast<uint32_t>(c - L'0');
        if (value > static_cast<uint32_t>(kWifiPortMax)) {
            return false;
        }
    }
    if (value < static_cast<uint32_t>(kWifiPortMin)) {
        return false;
    }
    outPort = static_cast<uint16_t>(value);
    return true;
}

inline uint16_t parseWifiPortOrDefault(const std::wstring& raw, uint16_t defaultPort = UDP_UPLINK_PORT) {
    uint16_t port = defaultPort;
    if (parseWifiPort(raw, defaultPort, port)) {
        return port;
    }
    return defaultPort;
}

inline std::string wideAsciiToString(const std::wstring& s) {
    std::string out;
    out.reserve(s.size());
    for (wchar_t c : s) {
        if (c >= 0x20 && c <= 0x7E) {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

inline std::wstring parseOptionalWifiPskHex(const std::wstring& raw) {
    std::wstring s = detail::trimWhitespace(raw);
    if (s.size() != UDP_PSK_LEN * 2) return L"";
    std::wstring normalized;
    normalized.reserve(s.size());
    for (wchar_t c : s) {
        if (c >= L'0' && c <= L'9') {
            normalized.push_back(c);
        } else if (c >= L'a' && c <= L'f') {
            normalized.push_back(c);
        } else if (c >= L'A' && c <= L'F') {
            normalized.push_back(static_cast<wchar_t>(c - L'A' + L'a'));
        } else {
            return L"";
        }
    }
    return normalized;
}

inline int resolveBindAdapterSelection(const std::vector<NetAdapterInfo>& adapters, const std::wstring& preferredIp) {
    if (preferredIp.empty()) return 0; // Index 0 represents "Auto (0.0.0.0)"
    for (size_t i = 0; i < adapters.size(); ++i) {
        if (adapters[i].ip == preferredIp) {
            return static_cast<int>(i) + 1;
        }
    }
    return -1;
}

inline int resolveOutputSelection(const std::vector<AudioDeviceInfo>& outputs, const std::wstring& preferredId) {
    if (outputs.empty()) return -1;
    if (!preferredId.empty()) {
        for (size_t i = 0; i < outputs.size(); ++i) {
            if (outputs[i].id == preferredId) {
                return static_cast<int>(i);
            }
        }
    }
    // Never default to physical speakers when VB-Cable is absent (prevents acoustic feedback).
    int fallback = -1;
    for (size_t i = 0; i < outputs.size(); ++i) {
        if (containsInsensitive(outputs[i].name, L"cable input")) {
            fallback = static_cast<int>(i);
        }
    }
    return fallback;
}

inline int resolveLoopbackSelection(const std::vector<AudioDeviceInfo>& loopbacks, const std::wstring& preferredId) {
    if (loopbacks.empty()) return -1;
    if (!preferredId.empty()) {
        for (size_t i = 0; i < loopbacks.size(); ++i) {
            if (loopbacks[i].id == preferredId) {
                return static_cast<int>(i);
            }
        }
    }
    int fallback = 0;
    for (size_t i = 0; i < loopbacks.size(); ++i) {
        if (loopbacks[i].isDefault) {
            fallback = static_cast<int>(i);
        }
    }
    return fallback;
}

inline int resolveBluetoothSelection(const std::vector<BtDeviceInfo>& btDevices, const std::wstring& preferredMac) {
    if (btDevices.empty()) return -1;
    if (!preferredMac.empty()) {
        for (size_t i = 0; i < btDevices.size(); ++i) {
            if (detail::equalsInsensitive(btDevices[i].macStr, preferredMac)) {
                return static_cast<int>(i);
            }
        }
    }
    int fallback = 0;
    for (size_t i = 0; i < btDevices.size(); ++i) {
        if (containsInsensitive(btDevices[i].name, L"watch") || containsInsensitive(btDevices[i].name, L"mi") ||
            containsInsensitive(btDevices[i].name, L"xiaomi")) {
            fallback = static_cast<int>(i);
        }
    }
    return fallback;
}

#ifdef _WIN32

inline bool applyUserOnlyFileAcl(const std::wstring& filePath) {
    if (filePath.empty()) return false;
    HANDLE hToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        return false;
    }
    DWORD needed = 0;
    GetTokenInformation(hToken, TokenUser, nullptr, 0, &needed);
    if (needed == 0) {
        CloseHandle(hToken);
        return false;
    }
    std::vector<uint8_t> buf(needed);
    if (!GetTokenInformation(hToken, TokenUser, buf.data(), needed, &needed)) {
        CloseHandle(hToken);
        return false;
    }
    CloseHandle(hToken);

    auto* tokenUser = reinterpret_cast<TOKEN_USER*>(buf.data());
    EXPLICIT_ACCESSW ea{};
    ea.grfAccessPermissions = GENERIC_ALL;
    ea.grfAccessMode = SET_ACCESS;
    ea.grfInheritance = NO_INHERITANCE;
    ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
    ea.Trustee.TrusteeType = TRUSTEE_IS_USER;
    ea.Trustee.ptstrName = reinterpret_cast<LPWSTR>(tokenUser->User.Sid);

    PACL newDacl = nullptr;
    DWORD rc = SetEntriesInAclW(1, &ea, nullptr, &newDacl);
    if (rc != ERROR_SUCCESS || !newDacl) {
        return false;
    }
    std::wstring mutablePath = filePath;
    rc = SetNamedSecurityInfoW(mutablePath.data(), SE_FILE_OBJECT,
                               DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr, nullptr,
                               newDacl, nullptr);
    LocalFree(newDacl);
    return rc == ERROR_SUCCESS;
}

inline AppConfig loadAppConfig(const std::wstring& iniPath) {
    AppConfig cfg;
    if (iniPath.empty()) return cfg;

    constexpr wchar_t kSection[] = L"Settings";
    auto readKey = [&](const wchar_t* key, const wchar_t* defVal) -> std::wstring {
        wchar_t buf[512]{};
        DWORD len = GetPrivateProfileStringW(kSection, key, defVal, buf,
                                             static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])), iniPath.c_str());
        return std::wstring(buf, len);
    };

    cfg.mode = parseModePref(readKey(L"mode", L"auto"));
    cfg.bufferPreset = parseBufferPreset(readKey(L"buffer_preset", L"balanced"));
    cfg.outputDeviceId = detail::trimWhitespace(readKey(L"output_device_id", L""));
    cfg.loopbackDeviceId = detail::trimWhitespace(readKey(L"loopback_device_id", L""));
    cfg.btMac = detail::trimWhitespace(readKey(L"bt_mac", L""));
    cfg.wifiManualIp = parseOptionalIpv4OrDefault(readKey(L"wifi_manual_ip", L""));
    cfg.wifiUplinkPort = parseWifiPortOrDefault(readKey(L"wifi_uplink_port", L"19679"), UDP_UPLINK_PORT);
    cfg.wifiBindIp = parseOptionalIpv4OrDefault(readKey(L"wifi_bind_ip", L""));
    cfg.wifiPskHex = parseOptionalWifiPskHex(readKey(L"wifi_psk", L""));
    cfg.micGain = parseFloatClamped(readKey(L"mic_gain", L"1.0"), 1.0f, kMicGainMin, kMicGainMax);
    cfg.speakerGain = parseFloatClamped(readKey(L"speaker_gain", L"1.0"), 1.0f, kSpkGainMin, kSpkGainMax);
    cfg.noiseGate = parseBoolOrDefault(readKey(L"noise_gate", L"0"), false);
    cfg.echoInterlock = parseBoolOrDefault(readKey(L"echo_interlock", L"1"), true);
    cfg.trayNoticeShown = parseBoolOrDefault(readKey(L"tray_notice_shown", L"0"), false);
    cfg.flashOnDisconnect = parseBoolOrDefault(readKey(L"flash_on_disconnect", L"1"), true);
    return cfg;
}

inline void saveAppConfig(const std::wstring& iniPath, const AppConfig& cfg) {
    if (iniPath.empty()) return;

    size_t slash = iniPath.find_last_of(L"\\/");
    if (slash != std::wstring::npos && slash > 0) {
        std::wstring parentDir = iniPath.substr(0, slash);
        CreateDirectoryW(parentDir.c_str(), nullptr);
    }

    constexpr wchar_t kSection[] = L"Settings";
    auto writeKey = [&](const wchar_t* key, const std::wstring& val) {
        WritePrivateProfileStringW(kSection, key, val.c_str(), iniPath.c_str());
    };

    writeKey(L"mode", modePrefToString(cfg.mode));
    writeKey(L"buffer_preset", bufferPresetToString(cfg.bufferPreset));
    writeKey(L"output_device_id", cfg.outputDeviceId);
    writeKey(L"loopback_device_id", cfg.loopbackDeviceId);
    writeKey(L"bt_mac", cfg.btMac);
    writeKey(L"wifi_manual_ip", cfg.wifiManualIp);
    writeKey(L"wifi_uplink_port", std::to_wstring(cfg.wifiUplinkPort));
    writeKey(L"wifi_bind_ip", cfg.wifiBindIp);
    writeKey(L"wifi_psk", parseOptionalWifiPskHex(cfg.wifiPskHex));
    writeKey(L"mic_gain", formatGainValue(std::clamp(cfg.micGain, kMicGainMin, kMicGainMax)));
    writeKey(L"speaker_gain", formatGainValue(std::clamp(cfg.speakerGain, kSpkGainMin, kSpkGainMax)));
    writeKey(L"noise_gate", cfg.noiseGate ? L"1" : L"0");
    writeKey(L"echo_interlock", cfg.echoInterlock ? L"1" : L"0");
    writeKey(L"tray_notice_shown", cfg.trayNoticeShown ? L"1" : L"0");
    writeKey(L"flash_on_disconnect", cfg.flashOnDisconnect ? L"1" : L"0");
    applyUserOnlyFileAcl(iniPath);
}

#endif // _WIN32

} // namespace nomi
