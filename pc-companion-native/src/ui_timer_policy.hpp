#pragma once

#include "protocol.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace nomi {

constexpr uint32_t kUiTimerIntervalMs = 60u;
constexpr uint64_t kFullStatusRefreshIntervalMs = 1000ULL;

struct UiTimerAction {
    bool startTimer = false;
    bool killTimer = false;
    bool syncFullUi = false;

    bool operator==(const UiTimerAction& other) const = default;
};

class UiTimerPolicy {
public:
    UiTimerAction onWindowShown(bool isIconic) noexcept {
        uiVisible_ = true;
        minimized_ = isIconic;
        UiTimerAction action;
        if (!isIconic && !timerRunning_) {
            timerRunning_ = true;
            action.startTimer = true;
        } else if (isIconic && timerRunning_) {
            timerRunning_ = false;
            action.killTimer = true;
        }
        return action;
    }

    UiTimerAction onHideToTray() noexcept {
        uiVisible_ = false;
        minimized_ = false;
        UiTimerAction action;
        if (timerRunning_) {
            timerRunning_ = false;
            action.killTimer = true;
        }
        return action;
    }

    // Called by restoreFromTray() after it has already synced full status before ShowWindow(SW_RESTORE).
    UiTimerAction onRestoreFromTray() noexcept {
        uiVisible_ = true;
        minimized_ = false;
        UiTimerAction action;
        if (!timerRunning_) {
            timerRunning_ = true;
            action.startTimer = true;
        }
        return action;
    }

    UiTimerAction onSizeMinimized() noexcept {
        minimized_ = true;
        UiTimerAction action;
        if (timerRunning_) {
            timerRunning_ = false;
            action.killTimer = true;
        }
        return action;
    }

    UiTimerAction onSizeRestoredOrMaximized() noexcept {
        const bool wasMinimized = minimized_;
        minimized_ = false;
        UiTimerAction action;
        if (uiVisible_ && (wasMinimized || !timerRunning_)) {
            action.syncFullUi = true;
            if (!timerRunning_) {
                timerRunning_ = true;
                action.startTimer = true;
            }
        }
        return action;
    }

    bool shouldPollTimerTick(bool isIconic) const noexcept { return uiVisible_ && !minimized_ && !isIconic; }

    bool shouldRepaintHeader(bool isIconic) const noexcept { return uiVisible_ && !minimized_ && !isIconic; }

    // Allow 1 Hz periodic full status refresh while visible even when disconnected so USB presence,
    // USB diagnostics, Wi-Fi errors/fallback, and WASAPI errors stay live without polling at 16.7 Hz.
    bool shouldPeriodicFullRefresh(bool /*connected*/, uint64_t nowMs) const noexcept {
        if (!hasFullRefresh_) return true;
        return nowMs >= lastFullRefreshMs_ && (nowMs - lastFullRefreshMs_) >= kFullStatusRefreshIntervalMs;
    }

    void markFullRefresh(uint64_t nowMs) noexcept {
        lastFullRefreshMs_ = nowMs;
        hasFullRefresh_ = true;
    }

    bool isUiVisible() const noexcept { return uiVisible_; }
    bool isMinimized() const noexcept { return minimized_; }
    bool isTimerRunning() const noexcept { return timerRunning_; }

private:
    bool uiVisible_ = false;
    bool minimized_ = false;
    bool timerRunning_ = false;
    bool hasFullRefresh_ = false;
    uint64_t lastFullRefreshMs_ = 0;
};

inline int computeRingBright(bool connected, bool muted, float smoothMic, float smoothSpk, float animPhase) noexcept {
    if (connected && muted) {
        return 0;
    }
    const float breath = 0.5f + 0.5f * std::sin(animPhase * 2.2f);
    if (connected) {
        return static_cast<int>(185.0f + 65.0f * std::min(1.0f, smoothMic + smoothSpk + breath * 0.25f));
    }
    return static_cast<int>(70.0f + 35.0f * breath);
}

inline int quantizeMeterWidthPx(float level, int trackWidthPx) noexcept {
    if (trackWidthPx <= 0) return 0;
    const float clamped = std::clamp(level, 0.0f, 1.0f);
    const float fillW = clamped * static_cast<float>(trackWidthPx);
    if (fillW <= 0.5f) return 0;
    return static_cast<int>(std::lround(fillW));
}

inline int quantizeBufferTenths(float bufferMs) noexcept {
    if (!std::isfinite(bufferMs) || bufferMs <= 0.0f) return 0;
    return static_cast<int>(std::lround(bufferMs * 10.0f));
}

struct HeaderVisualKey {
    int ringBright = 0;
    int micBarPx = 0;
    int spkBarPx = 0;
    bool connected = false;
    bool muted = false;
    bool validationHintActive = false;
    uint64_t statusRevision = 0;

    bool operator==(const HeaderVisualKey& other) const = default;
};

inline HeaderVisualKey computeHeaderVisualKey(bool connected, bool muted, float smoothMic, float smoothSpk,
                                              float animPhase, int trackWidthPx, bool showSpeakerMeter,
                                              bool validationHintActive, uint64_t statusRevision) noexcept {
    HeaderVisualKey key;
    key.ringBright = computeRingBright(connected, muted, smoothMic, smoothSpk, animPhase);
    key.micBarPx = quantizeMeterWidthPx(smoothMic, trackWidthPx);
    key.spkBarPx = showSpeakerMeter ? quantizeMeterWidthPx(smoothSpk, trackWidthPx) : 0;
    key.connected = connected;
    key.muted = connected && muted;
    key.validationHintActive = validationHintActive;
    key.statusRevision = statusRevision;
    return key;
}

inline bool hasHeaderStatusChanged(const EngineStatus& prev, const EngineStatus& next) {
    if (prev.connected != next.connected) return true;
    if (prev.muted != next.muted) return true;
    if (prev.duplexActive != next.duplexActive) return true;
    if (prev.battery != next.battery) return true;
    if (prev.dropouts != next.dropouts) return true;
    if (prev.connected && quantizeBufferTenths(prev.bufferMs) != quantizeBufferTenths(next.bufferMs)) return true;
    if (prev.vbcableFound != next.vbcableFound) return true;
    if (prev.vbCableHealth.status != next.vbCableHealth.status) return true;
    if (prev.outputPaused != next.outputPaused) return true;
    if (prev.localMonitorActive != next.localMonitorActive) return true;
    if (prev.localMonitorSuppressed != next.localMonitorSuppressed) return true;
    if (prev.transport != next.transport) return true;
    if (prev.detail != next.detail) return true;
    if (prev.wifiError != next.wifiError) return true;
    if (prev.wifiPaired != next.wifiPaired) return true;
    if (prev.errorCode != next.errorCode) return true;
    if (prev.errorSummary != next.errorSummary) return true;
    return false;
}

class HeaderDirtyTracker {
public:
    bool shouldRepaint(const HeaderVisualKey& next) const noexcept { return !hasLast_ || next != last_; }

    void recordPainted(const HeaderVisualKey& key) noexcept {
        last_ = key;
        hasLast_ = true;
    }

    void reset() noexcept { hasLast_ = false; }

private:
    bool hasLast_ = false;
    HeaderVisualKey last_{};
};

} // namespace nomi
