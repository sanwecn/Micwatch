#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>

#include "dsp.hpp"
#include "idle_wait_policy.hpp"
#include "protocol.hpp"
#include "rnnoise_denoiser.hpp"
#include "room_eq.hpp"

namespace nomi {

// Only the monitor consumer owns this timer. A short packet can stay below
// the priming threshold indefinitely. Remember its absolute end, not a count:
// more audio may arrive while WASAPI is waiting for the next render event.
class MonitorIdleTracker {
public:
    bool beforePull(AudioRingBuffer& ring, bool primed, uint64_t nowMs) {
        if (primed) {
            tracking_ = false;
            return false;
        }
        if (tracking_ && nowMs >= sinceMs_ && nowMs - sinceMs_ >= kRenderIdleParkMs) {
            ring.commitRead(end_);
            tracking_ = false;
            if (ring.available() == 0) return true;
        }
        const auto snap = ring.readSnapshot();
        const uint64_t end = snap.readPos + snap.available;
        if (!tracking_ || end != end_ || nowMs < sinceMs_) {
            tracking_ = true;
            sinceMs_ = nowMs;
            end_ = end;
        }
        return false;
    }

private:
    bool tracking_ = false;
    uint64_t sinceMs_ = 0;
    uint64_t end_ = 0;
};

// Both sides exchange the flag: either the consumer sees the published
// samples on its final check, or the producer signals the sleeping consumer.
class MonitorWakeGate {
public:
    bool armIfEmpty(const AudioRingBuffer& ring) {
        waiting_.exchange(true, std::memory_order_acq_rel);
        if (ring.available() == 0) return true;
        disarm();
        return false;
    }

