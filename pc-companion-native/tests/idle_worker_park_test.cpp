// Unit tests for event-driven idle worker thread parking, prompt wakeup, and clean cancellation
// across BT, USB, ADB watchdog, Wi-Fi discovery/uplink, and WASAPI monitor loops.

#include "../src/dsp.hpp"
#include "../src/idle_wait_policy.hpp"
#include "../src/monitor_logic.hpp"
#include "socket_test_utils.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <poll.h>
#endif

namespace {

// ---------------------------------------------------------------------------
// 1. Pure policy tests (idle_wait_policy.hpp)
// ---------------------------------------------------------------------------
void testIdleWaitPolicy() {
    assert(nomi::isUsbAllowed(nomi::ModePref::Auto));
    assert(nomi::isUsbAllowed(nomi::ModePref::Usb));
    assert(!nomi::isUsbAllowed(nomi::ModePref::Wifi));
    assert(!nomi::isUsbAllowed(nomi::ModePref::WifiMic));
    assert(!nomi::isUsbAllowed(nomi::ModePref::Bluetooth));

    assert(nomi::isWifiAllowed(nomi::ModePref::Auto, false));
    assert(!nomi::isWifiAllowed(nomi::ModePref::Auto, true));
    assert(!nomi::isWifiAllowed(nomi::ModePref::Usb, false));
    assert(nomi::isWifiAllowed(nomi::ModePref::Wifi, true));
    assert(nomi::isWifiAllowed(nomi::ModePref::WifiMic, true));
    assert(!nomi::isWifiAllowed(nomi::ModePref::Bluetooth, false));

    // Discovery probe deadline math
    assert(nomi::computeDiscoveryWaitMs(1000, 0, 1200) == 0);
    assert(nomi::computeDiscoveryWaitMs(1500, 1000, 1200) == 700);
    assert(nomi::computeDiscoveryWaitMs(2200, 1000, 1200) == 0);
    assert(nomi::computeDiscoveryWaitMs(2500, 1000, 1200) == 0);

    // Wi-Fi uplink wait math
    assert(nomi::computeWifiUplinkWaitMs(false, 10000, 0, 6500) == nomi::kInfiniteWaitMs);
    assert(nomi::computeWifiUplinkWaitMs(true, 12000, 10000, 6500) == 4501);
    assert(nomi::computeWifiUplinkWaitMs(true, 16500, 10000, 6500) == 1);
    assert(nomi::computeWifiUplinkWaitMs(true, 16501, 10000, 6500) == 0);

    // Offline USB recovery milestones
    {
        auto d1 = nomi::evaluateOfflineUsbRecovery(2000, 1000, 0, 0);
        assert(!d1.triggerRestart && d1.nextWaitMs == 1200);

        auto d2 = nomi::evaluateOfflineUsbRecovery(3200, 1000, 0, 0);
        assert(d2.triggerRestart && d2.incrementAttempts && !d2.setErrorDiag);

        auto d3 = nomi::evaluateOfflineUsbRecovery(6200, 1000, 3200, 1);
        assert(!d3.triggerRestart && d3.nextWaitMs == 9000);

        auto d4 = nomi::evaluateOfflineUsbRecovery(20000, 1000, 15000, 2);
        assert(!d4.triggerRestart && !d4.setErrorDiag && d4.nextWaitMs == 1000);

        auto d5 = nomi::evaluateOfflineUsbRecovery(21000, 1000, 15000, 2);
        assert(!d5.triggerRestart && d5.setErrorDiag && d5.nextWaitMs == 39000);

        auto d6 = nomi::evaluateOfflineUsbRecovery(60000, 1000, 15000, 2);
        assert(d6.triggerRestart && d6.setErrorDiag && !d6.incrementAttempts);
    }

    // Ghost USB recovery milestones
    {
        auto g1 = nomi::evaluateGhostUsbRecovery(2000, 1000, 0, 0);
        assert(!g1.triggerRestart && g1.nextWaitMs == 2000);

        auto g2 = nomi::evaluateGhostUsbRecovery(4000, 1000, 0, 0);
        assert(g2.triggerRestart && g2.incrementAttempts);

        // Immediate trigger when ghostSince == 1 (USB arrival event) and cooldown ready
        auto g3 = nomi::evaluateGhostUsbRecovery(5000, 1, 0, 0);
        assert(g3.triggerRestart && g3.incrementAttempts);

        // Cooldown 45s after first attempt
        auto g4 = nomi::evaluateGhostUsbRecovery(10000, 4000, 4000, 1);
        assert(!g4.triggerRestart && g4.nextWaitMs == 39000);

        // Error diag at 6s when attempts >= 2
        auto g5 = nomi::evaluateGhostUsbRecovery(10000, 4000, 4000, 2);
        assert(!g5.triggerRestart && g5.setErrorDiag && g5.nextWaitMs == 39000);
    }

    std::printf("[PASS] idle_wait_policy.hpp mode gating, deadlines, and USB recovery timers\n");
}

void testWifiDownlinkWaitPolicyAndFallbackBackoff() {
    // 1. Inactive downlink always returns kInfiniteWaitMs (0 Hz park)
    assert(nomi::computeWifiDownlinkWaitMs(false, 1000, 1000, 1000, 0.5f) == nomi::kInfiniteWaitMs);
    assert(nomi::computeWifiDownlinkWaitMs(false, 5000, 0, 0, 0.0f) == nomi::kInfiniteWaitMs);

    // 2. Active right after audio: 220 ms meter decay (+1 ms for strict '>') is sooner than 350 ms heartbeat
    assert(nomi::computeWifiDownlinkWaitMs(true, 1000, 1000, 1000, 0.42f) == 221u);
    assert(nomi::computeWifiDownlinkWaitMs(true, 1100, 1000, 1000, 0.42f) == 121u);
    assert(nomi::computeWifiDownlinkWaitMs(true, 1220, 1000, 1000, 0.42f) == 1u);
    assert(nomi::computeWifiDownlinkWaitMs(true, 1221, 1000, 1000, 0.42f) == 0u);

    // 3. After meter has decayed to 0.0f: exact remaining wait until 350 ms heartbeat
    assert(nomi::computeWifiDownlinkWaitMs(true, 1221, 1000, 1000, 0.0f) == 129u);
    assert(nomi::computeWifiDownlinkWaitMs(true, 1349, 1000, 1000, 0.0f) == 1u);
    assert(nomi::computeWifiDownlinkWaitMs(true, 1350, 1000, 1000, 0.0f) == 0u);
    assert(nomi::computeWifiDownlinkWaitMs(true, 1350, 1000, 1350, 0.0f) == 350u);

    // 4. When heartbeat is due sooner than meter decay, returns heartbeat remaining time
    assert(nomi::computeWifiDownlinkWaitMs(true, 1300, 1250, 1000, 0.5f) == 50u);

    // 5. Clock inversion / concurrent newer timestamp never underflows
    assert(nomi::computeWifiDownlinkWaitMs(true, 900, 1000, 1000, 0.5f) == 221u);
    assert(nomi::computeWifiDownlinkWaitMs(true, 900, 1000, 1000, 0.0f) == 350u);

    // 6. Fresh connection with lastSentMs == 0 triggers immediate heartbeat when nowMs >= 350
    assert(nomi::computeWifiDownlinkWaitMs(true, 5000, 0, 0, 0.0f) == 0u);

    // 7. Event-driven loopback wait timeout policy: INFINITE only with control wake event
    assert(nomi::computeLoopbackEventWaitMs(true) == nomi::kInfiniteWaitMs);
    assert(nomi::computeLoopbackEventWaitMs(false) == nomi::kLoopbackEventNoControlWaitMs);
    assert(nomi::kLoopbackEventNoControlWaitMs > 0u && nomi::kLoopbackEventNoControlWaitMs <= 100u);

    // 8. Non-event-driven loopback fallback backoff progression and immediate reset
    for (uint32_t s = 0; s <= nomi::kLoopbackFallbackGracePolls; ++s) {
        assert(nomi::computeLoopbackFallbackPollMs(s) == nomi::kLoopbackFallbackMinPollMs);
    }
    assert(nomi::computeLoopbackFallbackPollMs(nomi::kLoopbackFallbackGracePolls + 1u) == 10u);
    assert(nomi::computeLoopbackFallbackPollMs(nomi::kLoopbackFallbackGracePolls + 6u) == 10u);
    assert(nomi::computeLoopbackFallbackPollMs(nomi::kLoopbackFallbackGracePolls + 7u) == 20u);
    assert(nomi::computeLoopbackFallbackPollMs(nomi::kLoopbackFallbackGracePolls + 12u) == 20u);
    assert(nomi::computeLoopbackFallbackPollMs(nomi::kLoopbackFallbackGracePolls + 13u) ==
           nomi::kLoopbackFallbackMaxPollMs);
    assert(nomi::computeLoopbackFallbackPollMs(1000u) == nomi::kLoopbackFallbackMaxPollMs);
    assert(nomi::kLoopbackFallbackMaxPollMs < 50u); // strictly below 50 ms kLoopbackBufDur
    // Reset to streak 0 when pktLen > 0 immediately returns 5 ms
    assert(nomi::computeLoopbackFallbackPollMs(0u) == 5u);

    // 9. Simulated-clock model estimates over a 10-second silence window (not Windows real-machine measurements).
    // Old event-driven loopbackLoop checked (now - lastEmitTick >= 140) only when its 60 ms wait timed out,
    // so with no other wakeups the downlink check fired every 180 ms (3 * 60 ms), not 140 ms.
    constexpr uint64_t kWindowMs = 10000ULL;
    uint32_t oldEventLoopbackWakes = 0;
    uint32_t oldEventDownlinkWakes = 0;
    uint64_t oldEventLastEmitMs = 0;
    for (uint64_t t = 60ULL; t <= kWindowMs; t += 60ULL) {
        ++oldEventLoopbackWakes;
        if (t - oldEventLastEmitMs >= 140ULL) {
            oldEventLastEmitMs = t;
            ++oldEventDownlinkWakes;
        }
    }
    assert(oldEventLoopbackWakes == 166u);
    assert(oldEventDownlinkWakes == 55u); // every 180 ms
    const double eventDrivenBeforeModelHz =
        static_cast<double>(oldEventLoopbackWakes + oldEventDownlinkWakes) / 10.0; // 22.10 Hz

    uint64_t dlTimeMs = 1000ULL;
    uint64_t dlLastSentMs = 1000ULL;
    uint32_t dlWakeups = 0;
    while (dlTimeMs < 1000ULL + kWindowMs) {
        const uint32_t w = nomi::computeWifiDownlinkWaitMs(true, dlTimeMs, 0ULL, dlLastSentMs, 0.0f);
        if (w == 0) {
            dlLastSentMs = dlTimeMs;
            ++dlWakeups;
        } else {
            dlTimeMs += w;
        }
    }
    const double eventDrivenAfterModelHz = static_cast<double>(dlWakeups) / 10.0; // 2.80 Hz
    assert(eventDrivenAfterModelHz < 3.0);
    assert(eventDrivenAfterModelHz < eventDrivenBeforeModelHz * 0.15);

    uint32_t oldFallbackLoopbackWakes = 0;
    uint32_t oldFallbackDownlinkWakes = 0;
    uint64_t oldFallbackLastEmitMs = 0;
    for (uint64_t t = 5ULL; t <= kWindowMs; t += 5ULL) {
        ++oldFallbackLoopbackWakes;
        if (t - oldFallbackLastEmitMs >= 140ULL) {
            oldFallbackLastEmitMs = t;
            ++oldFallbackDownlinkWakes;
        }
    }
    const double fallbackBeforeModelHz =
        static_cast<double>(oldFallbackLoopbackWakes + oldFallbackDownlinkWakes) / 10.0; // 207.10 Hz

    uint64_t fbTimeMs = 0;
    uint32_t fbStreak = 0;
    uint32_t fbWakeups = 0;
    while (fbTimeMs < kWindowMs) {
        ++fbStreak;
        fbTimeMs += nomi::computeLoopbackFallbackPollMs(fbStreak);
        ++fbWakeups;
    }
    const double fallbackAfterModelHz = (static_cast<double>(fbWakeups) / 10.0) + eventDrivenAfterModelHz;
    assert(fallbackAfterModelHz < 30.0);

    std::printf("[PASS] Wi-Fi downlink wait policy & loopback fallback backoff "
                "(10s simulated-clock model: event-driven %.2f Hz -> %.2f Hz; fallback %.2f Hz -> %.2f Hz)\n",
                eventDrivenBeforeModelHz, eventDrivenAfterModelHz, fallbackBeforeModelHz, fallbackAfterModelHz);
}

void testLoopbackEventWaitBoundedStopAndReopenWithoutControlEvent() {
    // 1. Control wake event unavailable (nullptr) + capture event never signaled (silence):
    //    device switch (reopen) and stop/join MUST complete within bounded time (~60 ms).
    {
        std::atomic<bool> loopbackRunning{true};
        std::atomic<bool> loopbackReopen{false};
        std::atomic<int> openCount{0};
        std::atomic<int> activeDeviceToken{0};
        std::atomic<int> requestedDeviceToken{1};
        std::atomic<int> waitEnteredCount{0};

        std::mutex captureMtx;
        std::condition_variable captureCv; // never signaled during silence

        std::thread loopbackWorker([&]() {
            constexpr bool kHasControlWakeEvent = false;
            while (loopbackRunning.load(std::memory_order_acquire)) {
                loopbackReopen.store(false, std::memory_order_release);
                const int dev = requestedDeviceToken.load(std::memory_order_acquire);
                activeDeviceToken.store(dev, std::memory_order_release);
                openCount.fetch_add(1, std::memory_order_release);

                while (loopbackRunning.load(std::memory_order_acquire) &&
                       !loopbackReopen.load(std::memory_order_acquire)) {
                    const uint32_t waitMs = nomi::computeLoopbackEventWaitMs(kHasControlWakeEvent);
                    assert(waitMs != nomi::kInfiniteWaitMs);
                    waitEnteredCount.fetch_add(1, std::memory_order_release);
                    std::unique_lock<std::mutex> lk(captureMtx);
                    captureCv.wait_for(lk, std::chrono::milliseconds(waitMs), []() { return false; });
                }
            }
        });

        // Wait until the loop has opened device 1 and entered the bounded silence wait.
        while (waitEnteredCount.load(std::memory_order_acquire) < 1) nomi::test::sleepMs(1);
        assert(openCount.load(std::memory_order_acquire) == 1);
        assert(activeDeviceToken.load(std::memory_order_acquire) == 1);

        // Device switch without a control wake event must reopen device 2 in bounded time.
        const uint64_t tSwitch = nomi::transportSteadyNowMs();
        requestedDeviceToken.store(2, std::memory_order_release);
        loopbackReopen.store(true, std::memory_order_release);
        while (openCount.load(std::memory_order_acquire) < 2) {
            assert(nomi::transportSteadyNowMs() - tSwitch < 500ULL);
            nomi::test::sleepMs(2);
        }
        assert(activeDeviceToken.load(std::memory_order_acquire) == 2);

        // Wait until device 2 has also entered the silence wait.
        const int waitsBeforeStop = waitEnteredCount.load(std::memory_order_acquire);
        while (waitEnteredCount.load(std::memory_order_acquire) <= waitsBeforeStop) {
            assert(nomi::transportSteadyNowMs() - tSwitch < 1000ULL);
            nomi::test::sleepMs(2);
        }

        // Stop without a control wake event must finish join() in bounded time.
        const uint64_t tStop = nomi::transportSteadyNowMs();
        loopbackRunning.store(false, std::memory_order_release);
        loopbackWorker.join();
        assert(nomi::transportSteadyNowMs() - tStop < 500ULL);
    }

    // 2. Control wake event available: INFINITE wait produces 0 idle wakeups during silence,
    //    and both device switch (reopen) and stop wake immediately via the control event.
    {
        std::atomic<bool> loopbackRunning{true};
        std::atomic<bool> loopbackReopen{false};
        std::atomic<int> openCount{0};
        std::atomic<int> activeDeviceToken{0};
        std::atomic<int> requestedDeviceToken{1};
        std::atomic<int> waitEnteredCount{0};

        std::mutex wakeMtx;
        std::condition_variable wakeCv;
        bool wakeSignaled = false;
        auto signalControlWake = [&]() {
            {
                std::lock_guard<std::mutex> lk(wakeMtx);
                wakeSignaled = true;
            }
            wakeCv.notify_all();
        };

        std::thread loopbackWorker([&]() {
            constexpr bool kHasControlWakeEvent = true;
            while (loopbackRunning.load(std::memory_order_acquire)) {
                loopbackReopen.store(false, std::memory_order_release);
                const int dev = requestedDeviceToken.load(std::memory_order_acquire);
                activeDeviceToken.store(dev, std::memory_order_release);
                openCount.fetch_add(1, std::memory_order_release);

                while (loopbackRunning.load(std::memory_order_acquire) &&
                       !loopbackReopen.load(std::memory_order_acquire)) {
                    const uint32_t waitMs = nomi::computeLoopbackEventWaitMs(kHasControlWakeEvent);
                    assert(waitMs == nomi::kInfiniteWaitMs);
                    waitEnteredCount.fetch_add(1, std::memory_order_release);
                    std::unique_lock<std::mutex> lk(wakeMtx);
                    wakeCv.wait(lk, [&]() { return wakeSignaled; });
                    wakeSignaled = false;
                }
            }
        });

        while (waitEnteredCount.load(std::memory_order_acquire) < 1) nomi::test::sleepMs(1);
        nomi::test::sleepMs(150);
        // With control wake event, 0 wakeups during 150 ms of silence
        assert(waitEnteredCount.load(std::memory_order_acquire) == 1);

        const uint64_t tSwitch = nomi::transportSteadyNowMs();
        requestedDeviceToken.store(2, std::memory_order_release);
        loopbackReopen.store(true, std::memory_order_release);
        signalControlWake();
        while (openCount.load(std::memory_order_acquire) < 2) nomi::test::sleepMs(1);
        assert(nomi::transportSteadyNowMs() - tSwitch < 100ULL);
        assert(activeDeviceToken.load(std::memory_order_acquire) == 2);

        const uint64_t tStop = nomi::transportSteadyNowMs();
        loopbackRunning.store(false, std::memory_order_release);
        signalControlWake();
        loopbackWorker.join();
        assert(nomi::transportSteadyNowMs() - tStop < 100ULL);
    }

    std::printf("[PASS] Loopback event-driven wait: bounded stop/reopen without control event, "
                "INFINITE wait with control event\n");
}

// ---------------------------------------------------------------------------
// 2. BT & USB worker parking + cancellable backoff tests
// ---------------------------------------------------------------------------
void testBtAndUsbWorkerParking() {
    // --- BT worker ---
    {
        std::atomic<bool> running{true};
        std::atomic<nomi::ModePref> mode{nomi::ModePref::Auto};
        std::atomic<uint64_t> btAddr{0};
        std::atomic<uint32_t> btTargetSeq{0};
        std::atomic<int> idleLoops{0};
        std::atomic<int> activeWakes{0};
        std::mutex mtx;
        std::condition_variable cv;

        auto notifyBt = [&]() {
            { std::lock_guard<std::mutex> lk(mtx); }
            cv.notify_all();
        };

        std::thread btWorker([&]() {
            while (running.load(std::memory_order_acquire)) {
                if (mode.load(std::memory_order_acquire) != nomi::ModePref::Bluetooth ||
                    btAddr.load(std::memory_order_acquire) == 0) {
                    idleLoops.fetch_add(1, std::memory_order_relaxed);
                    std::unique_lock<std::mutex> lk(mtx);
                    cv.wait(lk, [&]() {
                        if (!running.load(std::memory_order_acquire)) return true;
                        return mode.load(std::memory_order_acquire) == nomi::ModePref::Bluetooth &&
                               btAddr.load(std::memory_order_acquire) != 0;
                    });
                    continue;
                }
                activeWakes.fetch_add(1, std::memory_order_relaxed);
                uint64_t addr = btAddr.load(std::memory_order_acquire);
                uint32_t seq = btTargetSeq.load(std::memory_order_acquire);
                std::unique_lock<std::mutex> lk(mtx);
                cv.wait_for(lk, std::chrono::milliseconds(5000), [&]() {
                    return !running.load(std::memory_order_acquire) ||
                           mode.load(std::memory_order_acquire) != nomi::ModePref::Bluetooth ||
                           btAddr.load(std::memory_order_acquire) != addr ||
                           btTargetSeq.load(std::memory_order_acquire) != seq;
                });
            }
        });

        nomi::test::sleepMs(250);
        // Parked indefinitely: must have entered idle wait once and NEVER woken up!
        assert(idleLoops.load() == 1);
        assert(activeWakes.load() == 0);

        // Switching to Bluetooth with btAddr == 0 stays parked
        mode.store(nomi::ModePref::Bluetooth, std::memory_order_release);
        notifyBt();
        nomi::test::sleepMs(100);
        assert(activeWakes.load() == 0);

        // Setting a Bluetooth target wakes immediately
        uint64_t t0 = nomi::transportSteadyNowMs();
        btAddr.store(0x112233445566ULL, std::memory_order_release);
        btTargetSeq.fetch_add(1, std::memory_order_acq_rel);
        notifyBt();
        while (activeWakes.load() < 1) nomi::test::sleepMs(1);
        uint64_t wakeMs = nomi::transportSteadyNowMs() - t0;
        assert(wakeMs < 100);

        // Shutdown from 5000 ms backoff completes immediately
        uint64_t tStop = nomi::transportSteadyNowMs();
        running.store(false, std::memory_order_release);
        notifyBt();
        btWorker.join();
        assert(nomi::transportSteadyNowMs() - tStop < 100);
    }

    // --- USB stream worker ---
    {
        std::atomic<bool> running{true};
        std::atomic<nomi::ModePref> mode{nomi::ModePref::Wifi};
        std::atomic<bool> hasUsbSerials{false};
        std::atomic<uint32_t> usbKick{0};
        std::atomic<int> idleLoops{0};
        std::atomic<int> connectAttempts{0};
        std::mutex mtx;
        std::condition_variable cv;

        auto notifyUsb = [&]() {
            { std::lock_guard<std::mutex> lk(mtx); }
            cv.notify_all();
        };

        std::thread usbWorker([&]() {
            while (running.load(std::memory_order_acquire)) {
                uint32_t kick = usbKick.load(std::memory_order_acquire);
                if (!nomi::isUsbAllowed(mode.load(std::memory_order_acquire)) ||
                    !hasUsbSerials.load(std::memory_order_acquire)) {
                    idleLoops.fetch_add(1, std::memory_order_relaxed);
                    std::unique_lock<std::mutex> lk(mtx);
                    cv.wait(lk, [&]() {
                        if (!running.load(std::memory_order_acquire)) return true;
                        return nomi::isUsbAllowed(mode.load(std::memory_order_acquire)) &&
                               hasUsbSerials.load(std::memory_order_acquire);
                    });
                    continue;
                }
                connectAttempts.fetch_add(1, std::memory_order_relaxed);
                std::unique_lock<std::mutex> lk(mtx);
                cv.wait_for(lk, std::chrono::milliseconds(5000), [&]() {
                    return !running.load(std::memory_order_acquire) || usbKick.load(std::memory_order_acquire) != kick;
                });
            }
        });

        nomi::test::sleepMs(250);
        assert(idleLoops.load() == 1);
        assert(connectAttempts.load() == 0);

        // Switch to Auto + USB serial arrival wakes immediately
        uint64_t t0 = nomi::transportSteadyNowMs();
        mode.store(nomi::ModePref::Auto, std::memory_order_release);
        hasUsbSerials.store(true, std::memory_order_release);
        usbKick.fetch_add(1, std::memory_order_acq_rel);
        notifyUsb();
        while (connectAttempts.load() < 1) nomi::test::sleepMs(1);
        assert(nomi::transportSteadyNowMs() - t0 < 100);

        // reconnectUsb / onSystemUsbOrPowerEvent kick wakes backoff immediately
        uint64_t tKick = nomi::transportSteadyNowMs();
        usbKick.fetch_add(1, std::memory_order_acq_rel);
        notifyUsb();
        while (connectAttempts.load() < 2) nomi::test::sleepMs(1);
        assert(nomi::transportSteadyNowMs() - tKick < 100);

        // Clean shutdown
        uint64_t tStop = nomi::transportSteadyNowMs();
        running.store(false, std::memory_order_release);
        notifyUsb();
        usbWorker.join();
        assert(nomi::transportSteadyNowMs() - tStop < 100);
    }

    std::printf("[PASS] BT & USB worker indefinite parking (0 idle wakeups) and prompt cancellation\n");
}

// ---------------------------------------------------------------------------
// 3. Event-driven ADB watchdog (0 idle SetupDi scans, non-blocking UI event)
// ---------------------------------------------------------------------------
void testEventDrivenAdbWatchdog() {
    std::atomic<bool> running{true};
    std::atomic<nomi::ModePref> mode{nomi::ModePref::Auto};
    std::atomic<bool> adbReachable{true};
    std::atomic<bool> usbPresentHardware{false};
    std::atomic<uint32_t> watchdogSeq{0};
    std::atomic<bool> scanRequested{true};
    std::atomic<int> scanCount{0};
    std::atomic<int> loopIterations{0};
    std::thread::id callerThreadId = std::this_thread::get_id();
    std::atomic<bool> scannedOnCallerThread{false};

    std::mutex mtx;
    std::condition_variable cv;

    auto notifyWatchdog = [&](bool reqScan) {
        if (reqScan) scanRequested.store(true, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(mtx);
            watchdogSeq.fetch_add(1, std::memory_order_acq_rel);
        }
        cv.notify_all();
    };

    auto onSystemUsbOrPowerEvent = [&]() {
        // Must be completely non-blocking and MUST NOT invoke hardware scan on UI thread.
        notifyWatchdog(true);
    };

    std::thread watchdog([&]() {
        bool lastPresent = false;
        bool timedWake = false;
        while (running.load(std::memory_order_acquire)) {
            loopIterations.fetch_add(1, std::memory_order_relaxed);
            uint32_t obsSeq = watchdogSeq.load(std::memory_order_acquire);
            bool req = scanRequested.exchange(false, std::memory_order_acq_rel);

            if (!nomi::isUsbAllowed(mode.load(std::memory_order_acquire))) {
                lastPresent = false;
                timedWake = false;
                std::unique_lock<std::mutex> lk(mtx);
                cv.wait(lk, [&]() {
                    return !running.load(std::memory_order_acquire) ||
                           watchdogSeq.load(std::memory_order_acquire) != obsSeq;
                });
                continue;
            }

            if (req || timedWake) {
                if (std::this_thread::get_id() == callerThreadId) {
                    scannedOnCallerThread.store(true);
                }
                lastPresent = usbPresentHardware.load(std::memory_order_acquire);
                scanCount.fetch_add(1, std::memory_order_release);
            }

            uint32_t nextWait = nomi::kInfiniteWaitMs;
            if (adbReachable.load(std::memory_order_acquire) && lastPresent) {
                nextWait = 3000; // active ghost-USB recovery wait
            }

            std::unique_lock<std::mutex> lk(mtx);
            auto pred = [&]() {
                return !running.load(std::memory_order_acquire) ||
                       watchdogSeq.load(std::memory_order_acquire) != obsSeq;
            };
            if (nextWait == nomi::kInfiniteWaitMs) {
                cv.wait(lk, pred);
                timedWake = false;
            } else {
                timedWake = !cv.wait_for(lk, std::chrono::milliseconds(nextWait), pred);
            }
        }
    });

    // Wait for single startup scan
    while (scanCount.load(std::memory_order_acquire) < 1) nomi::test::sleepMs(1);
    nomi::test::sleepMs(250);
    // Must stay at exactly 1 scan and 1 loop iteration over 250 ms idle!
    assert(scanCount.load() == 1);
    assert(loopIterations.load() == 1);

    // Simulate WM_DEVICECHANGE USB plug-in
    usbPresentHardware.store(true, std::memory_order_release);
    uint64_t t0 = nomi::transportSteadyNowMs();
    onSystemUsbOrPowerEvent();
    while (scanCount.load(std::memory_order_acquire) < 2) nomi::test::sleepMs(1);
    assert(nomi::transportSteadyNowMs() - t0 < 100);
    assert(!scannedOnCallerThread.load());

    // Shutdown cleanly even while in 3000 ms ghost-USB recovery wait
    uint64_t tStop = nomi::transportSteadyNowMs();
    running.store(false, std::memory_order_release);
    notifyWatchdog(false);
    watchdog.join();
    assert(nomi::transportSteadyNowMs() - tStop < 100);

    std::printf("[PASS] Event-driven ADB watchdog (1 startup scan, 0 idle scans, immediate USB arrival wake)\n");
}

// ---------------------------------------------------------------------------
// 4. Wi-Fi uplink event-driven wait with real loopback UDP socket
// ---------------------------------------------------------------------------
void testWifiEventDrivenUdpWait() {
    sockaddr_in bindAddr{};
    nomi::TransportSocket rxSock = nomi::test::bindLoopbackUdpSocket(bindAddr);
    assert(rxSock != nomi::kInvalidTransportSocket);

    std::atomic<bool> running{true};
    std::atomic<nomi::ModePref> mode{nomi::ModePref::Usb}; // Wi-Fi disallowed initially
    std::atomic<bool> wifiConnected{false};
    std::atomic<int> parkedCount{0};
    std::atomic<int> receivedPackets{0};

#ifdef _WIN32
    HANDLE wakeEvt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    WSAEVENT sockEvt = WSACreateEvent();
    assert(wakeEvt != nullptr && sockEvt != WSA_INVALID_EVENT);
    assert(WSAEventSelect(rxSock, sockEvt, FD_READ) == 0);
    auto signalWake = [&]() { SetEvent(wakeEvt); };
#else
    int flags = fcntl(rxSock, F_GETFL, 0);
    assert(flags >= 0 && fcntl(rxSock, F_SETFL, flags | O_NONBLOCK) == 0);
    int wakePipe[2] = {-1, -1};
    assert(pipe(wakePipe) == 0);
    int pflags = fcntl(wakePipe[0], F_GETFL, 0);
    assert(pflags >= 0 && fcntl(wakePipe[0], F_SETFL, pflags | O_NONBLOCK) == 0);
    auto signalWake = [&]() {
        char b = 1;
        ssize_t r = write(wakePipe[1], &b, 1);
        (void)r;
    };
#endif

    std::thread uplinkWorker([&]() {
        uint8_t buf[256];
        uint64_t lastRx = 0;
        while (running.load(std::memory_order_acquire)) {
            if (!nomi::isWifiAllowed(mode.load(std::memory_order_acquire), false)) {
                parkedCount.fetch_add(1, std::memory_order_relaxed);
#ifdef _WIN32
                WaitForSingleObject(wakeEvt, INFINITE);
#else
                pollfd pfd{wakePipe[0], POLLIN, 0};
                poll(&pfd, 1, -1);
                char drain[32];
                while (read(wakePipe[0], drain, sizeof(drain)) > 0) {
                }
#endif
                continue;
            }

            uint32_t waitMs = nomi::computeWifiUplinkWaitMs(wifiConnected.load(std::memory_order_acquire),
                                                            nomi::transportSteadyNowMs(), lastRx, 6500ULL);
#ifdef _WIN32
            WSAEVENT evs[2] = {wakeEvt, sockEvt};
            DWORD timeout = (waitMs == nomi::kInfiniteWaitMs) ? WSA_INFINITE : static_cast<DWORD>(waitMs);
            DWORD res = WSAWaitForMultipleEvents(2, evs, FALSE, timeout, FALSE);
            if (!running.load(std::memory_order_acquire)) break;
            if (res == WSA_WAIT_FAILED) break;
            if (res == WSA_WAIT_EVENT_0 + 1) {
                WSANETWORKEVENTS ne{};
                if (WSAEnumNetworkEvents(rxSock, sockEvt, &ne) == SOCKET_ERROR) break;
                if (ne.lNetworkEvents & FD_READ) {
                    while (true) {
                        int n = recvfrom(rxSock, reinterpret_cast<char*>(buf), sizeof(buf), 0, nullptr, nullptr);
                        if (n < 0) {
                            int err = WSAGetLastError();
                            if (err == WSAECONNRESET) continue;
                            break;
                        }
                        if (n == 0) continue;
                        lastRx = nomi::transportSteadyNowMs();
                        wifiConnected.store(true, std::memory_order_release);
                        receivedPackets.fetch_add(1, std::memory_order_release);
                    }
                }
            }
#else
            pollfd pfds[2] = {{wakePipe[0], POLLIN, 0}, {rxSock, POLLIN, 0}};
            int timeout = (waitMs == nomi::kInfiniteWaitMs) ? -1 : static_cast<int>(waitMs);
            int res = poll(pfds, 2, timeout);
            if (!running.load(std::memory_order_acquire)) break;
            if (res > 0 && (pfds[0].revents & POLLIN)) {
                char drain[32];
                while (read(wakePipe[0], drain, sizeof(drain)) > 0) {
                }
            }
            if (res > 0 && (pfds[1].revents & POLLIN)) {
                while (true) {
                    ssize_t n = recvfrom(rxSock, reinterpret_cast<char*>(buf), sizeof(buf), 0, nullptr, nullptr);
                    if (n <= 0) break;
                    lastRx = nomi::transportSteadyNowMs();
                    wifiConnected.store(true, std::memory_order_release);
                    receivedPackets.fetch_add(1, std::memory_order_release);
                }
            }
#endif
        }
    });

    // Parked while in Usb mode: 0 wakeups over 250 ms
    nomi::test::sleepMs(250);
    assert(parkedCount.load() == 1);
    assert(receivedPackets.load() == 0);

    // Switch to Wifi mode -> wakes and waits infinitely for UDP
    mode.store(nomi::ModePref::Wifi, std::memory_order_release);
    signalWake();
    nomi::test::sleepMs(100);
    assert(receivedPackets.load() == 0);

    // Send a loopback UDP packet -> immediate wakeup (< 100 ms)
    nomi::TransportSocket txSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    assert(txSock != nomi::kInvalidTransportSocket);
    uint8_t hb[6] = {nomi::TYPE_HEARTBEAT, 0, 95, 16, 0, 1};
    uint64_t tSend = nomi::transportSteadyNowMs();
    assert(sendto(txSock, reinterpret_cast<const char*>(hb), sizeof(hb), 0, reinterpret_cast<sockaddr*>(&bindAddr),
                  sizeof(bindAddr)) == 6);
    while (receivedPackets.load(std::memory_order_acquire) < 1) nomi::test::sleepMs(1);
    assert(nomi::transportSteadyNowMs() - tSend < 100);
    assert(wifiConnected.load());

    // Shutdown cleanly from 6500 ms peer-timeout wait
    uint64_t tStop = nomi::transportSteadyNowMs();
    running.store(false, std::memory_order_release);
    signalWake();
    uplinkWorker.join();
    assert(nomi::transportSteadyNowMs() - tStop < 100);

    nomi::transportCloseSocket(txSock);
    nomi::transportCloseSocket(rxSock);
#ifdef _WIN32
    WSACloseEvent(sockEvt);
    CloseHandle(wakeEvt);
#else
    close(wakePipe[0]);
    close(wakePipe[1]);
#endif

    std::printf("[PASS] Wi-Fi UDP event-driven wait (0 idle wakeups, immediate packet & shutdown wake)\n");
}

// ---------------------------------------------------------------------------
// 5. Monitor loop reused enumerator + INFINITE wait while suppressed
// ---------------------------------------------------------------------------
void testMonitorLoopReusedEnumeratorAndInfiniteSuppressionWait() {
    const std::wstring kSpeaker = L"{0.0.0.00000000}.{speaker}";
    const std::wstring kHeadphones = L"{0.0.0.00000000}.{headphones}";

    std::atomic<bool> monitorRunning{true};
    std::atomic<bool> monitorSuppressed{false};
    std::atomic<int> enumeratorCreateCount{0};
    std::atomic<int> suppressedWaitCount{0};
    std::atomic<int> streamOpenCount{0};

    std::mutex cfgMtx;
    std::wstring outputDeviceId = kSpeaker;
    std::wstring monitorDeviceId = L""; // default render device
    std::wstring defaultRenderId = kSpeaker;

    std::mutex wakeMtx;
    std::condition_variable wakeCv;
    bool wakePending = false;

    auto signalMonitorWake = [&]() {
        {
            std::lock_guard<std::mutex> lk(wakeMtx);
            wakePending = true;
        }
        wakeCv.notify_all();
    };

    std::thread monitorWorker([&]() {
        // Created ONCE per thread lifetime (mirrors WasapiAudioSystem::monitorLoop)
        enumeratorCreateCount.fetch_add(1, std::memory_order_relaxed);

        while (monitorRunning.load(std::memory_order_acquire)) {
            std::wstring outId;
            std::wstring monId;
            std::wstring defId;
            {
                std::lock_guard<std::mutex> lk(cfgMtx);
                outId = outputDeviceId;
                monId = monitorDeviceId;
                defId = defaultRenderId;
            }

            bool suppressed = nomi::shouldSuppressMonitorEndpoint(outId, monId, defId);
            monitorSuppressed.store(suppressed, std::memory_order_release);
            if (suppressed) {
                suppressedWaitCount.fetch_add(1, std::memory_order_release);
                std::unique_lock<std::mutex> lk(wakeMtx);
                wakeCv.wait(lk, [&]() { return wakePending || !monitorRunning.load(std::memory_order_acquire); });
                wakePending = false;
                continue;
            }

            streamOpenCount.fetch_add(1, std::memory_order_release);
            std::unique_lock<std::mutex> lk(wakeMtx);
            wakeCv.wait(lk, [&]() { return wakePending || !monitorRunning.load(std::memory_order_acquire); });
            wakePending = false;
        }
    });

    // Wait for initial suppression park
    while (suppressedWaitCount.load(std::memory_order_acquire) < 1) nomi::test::sleepMs(1);
    nomi::test::sleepMs(250);
    // 0 wakeups while suppressed!
    assert(suppressedWaitCount.load() == 1);
    assert(monitorSuppressed.load());
    assert(streamOpenCount.load() == 0);
    assert(enumeratorCreateCount.load() == 1);

    // Headphones plugged in -> AudioDeviceNotificationClient::OnDefaultDeviceChanged fires monitorWakeEvent_
    uint64_t tPlug = nomi::transportSteadyNowMs();
    {
        std::lock_guard<std::mutex> lk(cfgMtx);
        defaultRenderId = kHeadphones;
    }
    signalMonitorWake();
    while (streamOpenCount.load(std::memory_order_acquire) < 1) nomi::test::sleepMs(1);
    assert(nomi::transportSteadyNowMs() - tPlug < 100);
    assert(!monitorSuppressed.load());
    assert(enumeratorCreateCount.load() == 1); // Reused!

    // Headphones unplugged -> back to suppressed INFINITE wait, still 1 enumerator
    {
        std::lock_guard<std::mutex> lk(cfgMtx);
        defaultRenderId = kSpeaker;
    }
    signalMonitorWake();
    while (suppressedWaitCount.load(std::memory_order_acquire) < 2) nomi::test::sleepMs(1);
    assert(monitorSuppressed.load());
    assert(enumeratorCreateCount.load() == 1);

    // Clean stopMonitor() from INFINITE suppressed wait
    uint64_t tStop = nomi::transportSteadyNowMs();
    monitorRunning.store(false, std::memory_order_release);
    signalMonitorWake();
    monitorWorker.join();
    assert(nomi::transportSteadyNowMs() - tStop < 100);

    std::printf("[PASS] Monitor loop reused enumerator (count=1) and INFINITE suppression wait\n");
}

// ---------------------------------------------------------------------------
// 6. WASAPI render idle-park policy & DriftResampler silent tail short-circuit
// ---------------------------------------------------------------------------
void testMonitorIdleRecovery() {
    nomi::AudioRingBuffer ring;
    nomi::DriftResampler resampler;
    nomi::MonitorIdleTracker idle;
    const std::vector<float> oldPacket(320, -0.25f);
    const std::vector<float> fresh(640, 0.5f);
    float out[480]{};
    auto pull = [&]() {
        bool silent = false;
        resampler.pull(ring, out, 480, 16000, 48000, 45.0f, false, false, &silent);
        return silent;
    };
    auto primeShort = [&]() {
        ring.clear();
        resampler.reset();
        idle = {};
        ring.push(oldPacket.data(), oldPacket.size(), 8192);
        assert(!idle.beforePull(ring, resampler.isPrimed(), 1000));
        assert(pull() && !resampler.isPrimed());
        assert(ring.available() == 320);
    };

    // Within the grace period, the first packet still belongs to this speech burst.
    primeShort();
    ring.push(fresh.data(), fresh.size(), 8192);
    assert(!idle.beforePull(ring, resampler.isPrimed(), 2499));
    assert(!pull() && out[0] == -0.25f);
    const size_t pending = ring.available();
    assert(!idle.beforePull(ring, resampler.isPrimed(), 5000));
    assert(ring.available() == pending);

    // The render wait spans the deadline. Fresh samples are visible BEFORE pull.
    primeShort();
    assert(!idle.beforePull(ring, resampler.isPrimed(), 2499));
    ring.push(fresh.data(), fresh.size(), 8192);
    assert(!idle.beforePull(ring, resampler.isPrimed(), 2501));
    assert(ring.available() == fresh.size());
    assert(!pull() && out[0] == 0.5f);

    // Partial progress restarts the timer. No follow-up packet means we can park.
    primeShort();
    ring.push(fresh.data(), 80, 8192);
    assert(!idle.beforePull(ring, false, 2000));
    assert(!idle.beforePull(ring, false, 2500));
    assert(ring.available() == 400);
    assert(idle.beforePull(ring, false, 3500));
    assert(ring.available() == 0);

    // Cover both orders of the last empty check and the producer's wake.
    nomi::MonitorWakeGate gate;
    ring.push(fresh.data(), fresh.size(), 8192);
    assert(!gate.onPush());
    assert(!gate.armIfEmpty(ring));
    assert(!pull() && out[0] == 0.5f);
    ring.clear();
    resampler.reset();
    assert(gate.armIfEmpty(ring));
    ring.push(fresh.data(), fresh.size(), 8192);
    assert(gate.onPush());
    assert(!gate.onPush());
    assert(!pull() && out[0] == 0.5f);
    std::printf("[PASS] Monitor idle expiry, fresh audio across render wait and wake ordering\n");
}

void testRenderIdlePolicyAndSilentPullShortCircuit() {
    static_assert(nomi::kRenderIdleParkMs == 1500ULL);

    // Empty output device -> infinite wait, shouldPark=true
    {
        auto d = nomi::evaluateRenderIdleAction(false, true, true, true, 5000, 1000);
        assert(d.shouldPark && d.waitMs == nomi::kInfiniteWaitMs);
    }
    // Already parked -> infinite wait, shouldPark=true
    {
        auto d = nomi::evaluateRenderIdleAction(true, false, false, false, 5000, 0);
        assert(d.shouldPark && d.waitMs == nomi::kInfiniteWaitMs);
    }
    // Active with pending ring audio or primed resampler -> stay active
    {
        auto d1 = nomi::evaluateRenderIdleAction(true, true, true, false, 5000, 1000);
        assert(!d1.shouldPark && d1.waitMs == 60u);
        auto d2 = nomi::evaluateRenderIdleAction(true, true, false, true, 5000, 1000);
        assert(!d2.shouldPark && d2.waitMs == 60u);
    }
    // Idle clock not started or non-monotonic -> stay active
    {
        auto d1 = nomi::evaluateRenderIdleAction(true, true, false, false, 5000, 0);
        assert(!d1.shouldPark && d1.waitMs == 60u);
        auto d2 = nomi::evaluateRenderIdleAction(true, true, false, false, 900, 1000);
        assert(!d2.shouldPark && d2.waitMs == 60u);
    }
    // Brief DTX gap shorter than 1500 ms grace period -> stay active
    {
        auto d = nomi::evaluateRenderIdleAction(true, true, false, false, 2499, 1000);
        assert(!d.shouldPark && d.waitMs == 60u);
    }
    // At and past 1500 ms grace period -> trigger park
    {
        auto d1 = nomi::evaluateRenderIdleAction(true, true, false, false, 2500, 1000);
        assert(d1.shouldPark && d1.waitMs == nomi::kInfiniteWaitMs);
        auto d2 = nomi::evaluateRenderIdleAction(true, true, false, false, 9000, 1000);
        assert(d2.shouldPark && d2.waitMs == nomi::kInfiniteWaitMs);
    }

    // DriftResampler silent-tail short-circuit
    {
        nomi::AudioRingBuffer rb;
        nomi::DriftResampler rs;
        std::vector<float> out(480, 0.5f);
        bool silent = false;

        // Fresh unprimed pull on empty buffer -> pure silence memset + outSilent=true
        rs.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, true, false, &silent);
        assert(silent);
        assert(!rs.isPrimed());
        for (float v : out) assert(v == 0.0f);

        // Zero sample rate -> pure silence
        std::fill(out.begin(), out.end(), -0.25f);
        silent = false;
        rs.pull(rb, out.data(), out.size(), 0u, 48000u, 14.0f, true, false, &silent);
        assert(silent);
        for (float v : out) assert(v == 0.0f);

        // Push speech -> primed pull reports outSilent=false
        std::vector<float> speech(700, 0.75f);
        rb.push(speech.data(), speech.size(), 4000u);
        silent = true;
        rs.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, true, false, &silent);
        assert(!silent);
        assert(rs.isPrimed());

