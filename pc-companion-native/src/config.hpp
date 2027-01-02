#pragma once

#include "door_sentinel.hpp"
#include "protocol.hpp"
#include "room_eq.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <iterator>
#include <string>
#include <string_view>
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

#include "win32_text_file_utils.hpp"

namespace nomi {

constexpr int kRnnoiseStrengthSliderMin = 0;
constexpr int kRnnoiseStrengthSliderMax = 100;
constexpr float kRnnoiseStrengthMin = 0.0f;
constexpr float kRnnoiseStrengthMax = 1.0f;
constexpr float kRnnoiseStrengthDefault = 1.0f;

constexpr int kLegacyGateSliderMin = 5;
constexpr int kLegacyGateSliderMax = 80;
constexpr float kLegacyGateThresholdMin = 0.005f;
constexpr float kLegacyGateThresholdMax = 0.080f;
constexpr float kLegacyGateThresholdDefault = 0.015f;

constexpr int kMicSliderMin = 5;
constexpr int kMicSliderMax = 40;
constexpr float kMicGainMin = 0.5f;
constexpr float kMicGainMax = 4.0f;

constexpr int kSpkSliderMin = 2;
constexpr int kSpkSliderMax = 20;
constexpr float kSpkGainMin = 0.2f;
constexpr float kSpkGainMax = 2.0f;

constexpr int kMonitorSliderMin = 0;
constexpr int kMonitorSliderMax = 100;
constexpr float kMonitorGainMin = 0.0f;
constexpr float kMonitorGainMax = 1.0f;

constexpr uint16_t kWifiPortMin = 1024;
constexpr uint16_t kWifiPortMax = 65535;

constexpr uint32_t kHotkeyModAlt = 0x0001u;
constexpr uint32_t kHotkeyModCtrl = 0x0002u;
constexpr uint32_t kHotkeyModShift = 0x0004u;
constexpr uint32_t kHotkeyModWin = 0x0008u;
constexpr uint32_t kHotkeyModMask = kHotkeyModAlt | kHotkeyModCtrl | kHotkeyModShift | kHotkeyModWin;
constexpr wchar_t kDefaultMuteHotkey[] = L"Ctrl+Shift+M";
constexpr size_t kMaxStitchIdentifierLen = 128u;

enum class StitchIdentifierState : uint8_t {
    Empty = 0,
    Valid = 1,
    Invalid = 2,
};

inline bool isValidStitchIdentifier(std::string_view id) {
    if (id.empty() || id.size() > kMaxStitchIdentifierLen) {
        return false;
    }
    if (id[0] == '-' || id == "." || id == "..") {
        return false;
    }
    return std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
               c == '-';
    });
}

inline bool isValidStitchIdentifier(std::wstring_view id) {
    if (id.empty() || id.size() > kMaxStitchIdentifierLen) {
        return false;
    }
    if (id[0] == L'-' || id == L"." || id == L"..") {
        return false;
    }
    return std::all_of(id.begin(), id.end(), [](wchar_t c) {
        return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'.' ||
               c == L'_' || c == L'-';
    });
}

inline std::string_view trimStitchIdentifier(std::string_view raw) {
    auto isAsciiSpace = [](char c) {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
    };
    size_t start = 0;
    while (start < raw.size() && isAsciiSpace(raw[start])) {
        ++start;
    }
    size_t end = raw.size();
    while (end > start && isAsciiSpace(raw[end - 1])) {
        --end;
    }
    return raw.substr(start, end - start);
}

inline std::wstring_view trimStitchIdentifier(std::wstring_view raw) {
    size_t start = 0;
    while (start < raw.size() && std::iswspace(raw[start])) {
        ++start;
    }
    size_t end = raw.size();
    while (end > start && std::iswspace(raw[end - 1])) {
        --end;
    }
    return raw.substr(start, end - start);
}

inline StitchIdentifierState classifyStitchIdentifier(std::string_view raw) {
    const std::string_view trimmed = trimStitchIdentifier(raw);
    if (trimmed.empty()) {
        return StitchIdentifierState::Empty;
    }
    return isValidStitchIdentifier(trimmed) ? StitchIdentifierState::Valid : StitchIdentifierState::Invalid;
}

inline StitchIdentifierState classifyStitchIdentifier(std::wstring_view raw) {
    const std::wstring_view trimmed = trimStitchIdentifier(raw);
    if (trimmed.empty()) {
        return StitchIdentifierState::Empty;
    }
    return isValidStitchIdentifier(trimmed) ? StitchIdentifierState::Valid : StitchIdentifierState::Invalid;
}

