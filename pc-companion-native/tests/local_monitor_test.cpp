// Unit tests for local speaker monitor PCM teeing, duplicate-device suppression
// (including paused empty primary output semantics), and Wi-Fi duplex loopback pause/resume.

#include "../src/alert_policy.hpp"
#include "../src/dsp.hpp"
#include "../src/idle_wait_policy.hpp"
#include "../src/monitor_logic.hpp"
#include "../src/protocol.hpp"
#include "../src/ui_timer_policy.hpp"

#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

namespace {

bool approxEq(float a, float b, float eps = 1e-5f) {
    return std::fabs(a - b) <= eps;
}

void testProcessedPcmTeeingAndIndependentResamplers() {
    nomi::AudioRingBuffer primaryRing;
    nomi::AudioRingBuffer monitorRing;
    float scratch[2048]{};
    float gateGain = 1.0f;

    int16_t pcm[480]{};
    for (size_t i = 0; i < 480; ++i) {
        float s = 0.45f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / 48000.0f);
        pcm[i] = static_cast<int16_t>(s * 32767.0f);
    }

    // 1. Monitoring inactive: only primaryRing receives samples
    float lvlInactive = 0.0f;
    nomi::processAndTeeWatchMicPcm(pcm, 480, 48000, false, 1.5f, nomi::NoiseSuppressionMode::Off, gateGain, scratch,
                                   primaryRing, monitorRing, false, lvlInactive);

    assert(primaryRing.available() == 480);
    assert(monitorRing.available() == 0);
    assert(lvlInactive > 0.1f);

    primaryRing.clear();
    monitorRing.clear();

    // 2. Monitoring active with boost + noise gate: both rings receive identical processed samples
    float lvlActive = 0.0f;
    gateGain = 0.5f;
    nomi::processAndTeeWatchMicPcm(pcm, 480, 48000, false, 1.8f, nomi::NoiseSuppressionMode::LegacyGate, gateGain,
                                   scratch, primaryRing, monitorRing, true, lvlActive);

    assert(primaryRing.available() == 480);
    assert(monitorRing.available() == 480);
    assert(lvlActive > 0.1f);

    for (size_t i = 0; i < 480; ++i) {
        float p = primaryRing.peekAt(i);
        float m = monitorRing.peekAt(i);
        assert(approxEq(p, m, 1e-6f));
        assert(approxEq(p, scratch[i], 1e-6f));
    }

    // 3. Primary paused (pushToPrimary = false) still tees processed PCM to monitorRing
    primaryRing.clear();
    monitorRing.clear();
    float lvlPaused = 0.0f;
    nomi::processAndTeeWatchMicPcm(pcm, 480, 48000, false, 1.0f, nomi::NoiseSuppressionMode::Off, gateGain, scratch,
                                   primaryRing, monitorRing, true, lvlPaused, nomi::BufferPreset::Balanced,
                                   /*pushToPrimary=*/false);
    assert(primaryRing.available() == 0);
    assert(monitorRing.available() == 480);

    // 4. Low-level noise with noise gate active attenuates both rings identically
    int16_t quietPcm[480]{};
    for (size_t i = 0; i < 480; ++i) {
        quietPcm[i] = static_cast<int16_t>((i % 2 == 0) ? 100 : -100);
    }
    primaryRing.clear();
    monitorRing.clear();
    float gateBefore = gateGain;
    float lvlQuiet = 0.0f;
    nomi::processAndTeeWatchMicPcm(quietPcm, 480, 48000, true, 1.0f, nomi::NoiseSuppressionMode::LegacyGate, gateGain,
                                   scratch, primaryRing, monitorRing, true, lvlQuiet);

    assert(gateGain < gateBefore);
    assert(primaryRing.available() == 480);
    assert(monitorRing.available() == 480);
    for (size_t i = 0; i < 480; ++i) {
        assert(approxEq(primaryRing.peekAt(i), monitorRing.peekAt(i), 1e-6f));
    }

    // 5. Independent DriftResamplers pull from primary (48kHz) and monitor (44.1kHz)
    primaryRing.clear();
    monitorRing.clear();
    gateGain = 1.0f;
    for (int f = 0; f < 4; ++f) {
        float lvl = 0.0f;
        nomi::processAndTeeWatchMicPcm(pcm, 480, 48000, false, 1.0f, nomi::NoiseSuppressionMode::Off, gateGain, scratch,
                                       primaryRing, monitorRing, true, lvl);
    }
    assert(primaryRing.available() == 1920);
    assert(monitorRing.available() == 1920);

    nomi::DriftResampler primaryResampler;
    nomi::DriftResampler monitorResampler;
    float outPrimary[480]{};
    float outMonitor[441]{};
    primaryResampler.pull(primaryRing, outPrimary, 480, 48000, 48000, 14.0f);
    monitorResampler.pull(monitorRing, outMonitor, 441, 48000, 44100, 14.0f);

    float energyPrimary = 0.0f;
    float energyMonitor = 0.0f;
    for (float v : outPrimary) energyPrimary += v * v;
    for (float v : outMonitor) energyMonitor += v * v;
    assert(energyPrimary > 1.0f);
    assert(energyMonitor > 1.0f);
    assert(primaryRing.available() < 1920);
    assert(monitorRing.available() < 1920);

    std::printf("[PASS] Processed PCM teeing and independent resamplers\n");
}

void testDuplicateDeviceSuppression() {
    const std::wstring kVbCable = L"{0.0.0.00000000}.{vb-cable-input}";
    const std::wstring kSpeaker = L"{0.0.0.00000000}.{realtek-speaker}";
    const std::wstring kHeadset = L"{0.0.0.00000000}.{usb-headset}";

    // Exact match (explicit IDs) -> suppress
    assert(nomi::shouldSuppressMonitorEndpoint(kSpeaker, kSpeaker, kSpeaker));
    assert(nomi::shouldSuppressMonitorEndpoint(kVbCable, kVbCable, kSpeaker));

    // Monitor empty (default endpoint) and explicit output equals defaultRenderId -> suppress
    assert(nomi::shouldSuppressMonitorEndpoint(kSpeaker, L"", kSpeaker));

    // Paused primary output (outputDeviceId empty because VB-Cable is missing):
    // MUST NOT suppress local monitoring regardless of monitorDeviceId or defaultRenderId!
    assert(!nomi::shouldSuppressMonitorEndpoint(L"", L"", kSpeaker));
    assert(!nomi::shouldSuppressMonitorEndpoint(L"", L"", L""));
    assert(!nomi::shouldSuppressMonitorEndpoint(L"", kSpeaker, kSpeaker));
    assert(!nomi::shouldSuppressMonitorEndpoint(L"", kHeadset, kSpeaker));

    // Distinct explicit devices (VB-Cable output + physical speaker monitor) -> allow
    assert(!nomi::shouldSuppressMonitorEndpoint(kVbCable, kSpeaker, kSpeaker));
    assert(!nomi::shouldSuppressMonitorEndpoint(kVbCable, kHeadset, kSpeaker));

    // VB-Cable output + empty monitor (resolves to default speaker != VB-Cable) -> allow
    assert(!nomi::shouldSuppressMonitorEndpoint(kVbCable, L"", kSpeaker));

    // Empty defaultRenderId fallback when monitor is empty and output is non-empty -> allow
    assert(!nomi::shouldSuppressMonitorEndpoint(kVbCable, L"", L""));

    std::printf("[PASS] Duplicate-device suppression (including paused empty output)\n");
}

