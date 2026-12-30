#pragma once

#include "i18n.hpp"
#include "protocol.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cwctype>
#include <string>

namespace nomi {

enum class DoorSentinelAction : int {
    NotifyOnly = 0,
    MediaPlayPause = 1,
    BossKeyMinimizeAll = 2,
};

enum class DoorSentinelDecision : uint8_t {
    Disabled = 0,
    Cooldown = 1,
    TriggerNotifyOnly = 2,
    TriggerMediaPlayPause = 3,
    TriggerBossKeyMinimizeAll = 4,
};

inline const wchar_t* doorSentinelActionToString(DoorSentinelAction action) {
    switch (action) {
    case DoorSentinelAction::NotifyOnly:
        return L"notify";
    case DoorSentinelAction::MediaPlayPause:
        return L"media_pause";
    case DoorSentinelAction::BossKeyMinimizeAll:
        return L"minimize_all";
    }
    return L"notify";
}

inline DoorSentinelAction parseDoorSentinelAction(const std::wstring& raw) {
    std::wstring s;
    for (wchar_t c : raw) {
        if (!std::iswspace(c)) {
            s.push_back(static_cast<wchar_t>(std::towlower(c)));
        }
    }
    if (s == L"media_pause" || s == L"media" || s == L"1") {
        return DoorSentinelAction::MediaPlayPause;
    }
    if (s == L"minimize_all" || s == L"boss_key" || s == L"boss" || s == L"2") {
        return DoorSentinelAction::BossKeyMinimizeAll;
    }
    return DoorSentinelAction::NotifyOnly;
}

inline const wchar_t* doorKindToWide(uint8_t kind) {
    switch (kind) {
    case DOOR_KIND_OPEN_DROP:
        return L"open_drop";
    case DOOR_KIND_CLOSE_RISE:
        return L"close_rise";
    case DOOR_KIND_SURGE:
        return L"surge";
    default:
        return L"unknown";
    }
}

inline std::wstring formatDoorPressureDelta(int16_t deltaDeciPa) {
    double pa = static_cast<double>(deltaDeciPa) / 10.0;
    wchar_t buf[32]{};
    std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%+.1f Pa", pa);
    return std::wstring(buf);
}

inline std::string formatDoorWatchBannerUtf8(const DoorPressureEvent& ev, ResolvedLanguage lang = getActiveLanguage()) {
    double pa = static_cast<double>(ev.deltaDeciPa) / 10.0;
    std::string prefix = trUtf8(StrId::WatchAlertDoorPrefix, lang);
    if (prefix.empty()) {
        prefix = "DOOR";
    }
    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "%s %+.1fPa", prefix.c_str(), pa);
    return std::string(buf);
}

class DoorSentinelPolicy {
public:
    static constexpr uint64_t kDefaultCooldownMs = 4000ULL;

    explicit DoorSentinelPolicy(uint64_t cooldownMs = kDefaultCooldownMs) : cooldownMs_(cooldownMs) {}

    void setEnabled(bool enabled) { enabled_ = enabled; }
    bool isEnabled() const { return enabled_; }

    void setAction(DoorSentinelAction action) { action_ = action; }
    DoorSentinelAction action() const { return action_; }

    void reset() {
        hasLastTrigger_ = false;
        lastTriggerMs_ = 0;
    }

    DoorSentinelDecision evaluate(uint64_t nowMs) {
        if (!enabled_) {
            return DoorSentinelDecision::Disabled;
        }
        if (hasLastTrigger_ && nowMs >= lastTriggerMs_ && (nowMs - lastTriggerMs_) < cooldownMs_) {
            return DoorSentinelDecision::Cooldown;
        }
        hasLastTrigger_ = true;
        lastTriggerMs_ = nowMs;
        switch (action_) {
        case DoorSentinelAction::MediaPlayPause:
            return DoorSentinelDecision::TriggerMediaPlayPause;
        case DoorSentinelAction::BossKeyMinimizeAll:
            return DoorSentinelDecision::TriggerBossKeyMinimizeAll;
        case DoorSentinelAction::NotifyOnly:
        default:
            return DoorSentinelDecision::TriggerNotifyOnly;
        }
    }

private:
    uint64_t cooldownMs_ = kDefaultCooldownMs;
    bool enabled_ = false;
    DoorSentinelAction action_ = DoorSentinelAction::NotifyOnly;
    bool hasLastTrigger_ = false;
    uint64_t lastTriggerMs_ = 0;
};

} // namespace nomi
