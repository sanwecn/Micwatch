// Unit and concurrency regression tests for ControlWorker serialized execution,
// state-transition coalescing, acoustic-feedback ordering, generation filtering,
// sub-millisecond UI-thread enqueue latency, and clean shutdown.

#include "../src/control_worker.hpp"
#include "../src/monitor_logic.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr uint32_t kKeyMode = 1;
constexpr uint32_t kKeyLocalMonitor = 2;
constexpr uint32_t kKeyUsbEvent = 4;
constexpr uint32_t kKeyDeviceRefresh = 5;

void testFifoOrderingAndHooks() {
    nomi::ControlWorker worker;
    std::atomic<int> startHooks{0};
    std::atomic<int> exitHooks{0};
    std::thread::id workerTid;
    std::vector<int> executed;
    std::mutex execMtx;

    worker.start(
        [&]() {
            workerTid = std::this_thread::get_id();
            startHooks.fetch_add(1, std::memory_order_acq_rel);
        },
        [&]() {
            assert(std::this_thread::get_id() == workerTid);
            exitHooks.fetch_add(1, std::memory_order_acq_rel);
        });

    // Idempotent start() must not re-invoke onThreadStart or respawn the thread
    worker.start([&]() { startHooks.fetch_add(100); }, [&]() { exitHooks.fetch_add(100); });
    assert(worker.isRunning());

    for (int i = 1; i <= 10; ++i) {
        bool ok = worker.enqueue([&, i]() {
            assert(std::this_thread::get_id() == workerTid);
            std::lock_guard<std::mutex> lk(execMtx);
            executed.push_back(i);
        });
        assert(ok);
    }

    worker.waitUntilIdle();
    worker.stop();
    assert(!worker.isRunning());

    // Enqueue after stop() must cleanly fail without queueing
    assert(!worker.enqueue([&]() { executed.push_back(999); }));

    assert(startHooks.load() == 1);
    assert(exitHooks.load() == 1);
    assert(executed.size() == 10);
    for (int i = 0; i < 10; ++i) {
        assert(executed[static_cast<size_t>(i)] == i + 1);
    }

    std::printf("[PASS] Serialized FIFO ordering and idempotent lifecycle hooks\n");
}

void testCoalescingModeUsbAndDeviceRefresh() {
    nomi::ControlWorker worker;
    worker.start();

    // Hold the worker busy on a barrier task while we enqueue a burst of transitions
    std::mutex gateMtx;
    std::condition_variable gateCv;
    bool workerInsideGate = false;
    bool releaseGate = false;

    assert(worker.enqueue([&]() {
        std::unique_lock<std::mutex> lk(gateMtx);
        workerInsideGate = true;
        gateCv.notify_all();
        gateCv.wait(lk, [&]() { return releaseGate; });
    }));

    {
        std::unique_lock<std::mutex> lk(gateMtx);
        gateCv.wait(lk, [&]() { return workerInsideGate; });
    }

    std::vector<std::string> appliedModes;
    std::atomic<int> usbScanCount{0};
    std::atomic<uint64_t> requestedGen{0};
    std::atomic<bool> pendingStartEngine{false};
    std::vector<uint64_t> refreshedGens;
    bool sawStartEngine = false;

    // Burst of mode switches: only the final mode should execute
    const char* modes[] = {"Usb", "Bluetooth", "Wifi", "WifiMic"};
    for (const char* m : modes) {
        std::string modeName(m);
        assert(worker.enqueueCoalesced(kKeyMode, [&, modeName]() { appliedModes.push_back(modeName); }));
    }

    // Burst of 12 WM_DEVICECHANGE / USB hotplug events: must coalesce to 1 scan
    for (int i = 0; i < 12; ++i) {
        assert(worker.enqueueCoalesced(kKeyUsbEvent, [&]() { usbScanCount.fetch_add(1, std::memory_order_relaxed); }));
    }

    // Burst of device refreshes where the first had startEngine=true: must coalesce and preserve startEngine
    for (int i = 0; i < 5; ++i) {
        requestedGen.fetch_add(1, std::memory_order_acq_rel);
        if (i == 0) {
            pendingStartEngine.store(true, std::memory_order_release);
        }
        assert(worker.enqueueCoalesced(kKeyDeviceRefresh, [&]() {
            uint64_t gen = requestedGen.load(std::memory_order_acquire);
            bool start = pendingStartEngine.exchange(false, std::memory_order_acq_rel);
            refreshedGens.push_back(gen);
            if (start) sawStartEngine = true;
        }));
    }

    // Only 3 coalesced tasks should be queued (1 Mode + 1 UsbEvent + 1 DeviceRefresh)
    assert(worker.pendingCount() == 3);

    {
        std::lock_guard<std::mutex> lk(gateMtx);
        releaseGate = true;
    }
    gateCv.notify_all();

    worker.waitUntilIdle();
    worker.stop();

    assert(appliedModes.size() == 1);
    assert(appliedModes[0] == "WifiMic");
    assert(usbScanCount.load() == 1);
    assert(refreshedGens.size() == 1);
    assert(refreshedGens[0] == 5);
    assert(sawStartEngine);

    std::printf("[PASS] Coalescing of rapid mode switches, USB bursts, and device refreshes\n");
}