class WifiMonitorHarness {
public:
    std::atomic<bool> wifiConnected{false};
    std::atomic<bool> wifiDuplexActive{false};
    std::atomic<bool> localMonitorEnabled{false};
    std::atomic<bool> echoInterlock{true};

    bool wifiLoopbackRunning = false;
    bool monitorRunning = false;
    int startLoopbackCount = 0;
    int stopLoopbackCount = 0;
    int keepaliveCount = 0;
    std::vector<std::string> events;
    std::wstring monitorDeviceId;

    void syncWifiLoopback() {
        bool shouldRun =
            nomi::shouldRunWifiLoopback(wifiConnected.load(), wifiDuplexActive.load(), localMonitorEnabled.load());
        if (shouldRun && !wifiLoopbackRunning) {
            wifiLoopbackRunning = true;
            ++startLoopbackCount;
            events.push_back("startLoopback");
        } else if (!shouldRun && wifiLoopbackRunning) {
            wifiLoopbackRunning = false;
            ++stopLoopbackCount;
            events.push_back("stopLoopback");
        }
    }

    void onWifiConnected(bool wantDuplex) {
        wifiConnected.store(true);
        wifiDuplexActive.store(wantDuplex);
        syncWifiLoopback();
        if (!wifiLoopbackRunning) {
            ++keepaliveCount;
            events.push_back("keepalive");
        }
    }

    void onWifiDuplexChanged(bool wantDuplex) {
        wifiDuplexActive.store(wantDuplex);
        syncWifiLoopback();
    }

    void onWifiDisconnect() {
        wifiDuplexActive.store(false);
        if (wifiConnected.exchange(false)) {
            syncWifiLoopback();
        }
    }

    void onWifiTickKeepalive() {
        if (nomi::shouldSendWifiKeepalive(wifiConnected.load(), wifiDuplexActive.load(), localMonitorEnabled.load())) {
            ++keepaliveCount;
            events.push_back("keepalive");
        }
    }

    bool isEchoBlocked(bool recentDownlink) const {
        return nomi::shouldBlockEchoInterlock(wifiDuplexActive.load(), localMonitorEnabled.load(), echoInterlock.load(),
                                              recentDownlink);
    }

    void setLocalMonitor(bool enabled, const std::wstring& devId = L"") {
        if (!enabled) {
            if (!localMonitorEnabled.load() && !monitorRunning) return;
            monitorRunning = false;
            events.push_back("stopMonitor");
            localMonitorEnabled.store(false);
            syncWifiLoopback();
            return;
        }
        localMonitorEnabled.store(true);
        syncWifiLoopback();
        if (wifiConnected.load()) {
            ++keepaliveCount;
            events.push_back("keepalive");
        }
        monitorDeviceId = devId;
        monitorRunning = true;
        events.push_back("startMonitor");
    }
};

void testWifiDuplexLoopbackPauseAndResume() {
    // Case 1: Enable and disable monitor while Wi-Fi duplex is active
    {
        WifiMonitorHarness h;
        h.onWifiConnected(true);
        assert(h.wifiLoopbackRunning);
        assert(h.startLoopbackCount == 1);
        assert(h.isEchoBlocked(true));

        h.events.clear();
        h.setLocalMonitor(true, L"speaker-1");
        assert(!h.wifiLoopbackRunning);
        assert(h.wifiDuplexActive.load());
        assert(h.monitorRunning);
        assert(h.stopLoopbackCount == 1);
        assert(!h.isEchoBlocked(true));

        assert(h.events.size() == 3);
        assert(h.events[0] == "stopLoopback");
        assert(h.events[1] == "keepalive");
        assert(h.events[2] == "startMonitor");

        int kaBefore = h.keepaliveCount;
        h.onWifiTickKeepalive();
        assert(h.keepaliveCount == kaBefore + 1);

        h.events.clear();
        h.setLocalMonitor(false);
        assert(!h.monitorRunning);
        assert(h.wifiLoopbackRunning);
        assert(h.startLoopbackCount == 2);
        assert(h.events.size() == 2);
        assert(h.events[0] == "stopMonitor");
        assert(h.events[1] == "startLoopback");
    }

    // Case 2: Duplex turned off while monitoring -> loopback must NOT resume when monitor stops
    {
        WifiMonitorHarness h;
        h.onWifiConnected(true);
        assert(h.wifiLoopbackRunning);

        h.setLocalMonitor(true, L"speaker-1");
        assert(!h.wifiLoopbackRunning);

        h.onWifiDuplexChanged(false);
        assert(!h.wifiDuplexActive.load());

        h.setLocalMonitor(false);
        assert(!h.monitorRunning);
        assert(!h.wifiLoopbackRunning);
        assert(h.startLoopbackCount == 1);
    }

    // Case 3: Wi-Fi disconnects while monitoring -> loopback must NOT resume when monitor stops
    {
        WifiMonitorHarness h;
        h.onWifiConnected(true);
        h.setLocalMonitor(true, L"speaker-1");
        h.onWifiDisconnect();
        h.setLocalMonitor(false);
        assert(!h.wifiLoopbackRunning);
        assert(h.startLoopbackCount == 1);
    }

    // Case 4: Monitor already enabled when Wi-Fi duplex connects -> loopback stays paused until monitor turns off
    {
        WifiMonitorHarness h;
        h.setLocalMonitor(true, L"speaker-1");
        assert(h.monitorRunning);

        h.onWifiConnected(true);
        assert(!h.wifiLoopbackRunning);
        assert(h.startLoopbackCount == 0);
        assert(h.keepaliveCount >= 1);

        h.setLocalMonitor(false);
        assert(!h.monitorRunning);
        assert(h.wifiLoopbackRunning);
        assert(h.startLoopbackCount == 1);
    }

    std::printf("[PASS] Wi-Fi duplex loopback pause/resume and keepalives\n");
}