    bool onPush() { return waiting_.exchange(false, std::memory_order_acq_rel); }
    void disarm() { waiting_.store(false, std::memory_order_release); }

private:
    std::atomic<bool> waiting_{false};
};

/**
 * Returns true if the local speaker monitor target resolves to the same render
 * endpoint as the primary virtual-mic output (which would cause doubled audio).
 *
 * When primary output is paused (outputDeviceId is empty because VB-Cable is absent),
 * primary render is NOT active on the default speaker, so local monitoring must NOT
 * be suppressed.
 */
inline bool shouldSuppressMonitorEndpoint(const std::wstring& outputDeviceId, const std::wstring& monitorDeviceId,
                                          const std::wstring& defaultRenderId = L"") {
    if (outputDeviceId.empty()) {
        return false;
    }
    if (outputDeviceId == monitorDeviceId) {
        return true;
    }
    if (monitorDeviceId.empty() && !defaultRenderId.empty() && outputDeviceId == defaultRenderId) {
        return true;
    }
    return false;
}

/**
 * Returns the effective sample rate produced in the ring buffer for a given input
 * sample rate and noise suppression mode (16 kHz wireless frames are upsampled 3x
 * to 48 kHz when RNNoise is active).
 */
inline uint32_t effectiveMicRingSampleRate(uint32_t srcRate, NoiseSuppressionMode noiseMode,
                                           const RnnoiseDenoiser* denoiser) {
    if (noiseMode == NoiseSuppressionMode::Rnnoise && denoiser && denoiser->isReady() &&
        (srcRate == RnnoiseDenoiser::kTargetRate || srcRate == RnnoiseDenoiser::kWirelessRate)) {
        return RnnoiseDenoiser::kTargetRate;
    }
    return srcRate;
}

struct MicMeterSample {
    float peakDbfs = kMicMeterFloorDbfs;
    bool clipped = false;
};

inline float clampMonitorGain(float gain) noexcept {
    if (!std::isfinite(gain)) {
        return 0.0f;
    }
    return std::clamp(gain, 0.0f, 1.0f);
}

inline float scaleMonitorSampleFloat(float sample, float monitorGain) noexcept {
    const float g = clampMonitorGain(monitorGain);
    if (g <= 0.0f) {
        return 0.0f;
    }
    return std::clamp(sample * g, -1.0f, 1.0f);
}

inline int16_t scaleMonitorSampleInt16(float sample, float monitorGain) noexcept {
    return static_cast<int16_t>(scaleMonitorSampleFloat(sample, monitorGain) * 32767.0f);
}

/**
 * Expands mono float frames into an interleaved render buffer (float32 or int16_t).
 * Writes the scaled & clamped sample to the first two channels (c < 2) and zero-pads
 * any additional channels (c >= 2). Zero heap allocations.
 */
inline void writeMonoFramesToRenderBuffer(const float* monoFrames, size_t frameCount, void* dstBuffer,
                                          uint16_t dstChannels, bool useFloat, float gain = 1.0f) noexcept {
    if (!monoFrames || !dstBuffer || frameCount == 0 || dstChannels == 0) {
        return;
    }
    const float g = clampMonitorGain(gain);
    if (useFloat) {
        float* out = static_cast<float*>(dstBuffer);
        for (size_t f = 0; f < frameCount; ++f) {
            const float s = (g <= 0.0f) ? 0.0f : std::clamp(monoFrames[f] * g, -1.0f, 1.0f);
            for (uint16_t c = 0; c < dstChannels; ++c) {
                *out++ = (c < 2) ? s : 0.0f;
            }
        }
    } else {
        int16_t* out = static_cast<int16_t*>(dstBuffer);
        for (size_t f = 0; f < frameCount; ++f) {
            const float scaled = (g <= 0.0f) ? 0.0f : std::clamp(monoFrames[f] * g, -1.0f, 1.0f);
            const int16_t s = static_cast<int16_t>(scaled * 32767.0f);
            for (uint16_t c = 0; c < dstChannels; ++c) {
                *out++ = (c < 2) ? s : static_cast<int16_t>(0);
            }
        }
    }
}

inline float linearPeakToDbfs(float peak) noexcept {
    if (!std::isfinite(peak) || peak <= 0.0f) {
        return kMicMeterFloorDbfs;
    }
    const float dbfs = 20.0f * std::log10(peak);
    return std::clamp(dbfs, kMicMeterFloorDbfs, 0.0f);
}

/**
 * Processes incoming watch mic PCM16 mono into float samples (with RNNoise neural
 * denoising, legacy RMS gate, or bypass + optional software gain boost), pushes
 * into primaryRing when pushToPrimary is true, and tees the exact same processed
 * samples into monitorRing when teeToMonitor is true.
 *
 * Zero heap allocations in all streaming paths.
 */
inline void processAndTeeWatchMicPcm(const int16_t* pcm, size_t samples, uint32_t srcRate, bool isWirelessMode,
                                     float boost, NoiseSuppressionMode noiseMode, float& gateGain, float* pushScratch,
                                     AudioRingBuffer& primaryRing, AudioRingBuffer& monitorRing, bool teeToMonitor,
                                     float& outMicLevel, BufferPreset preset = BufferPreset::Balanced,
                                     bool pushToPrimary = true, RnnoiseDenoiser* denoiser = nullptr,
                                     uint32_t* outEffectiveRate = nullptr, RoomEqBank* roomEq = nullptr,
                                     MicMeterSample* outMeter = nullptr, float rnnoiseStrength = 1.0f,
                                     float gateThreshold = 0.015f, bool batchedUsb = false) {
    if (!pcm || !pushScratch || samples == 0) {
        if (outEffectiveRate) *outEffectiveRate = srcRate;
        if (outMeter) *outMeter = MicMeterSample{};
        return;
    }
    constexpr size_t kScratchCap = 2048;
    if (samples > kScratchCap) samples = kScratchCap;

    const bool doBoost = std::fabs(boost - 1.0f) > 0.02f;
    uint32_t effectiveRate = srcRate;
    size_t outSamples = samples;
    float rms = 0.0f;
    float preClipPeakAbs = 0.0f;
    float meterPeakAbs = 0.0f;

    if (noiseMode == NoiseSuppressionMode::Rnnoise && denoiser && denoiser->isReady() &&
        (srcRate == RnnoiseDenoiser::kTargetRate || srcRate == RnnoiseDenoiser::kWirelessRate)) {
        outSamples =
            denoiser->processPcm16(pcm, samples, srcRate, pushScratch, kScratchCap, effectiveRate, rnnoiseStrength);
        if (outSamples == 0) {
            outMicLevel = 0.0f;
            if (outEffectiveRate) *outEffectiveRate = effectiveRate;
            if (outMeter) *outMeter = MicMeterSample{};
            return;
        }
        float sumSq = 0.0f;
        if (doBoost) {
            for (size_t i = 0; i < outSamples; ++i) {
                float raw = pushScratch[i] * boost;
                float a = std::fabs(raw);
                if (a > preClipPeakAbs) preClipPeakAbs = a;
                float v = fastTanh(raw);
                pushScratch[i] = v;
                sumSq += v * v;
            }
        } else {
            for (size_t i = 0; i < outSamples; ++i) {
                float raw = pushScratch[i];
                float a = std::fabs(raw);
                if (a > preClipPeakAbs) preClipPeakAbs = a;
                float v = std::clamp(raw, -1.0f, 1.0f);
                pushScratch[i] = v;
                sumSq += v * v;
            }
        }
        meterPeakAbs = preClipPeakAbs;
        rms = std::sqrt(sumSq / static_cast<float>(outSamples));
    } else {
        float sumSq = 0.0f;
        const float inv32768 = 1.0f / 32768.0f;
        if (doBoost) {
            const float scale = inv32768 * boost;
            for (size_t i = 0; i < samples; ++i) {
                float raw = static_cast<float>(pcm[i]) * scale;
                float a = std::fabs(raw);
                if (a > preClipPeakAbs) preClipPeakAbs = a;
                float v = fastTanh(raw);
                pushScratch[i] = v;
                sumSq += v * v;
            }
        } else {
            for (size_t i = 0; i < samples; ++i) {
                float v = static_cast<float>(pcm[i]) * inv32768;
                float a = std::fabs(v);
                if (a > preClipPeakAbs) preClipPeakAbs = a;
                pushScratch[i] = v;
                sumSq += v * v;
            }
        }
        meterPeakAbs = preClipPeakAbs;
        rms = std::sqrt(sumSq / static_cast<float>(samples));
        if (noiseMode == NoiseSuppressionMode::LegacyGate) {
            const float effectiveThreshold =
                std::isfinite(gateThreshold) ? std::clamp(gateThreshold, 0.005f, 0.080f) : 0.015f;
            float targetG = (rms > effectiveThreshold) ? 1.0f : 0.08f;
            gateGain += (targetG - gateGain) * (targetG > gateGain ? 0.55f : 0.10f);
            if (std::fabs(gateGain - 1.0f) > 1e-4f) {
                for (size_t i = 0; i < samples; ++i) {
                    pushScratch[i] *= gateGain;
                }
                rms *= gateGain;
                meterPeakAbs *= gateGain;
            }
        }
    }

    if (roomEq && roomEq->isEnabled()) {
        roomEq->processInPlace(pushScratch, outSamples, effectiveRate);
    }

    if (outEffectiveRate) *outEffectiveRate = effectiveRate;
    outMicLevel = std::min(1.0f, rms * 3.5f);
    if (outMeter) {
        outMeter->peakDbfs = linearPeakToDbfs(meterPeakAbs);
        outMeter->clipped = (preClipPeakAbs >= kMicClipThreshold);
    }
    size_t cap = std::min<size_t>(AudioRingBuffer::kCap - 1024u,
                                  computeMaxLatencySamples(preset, effectiveRate, isWirelessMode, batchedUsb));
    if (pushToPrimary) {
        primaryRing.push(pushScratch, outSamples, cap);
    }
    if (teeToMonitor) {
        monitorRing.push(pushScratch, outSamples, cap);
    }
}

/**
 * Policy helpers governing Wi-Fi duplex WASAPI loopback pause/resume, keepalive
 * heartbeats, and echo interlock while local speaker monitoring is active.
 */
inline bool shouldRunWifiLoopback(bool wifiConnected, bool wifiDuplexActive, bool localMonitorEnabled) {
    return wifiConnected && wifiDuplexActive && !localMonitorEnabled;
}

inline bool shouldSendWifiKeepalive(bool wifiConnected, bool wifiDuplexActive, bool localMonitorEnabled,
                                    bool loopbackReady = false) {
    return wifiConnected && (!wifiDuplexActive || localMonitorEnabled || !loopbackReady);
}

inline bool isWifiDownlinkKeepaliveDue(uint64_t nowMs, uint64_t lastDownlinkSentMs, uint64_t intervalMs = 1200u) {
    return (lastDownlinkSentMs == 0u) || (nowMs >= lastDownlinkSentMs && (nowMs - lastDownlinkSentMs) >= intervalMs);
}

inline bool shouldSendWifiFallbackKeepalive(bool wifiConnected, uint64_t nowMs, uint64_t lastDownlinkSentMs,
                                            uint64_t intervalMs = 1200u) {
    return wifiConnected && isWifiDownlinkKeepaliveDue(nowMs, lastDownlinkSentMs, intervalMs);
}

constexpr uint64_t kEchoInterlockWindowMs = 420ULL;
constexpr uint64_t kEchoBlockedHoldMs = 360ULL;

inline bool shouldBlockEchoInterlock(bool wantDuplex, bool localMonitorEnabled, bool echoInterlockEnabled,
                                     bool recentDownlinkActive) {
    return wantDuplex && !localMonitorEnabled && echoInterlockEnabled && recentDownlinkActive;
}

struct WifiUplinkEchoGateResult {
    bool echoInterlockActive = false;
    bool dropMicPacket = false;
    bool passedNonMutedMicAudio = false;
};

inline WifiUplinkEchoGateResult
evaluateWifiUplinkEchoGate(uint8_t packetType, size_t payloadLen, bool isMuted, bool wantDuplex,
                           bool localMonitorEnabled, bool echoInterlockEnabled, uint64_t lastDownlinkActiveMs,
                           uint64_t nowMs, uint64_t interlockWindowMs = kEchoInterlockWindowMs) noexcept {
    WifiUplinkEchoGateResult res{};
    const bool recentDownlink = (lastDownlinkActiveMs > 0ULL && nowMs >= lastDownlinkActiveMs &&
                                 (nowMs - lastDownlinkActiveMs) < interlockWindowMs);
    res.echoInterlockActive =
        shouldBlockEchoInterlock(wantDuplex, localMonitorEnabled, echoInterlockEnabled, recentDownlink);
    const bool isMicAudio = (packetType == TYPE_MIC_AUDIO && payloadLen > 0u);
    res.dropMicPacket = isMicAudio && res.echoInterlockActive;
    const bool isPlayableMicAudio = (packetType == TYPE_MIC_AUDIO && payloadLen >= 2u);
    res.passedNonMutedMicAudio = isPlayableMicAudio && !res.dropMicPacket && !isMuted;
    return res;
}

inline bool resolveEchoBlockedWithHold(bool duplexConnected, bool paused, bool echoInterlockEnabled,
                                       bool localMonitorEnabled, bool echoBlockedActive, uint64_t lastDownlinkActiveMs,
                                       uint64_t lastEchoBlockedMs, uint64_t lastPassedMicMs, uint64_t nowMs,
                                       uint64_t interlockWindowMs = kEchoInterlockWindowMs,
                                       uint64_t holdMs = kEchoBlockedHoldMs) noexcept {
    if (!duplexConnected || paused || !echoInterlockEnabled || localMonitorEnabled) {
        return false;
    }
    if (lastEchoBlockedMs == 0ULL) {
        return false;
    }
    if (echoBlockedActive && lastDownlinkActiveMs > 0ULL && nowMs >= lastDownlinkActiveMs &&
        (nowMs - lastDownlinkActiveMs) < interlockWindowMs) {
        return true;
    }
    if (lastPassedMicMs > 0ULL && lastPassedMicMs >= lastEchoBlockedMs) {
        return false;
    }
    return nowMs >= lastEchoBlockedMs && (nowMs - lastEchoBlockedMs) < holdMs;
}

/**
 * Evaluates the effective echo-blocked state via resolveEchoBlockedWithHold and updates
 * notifiedEchoBlocked to match. Returns true if and only if the effective state changed
 * (meaning the UI / tray should be notified via WM_APP_STATE_CHANGED).
 */
inline bool syncEffectiveEchoBlockedState(bool& notifiedEchoBlocked, bool duplexConnected, bool paused,
                                          bool echoInterlockEnabled, bool localMonitorEnabled, bool echoBlockedActive,
                                          uint64_t lastDownlinkActiveMs, uint64_t lastEchoBlockedMs,
                                          uint64_t lastPassedMicMs, uint64_t nowMs,
                                          uint64_t interlockWindowMs = kEchoInterlockWindowMs,
                                          uint64_t holdMs = kEchoBlockedHoldMs) noexcept {
    const bool effective = resolveEchoBlockedWithHold(
        duplexConnected, paused, echoInterlockEnabled, localMonitorEnabled, echoBlockedActive, lastDownlinkActiveMs,
        lastEchoBlockedMs, lastPassedMicMs, nowMs, interlockWindowMs, holdMs);
    const bool changed = (effective != notifiedEchoBlocked);
    notifiedEchoBlocked = effective;
    return changed;
}

/**
 * Computes the remaining milliseconds until resolveEchoBlockedWithHold(...) transitions
 * from true to false, assuming no new downlink audio or uplink mic frames arrive.
 *
 * Returns:
 * - UINT32_MAX (kInfiniteWaitMs) when notifiedEchoBlocked is false (no pending expiry
 *   transition to notify -> zero extra wakeups when idle).
 * - 0 when notifiedEchoBlocked is true and the effective echo-blocked state is already false.
 * - Exact positive remaining ms until max(interlockExpiry, holdExpiry) otherwise.
 */
inline uint32_t computeEchoBlockedExpiryWaitMs(bool notifiedEchoBlocked, bool duplexConnected, bool paused,
                                               bool echoInterlockEnabled, bool localMonitorEnabled,
                                               bool echoBlockedActive, uint64_t lastDownlinkActiveMs,
                                               uint64_t lastEchoBlockedMs, uint64_t lastPassedMicMs, uint64_t nowMs,
                                               uint64_t interlockWindowMs = kEchoInterlockWindowMs,
                                               uint64_t holdMs = kEchoBlockedHoldMs) noexcept {
    if (!notifiedEchoBlocked) {
        return std::numeric_limits<uint32_t>::max();
    }
    if (!resolveEchoBlockedWithHold(duplexConnected, paused, echoInterlockEnabled, localMonitorEnabled,
                                    echoBlockedActive, lastDownlinkActiveMs, lastEchoBlockedMs, lastPassedMicMs, nowMs,
                                    interlockWindowMs, holdMs)) {
        return 0u;
    }
    uint64_t expiryMs = 0ULL;
    if (echoBlockedActive && lastDownlinkActiveMs > 0ULL && nowMs >= lastDownlinkActiveMs &&
        (nowMs - lastDownlinkActiveMs) < interlockWindowMs) {
        expiryMs = std::max(expiryMs, lastDownlinkActiveMs + interlockWindowMs);
    }
    const bool clearedByPassedMic = (lastPassedMicMs > 0ULL && lastPassedMicMs >= lastEchoBlockedMs);
    if (!clearedByPassedMic && lastEchoBlockedMs > 0ULL && nowMs >= lastEchoBlockedMs &&
        (nowMs - lastEchoBlockedMs) < holdMs) {
        expiryMs = std::max(expiryMs, lastEchoBlockedMs + holdMs);
    }
    if (nowMs >= expiryMs) {
        return 0u;
    }
    const uint64_t rem = expiryMs - nowMs;
    constexpr uint64_t kMaxWait = static_cast<uint64_t>(std::numeric_limits<uint32_t>::max() - 1u);
    return static_cast<uint32_t>(std::min(rem, kMaxWait));
}

inline uint8_t buildWifiControlFlags(bool muted, bool duplexDesired) {
    return static_cast<uint8_t>((muted ? FLAG_MUTED : 0u) | (duplexDesired ? FLAG_DUPLEX : 0u));
}

inline bool shouldWantWifiDuplex(ModePref mode, uint8_t watchUplinkFlags) {
    return (mode != ModePref::WifiMic) && ((watchUplinkFlags & FLAG_DUPLEX) != 0u);
}

inline bool shouldKeepWifiDuplexOnMuteToggle(ModePref mode, bool wifiDuplexActive) {
    return (mode != ModePref::WifiMic) && wifiDuplexActive;
}

inline bool shouldResendWifiDuplexCtrl(ModePref mode, uint8_t watchUplinkFlags, uint64_t nowMs, uint64_t lastCtrlSentMs,
                                       uint64_t minIntervalMs = 500u) {
    if (mode != ModePref::WifiMic || ((watchUplinkFlags & FLAG_DUPLEX) == 0u)) {
        return false;
    }
    return (lastCtrlSentMs == 0u) || (nowMs >= lastCtrlSentMs && (nowMs - lastCtrlSentMs) >= minIntervalMs);
}

} // namespace nomi