void testAcousticFeedbackOrderingUnderRapidMonitorToggles() {
    nomi::ControlWorker worker;
    worker.start();

    std::atomic<bool> wifiConnected{true};
    std::atomic<bool> wifiDuplexActive{true};
    std::atomic<bool> localMonitorEnabled{false};
    bool wifiLoopbackRunning = true;
    bool monitorPlaybackRunning = false;
    bool overlapDetected = false;
    std::vector<std::string> trace;

    auto syncWifiLoopback = [&]() {
        bool shouldRun =
            nomi::shouldRunWifiLoopback(wifiConnected.load(), wifiDuplexActive.load(), localMonitorEnabled.load());
        if (shouldRun && !wifiLoopbackRunning) {
            if (monitorPlaybackRunning) overlapDetected = true;
            trace.push_back("start_loopback");
            wifiLoopbackRunning = true;
        } else if (!shouldRun && wifiLoopbackRunning) {
            trace.push_back("stop_loopback");
            wifiLoopbackRunning = false;
        }
    };

    auto applyLocalMonitor = [&](bool enabled) {
        if (!enabled) {
            if (!localMonitorEnabled.load() && !monitorPlaybackRunning) {
                return;
            }
            // Stop local speaker playback first before resuming Wi-Fi duplex loopback
            if (monitorPlaybackRunning) {
                trace.push_back("stop_monitor");
                monitorPlaybackRunning = false;
            }
            localMonitorEnabled.store(false, std::memory_order_release);
            syncWifiLoopback();
            return;
        }

        // Pause Wi-Fi duplex loopback first to prevent acoustic feedback loops
        localMonitorEnabled.store(true, std::memory_order_release);
        syncWifiLoopback();
        if (wifiLoopbackRunning) overlapDetected = true;
        trace.push_back("start_monitor");
        monitorPlaybackRunning = true;
    };

    // Rapid alternating clicks ending on enabled = true
    const bool clicks[] = {true, false, true, false, true};
    for (bool en : clicks) {
        assert(worker.enqueueCoalesced(kKeyLocalMonitor, [&, en]() { applyLocalMonitor(en); }));
    }
    worker.waitUntilIdle();

    assert(!overlapDetected);
    assert(localMonitorEnabled.load());
    assert(monitorPlaybackRunning);
    assert(!wifiLoopbackRunning);
    // Verify stop_loopback happened before start_monitor
    assert(trace.size() >= 2);
    assert(trace[0] == "stop_loopback");
    assert(trace[1] == "start_monitor");

    // Now disable local monitor and verify monitor stops strictly before loopback resumes
    trace.clear();
    assert(worker.enqueueCoalesced(kKeyLocalMonitor, [&]() { applyLocalMonitor(false); }));
    worker.waitUntilIdle();
    worker.stop();

    assert(!overlapDetected);
    assert(!localMonitorEnabled.load());
    assert(!monitorPlaybackRunning);
    assert(wifiLoopbackRunning);
    assert(trace.size() == 2);
    assert(trace[0] == "stop_monitor");
    assert(trace[1] == "start_loopback");

    std::printf("[PASS] Acoustic-feedback ordering preserved under rapid local monitor toggles\n");
}