void testMicPeakDbfsAndClipDetection() {
    nomi::AudioRingBuffer primaryRing;
    nomi::AudioRingBuffer monitorRing;
    float scratch[2048]{};
    float gateGain = 1.0f;
    float micLevel = 0.0f;

    // 1. Empty frame resets meter to floor without clipping
    {
        nomi::MicMeterSample meter{};
        meter.peakDbfs = -10.0f;
        meter.clipped = true;
        nomi::processAndTeeWatchMicPcm(nullptr, 0, 48000, false, 1.0f, nomi::NoiseSuppressionMode::Off, gateGain,
                                       scratch, primaryRing, monitorRing, false, micLevel, nomi::BufferPreset::Balanced,
                                       true, nullptr, nullptr, nullptr, &meter);
        assert(approxEq(meter.peakDbfs, nomi::kMicMeterFloorDbfs, 1e-4f));
        assert(!meter.clipped);
    }

    // 2. Unboosted half-scale sine (~0.5 -> -6.02 dBFS, no clip)
    int16_t halfScalePcm[480]{};
    for (size_t i = 0; i < 480; ++i) {
        float s = 0.5f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / 48000.0f);
        halfScalePcm[i] = static_cast<int16_t>(s * 32768.0f);
    }
    {
        nomi::MicMeterSample meter{};
        nomi::processAndTeeWatchMicPcm(halfScalePcm, 480, 48000, false, 1.0f, nomi::NoiseSuppressionMode::Off, gateGain,
                                       scratch, primaryRing, monitorRing, false, micLevel, nomi::BufferPreset::Balanced,
                                       true, nullptr, nullptr, nullptr, &meter);
        assert(meter.peakDbfs > -6.3f && meter.peakDbfs < -5.8f);
        assert(!meter.clipped);
    }

    // 3. Unboosted full-scale sample (>= 0.99f -> ~0 dBFS, clipped = true)
    int16_t fullScalePcm[480]{};
    fullScalePcm[10] = 32767;
    {
        nomi::MicMeterSample meter{};
        nomi::processAndTeeWatchMicPcm(fullScalePcm, 480, 48000, false, 1.0f, nomi::NoiseSuppressionMode::Off, gateGain,
                                       scratch, primaryRing, monitorRing, false, micLevel, nomi::BufferPreset::Balanced,
                                       true, nullptr, nullptr, nullptr, &meter);
        assert(meter.peakDbfs > -0.1f && meter.peakDbfs <= 0.0f);
        assert(meter.clipped);
    }

    // 4. fastTanh-boosted frame: 0.5 * 3.0x = 1.5 pre-clip (fastTanh compresses output < 1.0, yet pre-clip flags clip!)
    {
        primaryRing.clear();
        nomi::MicMeterSample meter{};
        nomi::processAndTeeWatchMicPcm(halfScalePcm, 480, 48000, false, 3.0f, nomi::NoiseSuppressionMode::Off, gateGain,
                                       scratch, primaryRing, monitorRing, false, micLevel, nomi::BufferPreset::Balanced,
                                       true, nullptr, nullptr, nullptr, &meter);
        assert(approxEq(meter.peakDbfs, 0.0f, 1e-4f));
        assert(meter.clipped);
        // Verify fastTanh indeed compressed the output below 1.0 while meter still caught the pre-clip peak
        float maxOut = 0.0f;
        for (size_t i = 0; i < 480; ++i) {
            maxOut = std::max(maxOut, std::fabs(scratch[i]));
        }
        assert(maxOut < 0.98f);
    }

    // 5. LegacyGate frame: quiet noise is gated down (no clip); loud boosted frame still sets clip
    {
        int16_t quietPcm[480]{};
        for (size_t i = 0; i < 480; ++i) {
            quietPcm[i] = static_cast<int16_t>((i % 2 == 0) ? 100 : -100);
        }
        gateGain = 0.1f;
        nomi::MicMeterSample quietMeter{};
        nomi::processAndTeeWatchMicPcm(quietPcm, 480, 48000, false, 1.0f, nomi::NoiseSuppressionMode::LegacyGate,
                                       gateGain, scratch, primaryRing, monitorRing, false, micLevel,
                                       nomi::BufferPreset::Balanced, true, nullptr, nullptr, nullptr, &quietMeter);
        assert(quietMeter.peakDbfs <= -58.0f);
        assert(!quietMeter.clipped);

        gateGain = 0.2f;
        nomi::MicMeterSample loudMeter{};
        nomi::processAndTeeWatchMicPcm(halfScalePcm, 480, 48000, false, 3.0f, nomi::NoiseSuppressionMode::LegacyGate,
                                       gateGain, scratch, primaryRing, monitorRing, false, micLevel,
                                       nomi::BufferPreset::Balanced, true, nullptr, nullptr, nullptr, &loudMeter);
        assert(loudMeter.clipped);
    }

    // 6. RNNoise frame: unboosted speech-like tone produces valid dBFS; boosted RNNoise frame detects pre-clip peak
    {
        nomi::RnnoiseDenoiser denoiser;
        assert(denoiser.isReady());
        nomi::MicMeterSample rnUnboosted{};
        nomi::MicMeterSample rnBoosted{};
        for (int f = 0; f < 4; ++f) {
            nomi::processAndTeeWatchMicPcm(halfScalePcm, 480, 48000, false, 1.0f, nomi::NoiseSuppressionMode::Rnnoise,
                                           gateGain, scratch, primaryRing, monitorRing, false, micLevel,
                                           nomi::BufferPreset::Balanced, true, &denoiser, nullptr, nullptr,
                                           &rnUnboosted);
        }
        assert(rnUnboosted.peakDbfs >= nomi::kMicMeterFloorDbfs && rnUnboosted.peakDbfs <= 0.0f);

        for (int f = 0; f < 4; ++f) {
            nomi::processAndTeeWatchMicPcm(halfScalePcm, 480, 48000, false, 4.0f, nomi::NoiseSuppressionMode::Rnnoise,
                                           gateGain, scratch, primaryRing, monitorRing, false, micLevel,
                                           nomi::BufferPreset::Balanced, true, &denoiser, nullptr, nullptr, &rnBoosted);
        }
        assert(rnBoosted.peakDbfs > rnUnboosted.peakDbfs || approxEq(rnBoosted.peakDbfs, 0.0f, 1e-3f));
        assert(rnBoosted.clipped);
    }

    std::printf("[PASS] Pre-clip peak dBFS and clip detection across bypass, boost, LegacyGate, and RNNoise\n");
}

