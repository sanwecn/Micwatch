#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>

#include "protocol.hpp"

namespace nomi {

inline constexpr uint32_t kInfiniteWaitMs = std::numeric_limits<uint32_t>::max();

inline bool isUsbAllowed(ModePref mode) {
    return mode == ModePref::Auto || mode == ModePref::Usb;
}

inline bool isWifiAllowed(ModePref mode, bool usbConnected) {
    return (mode == ModePref::Wifi) || (mode == ModePref::WifiMic) || (mode == ModePref::Auto && !usbConnected);
}

inline uint32_t clampWaitMs(uint64_t ms) {
    if (ms >= static_cast<uint64_t>(kInfiniteWaitMs - 1u)) {
        return kInfiniteWaitMs - 1u;
    }
    return static_cast<uint32_t>(ms);
}

/**
 * Computes how long wifiDiscoveryLoop should wait before the next discovery probe.
 * Returns 0 if a probe is due immediately.
 */
inline uint32_t computeDiscoveryWaitMs(uint64_t nowMs, uint64_t lastProbeMs, uint64_t probeIntervalMs) {
    if (lastProbeMs == 0 || nowMs < lastProbeMs) {
        return 0;
    }
    uint64_t elapsed = nowMs - lastProbeMs;
    if (elapsed >= probeIntervalMs) {
        return 0;
    }
    return clampWaitMs(probeIntervalMs - elapsed);
}

/**
 * Computes how long wifiUplinkLoop should wait on WSAWaitForMultipleEvents:
 * - When disconnected (and Wi-Fi allowed): kInfiniteWaitMs (wake only on incoming UDP or wake event).
 * - When connected: exact remaining time until peerTimeoutMs (6500 ms), or 0 if already timed out.
 */
inline uint32_t computeWifiUplinkWaitMs(bool wifiConnected, uint64_t nowMs, uint64_t lastRxMs,
                                        uint64_t peerTimeoutMs = 6500ULL) {
    if (!wifiConnected) {
        return kInfiniteWaitMs;
    }
    if (lastRxMs == 0 || nowMs < lastRxMs) {
        return clampWaitMs(peerTimeoutMs);
    }
    uint64_t elapsed = nowMs - lastRxMs;
    if (elapsed > peerTimeoutMs) {
        return 0;
    }
    return clampWaitMs(peerTimeoutMs - elapsed + 1ULL);
}

/**
 * Computes how long wifiDownlinkLoop should wait when the downlink queue is empty:
 * - When downlink is inactive (!wifiConnected || !wifiDuplexActive || localMonitorEnabled):
 *   returns kInfiniteWaitMs (0 Hz idle park).
 * - When active: computes the exact remaining time until the next 350 ms heartbeat and,
 *   if spkLevel > 0.0f, the exact remaining time until the 220 ms speaker meter decay
 *   (strictly > meterDecayMs, i.e. meterDecayMs + 1 ms), returning the minimum of the two.
 * - Returns 0 when either maintenance milestone is already due.
 */
inline uint32_t computeWifiDownlinkWaitMs(bool downlinkActive, uint64_t nowMs, uint64_t lastActiveMs,
                                          uint64_t lastSentMs, float spkLevel, uint64_t meterDecayMs = 220ULL,
                                          uint64_t heartbeatIntervalMs = 350ULL) {
    if (!downlinkActive) {
        return kInfiniteWaitMs;
    }

    uint64_t hbWaitMs = heartbeatIntervalMs;
    if (nowMs >= lastSentMs) {
        const uint64_t sentElapsed = nowMs - lastSentMs;
        hbWaitMs = (sentElapsed >= heartbeatIntervalMs) ? 0ULL : (heartbeatIntervalMs - sentElapsed);
    }

    uint64_t waitMs = hbWaitMs;
    if (spkLevel > 0.0f) {
        uint64_t decayWaitMs = meterDecayMs + 1ULL;
        if (nowMs >= lastActiveMs) {
            const uint64_t activeElapsed = nowMs - lastActiveMs;
            decayWaitMs = (activeElapsed > meterDecayMs) ? 0ULL : (meterDecayMs - activeElapsed + 1ULL);
        }
        waitMs = std::min(waitMs, decayWaitMs);
    }

    return clampWaitMs(waitMs);
}

inline constexpr uint32_t kLoopbackEventNoControlWaitMs = 60u;

/**
 * Computes the wait timeout (in ms) for event-driven WASAPI loopback capture:
 * - When the control wake event (loopbackWakeEvent_) is present in the wait set,
 *   returns kInfiniteWaitMs so stop/reopen signals wake immediately with 0 Hz idle polling.
 * - When the control wake event is unavailable, returns a bounded timeout
 *   (kLoopbackEventNoControlWaitMs = 60 ms) so stop and device-switch transitions
 *   cannot block forever during silence when captureEvt is not signaled.
 */
inline uint32_t computeLoopbackEventWaitMs(bool hasControlWakeEvent) {
    return hasControlWakeEvent ? kInfiniteWaitMs : kLoopbackEventNoControlWaitMs;
}

inline constexpr uint32_t kLoopbackFallbackMinPollMs = 5u;
inline constexpr uint32_t kLoopbackFallbackMaxPollMs = 40u;
inline constexpr uint32_t kLoopbackFallbackGracePolls = 10u;

/**
 * Computes the waitable-timer poll period (in ms) for the non-event-driven WASAPI loopback
 * fallback path after observing emptyPollStreak consecutive pktLen == 0 polls.
 * Keeps 5 ms during a brief grace period (50 ms) to avoid jitter on active audio, then
 * steps 5 -> 10 -> 20 -> 40 ms (below the 50 ms shared loopback buffer duration).
 */
inline uint32_t computeLoopbackFallbackPollMs(uint32_t emptyPollStreak) {
    if (emptyPollStreak <= kLoopbackFallbackGracePolls) {
        return kLoopbackFallbackMinPollMs;
    }
    if (emptyPollStreak <= kLoopbackFallbackGracePolls + 6u) {
        return 10u;
    }
    if (emptyPollStreak <= kLoopbackFallbackGracePolls + 12u) {
        return 20u;
    }
    return kLoopbackFallbackMaxPollMs;
}

struct UsbRecoveryDecision {
    bool triggerRestart = false;
    bool incrementAttempts = false;
    bool setErrorDiag = false;
    uint32_t nextWaitMs = kInfiniteWaitMs;
};

/**
 * Evaluates offline-USB recovery state and returns whether to trigger an ADB restart now
 * or how long adbWatchdogLoop should wait before the next recovery milestone.
 */
inline UsbRecoveryDecision evaluateOfflineUsbRecovery(uint64_t nowMs, uint64_t offlineSinceMs, uint64_t lastRecoveryMs,
                                                      int attempts) {
    UsbRecoveryDecision d;
    if (offlineSinceMs == 0) {
        return d;
    }
    uint64_t offlineElapsed = (nowMs >= offlineSinceMs) ? (nowMs - offlineSinceMs) : 0ULL;
    if (offlineElapsed < 2200ULL) {
        d.nextWaitMs = clampWaitMs(2200ULL - offlineElapsed);
        return d;
    }

    uint64_t recElapsed = (lastRecoveryMs > 0 && nowMs >= lastRecoveryMs) ? (nowMs - lastRecoveryMs) : 0ULL;
    if (attempts < 2) {
        if (lastRecoveryMs == 0 || recElapsed >= 12000ULL) {
            d.triggerRestart = true;
            d.incrementAttempts = true;
            d.nextWaitMs = 0;
        } else {
            d.nextWaitMs = clampWaitMs(12000ULL - recElapsed);
        }
        return d;
    }

    if (lastRecoveryMs == 0 || recElapsed >= 45000ULL) {
        d.triggerRestart = true;
        d.setErrorDiag = true;
        d.nextWaitMs = 0;
    } else if (recElapsed >= 6000ULL) {
        d.setErrorDiag = true;
        d.nextWaitMs = clampWaitMs(45000ULL - recElapsed);
    } else {
        d.nextWaitMs = clampWaitMs(6000ULL - recElapsed);
    }
    return d;
}

/**
 * Evaluates ghost-USB recovery state (USB hardware present, ADB reachable, but no online/offline/unauthorized
 * serial reported) and returns whether to trigger an ADB restart now or the exact next wait duration.
 */
inline UsbRecoveryDecision evaluateGhostUsbRecovery(uint64_t nowMs, uint64_t ghostSinceMs, uint64_t lastRecoveryMs,
                                                    int attempts) {
    UsbRecoveryDecision d;
    if (ghostSinceMs == 0) {
        return d;
    }
    uint64_t cooldownMs = (attempts == 0) ? 3000ULL : 45000ULL;
    bool sinceReady = (ghostSinceMs == 1ULL) || (nowMs >= ghostSinceMs && (nowMs - ghostSinceMs) >= 3000ULL);
    bool cooldownReady = (lastRecoveryMs == 0) || (nowMs >= lastRecoveryMs && (nowMs - lastRecoveryMs) >= cooldownMs);

    if (sinceReady && cooldownReady) {
        d.triggerRestart = true;
        d.incrementAttempts = true;
        d.nextWaitMs = 0;
        return d;
    }

    uint64_t recElapsed = (lastRecoveryMs > 0 && nowMs >= lastRecoveryMs) ? (nowMs - lastRecoveryMs) : 0ULL;
    if (attempts >= 2 && lastRecoveryMs > 0 && recElapsed >= 6000ULL) {
        d.setErrorDiag = true;
    }

    uint64_t waitForRestart = 0ULL;
    if (!sinceReady) {
        uint64_t ghostElapsed = (nowMs >= ghostSinceMs) ? (nowMs - ghostSinceMs) : 0ULL;
        waitForRestart = std::max<uint64_t>(waitForRestart, (ghostElapsed < 3000ULL) ? (3000ULL - ghostElapsed) : 0ULL);
    }
    if (!cooldownReady) {
        waitForRestart =
            std::max<uint64_t>(waitForRestart, (recElapsed < cooldownMs) ? (cooldownMs - recElapsed) : 0ULL);
    }

    uint64_t nextMs = waitForRestart;
    if (attempts >= 2 && lastRecoveryMs > 0 && recElapsed < 6000ULL) {
        uint64_t waitForDiag = 6000ULL - recElapsed;
        nextMs = (nextMs == 0ULL) ? waitForDiag : std::min(nextMs, waitForDiag);
    }
    d.nextWaitMs = (nextMs == 0ULL) ? 1u : clampWaitMs(nextMs);
    return d;
}

inline constexpr uint64_t kRenderIdleParkMs = 1500ULL;

struct RenderIdleDecision {
    bool shouldPark = false;
    uint32_t waitMs = kInfiniteWaitMs;
};

/**
 * Evaluates WASAPI primary render thread idle-parking state.
 * - When no output device is selected (!hasOutputDevice) or already parked (!renderActive):
 *   returns shouldPark=true and waitMs=kInfiniteWaitMs (0 Hz idle wakeups).
 * - While active: stays active whenever ring has pending audio or the resampler is still primed/active,
 *   or while elapsed idle time since idleSinceMs is below graceMs (default kRenderIdleParkMs = 1500 ms).
 * - Once ring stays empty and resampler is unprimed for at least graceMs, triggers parking.
 */
inline RenderIdleDecision evaluateRenderIdleAction(bool hasOutputDevice, bool renderActive, bool hasPendingAudio,
                                                   bool resamplerActive, uint64_t nowMs, uint64_t idleSinceMs,
                                                   uint64_t graceMs = kRenderIdleParkMs,
                                                   uint32_t activePollWaitMs = 60u) {
    RenderIdleDecision d;
    if (!hasOutputDevice || !renderActive) {
        d.shouldPark = true;
        d.waitMs = kInfiniteWaitMs;
        return d;
    }
    if (hasPendingAudio || resamplerActive) {
        d.shouldPark = false;
        d.waitMs = activePollWaitMs;
        return d;
    }
    if (idleSinceMs == 0ULL || nowMs < idleSinceMs) {
        d.shouldPark = false;
        d.waitMs = activePollWaitMs;
        return d;
    }
    const uint64_t idleElapsed = nowMs - idleSinceMs;
    if (idleElapsed >= graceMs) {
        d.shouldPark = true;
        d.waitMs = kInfiniteWaitMs;
        return d;
    }
    d.shouldPark = false;
    d.waitMs = activePollWaitMs;
    return d;
}

} // namespace nomi
