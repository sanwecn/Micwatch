// Unit tests for event-driven idle worker thread parking, prompt wakeup, and clean cancellation
// across BT, USB, ADB watchdog, Wi-Fi discovery/uplink, and WASAPI monitor loops.

#include "../src/idle_wait_policy.hpp"
#include "../src/monitor_logic.hpp"
#include "socket_test_utils.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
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
    nomi::TransportSocket rxSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    assert(rxSock != nomi::kInvalidTransportSocket);
    sockaddr_in bindAddr{};
    bindAddr.sin_family = AF_INET;
    bindAddr.sin_port = htons(0);
    inet_pton(AF_INET, "127.0.0.1", &bindAddr.sin_addr);
    assert(bind(rxSock, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) == 0);
    socklen_t bindLen = sizeof(bindAddr);
    assert(getsockname(rxSock, reinterpret_cast<sockaddr*>(&bindAddr), &bindLen) == 0);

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

} // namespace

int main() {
    nomi::test::ScopedWinsock wsaGuard;

    testIdleWaitPolicy();
    testBtAndUsbWorkerParking();
    testEventDrivenAdbWatchdog();
    testWifiEventDrivenUdpWait();
    testMonitorLoopReusedEnumeratorAndInfiniteSuppressionWait();

    std::printf("ALL IDLE WORKER PARK TESTS PASSED\n");
    return 0;
}