void testMonitorGainScalingWithoutAlteringPrimaryRing() {
    // 1. Clamping edge cases
    assert(approxEq(nomi::clampMonitorGain(-0.5f), 0.0f));
    assert(approxEq(nomi::clampMonitorGain(0.0f), 0.0f));
    assert(approxEq(nomi::clampMonitorGain(0.5f), 0.5f));
    assert(approxEq(nomi::clampMonitorGain(1.0f), 1.0f));
    assert(approxEq(nomi::clampMonitorGain(2.5f), 1.0f));
    assert(approxEq(nomi::clampMonitorGain(std::nanf("")), 0.0f));
    assert(approxEq(nomi::clampMonitorGain(INFINITY), 0.0f));

    // 2. Float & int16 monitor sample scaling at 0% (mute), 50%, 100% (unity), and >1.0 clamped
    assert(approxEq(nomi::scaleMonitorSampleFloat(0.8f, 0.0f), 0.0f));
    assert(approxEq(nomi::scaleMonitorSampleFloat(-0.8f, 0.0f), 0.0f));
    assert(nomi::scaleMonitorSampleInt16(0.8f, 0.0f) == 0);
    assert(nomi::scaleMonitorSampleInt16(-0.8f, 0.0f) == 0);

    assert(approxEq(nomi::scaleMonitorSampleFloat(0.8f, 0.5f), 0.4f));
    assert(approxEq(nomi::scaleMonitorSampleFloat(-0.8f, 0.5f), -0.4f));
    assert(nomi::scaleMonitorSampleInt16(0.8f, 0.5f) == static_cast<int16_t>(0.4f * 32767.0f));
    assert(nomi::scaleMonitorSampleInt16(-0.8f, 0.5f) == static_cast<int16_t>(-0.4f * 32767.0f));

    assert(approxEq(nomi::scaleMonitorSampleFloat(0.8f, 1.0f), 0.8f));
    assert(approxEq(nomi::scaleMonitorSampleFloat(0.8f, 3.0f), 0.8f));
    assert(approxEq(nomi::scaleMonitorSampleFloat(1.5f, 1.0f), 1.0f));
    assert(approxEq(nomi::scaleMonitorSampleFloat(-1.5f, 1.0f), -1.0f));
    assert(nomi::scaleMonitorSampleInt16(0.8f, 1.0f) == static_cast<int16_t>(0.8f * 32767.0f));
    assert(nomi::scaleMonitorSampleInt16(1.5f, 1.0f) == 32767);
    assert(nomi::scaleMonitorSampleInt16(-1.5f, 1.0f) == -32767);

    // 3. Verify monitor render scaling does not alter primaryRing samples even with high micGain boost
    nomi::AudioRingBuffer primaryRing;
    nomi::AudioRingBuffer monitorRing;
    float scratch[2048]{};
    float gateGain = 1.0f;
    float micLevel = 0.0f;

    int16_t pcm[480]{};
    for (size_t i = 0; i < 480; ++i) {
        float s = 0.35f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / 48000.0f);
        pcm[i] = static_cast<int16_t>(s * 32767.0f);
    }

    nomi::processAndTeeWatchMicPcm(pcm, 480, 48000, false, 4.0f, nomi::NoiseSuppressionMode::Off, gateGain, scratch,
                                   primaryRing, monitorRing, true, micLevel);
    assert(primaryRing.available() == 480);
    assert(monitorRing.available() == 480);

    std::vector<float> primaryBefore(480);
    for (size_t i = 0; i < 480; ++i) {
        primaryBefore[i] = primaryRing.peekAt(i);
    }

    // Pull monitor samples and scale at 0% and 25%: primaryRing remains completely untouched
    float monScaledZeroPeak = 0.0f;
    float monScaledQuarterPeak = 0.0f;
    float primaryPeak = 0.0f;
    for (size_t i = 0; i < 480; ++i) {
        float m = monitorRing.peekAt(i);
        float p = primaryRing.peekAt(i);
        assert(approxEq(p, primaryBefore[i], 1e-6f));
        monScaledZeroPeak = std::max(monScaledZeroPeak, std::fabs(nomi::scaleMonitorSampleFloat(m, 0.0f)));
        monScaledQuarterPeak = std::max(monScaledQuarterPeak, std::fabs(nomi::scaleMonitorSampleFloat(m, 0.25f)));
        primaryPeak = std::max(primaryPeak, std::fabs(p));
    }
    assert(monScaledZeroPeak == 0.0f);
    assert(primaryPeak > 0.7f);
    assert(approxEq(monScaledQuarterPeak, primaryPeak * 0.25f, 1e-4f));

    std::printf("[PASS] Monitor gain scaling (0%%, 50%%, 100%%, clamping) without altering primaryRing\n");
}

void testWifiDuplexFallbackKeepalivesWhenLoopbackFails() {
    // 1. Policy helper: loopbackReady=false keeps keepalives enabled even in active duplex without local monitor
    assert(!nomi::shouldSendWifiKeepalive(false, false, false, false));
    assert(!nomi::shouldSendWifiKeepalive(false, true, false, false));
    assert(nomi::shouldSendWifiKeepalive(true, false, false, false));
    assert(nomi::shouldSendWifiKeepalive(true, true, true, true));
    assert(nomi::shouldSendWifiKeepalive(true, true, false, false));
    assert(!nomi::shouldSendWifiKeepalive(true, true, false, true));

    // 2. Overflow/underflow safety when nowMs < lastDownlinkSentMs (e.g. cross-thread clock advance)
    assert(!nomi::isWifiDownlinkKeepaliveDue(1000u, 1001u, 1200u));
    assert(!nomi::shouldSendWifiFallbackKeepalive(true, 1000u, 1001u, 1200u));
    assert(nomi::isWifiDownlinkKeepaliveDue(1000u, 0u, 1200u));
    assert(!nomi::shouldSendWifiFallbackKeepalive(false, 5000u, 0u, 1200u));

    // 3. Simulate Wi-Fi Duplex connect where wifiLoopbackRunning_ is true, local monitor is off,
    //    and WASAPI loopback fails to open (loopbackReady=false, zero loopback frames emitted).
    const bool wifiConnected = true;
    const bool wifiDuplexActive = true;
    const bool localMonitorEnabled = false;
    const bool wifiLoopbackRunning = true;
    bool loopbackReady = false;
    uint64_t lastDownlinkSentMs = 0u;
    std::vector<uint64_t> heartbeatTimestamps;

    // On connect (t = 1000 ms): loopback thread started, but WASAPI endpoint is not ready -> immediate heartbeat
    const uint64_t connectMs = 1000u;
    assert(wifiLoopbackRunning);
    if (nomi::shouldSendWifiKeepalive(wifiConnected, wifiDuplexActive, localMonitorEnabled, loopbackReady)) {
        heartbeatTimestamps.push_back(connectMs);
        lastDownlinkSentMs = connectMs;
    }
    assert(heartbeatTimestamps.size() == 1u);
    assert(heartbeatTimestamps[0] == 1000u);

    // Run 10 seconds of 20 ms uplink ticks while WASAPI loopback repeatedly fails to open:
    // watch timeout is 6500 ms; fallback keepalive must fire every 1200 ms with max gap <= 1200 ms.
    uint64_t maxGapMs = 0u;
    for (uint64_t now = connectMs + 20u; now <= connectMs + 10000u; now += 20u) {
        if (nomi::shouldSendWifiFallbackKeepalive(wifiConnected, now, lastDownlinkSentMs, 1200u)) {
            uint64_t gap = now - heartbeatTimestamps.back();
            if (gap > maxGapMs) maxGapMs = gap;
            heartbeatTimestamps.push_back(now);
            lastDownlinkSentMs = now;
        }
    }
    assert(heartbeatTimestamps.size() == 9u); // t = 1000, 2200, 3400, 4600, 5800, 7000, 8200, 9400, 10600
    assert(maxGapMs == 1200u);
    assert(maxGapMs < 6500u);

    // 4. When WASAPI loopback recovers and delivers frames/heartbeats every 350 ms,
    //    fallback keepalives emit zero redundant heartbeats.
    loopbackReady = true;
    assert(!nomi::shouldSendWifiKeepalive(wifiConnected, wifiDuplexActive, localMonitorEnabled, loopbackReady));
    uint64_t startHealthyMs = 12000u;
    lastDownlinkSentMs = startHealthyMs;
    size_t fallbackCountDuringHealthy = 0u;
    for (uint64_t now = startHealthyMs + 20u; now <= startHealthyMs + 5000u; now += 20u) {
        if ((now - lastDownlinkSentMs) >= 350u) {
            lastDownlinkSentMs = now; // simulated healthy loopback audio/heartbeat
        }
        if (nomi::shouldSendWifiFallbackKeepalive(wifiConnected, now, lastDownlinkSentMs, 1200u)) {
            ++fallbackCountDuringHealthy;
            lastDownlinkSentMs = now;
        }
    }
    assert(fallbackCountDuringHealthy == 0u);

    // 5. If healthy loopback later stalls (no frames for >= 1200 ms), fallback keepalive resumes automatically.
    uint64_t stallCheckMs = lastDownlinkSentMs + 1200u;
    assert(nomi::shouldSendWifiFallbackKeepalive(wifiConnected, stallCheckMs, lastDownlinkSentMs, 1200u));

    std::printf("[PASS] Wi-Fi duplex fallback keepalives stay active when WASAPI loopback fails or stalls\n");
}

