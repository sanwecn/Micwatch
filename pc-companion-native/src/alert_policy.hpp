#pragma once

#include "protocol.hpp"

#include <cstddef>
#include <cwchar>
#include <iterator>
#include <string>

namespace nomi {

constexpr int kLowBatteryThreshold = 15;
constexpr int kLowBatteryRearmThreshold = 20;

enum class TrayIconState { Idle = 0, Connected = 1, Muted = 2, LowBattery = 3, EchoBlocked = 4 };

enum class ConnectionActionState { Paused = 0, Searching = 1, Connected = 2 };

struct TrayAlertDecision {
    bool triggerLowBattery = false;
    bool triggerUnexpectedDisconnect = false;
    int lowBatteryPercent = -1;
    TrayIconState iconState = TrayIconState::Idle;
};

struct CollapseMonitorDecision {
    bool shouldDisableMonitor = false;
    bool shouldNotifyUser = false;
};

struct TrayRoomCalMenuState {
    bool enabled = true;
    std::wstring label;
};

constexpr bool isValidBatteryPercent(int battery) {
    return battery >= 1 && battery <= 100;
}

constexpr ConnectionActionState deriveConnectionActionState(bool connected, bool paused) noexcept {
    if (paused) {
        return ConnectionActionState::Paused;
    }
    if (connected) {
        return ConnectionActionState::Connected;
    }
    return ConnectionActionState::Searching;
}

constexpr ConnectionActionState deriveConnectionActionState(const EngineStatus& status) noexcept {
    return deriveConnectionActionState(status.connected, status.paused);
}

constexpr StrId mainWindowConnectButtonStrId(bool connected, bool paused) noexcept {
    switch (deriveConnectionActionState(connected, paused)) {
    case ConnectionActionState::Paused:
        return StrId::BtnConnect;
    case ConnectionActionState::Connected:
        return StrId::BtnDisconnect;
    case ConnectionActionState::Searching:
    default:
        return StrId::BtnPauseSearch;
    }
}

constexpr StrId trayConnectMenuStrId(bool connected, bool paused) noexcept {
    switch (deriveConnectionActionState(connected, paused)) {
    case ConnectionActionState::Paused:
        return StrId::TrayMenuConnect;
    case ConnectionActionState::Connected:
        return StrId::TrayMenuDisconnect;
    case ConnectionActionState::Searching:
    default:
        return StrId::TrayMenuPauseSearch;
    }
}

constexpr CollapseMonitorDecision evaluateWindowCollapseMonitorPolicy(bool localMonitorEnabled,
                                                                      bool trayAvailable) noexcept {
    CollapseMonitorDecision decision{};
    if (!localMonitorEnabled) {
        return decision;
    }
    decision.shouldDisableMonitor = true;
    decision.shouldNotifyUser = trayAvailable;
    return decision;
}

inline TrayRoomCalMenuState deriveTrayRoomCalMenuState(ActiveTransport activeTransport, bool muted, bool roomCalBusy,
                                                       ResolvedLanguage lang = getActiveLanguage()) {
    TrayRoomCalMenuState state;
    state.enabled = !roomCalBusy;
    state.label = tr(StrId::TrayLabRoomEqCalibrate, lang);
    if (roomCalBusy) {
        state.label += tr(StrId::TrayLabRoomEqSuffixBusy, lang);
    } else if (activeTransport != ActiveTransport::Usb) {
        state.label += tr(StrId::TrayLabRoomEqSuffixUsbRequired, lang);
    } else if (muted) {
        state.label += tr(StrId::TrayLabRoomEqSuffixWatchMuted, lang);
    }
    return state;
}

constexpr TrayIconState selectTrayIconState(bool connected, bool muted, int battery,
                                            bool echoBlocked = false) noexcept {
    if (!connected) {
        return TrayIconState::Idle;
    }
    if (muted) {
        return TrayIconState::Muted;
    }
    if (echoBlocked) {
        return TrayIconState::EchoBlocked;
    }
    if (isValidBatteryPercent(battery) && battery <= kLowBatteryThreshold) {
        return TrayIconState::LowBattery;
    }
    return TrayIconState::Connected;
}

class TrayAlertPolicy {
public:
    TrayAlertDecision update(bool connected, bool muted, int battery, bool expectedDisconnect, bool paused = false,
                             bool echoBlocked = false) {
        const bool effectiveConnected = connected && !paused;
        const bool effectiveExpected = expectedDisconnect || paused;
        TrayAlertDecision decision;
        decision.iconState = selectTrayIconState(effectiveConnected, muted, battery, echoBlocked);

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
        return update(status.connected, status.muted, status.battery, status.lastDisconnectExpected, status.paused,
                      status.echoBlocked);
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
        } else if (status.echoBlocked) {
            tip += tr(StrId::TrayTipEchoBlockedSuffix, lang);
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
