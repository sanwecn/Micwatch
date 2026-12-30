#pragma once

#include "protocol.hpp"

#include <cstddef>
#include <cwchar>
#include <iterator>
#include <string>

namespace nomi {

constexpr int kLowBatteryThreshold = 15;
constexpr int kLowBatteryRearmThreshold = 20;

enum class TrayIconState { Idle = 0, Connected = 1, Muted = 2, LowBattery = 3 };

struct TrayAlertDecision {
    bool triggerLowBattery = false;
    bool triggerUnexpectedDisconnect = false;
    int lowBatteryPercent = -1;
    TrayIconState iconState = TrayIconState::Idle;
};

constexpr bool isValidBatteryPercent(int battery) {
    return battery >= 1 && battery <= 100;
}

constexpr TrayIconState selectTrayIconState(bool connected, bool muted, int battery) {
    if (!connected) {
        return TrayIconState::Idle;
    }
    if (muted) {
        return TrayIconState::Muted;
    }
    if (isValidBatteryPercent(battery) && battery <= kLowBatteryThreshold) {
        return TrayIconState::LowBattery;
    }
    return TrayIconState::Connected;
}

class TrayAlertPolicy {
public:
    TrayAlertDecision update(bool connected, bool muted, int battery, bool expectedDisconnect, bool paused = false) {
        const bool effectiveConnected = connected && !paused;
        const bool effectiveExpected = expectedDisconnect || paused;
        TrayAlertDecision decision;
        decision.iconState = selectTrayIconState(effectiveConnected, muted, battery);

        if (effectiveConnected) {
            if (!wasConnected_) {
                // Re-arm low-battery alert on every fresh connection/reconnect.
                lowBatteryArmed_ = true;
            }
            wasConnected_ = true;

            if (isValidBatteryPercent(battery)) {
                if (battery <= kLowBatteryThreshold) {
                    if (lowBatteryArmed_) {
                        lowBatteryArmed_ = false;
                        decision.triggerLowBattery = true;
                        decision.lowBatteryPercent = battery;
                    }
                } else if (battery >= kLowBatteryRearmThreshold) {
                    lowBatteryArmed_ = true;
                }
            }
        } else {
            if (wasConnected_) {
                if (!effectiveExpected) {
                    decision.triggerUnexpectedDisconnect = true;
                }
                wasConnected_ = false;
                lowBatteryArmed_ = true;
            }
        }

        return decision;
    }

    TrayAlertDecision update(const EngineStatus& status) {
        return update(status.connected, status.muted, status.battery, status.lastDisconnectExpected, status.paused);
    }

    void reset() {
        wasConnected_ = false;
        lowBatteryArmed_ = true;
    }

    bool isLowBatteryArmed() const { return lowBatteryArmed_; }

private:
    bool wasConnected_ = false;
    bool lowBatteryArmed_ = true;
};

inline std::wstring formatTrayTooltip(const EngineStatus& status, size_t maxChars = 127,
                                      ResolvedLanguage lang = getActiveLanguage()) {
    std::wstring tip;
    if (status.paused) {
        tip = tr(StrId::TrayTipPaused, lang);
    } else if (!status.connected) {
        tip = tr(StrId::TrayTipDisconnected, lang);
    } else {
        tip = L"Micwatch · ";
        tip += status.transport.empty() ? tr(StrId::TrayTipConnectedFallback, lang) : status.transport;
        if (status.muted) {
            tip += tr(StrId::TrayTipMutedSuffix, lang);
        }
        if (isValidBatteryPercent(status.battery)) {
            wchar_t battBuf[64]{};
            if (status.battery <= kLowBatteryThreshold) {
                std::swprintf(battBuf, std::size(battBuf), tr(StrId::TrayTipLowBatteryFmt, lang), status.battery);
            } else {
                std::swprintf(battBuf, std::size(battBuf), tr(StrId::TrayTipBatteryFmt, lang), status.battery);
            }
            tip += battBuf;
        } else {
            tip += tr(StrId::TrayTipBatteryUnknown, lang);
        }
    }

    if (tip.size() > maxChars) {
        tip.resize(maxChars);
    }
    return tip;
}

} // namespace nomi