void testWriteMonoFramesToRenderBuffer() {
    // 1. Null / zero-frame / zero-channel guards are safe no-ops
    {
        float dst[4] = {0.25f, 0.25f, 0.25f, 0.25f};
        const float src[2] = {0.5f, -0.5f};
        nomi::writeMonoFramesToRenderBuffer(nullptr, 2, dst, 2, true);
        nomi::writeMonoFramesToRenderBuffer(src, 0, dst, 2, true);
        nomi::writeMonoFramesToRenderBuffer(src, 2, nullptr, 2, true);
        nomi::writeMonoFramesToRenderBuffer(src, 2, dst, 0, true);
        for (float v : dst) {
            assert(approxEq(v, 0.25f));
        }
    }

    const float samples[5] = {0.0f, 0.5f, -0.75f, 1.5f, -2.0f};

    // 2. Mono (1ch) float & int16 with unity default gain and boundary clipping
    {
        float outF[5]{};
        nomi::writeMonoFramesToRenderBuffer(samples, 5, outF, 1, /*useFloat=*/true);
        assert(approxEq(outF[0], 0.0f));
        assert(approxEq(outF[1], 0.5f));
        assert(approxEq(outF[2], -0.75f));
        assert(approxEq(outF[3], 1.0f));
        assert(approxEq(outF[4], -1.0f));

        int16_t outI[5]{};
        nomi::writeMonoFramesToRenderBuffer(samples, 5, outI, 1, /*useFloat=*/false);
        assert(outI[0] == 0);
        assert(outI[1] == static_cast<int16_t>(0.5f * 32767.0f));
        assert(outI[2] == static_cast<int16_t>(-0.75f * 32767.0f));
        assert(outI[3] == 32767);
        assert(outI[4] == -32767);
    }

    // 3. Stereo (2ch) float & int16 with monitor gain scaling (0.5f)
    {
        float outF[5 * 2]{};
        nomi::writeMonoFramesToRenderBuffer(samples, 5, outF, 2, /*useFloat=*/true, 0.5f);
        for (size_t f = 0; f < 5; ++f) {
            const float expected = nomi::scaleMonitorSampleFloat(samples[f], 0.5f);
            assert(approxEq(outF[f * 2 + 0], expected));
            assert(approxEq(outF[f * 2 + 1], expected));
        }

        int16_t outI[5 * 2]{};
        nomi::writeMonoFramesToRenderBuffer(samples, 5, outI, 2, /*useFloat=*/false, 0.5f);
        for (size_t f = 0; f < 5; ++f) {
            const int16_t expected = nomi::scaleMonitorSampleInt16(samples[f], 0.5f);
            assert(outI[f * 2 + 0] == expected);
            assert(outI[f * 2 + 1] == expected);
        }
    }

    // 4. Multichannel (6ch and 8ch) zero-padding for channels >= 2
    for (uint16_t ch : {static_cast<uint16_t>(6), static_cast<uint16_t>(8)}) {
        std::vector<float> outF(5 * ch, 99.0f);
        nomi::writeMonoFramesToRenderBuffer(samples, 5, outF.data(), ch, /*useFloat=*/true, 1.0f);
        for (size_t f = 0; f < 5; ++f) {
            const float expected = nomi::scaleMonitorSampleFloat(samples[f], 1.0f);
            assert(approxEq(outF[f * ch + 0], expected));
            assert(approxEq(outF[f * ch + 1], expected));
            for (uint16_t c = 2; c < ch; ++c) {
                assert(outF[f * ch + c] == 0.0f);
            }
        }

        std::vector<int16_t> outI(5 * ch, 12345);
        nomi::writeMonoFramesToRenderBuffer(samples, 5, outI.data(), ch, /*useFloat=*/false, 0.75f);
        for (size_t f = 0; f < 5; ++f) {
            const int16_t expected = nomi::scaleMonitorSampleInt16(samples[f], 0.75f);
            assert(outI[f * ch + 0] == expected);
            assert(outI[f * ch + 1] == expected);
            for (uint16_t c = 2; c < ch; ++c) {
                assert(outI[f * ch + c] == 0);
            }
        }
    }

    // 5. Gain clamping edge cases (0.0, negative, NaN, Inf -> mute; >1.0 -> clamped to 1.0)
    for (float muteGain : {0.0f, -0.5f, std::nanf(""), INFINITY}) {
        float outF[5 * 6];
        std::fill(std::begin(outF), std::end(outF), 1.0f);
        nomi::writeMonoFramesToRenderBuffer(samples, 5, outF, 6, /*useFloat=*/true, muteGain);
        for (float v : outF) {
            assert(v == 0.0f);
        }

        int16_t outI[5 * 6];
        std::fill(std::begin(outI), std::end(outI), static_cast<int16_t>(100));
        nomi::writeMonoFramesToRenderBuffer(samples, 5, outI, 6, /*useFloat=*/false, muteGain);
        for (int16_t v : outI) {
            assert(v == 0);
        }
    }

    {
        float outOverF[5 * 2]{};
        nomi::writeMonoFramesToRenderBuffer(samples, 5, outOverF, 2, /*useFloat=*/true, 3.0f);
        assert(approxEq(outOverF[2], 0.5f));
        assert(approxEq(outOverF[3], 0.5f));

        int16_t outOverI[5 * 2]{};
        nomi::writeMonoFramesToRenderBuffer(samples, 5, outOverI, 2, /*useFloat=*/false, 3.0f);
        assert(outOverI[2] == static_cast<int16_t>(0.5f * 32767.0f));
        assert(outOverI[3] == static_cast<int16_t>(0.5f * 32767.0f));
    }

    std::printf("[PASS] writeMonoFramesToRenderBuffer (mono/stereo/6ch/8ch, float/int16, clipping & gain)\n");
}