inline std::string sanitizeStitchIdentifier(std::string_view raw) {
    const std::string_view trimmed = trimStitchIdentifier(raw);
    return isValidStitchIdentifier(trimmed) ? std::string(trimmed) : std::string();
}

inline std::wstring sanitizeStitchIdentifier(std::wstring_view raw) {
    const std::wstring_view trimmed = trimStitchIdentifier(raw);
    return isValidStitchIdentifier(trimmed) ? std::wstring(trimmed) : std::wstring();
}

struct HotkeyBinding {
    uint32_t modifiers = 0;
    uint32_t vk = 0;

    bool isDisabled() const { return vk == 0u; }
    bool operator==(const HotkeyBinding& other) const = default;
};

struct AppConfig {
    ModePref mode = ModePref::Auto;
    BufferPreset bufferPreset = BufferPreset::Balanced;
    AppLanguage language = AppLanguage::Auto;
    std::wstring outputDeviceId;
    std::wstring loopbackDeviceId;
    std::wstring monitorDeviceId;
    std::wstring usbSerial;
    std::wstring btMac;
    std::wstring wifiManualIp;
    uint16_t wifiUplinkPort = UDP_UPLINK_PORT;
    std::wstring wifiBindIp;
    float micGain = 1.0f;
    float speakerGain = 1.0f;
    float monitorGain = 1.0f;
    NoiseSuppressionMode noiseSuppression = NoiseSuppressionMode::Off;
    float rnnoiseStrength = kRnnoiseStrengthDefault;
    float legacyGateThreshold = kLegacyGateThresholdDefault;
    bool echoInterlock = true;
    bool trayNoticeShown = false;
    bool dismissDefaultMicHint = false;
    bool flashOnDisconnect = true;
    std::wstring muteHotkey = kDefaultMuteHotkey;
    bool presenceWake = true;
    bool doorSentinel = false;
    DoorSentinelAction doorSentinelAction = DoorSentinelAction::NotifyOnly;
    DoorSentinelSensitivity doorSentinelSensitivity = DoorSentinelSensitivity::Medium;
    bool roomEqEnabled = false;
    std::array<float, RoomEqBank::kNumBands> roomEqGainsDb{0.0f, 0.0f, 0.0f, 0.0f};
    bool telemetryEnabled = false;
    std::wstring telemetryWorkspaceId;
    std::wstring telemetryContextId;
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

inline bool startsWithInsensitive(const std::wstring& s, std::wstring_view prefix) {
    if (s.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::towlower(s[i]) != std::towlower(prefix[i])) return false;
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

// Authoritative language-preference parsing contract (referenced by
// scripts/watch_completion.py). Exact aliases, numeric codes, and
// case-insensitive regional prefixes (en-/en_, zh-/zh_) are normalized here;
// unknown values fall back to AppLanguage::Auto.
inline AppLanguage parseAppLanguage(const std::wstring& raw) {
    std::wstring s = detail::trimWhitespace(raw);
    if (detail::equalsInsensitive(s, L"auto") || s == L"0") return AppLanguage::Auto;
    if (detail::equalsInsensitive(s, L"en") || detail::equalsInsensitive(s, L"english") || s == L"1" ||
        detail::startsWithInsensitive(s, L"en-") || detail::startsWithInsensitive(s, L"en_")) {
        return AppLanguage::English;
    }
    if (detail::equalsInsensitive(s, L"zh") || detail::equalsInsensitive(s, L"chinese") || s == L"2" ||
        detail::startsWithInsensitive(s, L"zh-") || detail::startsWithInsensitive(s, L"zh_")) {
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

inline int rnnoiseStrengthToSliderPos(float strength) {
    float clamped = std::isfinite(strength) ? std::clamp(strength, kRnnoiseStrengthMin, kRnnoiseStrengthMax)
                                            : kRnnoiseStrengthDefault;
    return std::clamp(static_cast<int>(std::lround(clamped * 100.0f)), kRnnoiseStrengthSliderMin,
                      kRnnoiseStrengthSliderMax);
}

inline float sliderPosToRnnoiseStrength(int pos) {
    return static_cast<float>(std::clamp(pos, kRnnoiseStrengthSliderMin, kRnnoiseStrengthSliderMax)) / 100.0f;
}

inline int legacyGateThresholdToSliderPos(float threshold) {
    float clamped = std::isfinite(threshold) ? std::clamp(threshold, kLegacyGateThresholdMin, kLegacyGateThresholdMax)
                                             : kLegacyGateThresholdDefault;
    return std::clamp(static_cast<int>(std::lround(clamped * 1000.0f)), kLegacyGateSliderMin, kLegacyGateSliderMax);
}

inline float sliderPosToLegacyGateThreshold(int pos) {
    return static_cast<float>(std::clamp(pos, kLegacyGateSliderMin, kLegacyGateSliderMax)) / 1000.0f;
}

inline std::wstring formatRnnoiseStrengthValue(float strength) {
    float clamped = std::isfinite(strength) ? std::clamp(strength, kRnnoiseStrengthMin, kRnnoiseStrengthMax)
                                            : kRnnoiseStrengthDefault;
    wchar_t buf[32]{};
    std::swprintf(buf, std::size(buf), L"%.2f", clamped);
    return std::wstring(buf);
}

inline std::wstring formatLegacyGateThresholdValue(float threshold) {
    float clamped = std::isfinite(threshold) ? std::clamp(threshold, kLegacyGateThresholdMin, kLegacyGateThresholdMax)
                                             : kLegacyGateThresholdDefault;
    wchar_t buf[32]{};
    std::swprintf(buf, std::size(buf), L"%.3f", clamped);
    return std::wstring(buf);
}

inline int micGainToSliderPos(float gain) {
    return detail::gainToSliderPos(gain, kMicGainMin, kMicGainMax, kMicSliderMin, kMicSliderMax);
}

inline int speakerGainToSliderPos(float gain) {
    return detail::gainToSliderPos(gain, kSpkGainMin, kSpkGainMax, kSpkSliderMin, kSpkSliderMax);
}

inline int monitorGainToSliderPos(float gain) {
    if (!std::isfinite(gain)) return kMonitorSliderMax;
    float clamped = std::clamp(gain, kMonitorGainMin, kMonitorGainMax);
    return std::clamp(static_cast<int>(std::lround(clamped * 100.0f)), kMonitorSliderMin, kMonitorSliderMax);
}

inline float monitorSliderPosToGain(int pos) {
    int clamped = std::clamp(pos, kMonitorSliderMin, kMonitorSliderMax);
    return static_cast<float>(clamped) / 100.0f;
}

inline std::wstring formatGainValue(float gain) {
    wchar_t buf[32]{};
    std::swprintf(buf, std::size(buf), L"%.1f", gain);
    return std::wstring(buf);
}

inline std::wstring formatMonitorGainValue(float gain) {
    wchar_t buf[32]{};
    float clamped = std::isfinite(gain) ? std::clamp(gain, kMonitorGainMin, kMonitorGainMax) : kMonitorGainMax;
    std::swprintf(buf, std::size(buf), L"%.2f", clamped);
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

namespace detail {

struct HotkeyNamedKey {
    uint32_t vk;
    const wchar_t* name;
};

inline constexpr HotkeyNamedKey kHotkeyNamedKeys[] = {
    {0x20u, L"Space"},  {0x13u, L"Pause"},  {0x2Du, L"Insert"},     {0x2Eu, L"Delete"}, {0x24u, L"Home"},
    {0x23u, L"End"},    {0x21u, L"PageUp"}, {0x22u, L"PageDown"},   {0x25u, L"Left"},   {0x26u, L"Up"},
    {0x27u, L"Right"},  {0x28u, L"Down"},   {0x60u, L"Num0"},       {0x61u, L"Num1"},   {0x62u, L"Num2"},
    {0x63u, L"Num3"},   {0x64u, L"Num4"},   {0x65u, L"Num5"},       {0x66u, L"Num6"},   {0x67u, L"Num7"},
    {0x68u, L"Num8"},   {0x69u, L"Num9"},   {0x6Au, L"NumMul"},     {0x6Bu, L"NumAdd"}, {0x6Du, L"NumSub"},
    {0x6Eu, L"NumDec"}, {0x6Fu, L"NumDiv"}, {0x91u, L"ScrollLock"}, {0xBAu, L";"},      {0xBBu, L"="},
    {0xBCu, L","},      {0xBDu, L"-"},      {0xBEu, L"."},          {0xBFu, L"/"},      {0xC0u, L"`"},
    {0xDBu, L"["},      {0xDCu, L"\\"},     {0xDDu, L"]"},          {0xDEu, L"'"},
};

inline bool parseHotkeyModifierToken(const std::wstring& token, uint32_t& outFlag) {
    if (equalsInsensitive(token, L"Ctrl") || equalsInsensitive(token, L"Control")) {
        outFlag = kHotkeyModCtrl;
        return true;
    }
    if (equalsInsensitive(token, L"Alt")) {
        outFlag = kHotkeyModAlt;
        return true;
    }
    if (equalsInsensitive(token, L"Shift")) {
        outFlag = kHotkeyModShift;
        return true;
    }
    if (equalsInsensitive(token, L"Win") || equalsInsensitive(token, L"Super")) {
        outFlag = kHotkeyModWin;
        return true;
    }
    return false;
}

inline bool parseHotkeyKeyToken(const std::wstring& token, uint32_t& outVk) {
    if (token.size() == 1) {
        const wchar_t ch = static_cast<wchar_t>(std::towupper(token[0]));
        if (ch >= L'A' && ch <= L'Z') {
            outVk = static_cast<uint32_t>(ch);
            return true;
        }
        if (ch >= L'0' && ch <= L'9') {
            outVk = static_cast<uint32_t>(ch);
            return true;
        }
    }

    if ((token.size() == 2 || token.size() == 3) && (token[0] == L'F' || token[0] == L'f')) {
        uint32_t num = 0;
        bool allDigits = true;
        for (size_t i = 1; i < token.size(); ++i) {
            if (token[i] < L'0' || token[i] > L'9') {
                allDigits = false;
                break;
            }
            num = num * 10u + static_cast<uint32_t>(token[i] - L'0');
        }
        if (allDigits && num >= 1u && num <= 12u) {
            outVk = 0x70u + (num - 1u);
            return true;
        }
    }

    if (equalsInsensitive(token, L"Ins")) {
        outVk = 0x2Du;
        return true;
    }
    if (equalsInsensitive(token, L"Del")) {
        outVk = 0x2Eu;
        return true;
    }
    if (equalsInsensitive(token, L"PgUp")) {
        outVk = 0x21u;
        return true;
    }
    if (equalsInsensitive(token, L"PgDn")) {
        outVk = 0x22u;
        return true;
    }

    const auto it = std::find_if(std::begin(kHotkeyNamedKeys), std::end(kHotkeyNamedKeys),
                                 [&](const HotkeyNamedKey& entry) { return equalsInsensitive(token, entry.name); });
    if (it != std::end(kHotkeyNamedKeys)) {
        outVk = it->vk;
        return true;
    }
    return false;
}

} // namespace detail

inline bool isHotkeyFunctionKey(uint32_t vk) {
    return vk >= 0x70u && vk <= 0x7Bu;
}

inline std::wstring formatHotkeyKeyName(uint32_t vk) {
    if (vk >= static_cast<uint32_t>(L'A') && vk <= static_cast<uint32_t>(L'Z')) {
        return std::wstring(1, static_cast<wchar_t>(vk));
    }
    if (vk >= static_cast<uint32_t>(L'0') && vk <= static_cast<uint32_t>(L'9')) {
        return std::wstring(1, static_cast<wchar_t>(vk));
    }
    if (isHotkeyFunctionKey(vk)) {
        return L"F" + std::to_wstring((vk - 0x70u) + 1u);
    }
    const auto it = std::find_if(std::begin(detail::kHotkeyNamedKeys), std::end(detail::kHotkeyNamedKeys),
                                 [vk](const detail::HotkeyNamedKey& entry) { return entry.vk == vk; });
    if (it != std::end(detail::kHotkeyNamedKeys)) {
        return it->name;
    }
    return L"";
}

inline bool isValidHotkeyBinding(const HotkeyBinding& binding) {
    if ((binding.modifiers & ~kHotkeyModMask) != 0u) {
        return false;
    }
    if (binding.vk == 0u) {
        return binding.modifiers == 0u;
    }
    if (formatHotkeyKeyName(binding.vk).empty()) {
        return false;
    }
    if (binding.modifiers == 0u && !isHotkeyFunctionKey(binding.vk)) {
        return false;
    }
    return true;
}

inline std::wstring formatHotkeyBinding(const HotkeyBinding& binding) {
    if (binding.vk == 0u || !isValidHotkeyBinding(binding)) {
        return L"";
    }
    std::wstring out;
    auto appendPart = [&](const wchar_t* part) {
        if (!out.empty()) out.push_back(L'+');
        out.append(part);
    };
    if ((binding.modifiers & kHotkeyModCtrl) != 0u) appendPart(L"Ctrl");
    if ((binding.modifiers & kHotkeyModAlt) != 0u) appendPart(L"Alt");
    if ((binding.modifiers & kHotkeyModShift) != 0u) appendPart(L"Shift");
    if ((binding.modifiers & kHotkeyModWin) != 0u) appendPart(L"Win");
    const std::wstring keyName = formatHotkeyKeyName(binding.vk);
    if (!out.empty()) out.push_back(L'+');
    out.append(keyName);
    return out;
}

inline bool parseHotkeyString(const std::wstring& raw, HotkeyBinding& outBinding) {
    outBinding = HotkeyBinding{};
    const std::wstring trimmed = detail::trimWhitespace(raw);
    if (trimmed.empty()) {
        return true;
    }

    HotkeyBinding candidate;
    bool hasKey = false;
    size_t start = 0;
    while (start <= trimmed.size()) {
        const size_t plusPos = trimmed.find(L'+', start);
        const size_t end = (plusPos == std::wstring::npos) ? trimmed.size() : plusPos;
        const std::wstring token = detail::trimWhitespace(trimmed.substr(start, end - start));
        if (token.empty()) {
            return false;
        }

        uint32_t modFlag = 0;
        if (detail::parseHotkeyModifierToken(token, modFlag)) {
            if ((candidate.modifiers & modFlag) != 0u) {
                return false;
            }
            candidate.modifiers |= modFlag;
        } else {
            if (hasKey) {
                return false;
            }
            uint32_t vk = 0;
            if (!detail::parseHotkeyKeyToken(token, vk)) {
                return false;
            }
            candidate.vk = vk;
            hasKey = true;
        }

        if (plusPos == std::wstring::npos) {
            break;
        }
        start = plusPos + 1;
    }

    if (!hasKey || !isValidHotkeyBinding(candidate)) {
        return false;
    }
    outBinding = candidate;
    return true;
}

inline std::wstring parseHotkeyOrDefault(const std::wstring& raw,
                                         const std::wstring& defaultHotkey = kDefaultMuteHotkey) {
    HotkeyBinding binding;
    if (parseHotkeyString(raw, binding)) {
        return binding.isDisabled() ? L"" : formatHotkeyBinding(binding);
    }
    return defaultHotkey;
}

enum class HotkeyCaptureAction : int {
    PassThrough = 0,
    IgnoreModifier = 1,
    Cancel = 2,
    Clear = 3,
    UnsupportedKey = 4,
    InvalidNeedsModifier = 5,
    Accept = 6,
    Commit = 7
};

inline HotkeyCaptureAction classifyHotkeyCaptureKey(uint32_t vk, uint32_t modifiers, HotkeyBinding& outBinding) {
    outBinding = HotkeyBinding{};
    const uint32_t mods = modifiers & kHotkeyModMask;

    // Preserve Tab / Shift+Tab keyboard focus navigation and Alt+F4 window close.
    if (vk == 0x09u && (mods & (kHotkeyModCtrl | kHotkeyModAlt | kHotkeyModWin)) == 0u) {
        return HotkeyCaptureAction::PassThrough;
    }
    if (vk == 0x73u && mods == kHotkeyModAlt) {
        return HotkeyCaptureAction::PassThrough;
    }

    // Bare Enter commits the staged shortcut; Esc cancels; bare Backspace / Delete clears.
    if (vk == 0x0Du && mods == 0u) {
        return HotkeyCaptureAction::Commit;
    }
    if (vk == 0x1Bu && mods == 0u) {
        return HotkeyCaptureAction::Cancel;
    }
    if ((vk == 0x08u || vk == 0x2Eu) && mods == 0u) {
        return HotkeyCaptureAction::Clear;
    }

    // Ignore standalone modifier key presses while the user is composing a combo.
    if (vk == 0x10u || vk == 0x11u || vk == 0x12u || vk == 0x5Bu || vk == 0x5Cu || (vk >= 0xA0u && vk <= 0xA5u)) {
        return HotkeyCaptureAction::IgnoreModifier;
    }

    if (formatHotkeyKeyName(vk).empty()) {
        return HotkeyCaptureAction::UnsupportedKey;
    }

    const HotkeyBinding candidate{mods, vk};
    if (!isValidHotkeyBinding(candidate)) {
        return HotkeyCaptureAction::InvalidNeedsModifier;
    }

    outBinding = candidate;
    return HotkeyCaptureAction::Accept;
}

struct HotkeyRegistrationState {
    bool registered = false;
    bool suspended = false;
    HotkeyBinding binding{};
};

enum class HotkeyApplyStatus : int {
    Disabled = 0,
    AlreadyActive = 1,
    Registered = 2,
    InvalidBinding = 3,
    RegisterFailed = 4,
    RegisterFailedRestored = 5,
    RegisterFailedLost = 6
};

enum class HotkeyResumeStatus : int { NotSuspended = 0, Resumed = 1, FailedLost = 2 };

enum class HotkeyHealthStatus : uint8_t {
    Disabled = 0,
    Active = 1,
    Conflict = 2,
    RegisterFailed = 3,
};

struct HotkeyUiStatus {
    HotkeyHealthStatus health = HotkeyHealthStatus::Disabled;
    HotkeyBinding failedBinding{};

    bool hasInlineWarning() const noexcept {
        return health == HotkeyHealthStatus::Conflict || health == HotkeyHealthStatus::RegisterFailed;
    }

    bool operator==(const HotkeyUiStatus& other) const = default;
};

inline HotkeyUiStatus transitionHotkeyUiStatusAfterApply(const HotkeyUiStatus& current, HotkeyApplyStatus applyStatus,
                                                         const HotkeyBinding& requested,
                                                         bool isAlreadyRegisteredConflict) noexcept {
    switch (applyStatus) {
    case HotkeyApplyStatus::Disabled:
        return {HotkeyHealthStatus::Disabled, HotkeyBinding{}};
    case HotkeyApplyStatus::AlreadyActive:
    case HotkeyApplyStatus::Registered:
    case HotkeyApplyStatus::RegisterFailedRestored:
        return {HotkeyHealthStatus::Active, HotkeyBinding{}};
    case HotkeyApplyStatus::RegisterFailed:
    case HotkeyApplyStatus::RegisterFailedLost:
        return {isAlreadyRegisteredConflict ? HotkeyHealthStatus::Conflict : HotkeyHealthStatus::RegisterFailed,
                requested};
    case HotkeyApplyStatus::InvalidBinding:
    default:
        return current;
    }
}

inline HotkeyUiStatus transitionHotkeyUiStatusAfterResume(const HotkeyUiStatus& current,
                                                          HotkeyResumeStatus resumeStatus,
                                                          const HotkeyBinding& targetBinding,
                                                          bool isAlreadyRegisteredConflict) noexcept {
    switch (resumeStatus) {
    case HotkeyResumeStatus::Resumed:
        return {HotkeyHealthStatus::Active, HotkeyBinding{}};
    case HotkeyResumeStatus::FailedLost:
        return {isAlreadyRegisteredConflict ? HotkeyHealthStatus::Conflict : HotkeyHealthStatus::RegisterFailed,
                targetBinding};
    case HotkeyResumeStatus::NotSuspended:
    default:
        return current;
    }
}

inline bool shouldDispatchMuteHotkey(const HotkeyRegistrationState& state, bool hotkeyInputFocused) {
    return state.registered && !state.suspended && !hotkeyInputFocused;
}

template <typename UnregisterFn>
inline bool suspendHotkeyRegistration(HotkeyRegistrationState& state, UnregisterFn&& unregisterFn) {
    if (!state.registered || state.suspended) {
        return false;
    }
    unregisterFn();
    state.suspended = true;
    return true;
}

template <typename RegisterFn>
inline HotkeyResumeStatus resumeHotkeyRegistration(HotkeyRegistrationState& state, RegisterFn&& registerFn) {
    if (!state.registered || !state.suspended) {
        return HotkeyResumeStatus::NotSuspended;
    }
    if (state.binding.isDisabled()) {
        state.registered = false;
        state.suspended = false;
        state.binding = HotkeyBinding{};
        return HotkeyResumeStatus::NotSuspended;
    }
    if (registerFn(state.binding)) {
        state.suspended = false;
        return HotkeyResumeStatus::Resumed;
    }
    state.registered = false;
    state.suspended = false;
    state.binding = HotkeyBinding{};
    return HotkeyResumeStatus::FailedLost;
}

template <typename RegisterFn, typename UnregisterFn>
inline HotkeyApplyStatus applyHotkeyBindingTransaction(HotkeyRegistrationState& state, const HotkeyBinding& requested,
                                                       RegisterFn&& registerFn, UnregisterFn&& unregisterFn) {
    // Validate before touching any currently registered hotkey.
    if (!requested.isDisabled() && !isValidHotkeyBinding(requested)) {
        return HotkeyApplyStatus::InvalidBinding;
    }

    if (requested.isDisabled()) {
        if (state.registered) {
            if (!state.suspended) {
                unregisterFn();
            }
            state.registered = false;
            state.suspended = false;
            state.binding = HotkeyBinding{};
        }
        return HotkeyApplyStatus::Disabled;
    }

    if (state.registered && state.binding == requested) {
        return HotkeyApplyStatus::AlreadyActive;
    }

    const HotkeyRegistrationState prev = state;
    if (state.registered) {
        if (!state.suspended) {
            unregisterFn();
        }
        state.registered = false;
        state.suspended = false;
        state.binding = HotkeyBinding{};
    }

    if (registerFn(requested)) {
        state.registered = true;
        state.suspended = false;
        state.binding = requested;
        return HotkeyApplyStatus::Registered;
    }

    // Registration failed: attempt to restore the previously active hotkey so state stays consistent.
    if (prev.registered && !prev.binding.isDisabled()) {
        if (registerFn(prev.binding)) {
            state.registered = true;
            state.suspended = false;
            state.binding = prev.binding;
            return HotkeyApplyStatus::RegisterFailedRestored;
        }
        state.registered = false;
        state.suspended = false;
        state.binding = HotkeyBinding{};
        return HotkeyApplyStatus::RegisterFailedLost;
    }

    return HotkeyApplyStatus::RegisterFailed;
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
    appendLine(L"monitor_device_id", cfg.monitorDeviceId);
    appendLine(L"usb_serial", cfg.usbSerial);
    appendLine(L"bt_mac", cfg.btMac);
    appendLine(L"wifi_manual_ip", cfg.wifiManualIp);
    appendLine(L"wifi_uplink_port", std::to_wstring(cfg.wifiUplinkPort));
    appendLine(L"wifi_bind_ip", cfg.wifiBindIp);
    appendLine(L"mic_gain", formatGainValue(std::clamp(cfg.micGain, kMicGainMin, kMicGainMax)));
    appendLine(L"speaker_gain", formatGainValue(std::clamp(cfg.speakerGain, kSpkGainMin, kSpkGainMax)));
    appendLine(L"monitor_gain", formatMonitorGainValue(cfg.monitorGain));
    appendLine(L"noise_suppression", noiseSuppressionModeToString(cfg.noiseSuppression));
    appendLine(L"rnnoise_strength", formatRnnoiseStrengthValue(cfg.rnnoiseStrength));
    appendLine(L"noise_gate_threshold", formatLegacyGateThresholdValue(cfg.legacyGateThreshold));
    appendLine(L"noise_gate", (cfg.noiseSuppression == NoiseSuppressionMode::LegacyGate) ? L"1" : L"0");
    appendLine(L"echo_interlock", cfg.echoInterlock ? L"1" : L"0");
    appendLine(L"tray_notice_shown", cfg.trayNoticeShown ? L"1" : L"0");
    appendLine(L"dismiss_default_mic_hint", cfg.dismissDefaultMicHint ? L"1" : L"0");
    appendLine(L"flash_on_disconnect", cfg.flashOnDisconnect ? L"1" : L"0");
    appendLine(L"mute_hotkey", cfg.muteHotkey);
    appendLine(L"presence_wake", cfg.presenceWake ? L"1" : L"0");
    appendLine(L"door_sentinel", cfg.doorSentinel ? L"1" : L"0");
    appendLine(L"door_sentinel_action", doorSentinelActionToString(cfg.doorSentinelAction));
    appendLine(L"door_sentinel_sensitivity", doorSentinelSensitivityToString(cfg.doorSentinelSensitivity));
    appendLine(L"room_eq_enabled", cfg.roomEqEnabled ? L"1" : L"0");
    appendLine(L"room_eq_gains", RoomEqBank::serializeGains(cfg.roomEqGainsDb));
    appendLine(L"telemetry_enabled", cfg.telemetryEnabled ? L"1" : L"0");
    appendLine(L"telemetry_workspace_id", cfg.telemetryWorkspaceId);
    appendLine(L"telemetry_context_id", cfg.telemetryContextId);
    return out;
}

// Authoritative config.ini parsing contract (referenced by
// scripts/watch_completion.py and scripts/push-telemetry-to-stitch.mjs):
// strip leading U+FEFF, skip ';'/'#' comments, restrict keys to the
// case-insensitive [Settings] section, and let later duplicate keys win.
inline AppConfig parseAppConfigIni(const std::wstring& content) {
    AppConfig cfg;
    size_t pos = 0;
    if (!content.empty() && content[0] == static_cast<wchar_t>(0xFEFF)) {
        pos = 1;
    }

    bool inSettings = false;
    bool hasMonitorDeviceKey = false;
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
        } else if (detail::equalsInsensitive(key, L"monitor_device_id")) {
            hasMonitorDeviceKey = true;
            cfg.monitorDeviceId = val;
        } else if (detail::equalsInsensitive(key, L"usb_serial")) {
            cfg.usbSerial = val;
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
        } else if (detail::equalsInsensitive(key, L"monitor_gain")) {
            cfg.monitorGain = parseFloatClamped(val, 1.0f, kMonitorGainMin, kMonitorGainMax);
        } else if (detail::equalsInsensitive(key, L"noise_suppression")) {
            hasNoiseSuppressionKey = true;
            cfg.noiseSuppression = parseNoiseSuppressionMode(val);
        } else if (detail::equalsInsensitive(key, L"rnnoise_strength")) {
            cfg.rnnoiseStrength =
                parseFloatClamped(val, kRnnoiseStrengthDefault, kRnnoiseStrengthMin, kRnnoiseStrengthMax);
        } else if (detail::equalsInsensitive(key, L"noise_gate_threshold")) {
            cfg.legacyGateThreshold =
                parseFloatClamped(val, kLegacyGateThresholdDefault, kLegacyGateThresholdMin, kLegacyGateThresholdMax);
        } else if (detail::equalsInsensitive(key, L"noise_gate")) {
            bool parsedGate = false;
            if (parseBoolStrict(val, parsedGate)) {
                hasValidLegacyGate = true;
                legacyGateValue = parsedGate;
            }
        } else if (detail::equalsInsensitive(key, L"echo_interlock")) {
            cfg.echoInterlock = parseBoolOrDefault(val, true);
        } else if (detail::equalsInsensitive(key, L"tray_notice_shown")) {
            cfg.trayNoticeShown = parseBoolOrDefault(val, false);
        } else if (detail::equalsInsensitive(key, L"dismiss_default_mic_hint")) {
            cfg.dismissDefaultMicHint = parseBoolOrDefault(val, false);
        } else if (detail::equalsInsensitive(key, L"flash_on_disconnect")) {
            cfg.flashOnDisconnect = parseBoolOrDefault(val, true);
        } else if (detail::equalsInsensitive(key, L"mute_hotkey")) {
            cfg.muteHotkey = parseHotkeyOrDefault(val, kDefaultMuteHotkey);
        } else if (detail::equalsInsensitive(key, L"presence_wake")) {
            cfg.presenceWake = parseBoolOrDefault(val, true);
        } else if (detail::equalsInsensitive(key, L"door_sentinel")) {
            cfg.doorSentinel = parseBoolOrDefault(val, false);
        } else if (detail::equalsInsensitive(key, L"door_sentinel_action")) {
            cfg.doorSentinelAction = parseDoorSentinelAction(val);
        } else if (detail::equalsInsensitive(key, L"door_sentinel_sensitivity")) {
            cfg.doorSentinelSensitivity = parseDoorSentinelSensitivity(val);
        } else if (detail::equalsInsensitive(key, L"room_eq_enabled")) {
            cfg.roomEqEnabled = parseBoolOrDefault(val, false);
        } else if (detail::equalsInsensitive(key, L"room_eq_gains")) {
            cfg.roomEqGainsDb = RoomEqBank::parseGains(val);
        } else if (detail::equalsInsensitive(key, L"telemetry_enabled")) {
            cfg.telemetryEnabled = parseBoolOrDefault(val, false);
        } else if (detail::equalsInsensitive(key, L"telemetry_workspace_id")) {
            cfg.telemetryWorkspaceId = val;
        } else if (detail::equalsInsensitive(key, L"telemetry_context_id")) {
            cfg.telemetryContextId = val;
        }
    }

    // Older versions shared the playback endpoint. An explicit empty ID selects the system default.
    if (!hasMonitorDeviceKey) {
        cfg.monitorDeviceId = cfg.loopbackDeviceId;
    }
    if (!hasNoiseSuppressionKey && hasValidLegacyGate) {
        cfg.noiseSuppression = legacyGateValue ? NoiseSuppressionMode::LegacyGate : NoiseSuppressionMode::Off;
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

    // Strict UTF-8 first, then CP_ACP fallback for legacy ANSI INI files on Windows.
    // Note: cross-platform helper scripts (scripts/watch_completion.py and
    // scripts/push-telemetry-to-stitch.mjs) intentionally fall back to latin-1 on
    // invalid UTF-8 bytes so they remain zero-dependency across OSes.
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

    std::wstring content = serializeAppConfigIni(cfg);
    if (content.empty()) return;

    std::string utf8 = wideToUtf8(content);
    if (utf8.empty()) return;

    writeUtf8FileAtomic(iniPath, utf8, 3, 10);
}

#endif // _WIN32

} // namespace nomi
