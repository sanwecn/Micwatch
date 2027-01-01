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

constexpr int kRingBrightStep = 8;

inline int computeRingBright(bool connected, bool muted, float smoothMic, float smoothSpk, float animPhase,
                             bool highContrast = false, bool echoBlocked = false) noexcept {
    if (highContrast || (connected && (muted || echoBlocked))) {
        return 0;
    }
    const float breath = 0.5f + 0.5f * std::sin(animPhase * 2.2f);
    const float raw = connected ? (185.0f + 65.0f * std::min(1.0f, smoothMic + smoothSpk + breath * 0.25f))
                                : (70.0f + 35.0f * breath);
    const int quantized = static_cast<int>(std::lround(raw / static_cast<float>(kRingBrightStep))) * kRingBrightStep;
    return std::clamp(quantized, 0, 255);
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

constexpr float kMicMeterMinDbfs = kMicMeterFloorDbfs;
constexpr float kMicMeterMaxDbfs = 0.0f;
constexpr float kMicZoneYellowDbfs = -20.0f;
constexpr float kMicZoneRedDbfs = -9.0f;
constexpr uint64_t kMicPeakHoldMs = 1500ULL;
constexpr float kMicPeakDecayDbfsPerSec = 24.0f;
constexpr uint64_t kMicClipFlashMs = 1500ULL;

inline float dbfsToMeterFraction(float dbfs) noexcept {
    if (!std::isfinite(dbfs) || dbfs <= kMicMeterMinDbfs) return 0.0f;
    if (dbfs >= kMicMeterMaxDbfs) return 1.0f;
    return (dbfs - kMicMeterMinDbfs) / (kMicMeterMaxDbfs - kMicMeterMinDbfs);
}

struct MicMeterTracker {
    float displayDbfs = kMicMeterMinDbfs;
    float peakHoldDbfs = kMicMeterMinDbfs;
    uint64_t peakHoldUntilMs = 0;
    uint64_t lastUpdateMs = 0;
    bool hasLastUpdate = false;
    uint32_t lastClipCount = 0;
    uint64_t clipFlashUntilMs = 0;

    void reset(uint32_t currentClipCount = 0) noexcept {
        displayDbfs = kMicMeterMinDbfs;
        peakHoldDbfs = kMicMeterMinDbfs;
        peakHoldUntilMs = 0;
        lastUpdateMs = 0;
        hasLastUpdate = false;
        lastClipCount = currentClipCount;
        clipFlashUntilMs = 0;
    }

    void update(bool connected, bool muted, float peakDbfs, uint32_t clipCount, uint64_t nowMs) noexcept {
        if (!connected || muted) {
            reset(clipCount);
            return;
        }

        const float clampedPeak =
            std::isfinite(peakDbfs) ? std::clamp(peakDbfs, kMicMeterMinDbfs, kMicMeterMaxDbfs) : kMicMeterMinDbfs;

        if (clampedPeak >= displayDbfs) {
            displayDbfs = clampedPeak;
        } else {
            displayDbfs += (clampedPeak - displayDbfs) * 0.35f;
            if (displayDbfs < kMicMeterMinDbfs + 0.1f) {
                displayDbfs = kMicMeterMinDbfs;
            }
        }

        if (clampedPeak > kMicMeterMinDbfs && clampedPeak >= peakHoldDbfs) {
            peakHoldDbfs = clampedPeak;
            peakHoldUntilMs = nowMs + kMicPeakHoldMs;
        } else if (peakHoldDbfs > kMicMeterMinDbfs && nowMs >= peakHoldUntilMs) {
            if (hasLastUpdate && nowMs > lastUpdateMs) {
                const float dtSec = static_cast<float>(nowMs - lastUpdateMs) / 1000.0f;
                peakHoldDbfs = std::max(clampedPeak, peakHoldDbfs - kMicPeakDecayDbfsPerSec * dtSec);
                if (peakHoldDbfs < kMicMeterMinDbfs + 0.1f) {
                    peakHoldDbfs = kMicMeterMinDbfs;
                }
            }
        }

        if (clipCount != lastClipCount) {
            lastClipCount = clipCount;
            clipFlashUntilMs = nowMs + kMicClipFlashMs;
        }

        lastUpdateMs = nowMs;
        hasLastUpdate = true;
    }

    float displayFraction() const noexcept { return dbfsToMeterFraction(displayDbfs); }
    float peakHoldFraction() const noexcept { return dbfsToMeterFraction(peakHoldDbfs); }
    bool isClipFlashActive(uint64_t nowMs) const noexcept { return clipFlashUntilMs > 0 && nowMs < clipFlashUntilMs; }
};

enum class HeaderDirtyRegion {
    None,
    HaloOnly,
    FullHeader,
};

struct PixelRect {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;

    int width() const noexcept { return std::max(0, right - left); }
    int height() const noexcept { return std::max(0, bottom - top); }
    bool empty() const noexcept { return right <= left || bottom <= top; }
    bool contains(const PixelRect& inner) const noexcept {
        return !empty() && !inner.empty() && inner.left >= left && inner.top >= top && inner.right <= right &&
               inner.bottom <= bottom;
    }

    bool operator==(const PixelRect& other) const = default;
};

inline PixelRect computeHeaderHaloRectPx(int widthPx, int heightPx, uint32_t dpi, bool showSpeakerMeter) noexcept {
    if (widthPx <= 0 || heightPx <= 0) {
        return {};
    }
    const uint32_t safeDpi = (dpi >= 96u) ? dpi : 96u;
    const float scale = static_cast<float>(safeDpi) / 96.0f;
    const float cardY = 10.0f * scale;
    const float cardH = static_cast<float>(heightPx) - 14.0f * scale;
    const float cx = 74.0f * scale;
    const float cy = cardY + cardH * 0.5f;
    const float r = (showSpeakerMeter ? 40.0f : 36.0f) * scale;
    // Half of max ring stroke (3.0 logical px) + anti-aliasing / rounding padding
    const float pad = 1.5f * scale + std::max(2.0f, std::ceil(2.0f * scale));

    const int left = std::clamp(static_cast<int>(std::floor(cx - r - pad)), 0, widthPx);
    const int top = std::clamp(static_cast<int>(std::floor(cy - r - pad)), 0, heightPx);
    const int right = std::clamp(static_cast<int>(std::ceil(cx + r + pad)), left, widthPx);
    const int bottom = std::clamp(static_cast<int>(std::ceil(cy + r + pad)), top, heightPx);
    return {left, top, right, bottom};
}

struct HeaderVisualKey {
    int ringBright = 0;
    int micBarPx = 0;
    int micPeakPx = 0;
    bool micClipActive = false;
    int spkBarPx = 0;
    bool connected = false;
    bool muted = false;
    bool echoBlocked = false;
    bool validationHintActive = false;
    bool highContrast = false;
    uint64_t statusRevision = 0;

    bool operator==(const HeaderVisualKey& other) const = default;
};

inline HeaderVisualKey computeHeaderVisualKey(bool connected, bool muted, float smoothMic, float smoothSpk,
                                              float animPhase, int trackWidthPx, bool showSpeakerMeter,
                                              bool validationHintActive, uint64_t statusRevision,
                                              float micMeterFrac = -1.0f, float micPeakFrac = 0.0f,
                                              bool micClipActive = false, bool highContrast = false,
                                              bool echoBlocked = false) noexcept {
    HeaderVisualKey key;
    const bool effectiveMuted = connected && muted;
    const bool effectiveEchoBlocked = connected && !muted && echoBlocked;
    key.ringBright =
        computeRingBright(connected, muted, smoothMic, smoothSpk, animPhase, highContrast, effectiveEchoBlocked);
    const float effectiveMicFrac = (micMeterFrac >= 0.0f) ? micMeterFrac : smoothMic;
    const bool micActive = connected && !muted && !echoBlocked;
    key.micBarPx = micActive ? quantizeMeterWidthPx(effectiveMicFrac, trackWidthPx) : 0;
    key.micPeakPx = micActive ? quantizeMeterWidthPx(micPeakFrac, trackWidthPx) : 0;
    key.micClipActive = micActive && micClipActive;
    key.spkBarPx = showSpeakerMeter ? quantizeMeterWidthPx(smoothSpk, trackWidthPx) : 0;
    key.connected = connected;
    key.muted = effectiveMuted;
    key.echoBlocked = effectiveEchoBlocked;
    key.validationHintActive = validationHintActive;
    key.highContrast = highContrast;
    key.statusRevision = statusRevision;
    return key;
}

inline bool hasHeaderStatusChanged(const EngineStatus& prev, const EngineStatus& next) {
    if (prev.connected != next.connected) return true;
    if (prev.paused != next.paused) return true;
    if (prev.muted != next.muted) return true;
    if (prev.echoBlocked != next.echoBlocked) return true;
    if (prev.duplexActive != next.duplexActive) return true;
    if (prev.battery != next.battery) return true;
    if (prev.dropouts != next.dropouts) return true;
    if (prev.connected && quantizeBufferTenths(prev.bufferMs) != quantizeBufferTenths(next.bufferMs)) return true;
    if (prev.vbcableFound != next.vbcableFound) return true;
    if (prev.outputIsVbCable != next.outputIsVbCable) return true;
    if (prev.vbCableHealth.status != next.vbCableHealth.status) return true;
    if (prev.vbCableHealth.probed != next.vbCableHealth.probed) return true;
    if (prev.vbCableHealth.isDefaultCapture() != next.vbCableHealth.isDefaultCapture()) return true;
    if (prev.outputPaused != next.outputPaused) return true;
    if (prev.localMonitorActive != next.localMonitorActive) return true;
    if (prev.localMonitorSuppressed != next.localMonitorSuppressed) return true;
    if (prev.localMonitorPlaying != next.localMonitorPlaying) return true;
    if (prev.transport != next.transport) return true;
    if (prev.detail != next.detail) return true;
    if (prev.wifiError != next.wifiError) return true;
    if (prev.wifiPaired != next.wifiPaired) return true;
    if (prev.wifiPairingPending != next.wifiPairingPending) return true;
    if (prev.wifiKeyPersistFailed != next.wifiKeyPersistFailed) return true;
    if (prev.errorCode != next.errorCode) return true;
    if (prev.errorSummary != next.errorSummary) return true;
    return false;
}

class HeaderDirtyTracker {
public:
    HeaderDirtyRegion classifyDirty(const HeaderVisualKey& next) const noexcept {
        if (!hasLast_) {
            return HeaderDirtyRegion::FullHeader;
        }
        if (next == last_) {
            return HeaderDirtyRegion::None;
        }
        if (next.micBarPx == last_.micBarPx && next.micPeakPx == last_.micPeakPx &&
            next.micClipActive == last_.micClipActive && next.spkBarPx == last_.spkBarPx &&
            next.connected == last_.connected && next.muted == last_.muted && next.echoBlocked == last_.echoBlocked &&
            next.validationHintActive == last_.validationHintActive && next.highContrast == last_.highContrast &&
            next.statusRevision == last_.statusRevision) {
            return HeaderDirtyRegion::HaloOnly;
        }
        return HeaderDirtyRegion::FullHeader;
    }

    bool shouldRepaint(const HeaderVisualKey& next) const noexcept {
        return classifyDirty(next) != HeaderDirtyRegion::None;
    }

    void recordPainted(const HeaderVisualKey& key) noexcept {
        last_ = key;
        hasLast_ = true;
    }

    void reset() noexcept { hasLast_ = false; }

private:
    bool hasLast_ = false;
    HeaderVisualKey last_{};
};

struct SensorVisualKey {
    bool connected = false;
    bool capabilitiesKnown = false;
    bool lightSupported = true;
    bool baroSupported = true;
    bool pausedOnWatch = false;
    bool lightValid = false;
    uint16_t curLux = 0;
    uint16_t baseLux = 0;
    bool baroValid = false;
    int baroDeltaDeciPa = 0;
    int baroThreshDeciPa = 0;
    int baroBaseDeciHpa = 0;
    int eqTenths[4]{0, 0, 0, 0};
    bool roomEqEnabled = false;
    bool roomCalBusy = false;
    uint8_t roomCalAnimStep = 0;
    uint32_t roomCalRev = 0;
    bool usbReady = false;
    bool watchMuted = false;

    bool operator==(const SensorVisualKey& other) const = default;
};

inline SensorVisualKey computeSensorVisualKey(bool connected, const SensorLiveSnapshot& snap, const float eqGains[4],
                                              uint64_t nowMs = 0, bool roomEqEnabled = false, bool roomCalBusy = false,
                                              uint32_t roomCalRev = 0, bool usbReady = false,
                                              bool watchMuted = false) noexcept {
    SensorVisualKey k{};
    k.connected = connected;
    k.capabilitiesKnown = connected && snap.capabilitiesKnown;
    k.lightSupported = !k.capabilitiesKnown || snap.lightSupported;
    k.baroSupported = !k.capabilitiesKnown || snap.baroSupported;
    k.pausedOnWatch = k.capabilitiesKnown && snap.pausedOnWatch;
    k.lightValid = connected && !k.pausedOnWatch && k.lightSupported && snap.lightValid;
    k.curLux = k.lightValid ? snap.currentLux : 0;
    k.baseLux = k.lightValid ? snap.baselineLux : 0;
    k.baroValid = connected && !k.pausedOnWatch && k.baroSupported && snap.baroValid;
    // Quantize barometer delta to 0.2 Pa steps so sub-noise 0.1 Pa flicker does not repaint at 8 Hz
    k.baroDeltaDeciPa = k.baroValid ? (static_cast<int>(std::lround(snap.baroDeltaPa * 5.0f)) * 2) : 0;
    k.baroThreshDeciPa = k.baroValid ? static_cast<int>(std::lround(snap.baroThresholdPa * 10.0f)) : 0;
    k.baroBaseDeciHpa = k.baroValid ? static_cast<int>(std::lround(snap.baroBaseHpa * 10.0f)) : 0;
    if (eqGains) {
        for (int i = 0; i < 4; ++i) {
            k.eqTenths[i] = static_cast<int>(std::lround(eqGains[i] * 10.0f));
        }
    }
    k.roomEqEnabled = roomEqEnabled;
    k.roomCalBusy = roomCalBusy;
    k.roomCalAnimStep = roomCalBusy ? static_cast<uint8_t>((nowMs / 60ULL) % 32ULL) : 0u;
    k.roomCalRev = roomCalRev;
    k.usbReady = usbReady;
    k.watchMuted = watchMuted;
    return k;
}

class SensorDirtyTracker {
public:
    bool shouldRepaint(const SensorVisualKey& next) const noexcept { return !hasLast_ || next != last_; }

    void recordPainted(const SensorVisualKey& key) noexcept {
        last_ = key;
        hasLast_ = true;
    }

    void reset() noexcept { hasLast_ = false; }

private:
    bool hasLast_ = false;
    SensorVisualKey last_{};
};

enum class SensorPollAction {
    Skip,
    ClearSnapshot,
    FetchSnapshot,
};

class SensorPollGate {
public:
    SensorPollAction evaluate(bool streamEnabled, bool connected, uint64_t liveSeq) noexcept {
        if (!streamEnabled || !connected) {
            const bool needClear = hasSnapshot_;
            hasSnapshot_ = false;
            lastConnected_ = false;
            return needClear ? SensorPollAction::ClearSnapshot : SensorPollAction::Skip;
        }
        if (!hasSnapshot_ || !lastConnected_ || liveSeq != lastSeq_) {
            hasSnapshot_ = true;
            lastConnected_ = true;
            lastSeq_ = liveSeq;
            return SensorPollAction::FetchSnapshot;
        }
        return SensorPollAction::Skip;
    }

    void reset() noexcept {
        hasSnapshot_ = false;
        lastConnected_ = false;
        lastSeq_ = 0;
    }

private:
    bool hasSnapshot_ = false;
    bool lastConnected_ = false;
    uint64_t lastSeq_ = 0;
};

} // namespace nomi