void testEchoBlockedDebounceHoldAndImmediateClear() {
    // 1. Active downlink within interlock window -> true
    assert(nomi::resolveEchoBlockedWithHold(true, false, true, false, true, 1000ULL, 1000ULL, 0ULL, 1100ULL));
    assert(nomi::resolveEchoBlockedWithHold(true, false, true, false, true, 1000ULL, 1000ULL, 0ULL, 1419ULL));

    // 2. Interlock ended (echoBlockedActive=false), NO new mic frame passed through ->
    //    360ms visual hold stays true until 1660ms to avoid flicker during DTX/silence
    assert(nomi::resolveEchoBlockedWithHold(true, false, true, false, false, 1000ULL, 1300ULL, 0ULL, 1500ULL));
    assert(nomi::resolveEchoBlockedWithHold(true, false, true, false, false, 1000ULL, 1300ULL, 0ULL, 1659ULL));

    // 3. Past 360ms hold window -> cleanly clears to false
    assert(!nomi::resolveEchoBlockedWithHold(true, false, true, false, false, 1000ULL, 1300ULL, 0ULL, 1660ULL));
    assert(!nomi::resolveEchoBlockedWithHold(true, false, true, false, true, 1000ULL, 1000ULL, 0ULL, 1420ULL));

    // 4. First passed-through non-muted mic frame at 1500ms immediately cancels hold (no delay to 1660ms)
    assert(!nomi::resolveEchoBlockedWithHold(true, false, true, false, false, 1000ULL, 1300ULL, 1500ULL, 1500ULL));
    assert(!nomi::resolveEchoBlockedWithHold(true, false, true, false, false, 1000ULL, 1300ULL, 1500ULL, 1550ULL));

    // 5. Older passed-through frame before lastEchoBlockedMs does NOT cancel a newer block/hold
    assert(nomi::resolveEchoBlockedWithHold(true, false, true, false, false, 1000ULL, 1300ULL, 900ULL, 1500ULL));

    // 6. Immediate clear on disconnect, pause, non-duplex, echoInterlock=false, localMonitor=true, or zero timestamp
    assert(!nomi::resolveEchoBlockedWithHold(false, false, true, false, true, 1000ULL, 1000ULL, 0ULL, 1050ULL));
    assert(!nomi::resolveEchoBlockedWithHold(true, true, true, false, true, 1000ULL, 1000ULL, 0ULL, 1050ULL));
    assert(!nomi::resolveEchoBlockedWithHold(true, false, false, false, true, 1000ULL, 1000ULL, 0ULL, 1050ULL));
    assert(!nomi::resolveEchoBlockedWithHold(true, false, true, true, true, 1000ULL, 1000ULL, 0ULL, 1050ULL));
    assert(!nomi::resolveEchoBlockedWithHold(true, false, true, false, true, 1000ULL, 0ULL, 0ULL, 1050ULL));

    std::printf("[PASS] echoBlocked debounce hold and immediate clear conditions\n");
}

void testEchoBlockedToPassThroughLinkage() {
    constexpr int kTrackW = 270;
    constexpr size_t kMicFrameBytes = 640u; // 20ms @ 16kHz PCM16

    // Simulated engine state matching transports.hpp + main.cpp
    uint64_t lastDownlinkActiveMs = 0ULL;
    bool echoBlockedActive = false;
    uint64_t lastEchoBlockedMs = 0ULL;
    uint64_t lastPassedMicMs = 0ULL;
    nomi::MicMeterTracker micMeter;
    nomi::HeaderDirtyTracker dirtyTracker;

    auto resolveUiEchoBlocked = [&](bool connected, bool paused, uint64_t nowMs) {
        return nomi::resolveEchoBlockedWithHold(connected, paused, true, false, echoBlockedActive, lastDownlinkActiveMs,
                                                lastEchoBlockedMs, lastPassedMicMs, nowMs);
    };

    // Step 1 (1000 ms): active speaker downlink triggers echo interlock
    lastDownlinkActiveMs = 1000ULL;
    echoBlockedActive = true;
    lastEchoBlockedMs = 1000ULL;

    // Step 2 (1300 ms): uplink mic frame arrives within 420ms window -> dropped, echoBlocked=true, meter suppressed
    {
        const uint64_t now = 1300ULL;
        const auto gate = nomi::evaluateWifiUplinkEchoGate(nomi::TYPE_MIC_AUDIO, kMicFrameBytes, false, true, false,
                                                           true, lastDownlinkActiveMs, now);
        assert(gate.echoInterlockActive);
        assert(gate.dropMicPacket);
        assert(!gate.passedNonMutedMicAudio);
        echoBlockedActive = true;
        lastEchoBlockedMs = now;

        const bool uiEcho = resolveUiEchoBlocked(true, false, now);
        assert(uiEcho);
        micMeter.update(true, false || uiEcho, nomi::kMicMeterFloorDbfs, 0u, now);
        const auto key = nomi::computeHeaderVisualKey(true, false, 0.0f, 0.5f, 0.4f, kTrackW, true, false, 1,
                                                      micMeter.displayFraction(), micMeter.peakHoldFraction(),
                                                      micMeter.isClipFlashActive(now), false, uiEcho);
        assert(key.echoBlocked);
        assert(key.micBarPx == 0);
        assert(key.micPeakPx == 0);
        dirtyTracker.recordPainted(key);
    }

    // Step 3 (1450 ms): 420ms audio window ended, heartbeat arrives (no new mic audio frame) ->
    // visual debounce hold stays active to avoid flicker while idle/DTX
    {
        const uint64_t now = 1450ULL;
        const auto gate = nomi::evaluateWifiUplinkEchoGate(nomi::TYPE_HEARTBEAT, 0u, false, true, false, true,
                                                           lastDownlinkActiveMs, now);
        assert(!gate.echoInterlockActive);
        assert(!gate.dropMicPacket);
        assert(!gate.passedNonMutedMicAudio);
        echoBlockedActive = false;

        assert(resolveUiEchoBlocked(true, false, now));
    }

    // Step 4 (1500 ms): first valid non-muted mic frame arrives after 420ms window ->
    // NOT dropped (audio gating NOT extended), immediately cancels hold and restores real status & meter level
    {
        const uint64_t now = 1500ULL;
        const auto gate = nomi::evaluateWifiUplinkEchoGate(nomi::TYPE_MIC_AUDIO, kMicFrameBytes, false, true, false,
                                                           true, lastDownlinkActiveMs, now);
        assert(!gate.echoInterlockActive);
        assert(!gate.dropMicPacket);
        assert(gate.passedNonMutedMicAudio);
        echoBlockedActive = false;
        lastPassedMicMs = now;

        const bool uiEcho = resolveUiEchoBlocked(true, false, now);
        assert(!uiEcho);

        // Live speech peak (-12 dBFS) is immediately reflected in MicMeterTracker and HeaderVisualKey
        micMeter.update(true, false || uiEcho, -12.0f, 0u, now);
        assert(micMeter.displayFraction() > 0.5f);
        assert(micMeter.peakHoldFraction() > 0.5f);

        const auto key = nomi::computeHeaderVisualKey(true, false, 0.55f, 0.0f, 0.5f, kTrackW, true, false, 1,
                                                      micMeter.displayFraction(), micMeter.peakHoldFraction(),
                                                      micMeter.isClipFlashActive(now), false, uiEcho);
        assert(!key.echoBlocked);
        assert(!key.muted);
        assert(key.micBarPx > 0);
        assert(key.micPeakPx > 0);
        assert(dirtyTracker.classifyDirty(key) == nomi::HeaderDirtyRegion::FullHeader);
        dirtyTracker.recordPainted(key);
    }

    // Step 5 (1520 ms): new speaker downlink re-engages echo interlock, then at 1950 ms a MUTED mic frame arrives ->
    // muted frame does NOT count as passedNonMutedMicAudio, and manual mute takes priority over echoBlocked
    {
        lastDownlinkActiveMs = 1520ULL;
        echoBlockedActive = true;
        lastEchoBlockedMs = 1800ULL;

        const uint64_t now = 1950ULL;
        const auto gate = nomi::evaluateWifiUplinkEchoGate(nomi::TYPE_MIC_AUDIO, kMicFrameBytes, true, true, false,
                                                           true, lastDownlinkActiveMs, now);
        assert(!gate.echoInterlockActive);
        assert(!gate.dropMicPacket);
        assert(!gate.passedNonMutedMicAudio);
        echoBlockedActive = false;

        // Still within hold (1950 - 1800 = 150 < 360), but manual mute dominates visual state & meter
        const bool uiEcho = resolveUiEchoBlocked(true, false, now);
        assert(uiEcho);
        micMeter.update(true, true || uiEcho, -10.0f, 0u, now);
        const auto keyMuted = nomi::computeHeaderVisualKey(true, true, 0.6f, 0.0f, 0.6f, kTrackW, true, false, 1,
                                                           micMeter.displayFraction(), micMeter.peakHoldFraction(),
                                                           micMeter.isClipFlashActive(now), false, uiEcho);
        assert(keyMuted.muted);
        assert(!keyMuted.echoBlocked);
        assert(keyMuted.micBarPx == 0);

        // Disconnect priority: disconnected clears echoBlocked immediately even during active window
        assert(!resolveUiEchoBlocked(false, false, 1600ULL));
        const auto keyDisc = nomi::computeHeaderVisualKey(false, false, 0.6f, 0.0f, 0.6f, kTrackW, true, false, 1, 0.5f,
                                                          0.5f, false, false, true);
        assert(!keyDisc.connected);
        assert(!keyDisc.echoBlocked);
        assert(keyDisc.micBarPx == 0);
    }

    std::printf("[PASS] echoBlocked blocked-to-pass-through linkage restores live state and mic level immediately\n");
}

