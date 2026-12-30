#pragma once

#include "protocol.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <iterator>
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
    AppLanguage language = AppLanguage::Auto;
    std::wstring outputDeviceId;
    std::wstring loopbackDeviceId;
    std::wstring btMac;
    std::wstring wifiManualIp;
    uint16_t wifiUplinkPort = UDP_UPLINK_PORT;
    std::wstring wifiBindIp;
    float micGain = 1.0f;
    float speakerGain = 1.0f;
    NoiseSuppressionMode noiseSuppression = NoiseSuppressionMode::Off;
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

inline std::wstring sanitizeIniValue(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    std::copy_if(s.begin(), s.end(), std::back_inserter(out),
                 [](wchar_t c) { return c != L'\r' && c != L'\n' && c != L'\0'; });
    return out;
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

inline const wchar_t* noiseSuppressionModeToString(NoiseSuppressionMode mode) {
    switch (mode) {
    case NoiseSuppressionMode::Off:
        return L"off";
    case NoiseSuppressionMode::LegacyGate:
        return L"legacy_gate";
    case NoiseSuppressionMode::Rnnoise:
        return L"rnnoise";
    }
    return L"off";
}

inline NoiseSuppressionMode parseNoiseSuppressionMode(const std::wstring& raw, bool* outValid = nullptr) {
    std::wstring s = detail::trimWhitespace(raw);
    if (detail::equalsInsensitive(s, L"off") || detail::equalsInsensitive(s, L"none") ||
        detail::equalsInsensitive(s, L"disabled") || s == L"0") {
        if (outValid) *outValid = true;
        return NoiseSuppressionMode::Off;
    }
    if (detail::equalsInsensitive(s, L"legacy_gate") || detail::equalsInsensitive(s, L"gate") ||
        detail::equalsInsensitive(s, L"legacy") || s == L"1") {
        if (outValid) *outValid = true;
        return NoiseSuppressionMode::LegacyGate;
    }
    if (detail::equalsInsensitive(s, L"rnnoise") || detail::equalsInsensitive(s, L"ai") ||
        detail::equalsInsensitive(s, L"on") || s == L"2") {
        if (outValid) *outValid = true;
        return NoiseSuppressionMode::Rnnoise;
    }
    if (outValid) *outValid = false;
    return NoiseSuppressionMode::Off;
}

inline bool parseBoolStrict(const std::wstring& raw, bool& outVal) {
    std::wstring s = detail::trimWhitespace(raw);
    if (s == L"1" || detail::equalsInsensitive(s, L"true") || detail::equalsInsensitive(s, L"yes") ||
        detail::equalsInsensitive(s, L"on")) {
        outVal = true;
        return true;
    }
    if (s == L"0" || detail::equalsInsensitive(s, L"false") || detail::equalsInsensitive(s, L"no") ||
        detail::equalsInsensitive(s, L"off")) {
        outVal = false;
        return true;
    }
    return false;
}

inline const wchar_t* appLanguageToString(AppLanguage lang) {
    switch (lang) {
    case AppLanguage::Auto:
        return L"auto";
    case AppLanguage::English:
        return L"en";
    case AppLanguage::Chinese:
        return L"zh";
    }
    return L"auto";
}

inline AppLanguage parseAppLanguage(const std::wstring& raw) {
    std::wstring s = detail::trimWhitespace(raw);
    if (detail::equalsInsensitive(s, L"auto") || s == L"0") return AppLanguage::Auto;
    if (detail::equalsInsensitive(s, L"en") || detail::equalsInsensitive(s, L"en-us") ||
        detail::equalsInsensitive(s, L"en_us") || detail::equalsInsensitive(s, L"english") || s == L"1") {
        return AppLanguage::English;
    }
    if (detail::equalsInsensitive(s, L"zh") || detail::equalsInsensitive(s, L"zh-cn") ||
        detail::equalsInsensitive(s, L"zh_cn") || detail::equalsInsensitive(s, L"chinese") || s == L"2") {
        return AppLanguage::Chinese;
    }
    return AppLanguage::Auto;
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

inline uint32_t parseManualIpv4Addr(const std::string& manualIp) {
    if (manualIp.empty()) return 0u;
    in_addr addr{};
    if (inet_pton(AF_INET, manualIp.c_str(), &addr) == 1) {
        uint32_t netAddr = static_cast<uint32_t>(addr.s_addr);
        return (netAddr != 0u) ? netAddr : static_cast<uint32_t>(INADDR_NONE);
    }
    return static_cast<uint32_t>(INADDR_NONE);
}

inline bool matchesManualIpv4Addr(uint32_t manualAddr, uint32_t peerAddr) {
    if (manualAddr == 0u) return true;
    if (manualAddr == static_cast<uint32_t>(INADDR_NONE)) return false;
    return manualAddr == peerAddr;
}

inline bool formatIpv4Addr(uint32_t addrNetOrder, char* buf, size_t bufLen) {
    if (!buf || bufLen == 0) return false;
    in_addr addr{};
    addr.s_addr = addrNetOrder;
#ifdef _WIN32
    return inet_ntop(AF_INET, &addr, buf, bufLen) != nullptr;
#else
    return inet_ntop(AF_INET, &addr, buf, static_cast<socklen_t>(bufLen)) != nullptr;
#endif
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

inline std::wstring serializeAppConfigIni(const AppConfig& cfg) {
    std::wstring out;
    out.reserve(512);
    auto appendLine = [&](const wchar_t* key, const std::wstring& val) {
        out.append(key);
        out.push_back(L'=');
        out.append(detail::sanitizeIniValue(val));
        out.append(L"\r\n");
    };

    out.append(L"[Settings]\r\n");
    appendLine(L"mode", modePrefToString(cfg.mode));
    appendLine(L"buffer_preset", bufferPresetToString(cfg.bufferPreset));
    appendLine(L"language", appLanguageToString(cfg.language));
    appendLine(L"output_device_id", cfg.outputDeviceId);
    appendLine(L"loopback_device_id", cfg.loopbackDeviceId);
    appendLine(L"bt_mac", cfg.btMac);
    appendLine(L"wifi_manual_ip", cfg.wifiManualIp);
    appendLine(L"wifi_uplink_port", std::to_wstring(cfg.wifiUplinkPort));
    appendLine(L"wifi_bind_ip", cfg.wifiBindIp);
    appendLine(L"mic_gain", formatGainValue(std::clamp(cfg.micGain, kMicGainMin, kMicGainMax)));
    appendLine(L"speaker_gain", formatGainValue(std::clamp(cfg.speakerGain, kSpkGainMin, kSpkGainMax)));
    appendLine(L"noise_suppression", noiseSuppressionModeToString(cfg.noiseSuppression));
    appendLine(L"noise_gate", (cfg.noiseSuppression == NoiseSuppressionMode::LegacyGate) ? L"1" : L"0");
    appendLine(L"echo_interlock", cfg.echoInterlock ? L"1" : L"0");
    appendLine(L"tray_notice_shown", cfg.trayNoticeShown ? L"1" : L"0");
    appendLine(L"flash_on_disconnect", cfg.flashOnDisconnect ? L"1" : L"0");
    return out;
}

inline AppConfig parseAppConfigIni(const std::wstring& content) {
    AppConfig cfg;
    size_t pos = 0;
    if (!content.empty() && content[0] == static_cast<wchar_t>(0xFEFF)) {
        pos = 1;
    }

    bool inSettings = false;
    bool hasNoiseSuppressionKey = false;
    bool hasValidLegacyGate = false;
    bool legacyGateValue = false;
    while (pos < content.size()) {
        size_t lineEnd = content.find(L'\n', pos);
        size_t nextPos = (lineEnd == std::wstring::npos) ? content.size() : lineEnd + 1;
        size_t lineLen = ((lineEnd == std::wstring::npos) ? content.size() : lineEnd) - pos;
        if (lineLen > 0 && content[pos + lineLen - 1] == L'\r') {
            --lineLen;
        }

        std::wstring trimmed = detail::trimWhitespace(content.substr(pos, lineLen));
        pos = nextPos;

        if (trimmed.empty() || trimmed[0] == L';' || trimmed[0] == L'#') {
            continue;
        }
        if (trimmed[0] == L'[') {
            size_t close = trimmed.find(L']');
            if (close != std::wstring::npos) {
                std::wstring section = detail::trimWhitespace(trimmed.substr(1, close - 1));
                inSettings = detail::equalsInsensitive(section, L"Settings");
            }
            continue;
        }
        if (!inSettings) {
            continue;
        }

        size_t eq = trimmed.find(L'=');
        if (eq == std::wstring::npos) {
            continue;
        }

        std::wstring key = detail::trimWhitespace(trimmed.substr(0, eq));
        std::wstring val = detail::trimWhitespace(trimmed.substr(eq + 1));

        if (detail::equalsInsensitive(key, L"mode")) {
            cfg.mode = parseModePref(val);
        } else if (detail::equalsInsensitive(key, L"buffer_preset")) {
            cfg.bufferPreset = parseBufferPreset(val);
        } else if (detail::equalsInsensitive(key, L"language")) {
            cfg.language = parseAppLanguage(val);
        } else if (detail::equalsInsensitive(key, L"output_device_id")) {
            cfg.outputDeviceId = val;
        } else if (detail::equalsInsensitive(key, L"loopback_device_id")) {
            cfg.loopbackDeviceId = val;
        } else if (detail::equalsInsensitive(key, L"bt_mac")) {
            cfg.btMac = val;
        } else if (detail::equalsInsensitive(key, L"wifi_manual_ip")) {
            cfg.wifiManualIp = parseOptionalIpv4OrDefault(val);
        } else if (detail::equalsInsensitive(key, L"wifi_uplink_port")) {
            cfg.wifiUplinkPort = parseWifiPortOrDefault(val, UDP_UPLINK_PORT);
        } else if (detail::equalsInsensitive(key, L"wifi_bind_ip")) {
            cfg.wifiBindIp = parseOptionalIpv4OrDefault(val);
        } else if (detail::equalsInsensitive(key, L"mic_gain")) {
            cfg.micGain = parseFloatClamped(val, 1.0f, kMicGainMin, kMicGainMax);
        } else if (detail::equalsInsensitive(key, L"speaker_gain")) {
            cfg.speakerGain = parseFloatClamped(val, 1.0f, kSpkGainMin, kSpkGainMax);
        } else if (detail::equalsInsensitive(key, L"noise_suppression")) {
            hasNoiseSuppressionKey = true;
            cfg.noiseSuppression = parseNoiseSuppressionMode(val);
            cfg.noiseGate = (cfg.noiseSuppression == NoiseSuppressionMode::LegacyGate);
        } else if (detail::equalsInsensitive(key, L"noise_gate")) {
            bool parsedGate = false;
            if (parseBoolStrict(val, parsedGate)) {
                hasValidLegacyGate = true;
                legacyGateValue = parsedGate;
            }
            cfg.noiseGate = parsedGate;
        } else if (detail::equalsInsensitive(key, L"echo_interlock")) {
            cfg.echoInterlock = parseBoolOrDefault(val, true);
        } else if (detail::equalsInsensitive(key, L"tray_notice_shown")) {
            cfg.trayNoticeShown = parseBoolOrDefault(val, false);
        } else if (detail::equalsInsensitive(key, L"flash_on_disconnect")) {
            cfg.flashOnDisconnect = parseBoolOrDefault(val, true);
        }
    }

    if (!hasNoiseSuppressionKey && hasValidLegacyGate) {
        cfg.noiseSuppression = legacyGateValue ? NoiseSuppressionMode::LegacyGate : NoiseSuppressionMode::Off;
        cfg.noiseGate = legacyGateValue;
    } else {
        cfg.noiseGate = (cfg.noiseSuppression == NoiseSuppressionMode::LegacyGate);
    }

    return cfg;
}

#ifdef _WIN32

namespace detail {

inline std::wstring multiByteToWide(UINT codePage, DWORD flags, const char* data, size_t size) {
    if (size == 0) return L"";
    int needed = MultiByteToWideChar(codePage, flags, data, static_cast<int>(size), nullptr, 0);
    if (needed <= 0) return L"";
    std::wstring out(static_cast<size_t>(needed), L'\0');
    int written = MultiByteToWideChar(codePage, flags, data, static_cast<int>(size), out.data(), needed);
    if (written <= 0) return L"";
    out.resize(static_cast<size_t>(written));
    return out;
}

inline std::wstring decodeIniBytesToWide(const char* data, size_t size) {
    if (size == 0) return L"";

    const auto* bytes = reinterpret_cast<const unsigned char*>(data);

    // UTF-16LE BOM
    if (size >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE) {
        size_t remBytes = size - 2;
        size_t wcharCount = remBytes / sizeof(wchar_t);
        if (wcharCount == 0) return L"";
        std::wstring out(wcharCount, L'\0');
        std::memcpy(out.data(), data + 2, wcharCount * sizeof(wchar_t));
        return out;
    }

    // UTF-8 BOM
    const char* text = data;
    size_t textSize = size;
    if (size >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) {
        text = data + 3;
        textSize = size - 3;
        if (textSize == 0) return L"";
    }

    // Strict UTF-8 first, then CP_ACP fallback for legacy ANSI INI files.
    std::wstring utf8Decoded = multiByteToWide(CP_UTF8, MB_ERR_INVALID_CHARS, text, textSize);
    if (!utf8Decoded.empty()) {
        return utf8Decoded;
    }
    return multiByteToWide(CP_ACP, 0, text, textSize);
}

} // namespace detail

inline AppConfig loadAppConfig(const std::wstring& iniPath) {
    AppConfig cfg;
    if (iniPath.empty()) return cfg;

    constexpr size_t kMaxConfigFileBytes = 1024u * 1024u;

    HANDLE hFile = CreateFileW(iniPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        return cfg;
    }

    LARGE_INTEGER fileSize{};
    if (!GetFileSizeEx(hFile, &fileSize) || fileSize.QuadPart <= 0 ||
        fileSize.QuadPart > static_cast<LONGLONG>(kMaxConfigFileBytes)) {
        CloseHandle(hFile);
        return cfg;
    }

    const auto targetSize = static_cast<size_t>(fileSize.QuadPart);
    std::string raw(targetSize, '\0');
    size_t totalRead = 0;
    while (totalRead < targetSize) {
        DWORD chunkRead = 0;
        DWORD toRead = static_cast<DWORD>(targetSize - totalRead);
        if (!ReadFile(hFile, raw.data() + totalRead, toRead, &chunkRead, nullptr)) {
            CloseHandle(hFile);
            return cfg;
        }
        if (chunkRead == 0) {
            break;
        }
        totalRead += static_cast<size_t>(chunkRead);
    }
    CloseHandle(hFile);

    if (totalRead == 0) {
        return cfg;
    }
    raw.resize(totalRead);

    std::wstring decoded = detail::decodeIniBytesToWide(raw.data(), raw.size());
    return parseAppConfigIni(decoded);
}

inline void saveAppConfig(const std::wstring& iniPath, const AppConfig& cfg) {
    if (iniPath.empty()) return;

    size_t slash = iniPath.find_last_of(L"\\/");
    if (slash != std::wstring::npos && slash > 0) {
        std::wstring parentDir = iniPath.substr(0, slash);
        CreateDirectoryW(parentDir.c_str(), nullptr);
    }

    std::wstring content = serializeAppConfigIni(cfg);
    if (content.empty()) return;

    int utf8Len =
        WideCharToMultiByte(CP_UTF8, 0, content.data(), static_cast<int>(content.size()), nullptr, 0, nullptr, nullptr);
    if (utf8Len <= 0) return;

    std::string utf8(static_cast<size_t>(utf8Len), '\0');
    int writtenLen = WideCharToMultiByte(CP_UTF8, 0, content.data(), static_cast<int>(content.size()), utf8.data(),
                                         utf8Len, nullptr, nullptr);
    if (writtenLen <= 0) return;
    utf8.resize(static_cast<size_t>(writtenLen));

    std::wstring tmpPath = iniPath + L".tmp";
    HANDLE hFile =
        CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        return;
    }

    size_t totalWritten = 0;
    bool writeOk = true;
    while (totalWritten < utf8.size()) {
        DWORD chunkWritten = 0;
        DWORD toWrite = static_cast<DWORD>(utf8.size() - totalWritten);
        if (!WriteFile(hFile, utf8.data() + totalWritten, toWrite, &chunkWritten, nullptr) || chunkWritten == 0) {
            writeOk = false;
            break;
        }
        totalWritten += static_cast<size_t>(chunkWritten);
    }
    CloseHandle(hFile);

    if (!writeOk) {
        DeleteFileW(tmpPath.c_str());
        return;
    }

    bool moved = false;
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (MoveFileExW(tmpPath.c_str(), iniPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            moved = true;
            break;
        }
        DWORD err = GetLastError();
        if (err != ERROR_SHARING_VIOLATION && err != ERROR_ACCESS_DENIED) {
            break;
        }
        Sleep(10);
    }
    if (!moved) {
        DeleteFileW(tmpPath.c_str());
    }
}

#endif // _WIN32

} // namespace nomi