        // Deplete remaining samples mid-frame (underrun fade-out) -> outSilent=false, unprimed
        silent = true;
        rs.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, true, false, &silent);
        assert(!silent);
        assert(!rs.isPrimed());

        // Next pull decays tail below 1e-6f and snaps to 0.0f
        rs.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, true, false, &silent);
        assert(out.back() == 0.0f);

        // Subsequent pull must hit pure-silence memset fast path (outSilent=true)
        std::fill(out.begin(), out.end(), 1.0f);
        silent = false;
        rs.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, true, false, &silent);
        assert(silent);
        for (float v : out) assert(v == 0.0f);
    }

    std::printf("[PASS] Render idle-park policy and DriftResampler silent-tail short-circuit\n");
}

// ---------------------------------------------------------------------------
// 7. WASAPI render thread parking, MMCSS scoping, empty-device infinite wait,
//    and concurrent push-vs-park race test
// ---------------------------------------------------------------------------
void testRenderLoopParkingAndConcurrentPushRace() {
    constexpr uint64_t kTestGraceMs = 80ULL;

    nomi::AudioRingBuffer ring;
    nomi::DriftResampler resampler;

    std::atomic<bool> running{true};
    std::atomic<bool> renderActive{false};
    std::atomic<bool> renderReopen{false};
    std::atomic<bool> outputPaused{false};
    std::atomic<float> lastBufferMs{0.0f};
    std::atomic<bool> mmcssActive{false};
    std::atomic<int> mmcssAcquireCount{0};
    std::atomic<int> mmcssRevertCount{0};
    std::atomic<int> streamOpenCount{0};
    std::atomic<int> streamCloseCount{0};
    std::atomic<int> parkWaitCount{0};
    std::atomic<int> emptyDevWaitCount{0};
    std::atomic<int> silentReleaseCount{0};
    std::atomic<uint64_t> activePullCount{0};

    std::mutex cfgMtx;
    std::wstring outputDeviceId = L"{0.0.0.00000000}.{vbcable}";

    std::mutex wakeMtx;
    std::condition_variable wakeCv;
    bool wakeSignaled = false;

    auto signalWake = [&]() {
        {
            std::lock_guard<std::mutex> lk(wakeMtx);
            wakeSignaled = true;
        }
        wakeCv.notify_all();
    };

    auto waitWake = [&](uint32_t waitMs) {
        std::unique_lock<std::mutex> lk(wakeMtx);
        if (waitMs == nomi::kInfiniteWaitMs) {
            wakeCv.wait(lk, [&]() { return wakeSignaled; });
        } else {
            wakeCv.wait_for(lk, std::chrono::milliseconds(waitMs), [&]() { return wakeSignaled; });
        }
        wakeSignaled = false;
    };

    auto pushAudio = [&](size_t count, float sampleVal) {
        std::vector<float> buf(count, sampleVal);
        bool pushToPrimary = !outputPaused.load(std::memory_order_relaxed);
        if (pushToPrimary) {
            ring.push(buf.data(), buf.size(), 8192u);
            if (ring.available() > 0) {
                std::atomic_thread_fence(std::memory_order_seq_cst);
                if (!renderActive.exchange(true, std::memory_order_acq_rel)) {
                    signalWake();
                }
            }
        }
    };

    auto setOutputDevice = [&](const std::wstring& devId) {
        {
            std::lock_guard<std::mutex> lk(cfgMtx);
            outputDeviceId = devId;
        }
        outputPaused.store(devId.empty(), std::memory_order_relaxed);
        renderReopen.store(true, std::memory_order_release);
        signalWake();
    };

    std::atomic<uint64_t> graceMsAtomic{kTestGraceMs};
    std::thread renderWorker([&]() {
        float monoBuf[480];
        while (running.load(std::memory_order_acquire)) {
            renderReopen.store(false, std::memory_order_release);
            std::wstring devId;
            {
                std::lock_guard<std::mutex> lk(cfgMtx);
                devId = outputDeviceId;
            }
            if (devId.empty()) {
                outputPaused.store(true, std::memory_order_relaxed);
                lastBufferMs.store(0.0f, std::memory_order_relaxed);
                renderActive.store(false, std::memory_order_release);
                ring.clear();
                while (running.load(std::memory_order_acquire) && !renderReopen.load(std::memory_order_acquire)) {
                    auto d = nomi::evaluateRenderIdleAction(false, false, false, false, 0ULL, 0ULL);
                    assert(d.waitMs == nomi::kInfiniteWaitMs);
                    emptyDevWaitCount.fetch_add(1, std::memory_order_release);
                    waitWake(d.waitMs);
                }
                ring.clear();
                continue;
            }
            outputPaused.store(false, std::memory_order_relaxed);

            if (!renderActive.load(std::memory_order_acquire)) {
                if (ring.available() > 0) {
                    renderActive.store(true, std::memory_order_release);
                } else {
                    lastBufferMs.store(0.0f, std::memory_order_relaxed);
                    while (running.load(std::memory_order_acquire) && !renderReopen.load(std::memory_order_acquire) &&
                           !renderActive.load(std::memory_order_acquire)) {
                        if (ring.available() > 0) {
                            renderActive.store(true, std::memory_order_release);
                            break;
                        }
                        auto d = nomi::evaluateRenderIdleAction(true, false, false, false, 0ULL, 0ULL);
                        assert(d.waitMs == nomi::kInfiniteWaitMs);
                        parkWaitCount.fetch_add(1, std::memory_order_release);
                        waitWake(d.waitMs);
                    }
                    continue;
                }
            }

            // Open simulated WASAPI endpoint & acquire MMCSS
            streamOpenCount.fetch_add(1, std::memory_order_release);
            mmcssActive.store(true, std::memory_order_release);
            mmcssAcquireCount.fetch_add(1, std::memory_order_release);
            resampler.reset();

            uint64_t idleSinceMs = 0ULL;
            bool parkedDueToIdle = false;
            bool releasedSilentTail = false;

            while (running.load(std::memory_order_acquire) && !renderReopen.load(std::memory_order_acquire)) {
                uint64_t grace = graceMsAtomic.load(std::memory_order_relaxed);
                uint64_t nowBefore = nomi::transportSteadyNowMs();
                auto pre = nomi::evaluateRenderIdleAction(true, true, ring.available() > 0, resampler.isPrimed(),
                                                          nowBefore, idleSinceMs, grace, 10u);
                if (pre.shouldPark && releasedSilentTail) {
                    parkedDueToIdle = true;
                    break;
                }
                waitWake(pre.waitMs == nomi::kInfiniteWaitMs ? 10u : pre.waitMs);
                if (!running.load(std::memory_order_acquire) || renderReopen.load(std::memory_order_acquire)) break;

                bool pullSilent = false;
                float curMs = resampler.pull(ring, monoBuf, 480u, 48000u, 48000u, 14.0f, true, false, &pullSilent);
                lastBufferMs.store(curMs, std::memory_order_relaxed);
                if (pullSilent) {
                    silentReleaseCount.fetch_add(1, std::memory_order_release);
                    releasedSilentTail = true;
                } else {
                    releasedSilentTail = false;
                    activePullCount.fetch_add(1, std::memory_order_release);
                }

                uint64_t nowMs = nomi::transportSteadyNowMs();
                if (ring.available() == 0 && !resampler.isPrimed() && pullSilent) {
                    if (idleSinceMs == 0ULL) {
                        idleSinceMs = nowMs;
                    } else if (nomi::evaluateRenderIdleAction(true, true, false, false, nowMs, idleSinceMs, grace, 10u)
                                   .shouldPark) {
                        parkedDueToIdle = true;
                        break;
                    }
                } else {
                    idleSinceMs = 0ULL;
                }
            }

            // Close simulated WASAPI endpoint & revert MMCSS
            streamCloseCount.fetch_add(1, std::memory_order_release);
            mmcssActive.store(false, std::memory_order_release);
            mmcssRevertCount.fetch_add(1, std::memory_order_release);

            if (parkedDueToIdle) {
                lastBufferMs.store(0.0f, std::memory_order_relaxed);
                renderActive.store(false, std::memory_order_release);
                std::atomic_thread_fence(std::memory_order_seq_cst);
                if (ring.available() > 0) {
                    renderActive.store(true, std::memory_order_release);
                }
            }
        }
    });

    // 1. Startup with output device configured: must park immediately at 0 Hz with no WASAPI open or MMCSS
    while (parkWaitCount.load(std::memory_order_acquire) < 1) nomi::test::sleepMs(1);
    nomi::test::sleepMs(150);
    assert(parkWaitCount.load() == 1);
    assert(streamOpenCount.load() == 0);
    assert(!mmcssActive.load());
    assert(mmcssAcquireCount.load() == 0);

    // 2. First audio push wakes render worker promptly, opens stream, and acquires MMCSS
    uint64_t tPush = nomi::transportSteadyNowMs();
    pushAudio(960, 0.5f);
    while (streamOpenCount.load(std::memory_order_acquire) < 1) nomi::test::sleepMs(1);
    assert(nomi::transportSteadyNowMs() - tPush < 100);
    assert(mmcssActive.load());
    assert(mmcssAcquireCount.load() == 1);

    // 3. Brief DTX gap (< kTestGraceMs) must keep stream open without flapping
    while (ring.available() > 0) nomi::test::sleepMs(1);
    nomi::test::sleepMs(25);
    pushAudio(960, 0.4f);
    while (ring.available() > 0) nomi::test::sleepMs(1);
    assert(streamOpenCount.load() == 1);
    assert(streamCloseCount.load() == 0);

    // 4. Sustained silence past grace period parks stream, releases silent buffer, reverts MMCSS, 0 wakeups afterward
    while (streamCloseCount.load(std::memory_order_acquire) < 1) nomi::test::sleepMs(5);
    while (parkWaitCount.load(std::memory_order_acquire) < 2) nomi::test::sleepMs(1);
    int parksAfterIdle = parkWaitCount.load(std::memory_order_acquire);
    nomi::test::sleepMs(120);
    assert(parkWaitCount.load() == parksAfterIdle);
    assert(silentReleaseCount.load() >= 1);
    assert(!mmcssActive.load());
    assert(mmcssRevertCount.load() == 1);
    assert(lastBufferMs.load() == 0.0f);

    // 5. Switching to empty outputDeviceId_ parks on INFINITE wait (0 wakeups)
    setOutputDevice(L"");
    while (emptyDevWaitCount.load(std::memory_order_acquire) < 1) nomi::test::sleepMs(1);
    int emptyWaits = emptyDevWaitCount.load(std::memory_order_acquire);
    nomi::test::sleepMs(120);
    assert(emptyDevWaitCount.load() == emptyWaits);
    assert(outputPaused.load());

    // Switching back to a configured device while idle stays parked until audio arrives
    int opensBeforeSwitch = streamOpenCount.load();
    setOutputDevice(L"{0.0.0.00000000}.{vbcable2}");
    while (outputPaused.load(std::memory_order_acquire)) nomi::test::sleepMs(1);
    nomi::test::sleepMs(50);
    assert(streamOpenCount.load() == opensBeforeSwitch);

    // 6. Concurrent push-vs-park race stress test (tight 1 ms grace period)
    graceMsAtomic.store(1ULL, std::memory_order_relaxed);
    for (int iter = 0; iter < 60; ++iter) {
        pushAudio(960, 0.3f);
        uint64_t deadline = nomi::transportSteadyNowMs() + 1000ULL;
        while (ring.available() > 0) {
            assert(nomi::transportSteadyNowMs() < deadline);
            nomi::test::sleepMs(1);
        }
        // Sleep 0..15 ms to collide with parking teardown across iterations
        if (iter % 3 != 0) {
            nomi::test::sleepMs(static_cast<uint32_t>((iter % 5) * 4));
        }
    }
    assert(activePullCount.load() >= 60);

    // Clean shutdown from parked/active state
    uint64_t tStop = nomi::transportSteadyNowMs();
    running.store(false, std::memory_order_release);
    signalWake();
    renderWorker.join();
    assert(nomi::transportSteadyNowMs() - tStop < 100);
    assert(!mmcssActive.load());
    assert(mmcssAcquireCount.load() == mmcssRevertCount.load());

    std::printf(
        "[PASS] WASAPI render idle parking, MMCSS scoping, empty-device INFINITE wait, and push-vs-park race\n");
}

} // namespace

int main() {
    nomi::test::ScopedWinsock wsaGuard;

    testIdleWaitPolicy();
    testWifiDownlinkWaitPolicyAndFallbackBackoff();
    testLoopbackEventWaitBoundedStopAndReopenWithoutControlEvent();
    testBtAndUsbWorkerParking();
    testEventDrivenAdbWatchdog();
    testWifiEventDrivenUdpWait();
    testMonitorLoopReusedEnumeratorAndInfiniteSuppressionWait();
    testMonitorIdleRecovery();
    testRenderIdlePolicyAndSilentPullShortCircuit();
    testRenderLoopParkingAndConcurrentPushRace();

    std::printf("ALL IDLE WORKER PARK TESTS PASSED\n");
    return 0;
}