void testHiddenTrayEchoBlockedEffectiveNotificationAndZeroIdlePolling() {
    constexpr size_t kMicFrameBytes = 640u; // 20ms @ 16kHz PCM16

    // Confirm UI timer polling is completely disabled when hidden to tray
    nomi::UiTimerPolicy uiTimer;
    uiTimer.onWindowShown(false);
    assert(uiTimer.isTimerRunning());
    const nomi::UiTimerAction hideAction = uiTimer.onHideToTray();
    assert(hideAction.killTimer);
    assert(!hideAction.startTimer);
    assert(!uiTimer.isTimerRunning());
    assert(!uiTimer.shouldPollTimerTick(false));

    struct HiddenTraySim {
        bool duplexConnected = true;
        bool paused = false;
        bool echoInterlockEnabled = true;
        bool localMonitorEnabled = false;
        bool muted = false;
        bool echoBlockedActive = false;
        bool notifiedEchoBlocked = false;
        uint64_t lastDownlinkActiveMs = 0ULL;
        uint64_t lastEchoBlockedMs = 0ULL;
        uint64_t lastPassedMicMs = 0ULL;

        int notifyCount = 0;
        nomi::TrayAlertPolicy trayPolicy;
        nomi::TrayIconState trayIcon = nomi::TrayIconState::Idle;
        std::wstring trayTipEn;
        std::wstring trayTipZh;

        bool effectiveEchoBlocked(uint64_t nowMs) const {
            return nomi::resolveEchoBlockedWithHold(duplexConnected, paused, echoInterlockEnabled, localMonitorEnabled,
                                                    echoBlockedActive, lastDownlinkActiveMs, lastEchoBlockedMs,
                                                    lastPassedMicMs, nowMs);
        }

        void deliverStateChangedNotification(uint64_t nowMs) {
            ++notifyCount;
            nomi::EngineStatus st{};
            st.connected = duplexConnected && !paused;
            st.paused = paused;
            st.muted = muted;
            st.battery = 85;
            st.activeTransport = duplexConnected ? nomi::ActiveTransport::WifiDuplex : nomi::ActiveTransport::None;
            st.echoBlocked = effectiveEchoBlocked(nowMs);
            const auto upd = trayPolicy.update(st);
            trayIcon = upd.iconState;
            trayTipEn = nomi::formatTrayTooltip(st, 127, nomi::ResolvedLanguage::English);
            trayTipZh = nomi::formatTrayTooltip(st, 127, nomi::ResolvedLanguage::Chinese);
        }

        void syncAndNotify(uint64_t nowMs) {
            if (nomi::syncEffectiveEchoBlockedState(notifiedEchoBlocked, duplexConnected, paused, echoInterlockEnabled,
                                                    localMonitorEnabled, echoBlockedActive, lastDownlinkActiveMs,
                                                    lastEchoBlockedMs, lastPassedMicMs, nowMs)) {
                deliverStateChangedNotification(nowMs);
            }
        }

        void onDownlinkAudio(uint64_t nowMs) {
            lastDownlinkActiveMs = nowMs;
            echoBlockedActive = true;
            lastEchoBlockedMs = nowMs;
            syncAndNotify(nowMs);
        }

        void onUplinkPacket(uint8_t packetType, size_t payloadLen, uint64_t nowMs) {
            const auto gate =
                nomi::evaluateWifiUplinkEchoGate(packetType, payloadLen, muted, duplexConnected, localMonitorEnabled,
                                                 echoInterlockEnabled, lastDownlinkActiveMs, nowMs);
            if (gate.echoInterlockActive) {
                echoBlockedActive = true;
                lastEchoBlockedMs = nowMs;
            } else {
                echoBlockedActive = false;
                if (gate.passedNonMutedMicAudio) {
                    lastPassedMicMs = nowMs;
                }
            }
            syncAndNotify(nowMs);
        }

        uint32_t expiryWaitMs(uint64_t nowMs) const {
            return nomi::computeEchoBlockedExpiryWaitMs(
                notifiedEchoBlocked, duplexConnected, paused, echoInterlockEnabled, localMonitorEnabled,
                echoBlockedActive, lastDownlinkActiveMs, lastEchoBlockedMs, lastPassedMicMs, nowMs);
        }
    };

    // Case 1: Exact reviewer timeline — first passed-through non-muted mic audio packet
    // clears effective echoBlocked while UI polling is off.
    {
        HiddenTraySim sim;
        // 1000 ms: last downlink audio activates echo-guard
        sim.onDownlinkAudio(1000ULL);
        assert(sim.notifyCount == 1);
        assert(sim.notifiedEchoBlocked);
        assert(sim.trayIcon == nomi::TrayIconState::EchoBlocked);
        assert(sim.trayTipEn.find(L" [Echo Guard]") != std::wstring::npos);
        assert(sim.trayTipZh.find(L" [\x9632\x56DE\x58F0\x9759\x97F3]") != std::wstring::npos);

        // 1400 ms: mic packet still within 420 ms window -> blocked, extends hold to 1760 ms
        sim.onUplinkPacket(nomi::TYPE_MIC_AUDIO, kMicFrameBytes, 1400ULL);
        assert(sim.notifyCount == 1);
        assert(sim.lastEchoBlockedMs == 1400ULL);
        assert(sim.trayIcon == nomi::TrayIconState::EchoBlocked);

        // 1421 ms: heartbeat arrives after 420 ms window -> raw echoBlockedActive becomes false,
        // but 360 ms hold keeps effective state true -> MUST NOT emit premature notification
        sim.onUplinkPacket(nomi::TYPE_HEARTBEAT, 0u, 1421ULL);
        assert(!sim.echoBlockedActive);
        assert(sim.effectiveEchoBlocked(1421ULL));
        assert(sim.notifiedEchoBlocked);
        assert(sim.notifyCount == 1);
        assert(sim.trayIcon == nomi::TrayIconState::EchoBlocked);

        // 1440 ms: first non-muted mic audio passes through -> effective state becomes false immediately
        // -> MUST emit second notification even though raw echoBlockedActive was already false
        sim.onUplinkPacket(nomi::TYPE_MIC_AUDIO, kMicFrameBytes, 1440ULL);
        assert(!sim.effectiveEchoBlocked(1440ULL));
        assert(!sim.notifiedEchoBlocked);
        assert(sim.notifyCount == 2);
        assert(sim.trayIcon == nomi::TrayIconState::Connected);
        assert(sim.trayTipEn.find(L" [Echo Guard]") == std::wstring::npos);
        assert(sim.trayTipZh.find(L" [\x9632\x56DE\x58F0\x9759\x97F3]") == std::wstring::npos);

        // 1900 ms: remains Connected with no extra notifications and infinite expiry wait
        sim.syncAndNotify(1900ULL);
        assert(sim.notifyCount == 2);
        assert(sim.trayIcon == nomi::TrayIconState::Connected);
        assert(sim.expiryWaitMs(1900ULL) == nomi::kInfiniteWaitMs);
    }

    // Case 2: Hold-expiry-only (no passed-through mic audio arrives after 1421 ms heartbeat)
    {
        HiddenTraySim sim;
        sim.onDownlinkAudio(1000ULL);
        sim.onUplinkPacket(nomi::TYPE_MIC_AUDIO, kMicFrameBytes, 1400ULL);
        sim.onUplinkPacket(nomi::TYPE_HEARTBEAT, 0u, 1421ULL);
        assert(sim.notifyCount == 1);
        assert(sim.trayIcon == nomi::TrayIconState::EchoBlocked);
        // Exact remaining time until hold expires at 1400 + 360 = 1760 ms
        assert(sim.expiryWaitMs(1421ULL) == 339u);

        // 1759 ms: 1 ms left in hold -> still EchoBlocked, no notification yet
        assert(sim.expiryWaitMs(1759ULL) == 1u);
        sim.syncAndNotify(1759ULL);
        assert(sim.notifyCount == 1);
        assert(sim.trayIcon == nomi::TrayIconState::EchoBlocked);

        // 1760 ms: hold expires -> downlink worker wakes on exact deadline (wait == 0) and notifies
        assert(sim.expiryWaitMs(1760ULL) == 0u);
        sim.syncAndNotify(1760ULL);
        assert(!sim.notifiedEchoBlocked);
        assert(sim.notifyCount == 2);
        assert(sim.trayIcon == nomi::TrayIconState::Connected);
        assert(sim.trayTipEn.find(L" [Echo Guard]") == std::wstring::npos);
        assert(sim.trayTipZh.find(L" [\x9632\x56DE\x58F0\x9759\x97F3]") == std::wstring::npos);

        // After expiry notification, expiryWaitMs returns kInfiniteWaitMs (zero extra wakeups)
        assert(sim.expiryWaitMs(1760ULL) == nomi::kInfiniteWaitMs);
        assert(sim.expiryWaitMs(1900ULL) == nomi::kInfiniteWaitMs);
    }

    // Case 3: Active interlock window expiry with zero uplink packets after downlink audio
    {
        HiddenTraySim sim;
        sim.onDownlinkAudio(1000ULL);
        assert(sim.notifyCount == 1);
        assert(sim.trayIcon == nomi::TrayIconState::EchoBlocked);
        // Active interlock ends at 1000 + 420 = 1420 ms (> hold 1360 ms)
        assert(sim.expiryWaitMs(1419ULL) == 1u);
        sim.syncAndNotify(1419ULL);
        assert(sim.notifyCount == 1);

        assert(sim.expiryWaitMs(1420ULL) == 0u);
        sim.syncAndNotify(1420ULL);
        assert(!sim.notifiedEchoBlocked);
        assert(sim.notifyCount == 2);
        assert(sim.trayIcon == nomi::TrayIconState::Connected);
        assert(sim.expiryWaitMs(1420ULL) == nomi::kInfiniteWaitMs);
    }

    // Case 4: Zero idle polling invariants (UI timer stopped + infinite wait when idle/disconnected)
    {
        assert(!uiTimer.shouldPollTimerTick(false));
        assert(nomi::computeWifiDownlinkWaitMs(false, 5000ULL, 1000ULL, 1000ULL, 0.0f) == nomi::kInfiniteWaitMs);
        assert(nomi::computeEchoBlockedExpiryWaitMs(false, false, false, true, false, false, 1000ULL, 1400ULL, 0ULL,
                                                    5000ULL) == nomi::kInfiniteWaitMs);
        // Connected & idle (notifiedEchoBlocked == false): does not shorten downlink wait
        const uint32_t baseDownlinkWait =
            nomi::computeWifiDownlinkWaitMs(true, 2000ULL, 1000ULL, 1900ULL, 0.0f, 220ULL, 350ULL);
        const uint32_t idleEchoWait = nomi::computeEchoBlockedExpiryWaitMs(false, true, false, true, false, false,
                                                                           1000ULL, 1400ULL, 1440ULL, 2000ULL);
        assert(idleEchoWait == nomi::kInfiniteWaitMs);
        assert(std::min(baseDownlinkWait, idleEchoWait) == baseDownlinkWait);
    }

    std::printf("[PASS] hidden-to-tray effective echoBlocked notifications (pass-through, hold expiry, zero idle "
                "polling)\n");
}

} // namespace

int main() {
    testProcessedPcmTeeingAndIndependentResamplers();
    testDuplicateDeviceSuppression();
    testWifiDuplexLoopbackPauseAndResume();
    testMicPeakDbfsAndClipDetection();
    testMonitorGainScalingWithoutAlteringPrimaryRing();
    testWifiDuplexFallbackKeepalivesWhenLoopbackFails();
    testWriteMonoFramesToRenderBuffer();
    testEchoBlockedDebounceHoldAndImmediateClear();
    testEchoBlockedToPassThroughLinkage();
    testHiddenTrayEchoBlockedEffectiveNotificationAndZeroIdlePolling();
    std::printf("ALL LOCAL MONITOR TESTS PASSED\n");
    return 0;
}
