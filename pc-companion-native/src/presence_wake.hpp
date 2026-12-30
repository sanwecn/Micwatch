#pragma once

#include "protocol.hpp"

#include <cstdint>

namespace nomi {

enum class DisplayPowerState : int { Unknown = -1, Off = 0, On = 1, Dimmed = 2 };

enum class PresenceWakeDecision : int {
    WakeDisplay = 0,
    IgnoredDisabled = 1,
    IgnoredDisplayNotOff = 2,
    IgnoredDisplayOffCooldown = 3,
    IgnoredPostWakeCooldown = 4
};

inline DisplayPowerState displayPowerStateFromWindowsDword(uint32_t raw) {
    switch (raw) {
    case 0u:
        return DisplayPowerState::Off;
    case 1u:
        return DisplayPowerState::On;
    case 2u:
        return DisplayPowerState::Dimmed;
    default:
        return DisplayPowerState::Unknown;
    }
}

inline const wchar_t* presenceReasonToWide(uint8_t reason) {
    switch (reason) {
    case PRESENCE_REASON_LIGHT_DROP:
        return L"LIGHT_DROP";
    case PRESENCE_REASON_LIGHT_RISE:
        return L"LIGHT_RISE";
    default:
        return L"UNKNOWN";
    }
}

inline const wchar_t* presenceDecisionToWide(PresenceWakeDecision decision) {
    switch (decision) {
    case PresenceWakeDecision::WakeDisplay:
        return L"WAKE_DISPLAY";
    case PresenceWakeDecision::IgnoredDisabled:
        return L"IGNORED_DISABLED";
    case PresenceWakeDecision::IgnoredDisplayNotOff:
        return L"IGNORED_DISPLAY_NOT_OFF";
    case PresenceWakeDecision::IgnoredDisplayOffCooldown:
        return L"IGNORED_OFF_COOLDOWN";
    case PresenceWakeDecision::IgnoredPostWakeCooldown:
        return L"IGNORED_POST_WAKE_COOLDOWN";
    }
    return L"UNKNOWN";
}

// Guards Windows display wake requests from the watch ambient-light presence detector:
//   - Only wakes when the feature is enabled AND the console display is confirmed Off.
//   - Enforces a cooldown right after display-off so the monitor backlight turning off
//     never triggers a self-wake loop on the desk watch.
//   - Enforces a post-wake refractory cooldown to suppress duplicate wake pulses.
class PresenceWakePolicy {
public:
    static constexpr uint64_t kDisplayOffCooldownMs = 6000ULL;
    static constexpr uint64_t kPostWakeCooldownMs = 5000ULL;

    void setEnabled(bool enabled) { enabled_ = enabled; }
    bool isEnabled() const { return enabled_; }

    DisplayPowerState displayState() const { return displayState_; }

    void onDisplayStateChanged(DisplayPowerState nextState, uint64_t nowMs) {
        if (nextState == DisplayPowerState::Off) {
            if (displayState_ != DisplayPowerState::Off) {
                displayOffSinceMs_ = nowMs;
            }
        } else if (nextState == DisplayPowerState::On) {
            displayOffSinceMs_ = 0ULL;
        }
        displayState_ = nextState;
    }

    PresenceWakeDecision evaluate(uint64_t nowMs) {
        if (!enabled_) {
            return PresenceWakeDecision::IgnoredDisabled;
        }
        if (displayState_ != DisplayPowerState::Off) {
            return PresenceWakeDecision::IgnoredDisplayNotOff;
        }
        if (nowMs < displayOffSinceMs_ || (nowMs - displayOffSinceMs_) < kDisplayOffCooldownMs) {
            return PresenceWakeDecision::IgnoredDisplayOffCooldown;
        }
        if (lastWakeMs_ != 0ULL && nowMs >= lastWakeMs_ && (nowMs - lastWakeMs_) < kPostWakeCooldownMs) {
            return PresenceWakeDecision::IgnoredPostWakeCooldown;
        }
        lastWakeMs_ = nowMs;
        return PresenceWakeDecision::WakeDisplay;
    }

private:
    bool enabled_ = true;
    DisplayPowerState displayState_ = DisplayPowerState::Unknown;
    uint64_t displayOffSinceMs_ = 0ULL;
    uint64_t lastWakeMs_ = 0ULL;
};

} // namespace nomi
