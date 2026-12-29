// Unit tests for local speaker monitor PCM teeing, duplicate-device suppression,
// and Wi-Fi duplex loopback pause/resume with keepalives.
// Build & run on Linux:
//   g++ -std=c++20 -O2 -Wall -Wextra -Werror -pthread pc-companion-native/tests/local_monitor_test.cpp -o /tmp/local_monitor_test && /tmp/local_monitor_test
// Build on Windows (MinGW):
//   x86_64-w64-mingw32-g++-posix -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/local_monitor_test.cpp -o /tmp/local_monitor_test.exe

#include "../src/dsp.hpp"
#include "../src/monitor_logic.hpp"
#include "../src/protocol.hpp"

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

    // Generate a 480-sample (10ms @ 48kHz) sine wave
    int16_t pcm[480]{};
    for (size_t i = 0; i < 480; ++i) {
        float s = 0.45f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / 48000.0f);
        pcm[i] = static_cast<int16_t>(s * 32767.0f);
    }

    // 1. Monitoring inactive: only primaryRing receives samples
    float lvlInactive = 0.0f;
    nomi::processAndTeeWatchMicPcm(
        pcm, 480, 48000, false, 1.5f, false,
        gateGain, scratch, primaryRing, monitorRing, false, lvlInactive);

    assert(primaryRing.available() == 480);
    assert(monitorRing.available() == 0);
    assert(lvlInactive > 0.1f);

    primaryRing.clear();
    monitorRing.clear();

    // 2. Monitoring active with boost + noise gate: both rings receive identical processed samples
    float lvlActive = 0.0f;
    gateGain = 0.5f; // start mid-ramp so noise gate scaling is exercised
    nomi::processAndTeeWatchMicPcm(
        pcm, 480, 48000, false, 1.8f, true,
        gateGain, scratch, primaryRing, monitorRing, true, lvlActive);

    assert(primaryRing.available() == 480);
    assert(monitorRing.available() == 480);
    assert(lvlActive > 0.1f);

    for (size_t i = 0; i < 480; ++i) {
        float p = primaryRing.peekAt(i);
        float m = monitorRing.peekAt(i);
        assert(approxEq(p, m, 1e-6f));
        assert(approxEq(p, scratch[i], 1e-6f));
    }

    // 3. Low-level noise with noise gate active attenuates both rings identically
    int16_t quietPcm[480]{};
    for (size_t i = 0; i < 480; ++i) {
        quietPcm[i] = static_cast<int16_t>((i % 2 == 0) ? 100 : -100);
    }
    primaryRing.clear();
    monitorRing.clear();
    float gateBefore = gateGain;
    float lvlQuiet = 0.0f;
    nomi::processAndTeeWatchMicPcm(
        quietPcm, 480, 48000, true, 1.0f, true,
        gateGain, scratch, primaryRing, monitorRing, true, lvlQuiet);

    assert(gateGain < gateBefore); // noise gate closed down
    assert(primaryRing.available() == 480);
    assert(monitorRing.available() == 480);
    for (size_t i = 0; i < 480; ++i) {
        assert(approxEq(primaryRing.peekAt(i), monitorRing.peekAt(i), 1e-6f));
    }

    // 4. Independent DriftResamplers pull from primary (48kHz) and monitor (44.1kHz) without interference
    primaryRing.clear();
    monitorRing.clear();
    gateGain = 1.0f;
    for (int f = 0; f < 4; ++f) {
        float lvl = 0.0f;
        nomi::processAndTeeWatchMicPcm(
            pcm, 480, 48000, false, 1.0f, false,
            gateGain, scratch, primaryRing, monitorRing, true, lvl);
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

    // Both empty (both target default endpoint) -> suppress
    assert(nomi::shouldSuppressMonitorEndpoint(L"", L"", kSpeaker));
    assert(nomi::shouldSuppressMonitorEndpoint(L"", L"", L""));

    // One empty (default endpoint) and the other equals defaultRenderId -> suppress
    assert(nomi::shouldSuppressMonitorEndpoint(L"", kSpeaker, kSpeaker));
    assert(nomi::shouldSuppressMonitorEndpoint(kSpeaker, L"", kSpeaker));

    // Distinct explicit devices (VB-Cable output + physical speaker monitor) -> allow
    assert(!nomi::shouldSuppressMonitorEndpoint(kVbCable, kSpeaker, kSpeaker));
    assert(!nomi::shouldSuppressMonitorEndpoint(kVbCable, kHeadset, kSpeaker));

    // VB-Cable output + empty monitor (resolves to default speaker != VB-Cable) -> allow
    assert(!nomi::shouldSuppressMonitorEndpoint(kVbCable, L"", kSpeaker));

    // Empty output (default speaker) + explicit headset (!= default speaker) -> allow
    assert(!nomi::shouldSuppressMonitorEndpoint(L"", kHeadset, kSpeaker));

    // Empty defaultRenderId fallback when one is empty and other is non-empty -> allow
    assert(!nomi::shouldSuppressMonitorEndpoint(kVbCable, L"", L""));

    std::printf("[PASS] Duplicate-device suppression\n");
}

// Harness mirroring NomiEngine's Wi-Fi duplex loopback pause/resume & monitor ordering.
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
        bool shouldRun = nomi::shouldRunWifiLoopback(
            wifiConnected.load(),
            wifiDuplexActive.load(),
            localMonitorEnabled.load());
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
        if (nomi::shouldSendWifiKeepalive(
                wifiConnected.load(),
                wifiDuplexActive.load(),
                localMonitorEnabled.load())) {
            ++keepaliveCount;
            events.push_back("keepalive");
        }
    }

    bool isEchoBlocked(bool recentDownlink) const {
        return nomi::shouldBlockEchoInterlock(
            wifiDuplexActive.load(),
            localMonitorEnabled.load(),
            echoInterlock.load(),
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
        assert(!h.isEchoBlocked(true)); // Must not echo-block mic while monitor paused loopback

        // Verify loopback stopped BEFORE monitor started (prevents acoustic feedback)
        assert(h.events.size() == 3);
        assert(h.events[0] == "stopLoopback");
        assert(h.events[1] == "keepalive");
        assert(h.events[2] == "startMonitor");

        // Periodic keepalive must fire while paused in duplex mode
        int kaBefore = h.keepaliveCount;
        h.onWifiTickKeepalive();
        assert(h.keepaliveCount == kaBefore + 1);

        // Disable monitor -> monitor stops BEFORE loopback resumes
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

} // namespace

int main() {
    testProcessedPcmTeeingAndIndependentResamplers();
    testDuplicateDeviceSuppression();
    testWifiDuplexLoopbackPauseAndResume();
    std::printf("ALL LOCAL MONITOR TESTS PASSED\n");
    return 0;
}
