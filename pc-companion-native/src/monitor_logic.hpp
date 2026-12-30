#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>

#include "dsp.hpp"
#include "protocol.hpp"

namespace nomi {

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
 * Processes incoming watch mic PCM16 mono into float samples (with optional gain
 * boost and noise gate), pushes into primaryRing when pushToPrimary is true, and
 * tees the exact same processed samples into monitorRing when teeToMonitor is true.
 */
inline void processAndTeeWatchMicPcm(const int16_t* pcm, size_t samples, uint32_t srcRate, bool isWirelessMode,
                                     float boost, bool noiseGate, float& gateGain, float* pushScratch,
                                     AudioRingBuffer& primaryRing, AudioRingBuffer& monitorRing, bool teeToMonitor,
                                     float& outMicLevel, BufferPreset preset = BufferPreset::Balanced,
                                     bool pushToPrimary = true) {
    if (!pcm || !pushScratch || samples == 0) return;
    if (samples > 2048) samples = 2048;

    float sumSq = 0.0f;
    const float inv32768 = 1.0f / 32768.0f;
    bool doBoost = std::fabs(boost - 1.0f) > 0.02f;

    if (doBoost) {
        const float scale = inv32768 * boost;
        for (size_t i = 0; i < samples; ++i) {
            float v = fastTanh(static_cast<float>(pcm[i]) * scale);
            pushScratch[i] = v;
            sumSq += v * v;
        }
    } else {
        for (size_t i = 0; i < samples; ++i) {
            float v = static_cast<float>(pcm[i]) * inv32768;
            pushScratch[i] = v;
            sumSq += v * v;
        }
    }
    float rms = std::sqrt(sumSq / static_cast<float>(samples));
    if (noiseGate) {
        float targetG = (rms > 0.015f) ? 1.0f : 0.08f;
        gateGain += (targetG - gateGain) * (targetG > gateGain ? 0.55f : 0.10f);
        if (std::fabs(gateGain - 1.0f) > 1e-4f) {
            for (size_t i = 0; i < samples; ++i) {
                pushScratch[i] *= gateGain;
            }
            rms *= gateGain;
        }
    }

    outMicLevel = std::min(1.0f, rms * 3.5f);
    size_t cap =
        std::min<size_t>(AudioRingBuffer::kCap - 1024u, computeMaxLatencySamples(preset, srcRate, isWirelessMode));
    if (pushToPrimary) {
        primaryRing.push(pushScratch, samples, cap);
    }
    if (teeToMonitor) {
        monitorRing.push(pushScratch, samples, cap);
    }
}

/**
 * Policy helpers governing Wi-Fi duplex WASAPI loopback pause/resume, keepalive
 * heartbeats, and echo interlock while local speaker monitoring is active.
 */
inline bool shouldRunWifiLoopback(bool wifiConnected, bool wifiDuplexActive, bool localMonitorEnabled) {
    return wifiConnected && wifiDuplexActive && !localMonitorEnabled;
}

inline bool shouldSendWifiKeepalive(bool wifiConnected, bool wifiDuplexActive, bool localMonitorEnabled) {
    return wifiConnected && (!wifiDuplexActive || localMonitorEnabled);
}

inline bool shouldBlockEchoInterlock(bool wantDuplex, bool localMonitorEnabled, bool echoInterlockEnabled,
                                     bool recentDownlinkActive) {
    return wantDuplex && !localMonitorEnabled && echoInterlockEnabled && recentDownlinkActive;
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