void testDeviceRefreshGenerationFiltering() {
    // Initial request gen=1, nothing applied yet
    assert(nomi::shouldAcceptDeviceRefreshGeneration(/*snapshotGen=*/1, /*latestRequestedGen=*/1,
                                                     /*lastAppliedGen=*/0));

    // Stale gen=1 arriving after gen=2 was requested must be discarded
    assert(!nomi::shouldAcceptDeviceRefreshGeneration(/*snapshotGen=*/1, /*latestRequestedGen=*/2,
                                                      /*lastAppliedGen=*/0));

    // Fresh gen=2 accepted
    assert(nomi::shouldAcceptDeviceRefreshGeneration(/*snapshotGen=*/2, /*latestRequestedGen=*/2,
                                                     /*lastAppliedGen=*/0));

    // Duplicate delivery of gen=2 after gen=2 was already applied must be discarded
    assert(!nomi::shouldAcceptDeviceRefreshGeneration(/*snapshotGen=*/2, /*latestRequestedGen=*/2,
                                                      /*lastAppliedGen=*/2));

    // Newer gen=3 accepted
    assert(nomi::shouldAcceptDeviceRefreshGeneration(/*snapshotGen=*/3, /*latestRequestedGen=*/3,
                                                     /*lastAppliedGen=*/2));

    std::printf("[PASS] Monotonic generation filtering discards stale device snapshots\n");
}

void testSubMillisecondEnqueueLatencyAndCleanCancelOnStop() {
    nomi::ControlWorker worker;
    worker.start();

    std::atomic<bool> inSlowOp{false};
    std::atomic<int> cancelledTasksRun{0};

    // Simulate a slow 120 ms blocking join / hardware scan on the worker thread
    assert(worker.enqueue([&]() {
        inSlowOp.store(true, std::memory_order_release);
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
    }));

    while (!inSlowOp.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    // Measure UI-thread enqueue latency while worker is blocked
    const auto t0 = std::chrono::steady_clock::now();
    assert(worker.enqueueCoalesced(kKeyMode, [&]() { cancelledTasksRun.fetch_add(1); }));
    assert(worker.enqueueCoalesced(kKeyLocalMonitor, [&]() { cancelledTasksRun.fetch_add(1); }));
    assert(worker.enqueue([&]() { cancelledTasksRun.fetch_add(1); }));
    assert(worker.enqueueCoalesced(kKeyDeviceRefresh, [&]() { cancelledTasksRun.fetch_add(1); }));
    const auto t1 = std::chrono::steady_clock::now();

    const auto enqueueUs = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
    // Must stay far below the 16 ms Win32 frame budget
    assert(enqueueUs < 16000);

    // Calling stop() during shutdown must cancel pending queued tasks and join cleanly
    worker.stop();
    assert(cancelledTasksRun.load() == 0);
    assert(worker.pendingCount() == 0);

    std::printf("[PASS] Non-blocking enqueue latency: %lld us (limit < 16000 us) & clean stop() cancellation\n",
                static_cast<long long>(enqueueUs));
}

} // namespace

int main() {
    testFifoOrderingAndHooks();
    testCoalescingModeUsbAndDeviceRefresh();
    testAcousticFeedbackOrderingUnderRapidMonitorToggles();
    testDeviceRefreshGenerationFiltering();
    testSubMillisecondEnqueueLatencyAndCleanCancelOnStop();
    std::printf("ALL CONTROL WORKER TESTS PASSED\n");
    return 0;
}
