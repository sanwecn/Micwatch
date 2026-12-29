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
inline bool shouldSuppressMonitorEndpoint(const std::wstring& outputDeviceId,
                                          const std::wstring& monitorDeviceId,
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
inline void processAndTeeWatchMicPcm(const int16_t* pcm,
                                     size_t samples,
                                     uint32_t srcRate,
                                     bool isWirelessMode,
                                     float boost,
                                     bool noiseGate,
                                     float& gateGain,
                                     float* pushScratch,
                                     AudioRingBuffer& primaryRing,
                                     AudioRingBuffer& monitorRing,
                                     bool teeToMonitor,
                                     float& outMicLevel,
                                     BufferPreset preset = BufferPreset::Balanced,
                                     bool pushToPrimary = true) {
    if (!pcm || !pushScratch || samples == 0) return;
    if (samples > 2048) samples = 2048;

    float sumSq = 0.0f;
    const float inv32768 = 1.0f / 32768.0f;
    bool doBoost = std::fabs(boost - 1.0f) > 0.02f;

    for (size_t i = 0; i < samples; ++i) {
        float v = static_cast<float>(pcm[i]) * inv32768;
        if (doBoost) {
            v = fastTanh(v * boost);
        }
        pushScratch[i] = v;
        sumSq += v * v;
    }
    float rms = std::sqrt(sumSq / static_cast<float>(samples));
    if (noiseGate) {
        float targetG = (rms > 0.015f) ? 1.0f : 0.08f;
        gateGain += (targetG - gateGain) * (targetG > gateGain ? 0.55f : 0.10f);
        for (size_t i = 0; i < samples; ++i) {
            pushScratch[i] *= gateGain;
        }
        rms *= gateGain;
    }

    outMicLevel = std::min(1.0f, rms * 3.5f);
    size_t cap = std::min<size_t>(
        AudioRingBuffer::kCap - 1024u,
        computeMaxLatencySamples(preset, srcRate, isWirelessMode));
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
inline bool shouldRunWifiLoopback(bool wifiConnected,
                                  bool wifiDuplexActive,
                                  bool localMonitorEnabled) {
    return wifiConnected && wifiDuplexActive && !localMonitorEnabled;
}

inline bool shouldSendWifiKeepalive(bool wifiConnected,
                                    bool wifiDuplexActive,
                                    bool localMonitorEnabled) {
    return wifiConnected && (!wifiDuplexActive || localMonitorEnabled);
}

inline bool shouldBlockEchoInterlock(bool wantDuplex,
                                     bool localMonitorEnabled,
                                     bool echoInterlockEnabled,
                                     bool recentDownlinkActive) {
    return wantDuplex && !localMonitorEnabled && echoInterlockEnabled && recentDownlinkActive;
}

} // namespace nomi
