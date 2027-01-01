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

struct RenderIdleStepResult {
    bool shouldPark = false;
    bool shouldDiscardStale = false;
    uint64_t discardUpToPos = 0ULL;
    uint32_t waitMs = kInfiniteWaitMs;
};

/**
 * Tracks idle grace timing for an active WASAPI render/monitor loop, including
 * unprimed sub-threshold ring buffer residue (e.g. a single 20 ms 16 kHz packet
 * that never reaches DriftResampler's priming threshold).
 *
 * When the resampler remains unprimed and silent without any writePos progress
 * for graceMs, the tracker marks the expired prefix up to stalledWritePos for
 * bounded discard (via AudioRingBuffer::commitRead(discardUpToPos)) so newly
 * arriving frames past stalledWritePos are preserved while expired residue
 * cannot pin the endpoint/MMCSS open or leak into later speech.
 */
struct RenderIdleTracker {
    uint64_t idleSinceMs = 0ULL;
    uint64_t stalledWritePos = 0ULL;
    bool trackingStalledResidual = false;
    bool releasedSilentTail = false;

    void reset() {
        idleSinceMs = 0ULL;
        stalledWritePos = 0ULL;
        trackingStalledResidual = false;
        releasedSilentTail = false;
    }

    void resetAfterFreshAudio(uint64_t nowMs, size_t ringAvailable, uint64_t ringWritePos) {
        if (ringAvailable > 0) {
            idleSinceMs = nowMs;
            stalledWritePos = ringWritePos;
            trackingStalledResidual = true;
        } else {
            idleSinceMs = 0ULL;
            stalledWritePos = 0ULL;
            trackingStalledResidual = false;
        }
    }

    RenderIdleStepResult evaluateBeforeWait(size_t ringAvailable, uint64_t ringWritePos, bool resamplerPrimed,
                                            uint64_t nowMs, uint64_t graceMs = kRenderIdleParkMs,
                                            uint32_t activePollWaitMs = 60u) {
        RenderIdleStepResult res;
        if (resamplerPrimed) {
            reset();
            res.waitMs = activePollWaitMs;
            return res;
        }

        if (trackingStalledResidual) {
            if (ringAvailable == 0) {
                trackingStalledResidual = false;
                stalledWritePos = 0ULL;
            } else {
                const auto staleDecision =
                    evaluateRenderIdleAction(true, true, false, false, nowMs, idleSinceMs, graceMs, activePollWaitMs);
                if (staleDecision.shouldPark && releasedSilentTail) {
                    res.shouldDiscardStale = true;
                    res.discardUpToPos = stalledWritePos;
                    res.shouldPark = (ringWritePos == stalledWritePos);
                    res.waitMs = res.shouldPark ? kInfiniteWaitMs : activePollWaitMs;
                    return res;
                }
                if (ringWritePos != stalledWritePos) {
                    stalledWritePos = ringWritePos;
                    idleSinceMs = nowMs;
                    res.waitMs = activePollWaitMs;
                    return res;
                }
                res.waitMs = staleDecision.waitMs;
                return res;
            }
        }

        const auto d = evaluateRenderIdleAction(true, true, ringAvailable > 0, false, nowMs, idleSinceMs, graceMs,
                                                activePollWaitMs);
        res.shouldPark = d.shouldPark && releasedSilentTail;
        res.waitMs = res.shouldPark ? kInfiniteWaitMs : activePollWaitMs;
        return res;
    }

    void onZeroAvailableFrames(size_t ringAvailable, uint64_t ringWritePos, bool resamplerPrimed, uint64_t nowMs) {
        if (resamplerPrimed) {
            reset();
            return;
        }
        if (ringAvailable == 0) {
            trackingStalledResidual = false;
            stalledWritePos = 0ULL;
            if (idleSinceMs == 0ULL) idleSinceMs = nowMs;
            return;
        }
        if (trackingStalledResidual && ringWritePos == stalledWritePos) {
            if (idleSinceMs == 0ULL) idleSinceMs = nowMs;
            return;
        }
        reset();
    }

    RenderIdleStepResult onPullCompleted(size_t ringAvailable, uint64_t ringWritePos, bool resamplerPrimed,
                                         bool pullSilent, uint64_t nowMs, uint64_t graceMs = kRenderIdleParkMs,
                                         uint32_t activePollWaitMs = 60u) {
        RenderIdleStepResult res;
        res.waitMs = activePollWaitMs;

        if (!pullSilent) {
            reset();
            return res;
        }
        releasedSilentTail = true;

        if (resamplerPrimed) {
            idleSinceMs = 0ULL;
            stalledWritePos = 0ULL;
            trackingStalledResidual = false;
            return res;
        }

        if (ringAvailable == 0) {
            trackingStalledResidual = false;
            stalledWritePos = 0ULL;
            if (idleSinceMs == 0ULL) {
                idleSinceMs = nowMs;
            } else if (evaluateRenderIdleAction(true, true, false, false, nowMs, idleSinceMs, graceMs, activePollWaitMs)
                           .shouldPark) {
                res.shouldPark = true;
                res.waitMs = kInfiniteWaitMs;
            }
            return res;
        }

        if (!trackingStalledResidual) {
            trackingStalledResidual = true;
            stalledWritePos = ringWritePos;
            idleSinceMs = nowMs;
            return res;
        }

        const bool timedOut =
            evaluateRenderIdleAction(true, true, false, false, nowMs, idleSinceMs, graceMs, activePollWaitMs)
                .shouldPark;
        if (timedOut) {
            res.shouldDiscardStale = true;
            res.discardUpToPos = stalledWritePos;
            res.shouldPark = (ringWritePos == stalledWritePos);
            res.waitMs = res.shouldPark ? kInfiniteWaitMs : activePollWaitMs;
            return res;
        }

        if (ringWritePos != stalledWritePos) {
            stalledWritePos = ringWritePos;
            idleSinceMs = nowMs;
        }
        return res;
    }
};

} // namespace nomi
