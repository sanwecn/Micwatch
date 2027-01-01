// Unit and concurrency regression tests for offloading Wi-Fi key operations onto
// ControlWorker and splitting wifiKeyPersistMtx_ from wifiCryptoMtx_.
//
// Verifies:
// - Serialized off-caller-thread execution on ControlWorker with monotonic request IDs
// - Sub-5 ms caller-thread dispatch latency during simulated slow PBKDF2/DPAPI/USB ops
// - Duplicate concurrent submission rejection while an operation is active
// - Non-blocking wifiCryptoMtx_ (< 1 ms hold/wait) during simulated slow DPAPI writes/deletes
// - Race-free double-checking in ensureOrGetWifiKeySplitLocked (never overwrites user key)
// - SensitiveString / SensitiveKey zeroing on success, failure, and ControlWorker::stop()
// - Clean wait for in-flight persistence on ControlWorker::stop() without truncation

#include "../src/config.hpp"
#include "../src/ui_layout.hpp"
#include "../src/wifi_key_ops.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> makeKey(uint8_t fill) {
    std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> k{};
    k.fill(fill);
    return k;
}

void testSerializedOrderingAndOffCallerThreadDispatch() {
    nomi::ControlWorker worker;
    nomi::WifiKeyOpTracker tracker;
    const std::thread::id callerTid = std::this_thread::get_id();

    std::atomic<int> notifyCount{0};
    std::vector<nomi::WifiKeyOpKind> executedKinds;
    std::mutex execMtx;

    auto ensureStarted = [&]() { worker.start(); };
    auto notify = [&]() { notifyCount.fetch_add(1, std::memory_order_acq_rel); };

    // 1. SetPairingCode with gate so we can also test duplicate-submission rejection
    std::mutex gateMtx;
    std::condition_variable gateCv;
    bool workerEntered = false;
    bool releaseWorker = false;

    const uint64_t req1 = nomi::dispatchWifiKeyOpOnWorker(
        worker, tracker, nomi::WifiKeyOpKind::SetPairingCode, ensureStarted, notify, [&](bool& /*usbSynced*/) {
            // Regression check: key operation MUST NOT run synchronously on the caller thread
            assert(std::this_thread::get_id() != callerTid);
            {
                std::unique_lock<std::mutex> lk(gateMtx);
                workerEntered = true;
                gateCv.notify_all();
                gateCv.wait(lk, [&]() { return releaseWorker; });
            }
            {
                std::lock_guard<std::mutex> lk(execMtx);
                executedKinds.push_back(nomi::WifiKeyOpKind::SetPairingCode);
            }
            return true;
        });
    assert(req1 == 1);

    {
        std::unique_lock<std::mutex> lk(gateMtx);
        gateCv.wait(lk, [&]() { return workerEntered; });
    }

    // While req1 is active, status reports inFlight and duplicate submissions must be rejected (0)
    const nomi::WifiKeyOpStatus activeSt = tracker.getStatus();
    assert(activeSt.inFlight);
    assert(activeSt.activeKind == nomi::WifiKeyOpKind::SetPairingCode);
    assert(activeSt.activeRequestId == req1);

    assert(nomi::dispatchWifiKeyOpOnWorker(worker, tracker, nomi::WifiKeyOpKind::RotateKey, ensureStarted, notify,
                                           [](bool&) { return true; }) == 0);
    assert(nomi::dispatchWifiKeyOpOnWorker(worker, tracker, nomi::WifiKeyOpKind::Unpair, ensureStarted, notify,
                                           [](bool&) { return true; }) == 0);

    {
        std::lock_guard<std::mutex> lk(gateMtx);
        releaseWorker = true;
    }
    gateCv.notify_all();
    worker.waitUntilIdle();

    const nomi::WifiKeyOpStatus st1 = tracker.getStatus();
    assert(!st1.inFlight);
    assert(st1.completedRequestId == req1);
    assert(st1.completedKind == nomi::WifiKeyOpKind::SetPairingCode);
    assert(st1.completedSuccess);
    assert(!st1.completedUsbSynced);
    assert(notifyCount.load() == 2); // start + finish

    // 2. RotateKey (with usbSynced = true)
    const uint64_t req2 = nomi::dispatchWifiKeyOpOnWorker(worker, tracker, nomi::WifiKeyOpKind::RotateKey,
                                                          ensureStarted, notify, [&](bool& outUsbSynced) {
                                                              assert(std::this_thread::get_id() != callerTid);
                                                              std::lock_guard<std::mutex> lk(execMtx);
                                                              executedKinds.push_back(nomi::WifiKeyOpKind::RotateKey);
                                                              outUsbSynced = true;
                                                              return true;
                                                          });
    assert(req2 == 2);
    worker.waitUntilIdle();

    const nomi::WifiKeyOpStatus st2 = tracker.getStatus();
    assert(!st2.inFlight);
    assert(st2.completedRequestId == req2);
    assert(st2.completedKind == nomi::WifiKeyOpKind::RotateKey);
    assert(st2.completedSuccess);
    assert(st2.completedUsbSynced);
    assert(notifyCount.load() == 4);

    // 3. Unpair
    const uint64_t req3 = nomi::dispatchWifiKeyOpOnWorker(worker, tracker, nomi::WifiKeyOpKind::Unpair, ensureStarted,
                                                          notify, [&](bool& /*outUsbSynced*/) {
                                                              assert(std::this_thread::get_id() != callerTid);
                                                              std::lock_guard<std::mutex> lk(execMtx);
                                                              executedKinds.push_back(nomi::WifiKeyOpKind::Unpair);
                                                              return true;
                                                          });
    assert(req3 == 3);
    worker.waitUntilIdle();
    worker.stop();

    const nomi::WifiKeyOpStatus st3 = tracker.getStatus();
    assert(!st3.inFlight);
    assert(st3.completedRequestId == req3);
    assert(st3.completedKind == nomi::WifiKeyOpKind::Unpair);
    assert(st3.completedSuccess);
    assert(notifyCount.load() == 6);

    assert(executedKinds.size() == 3);
    assert(executedKinds[0] == nomi::WifiKeyOpKind::SetPairingCode);
    assert(executedKinds[1] == nomi::WifiKeyOpKind::RotateKey);
    assert(executedKinds[2] == nomi::WifiKeyOpKind::Unpair);

    std::printf("[PASS] Serialized off-caller-thread dispatch, monotonic IDs, and duplicate rejection\n");
}

void testCallerThreadLatencyUnderSlowKeyOps() {
    nomi::ControlWorker worker;
    nomi::WifiKeyOpTracker tracker;
    worker.start();

    constexpr int kSimulatedSlowOpMs = 80;
    const auto t0 = Clock::now();
    const uint64_t reqId = nomi::dispatchWifiKeyOpOnWorker(
        worker, tracker, nomi::WifiKeyOpKind::SetPairingCode, [&]() { worker.start(); }, []() {},
        [&](bool& /*outUsbSynced*/) {
            // Simulate PBKDF2 + DPAPI write + loopback stop + USB send
            std::this_thread::sleep_for(std::chrono::milliseconds(kSimulatedSlowOpMs));
            return true;
        });
    const auto t1 = Clock::now();
    assert(reqId == 1);

    const auto dispatchUs = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
    // UI handler dispatch must return in well under 5 ms (5000 us) instead of blocking for 80+ ms
    assert(dispatchUs < 5000);

    worker.waitUntilIdle();
    worker.stop();

    std::printf("[PASS] UI-thread key-op dispatch latency: %lld us (limit < 5000 us; simulated op %d ms)\n",
                static_cast<long long>(dispatchUs), kSimulatedSlowOpMs);
}

void testSplitMutexNonBlockingAudioReadersDuringSlowDpapiWrite() {
    std::mutex persistMtx;
    std::mutex cryptoMtx;
    std::atomic<bool> pskReady{false};
    std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> activePsk{};
    std::wstring activeFp;

    std::atomic<bool> insidePersist{false};
    std::atomic<bool> allowPersistFinish{false};

    // Start slow DPAPI write in persistAndSwapWifiKey (used by setWifiPairingCode / rotateWifiKey / unpairWifi)
    const auto newKey = makeKey(0x42);
    std::wstring fp = nomi::wifiPskFingerprintWide(newKey);

    std::thread writer([&]() {
        nomi::persistAndSwapWifiKey(
            persistMtx, cryptoMtx,
            [&]() {
                insidePersist.store(true, std::memory_order_release);
                while (!allowPersistFinish.load(std::memory_order_acquire)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            },
            [&]() {
                activePsk = newKey;
                pskReady.store(true, std::memory_order_release);
                activeFp = fp;
            });
    });

    while (!insidePersist.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    // Regression check: wifiCryptoMtx_ MUST NOT be held while DPAPI persistence is running
    bool acquiredDuringPersist = cryptoMtx.try_lock();
    assert(acquiredDuringPersist);
    cryptoMtx.unlock();

    // Measure 50 Hz audio-thread lock wait time while slow persistence is executing
    int64_t maxWaitUs = 0;
    for (int i = 0; i < 20; ++i) {
        const auto t0 = Clock::now();
        {
            std::lock_guard<std::mutex> lk(cryptoMtx);
            (void)pskReady.load(std::memory_order_acquire);
        }
        const auto t1 = Clock::now();
        const int64_t waitUs = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
        if (waitUs > maxWaitUs) {
            maxWaitUs = waitUs;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    assert(maxWaitUs < 1000);

    allowPersistFinish.store(true, std::memory_order_release);
    writer.join();

    assert(pskReady.load(std::memory_order_acquire));
    assert(activePsk == newKey);
    assert(activeFp == fp);

    // Now test ensureOrGetWifiKeySplitLocked slow path (unpaired -> slow DPAPI write)
    pskReady.store(false, std::memory_order_release);
    activePsk.fill(0);
    insidePersist.store(false, std::memory_order_release);
    allowPersistFinish.store(false, std::memory_order_release);

    std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> outPsk{};
    bool newlyGenerated = false;
    std::wstring committedFp;

    std::thread usbProvisioner([&]() {
        const bool ok = nomi::ensureOrGetWifiKeySplitLocked(
            persistMtx, cryptoMtx, pskReady, activePsk, outPsk, newlyGenerated, committedFp,
            [](std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& cand) {
                cand = makeKey(0x77);
                return true;
            },
            [](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& cand) {
                return nomi::wifiPskFingerprintWide(cand);
            },
            [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) {
                insidePersist.store(true, std::memory_order_release);
                while (!allowPersistFinish.load(std::memory_order_acquire)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            },
            [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& cand, const std::wstring& candFp) {
                activePsk = cand;
                pskReady.store(true, std::memory_order_release);
                activeFp = candFp;
            });
        assert(ok);
    });

    while (!insidePersist.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    // Regression check: wifiCryptoMtx_ MUST NOT be held during ensureOrGetWifiPsk DPAPI write
    assert(cryptoMtx.try_lock());
    cryptoMtx.unlock();

    allowPersistFinish.store(true, std::memory_order_release);
    usbProvisioner.join();

    assert(newlyGenerated);
    assert(outPsk == makeKey(0x77));
    assert(activePsk == makeKey(0x77));

    std::printf(
        "[PASS] Split-mutex non-blocking wifiCryptoMtx_ during slow DPAPI writes (max wait %lld us < 1000 us)\n",
        static_cast<long long>(maxWaitUs));
}

void testEnsureOrGetWifiPskRaceFreeDoubleCheck() {
    // Scenario A: User sets a key concurrently while USB auto-provisioning is generating a candidate
    {
        std::mutex persistMtx;
        std::mutex cryptoMtx;
        std::atomic<bool> pskReady{false};
        std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> activePsk{};
        std::wstring activeFp;

        const auto userKey = makeKey(0xA5);
        const auto usbCandKey = makeKey(0x5A);
        std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> persistedDiskKey{};
        std::atomic<int> usbPersistCalls{0};

        std::mutex raceMtx;
        std::condition_variable raceCv;
        bool usbGenerated = false;
        bool userCommitted = false;

        std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> usbOutPsk{};
        bool usbNewlyGenerated = true;
        std::wstring usbCommittedFp;

        std::thread usbThread([&]() {
            const bool ok = nomi::ensureOrGetWifiKeySplitLocked(
                persistMtx, cryptoMtx, pskReady, activePsk, usbOutPsk, usbNewlyGenerated, usbCommittedFp,
                [&](std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& cand) {
                    cand = usbCandKey;
                    // Pause after generating candidate so user thread commits first
                    std::unique_lock<std::mutex> lk(raceMtx);
                    usbGenerated = true;
                    raceCv.notify_all();
                    raceCv.wait(lk, [&]() { return userCommitted; });
                    return true;
                },
                [](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& cand) {
                    return nomi::wifiPskFingerprintWide(cand);
                },
                [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& cand) {
                    usbPersistCalls.fetch_add(1, std::memory_order_acq_rel);
                    persistedDiskKey = cand;
                },
                [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& cand, const std::wstring& candFp) {
                    activePsk = cand;
                    pskReady.store(true, std::memory_order_release);
                    activeFp = candFp;
                });
            assert(ok);
        });

        {
            std::unique_lock<std::mutex> lk(raceMtx);
            raceCv.wait(lk, [&]() { return usbGenerated; });
        }

        // User sets pairing key while USB auto-provisioning is in-flight
        nomi::persistAndSwapWifiKey(
            persistMtx, cryptoMtx, [&]() { persistedDiskKey = userKey; },
            [&]() {
                activePsk = userKey;
                pskReady.store(true, std::memory_order_release);
                activeFp = nomi::wifiPskFingerprintWide(userKey);
            });

        {
            std::lock_guard<std::mutex> lk(raceMtx);
            userCommitted = true;
        }
        raceCv.notify_all();
        usbThread.join();

        // User key MUST win in memory, on disk, and in usbOutPsk; USB must NOT have overwritten disk
        assert(usbPersistCalls.load() == 0);
        assert(!usbNewlyGenerated);
        assert(activePsk == userKey);
        assert(persistedDiskKey == userKey);
        assert(usbOutPsk == userKey);
    }

    // Scenario B: Post-persistence double-check protects in-memory key if pskReady flips during persist
    {
        std::mutex persistMtx;
        std::mutex cryptoMtx;
        std::atomic<bool> pskReady{false};
        std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> activePsk{};
        const auto userKey = makeKey(0xBB);
        const auto usbCandKey = makeKey(0xCC);
        std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> outPsk{};
        bool newlyGenerated = true;
        std::wstring committedFp;

        const bool ok = nomi::ensureOrGetWifiKeySplitLocked(
            persistMtx, cryptoMtx, pskReady, activePsk, outPsk, newlyGenerated, committedFp,
            [&](std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& cand) {
                cand = usbCandKey;
                return true;
            },
            [](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& cand) {
                return nomi::wifiPskFingerprintWide(cand);
            },
            [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) {
                // Simulate concurrent in-memory key commit while persistence ran outside cryptoMtx
                std::lock_guard<std::mutex> lk(cryptoMtx);
                activePsk = userKey;
                pskReady.store(true, std::memory_order_release);
            },
            [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& cand, const std::wstring&) {
                activePsk = cand;
                pskReady.store(true, std::memory_order_release);
            });
        assert(ok);
        assert(!newlyGenerated);
        assert(activePsk == userKey);
        assert(outPsk == userKey);
    }

    std::printf("[PASS] Race-free double-check in ensureOrGetWifiPsk preserves concurrent user key\n");
}

void testSensitiveBufferZeroingAndCleanShutdownWait() {
    // 1. SensitiveString explicit zeroNow() scrubs backing memory
    {
        nomi::SensitiveString s("123456");
        const char* rawPtr = s.value.data();
        const size_t rawLen = s.value.size();
        assert(rawLen == 6);
        s.zeroNow();
        assert(s.value.empty());
        // Backing SSO bytes up to rawLen must be zeroed
        for (size_t i = 0; i < rawLen; ++i) {
            assert(rawPtr[i] == 0);
        }
    }

    // 2. SensitiveKey zeroNow() scrubs all 32 bytes
    {
        nomi::SensitiveKey k;
        k.bytes.fill(0xEF);
        k.zeroNow();
        const bool allZero = std::all_of(k.bytes.begin(), k.bytes.end(), [](uint8_t b) { return b == 0; });
        assert(allZero);
    }

    // 3. ControlWorker::stop() waits for in-flight DPAPI write to finish cleanly AND destroys
    //    cancelled unstarted tasks so their SensitiveString destructor runs and zeros memory.
    {
        nomi::ControlWorker worker;
        worker.start();

        std::atomic<bool> inFlightStarted{false};
        std::atomic<bool> inFlightCompleted{false};
        std::atomic<bool> cancelledTaskRan{false};

        assert(worker.enqueue([&]() {
            inFlightStarted.store(true, std::memory_order_release);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            inFlightCompleted.store(true, std::memory_order_release);
        }));

        while (!inFlightStarted.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        // Queue a second task holding a SensitiveString; stop() will cancel it before it runs
        auto secretCode = std::make_shared<nomi::SensitiveString>("987654");
        std::weak_ptr<nomi::SensitiveString> weakSecret = secretCode;
        assert(worker.enqueue([secretCode, &cancelledTaskRan]() {
            (void)secretCode;
            cancelledTaskRan.store(true, std::memory_order_release);
        }));
        secretCode.reset();
        assert(!weakSecret.expired());

        // stop() must wait for the in-flight task to complete (no truncation) and drop queued tasks
        worker.stop();
        assert(inFlightCompleted.load(std::memory_order_acquire));
        assert(!cancelledTaskRan.load(std::memory_order_acquire));
        assert(weakSecret.expired()); // SensitiveString destroyed & zeroed on cancellation
    }

    std::printf("[PASS] Sensitive buffer zeroing on success/cancel and clean in-flight wait on stop()\n");
}

void testPersistConfirmedWifiKeyGenerationGuard() {
    std::mutex persistMtx;
    std::mutex cryptoMtx;
    std::atomic<bool> pskReady{true};
    std::atomic<bool> pendingConfirmation{true};
    std::atomic<uint64_t> generation{5};

    const auto keyV5 = makeKey(0x55);
    int persistCalls = 0;
    std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> persistedKey{};

    // 1. Write failure must propagate false, keep pendingConfirmation=true, and report writeFailed=true
    bool writeFailed = false;
    bool failOk = nomi::persistConfirmedWifiKeyIfGenerationMatches(
        persistMtx, cryptoMtx, pskReady, pendingConfirmation, generation, 5, keyV5,
        [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) {
            ++persistCalls;
            return false;
        },
        &writeFailed);
    assert(!failOk);
    assert(writeFailed);
    assert(persistCalls == 1);
    assert(pendingConfirmation.load());

    // 2. Retry on the same generation succeeds, clears pendingConfirmation, and resets writeFailed
    bool retryOk = nomi::persistConfirmedWifiKeyIfGenerationMatches(
        persistMtx, cryptoMtx, pskReady, pendingConfirmation, generation, 5, keyV5,
        [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& k) {
            ++persistCalls;
            persistedKey = k;
            return true;
        },
        &writeFailed);
    assert(retryOk);
    assert(!writeFailed);
    assert(persistCalls == 2);
    assert(persistedKey == keyV5);
    assert(!pendingConfirmation.load());

    // 3. Stale generation (e.g., refreshed/unpaired before confirmation task ran) must NOT write to disk
    pendingConfirmation.store(true);
    generation.store(6);
    const auto keyV6 = makeKey(0x66);
    bool staleOk = nomi::persistConfirmedWifiKeyIfGenerationMatches(
        persistMtx, cryptoMtx, pskReady, pendingConfirmation, generation, 5, keyV6,
        [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) {
            ++persistCalls;
            return true;
        },
        &writeFailed);
    assert(!staleOk);
    assert(!writeFailed);
    assert(persistCalls == 2);
    assert(pendingConfirmation.load());

    // 4. Unpaired state (pskReady == false) must NOT write to disk
    pskReady.store(false);
    bool unpairedOk = nomi::persistConfirmedWifiKeyIfGenerationMatches(
        persistMtx, cryptoMtx, pskReady, pendingConfirmation, generation, 6, keyV6,
        [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) {
            ++persistCalls;
            return true;
        },
        &writeFailed);
    assert(!unpairedOk);
    assert(!writeFailed);
    assert(persistCalls == 2);

    std::printf("[PASS] Pending Wi-Fi PSK confirmation propagates write failure, supports retry, and guards "
                "stale/unpaired writes\n");
}

void testUsbKeySyncDeferredConfirmAndRefreshRace() {
    std::mutex persistMtx;
    std::mutex cryptoMtx;
    std::atomic<bool> pskReady{true};
    std::atomic<bool> pendingConfirmation{true};
    std::atomic<uint64_t> generation{5};
    auto currentPsk = makeKey(0x51);

    auto snapshotKey = [&](std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& outPsk, uint64_t& outGen,
                           bool& outWasPending) {
        bool newlyGenerated = false;
        std::wstring fp;
        return nomi::ensureOrGetWifiKeySplitLocked(
            persistMtx, cryptoMtx, pskReady, currentPsk, outPsk, newlyGenerated, fp,
            [](std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) { return false; },
            [](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) { return std::wstring(L"00000000"); },
            [](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) {},
            [](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&, const std::wstring&) {}, &generation,
            &pendingConfirmation, &outGen, &outWasPending);
    };

    // 1. Send failure: must NOT clear sync flags or schedule/run persistence
    {
        int onSyncSuccessCalls = 0;
        int confirmScheduledCalls = 0;
        int persistCalls = 0;
        bool ok = nomi::syncUsbWifiKeyWithDeferredConfirm(
            cryptoMtx, generation, pskReady, pendingConfirmation, snapshotKey,
            [](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) { return false; },
            [&]() { ++onSyncSuccessCalls; },
            [&](uint64_t syncedGen, const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& syncedPsk) {
                ++confirmScheduledCalls;
                nomi::persistConfirmedWifiKeyIfGenerationMatches(
                    persistMtx, cryptoMtx, pskReady, pendingConfirmation, generation, syncedGen, syncedPsk,
                    [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) {
                        ++persistCalls;
                        return true;
                    });
            });
        assert(!ok);
        assert(onSyncSuccessCalls == 0);
        assert(confirmScheduledCalls == 0);
        assert(persistCalls == 0);
        assert(pendingConfirmation.load());
    }

    // 2. Refresh while TYPE_KEY_SYNC is in flight: new generation must NOT be falsely confirmed/persisted
    {
        const auto keyV6 = makeKey(0x62);
        int onSyncSuccessCalls = 0;
        int confirmScheduledCalls = 0;
        int persistCalls = 0;
        std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> sentOnWire{};
        bool ok = nomi::syncUsbWifiKeyWithDeferredConfirm(
            cryptoMtx, generation, pskReady, pendingConfirmation, snapshotKey,
            [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& psk) {
                sentOnWire = psk;
                // User refreshes pairing code while USB send is in progress
                std::lock_guard<std::mutex> lk(cryptoMtx);
                currentPsk = keyV6;
                pendingConfirmation.store(true, std::memory_order_release);
                generation.fetch_add(1, std::memory_order_acq_rel);
                return true;
            },
            [&]() { ++onSyncSuccessCalls; },
            [&](uint64_t syncedGen, const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& syncedPsk) {
                ++confirmScheduledCalls;
                nomi::persistConfirmedWifiKeyIfGenerationMatches(
                    persistMtx, cryptoMtx, pskReady, pendingConfirmation, generation, syncedGen, syncedPsk,
                    [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) {
                        ++persistCalls;
                        return true;
                    });
            });
        assert(ok);
        assert(sentOnWire == makeKey(0x51));
        assert(onSyncSuccessCalls == 0);
        assert(confirmScheduledCalls == 0);
        assert(persistCalls == 0);
        assert(generation.load() == 6);
        assert(pendingConfirmation.load());
    }

    // 3. Refresh after send succeeds but before queued persistence runs: generation guard skips stale write
    {
        const auto keyV7 = makeKey(0x73);
        int onSyncSuccessCalls = 0;
        int confirmScheduledCalls = 0;
        int persistCalls = 0;
        uint64_t capturedGen = 0;
        std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> capturedPsk{};
        bool ok = nomi::syncUsbWifiKeyWithDeferredConfirm(
            cryptoMtx, generation, pskReady, pendingConfirmation, snapshotKey,
            [](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) { return true; }, [&]() { ++onSyncSuccessCalls; },
            [&](uint64_t syncedGen, const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& syncedPsk) {
                ++confirmScheduledCalls;
                capturedGen = syncedGen;
                capturedPsk = syncedPsk;
            });
        assert(ok);
        assert(onSyncSuccessCalls == 1);
        assert(confirmScheduledCalls == 1);
        assert(capturedGen == 6);
        assert(capturedPsk == makeKey(0x62));

        // User refreshes to generation 7 before worker runs the queued persistence task
        {
            std::lock_guard<std::mutex> lk(cryptoMtx);
            currentPsk = keyV7;
            pendingConfirmation.store(true, std::memory_order_release);
            generation.fetch_add(1, std::memory_order_acq_rel);
        }
        bool writeFailed = false;
        bool persisted = nomi::persistConfirmedWifiKeyIfGenerationMatches(
            persistMtx, cryptoMtx, pskReady, pendingConfirmation, generation, capturedGen, capturedPsk,
            [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) {
                ++persistCalls;
                return true;
            },
            &writeFailed);
        assert(!persisted);
        assert(!writeFailed);
        assert(persistCalls == 0);
        assert(generation.load() == 7);
        assert(pendingConfirmation.load());
    }

    // 4. Normal USB sync: sends current generation 7, clears sync flags, and persists exact transmitted key
    {
        int onSyncSuccessCalls = 0;
        int confirmScheduledCalls = 0;
        int persistCalls = 0;
        std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> persistedKey{};
        bool ok = nomi::syncUsbWifiKeyWithDeferredConfirm(
            cryptoMtx, generation, pskReady, pendingConfirmation, snapshotKey,
            [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& psk) {
                assert(psk == makeKey(0x73));
                return true;
            },
            [&]() { ++onSyncSuccessCalls; },
            [&](uint64_t syncedGen, const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& syncedPsk) {
                ++confirmScheduledCalls;
                assert(syncedGen == 7);
                bool writeFailed = false;
                bool persisted = nomi::persistConfirmedWifiKeyIfGenerationMatches(
                    persistMtx, cryptoMtx, pskReady, pendingConfirmation, generation, syncedGen, syncedPsk,
                    [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& k) {
                        ++persistCalls;
                        persistedKey = k;
                        return true;
                    },
                    &writeFailed);
                assert(persisted);
                assert(!writeFailed);
            });
        assert(ok);
        assert(onSyncSuccessCalls == 1);
        assert(confirmScheduledCalls == 1);
        assert(persistCalls == 1);
        assert(persistedKey == makeKey(0x73));
        assert(!pendingConfirmation.load());
    }

    std::printf("[PASS] USB key sync defers confirmation until send succeeds and guards against refresh races\n");
}

void testWifiConfirmRefreshBetweenClaimAndEnqueueRejectsNewGen() {
    std::mutex persistMtx;
    std::mutex cryptoMtx;
    std::atomic<bool> pskReady{true};
    std::atomic<bool> pendingConfirmation{true};
    std::atomic<uint64_t> generation{5};
    std::atomic<uint64_t> confirmingGen{0};
    auto currentPsk = makeKey(0x55);

    uint64_t savedGen = 0;
    std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> savedKey{};
    int persistCalls = 0;

    // 1. Session claims generation 5; before confirm enqueues, control thread refreshes to generation 6.
    //    Calling preparePendingWifiKeyConfirmSnapshot with claimedGen=5 MUST reject and never persist gen 6.
    const uint64_t claimedGen = 5;
    {
        std::lock_guard<std::mutex> lk(cryptoMtx);
        currentPsk = makeKey(0x66);
        pendingConfirmation.store(true, std::memory_order_release);
        confirmingGen.store(0, std::memory_order_release);
        generation.store(6, std::memory_order_release);
    }

    nomi::SensitiveKey keyCopy;
    assert(!nomi::preparePendingWifiKeyConfirmSnapshot(cryptoMtx, pskReady, pendingConfirmation, generation,
                                                       confirmingGen, currentPsk, claimedGen, nullptr, keyCopy.bytes));
    assert(confirmingGen.load() == 0);
    assert(savedGen == 0);
    assert(persistCalls == 0);
    assert(pendingConfirmation.load());
    assert(generation.load() == 6);

    // 2. expectedGeneration == 0 must NEVER fall back to the current generation
    assert(!nomi::preparePendingWifiKeyConfirmSnapshot(cryptoMtx, pskReady, pendingConfirmation, generation,
                                                       confirmingGen, currentPsk, 0, nullptr, keyCopy.bytes));
    assert(confirmingGen.load() == 0);
    assert(pendingConfirmation.load());

    // 3. Confirm enqueued for generation 6, then refreshed to generation 7 before worker runs -> rejected
    assert(nomi::preparePendingWifiKeyConfirmSnapshot(cryptoMtx, pskReady, pendingConfirmation, generation,
                                                      confirmingGen, currentPsk, 6, nullptr, keyCopy.bytes));
    assert(confirmingGen.load() == 6);
    {
        std::lock_guard<std::mutex> lk(cryptoMtx);
        currentPsk = makeKey(0x77);
        pendingConfirmation.store(true, std::memory_order_release);
        confirmingGen.store(0, std::memory_order_release);
        generation.store(7, std::memory_order_release);
    }
    bool writeFailed = false;
    assert(!nomi::persistConfirmedWifiKeyIfGenerationMatches(
        persistMtx, cryptoMtx, pskReady, pendingConfirmation, generation, 6, keyCopy.bytes,
        [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& k) {
            ++persistCalls;
            savedGen = 6;
            savedKey = k;
            return true;
        },
        &writeFailed));
    assert(!writeFailed);
    assert(persistCalls == 0);
    assert(savedGen == 0);
    assert(pendingConfirmation.load());

    // 4. Matching generation 7 without intervening refresh persists cleanly
    assert(nomi::preparePendingWifiKeyConfirmSnapshot(cryptoMtx, pskReady, pendingConfirmation, generation,
                                                      confirmingGen, currentPsk, 7, nullptr, keyCopy.bytes));
    assert(confirmingGen.load() == 7);
    assert(nomi::persistConfirmedWifiKeyIfGenerationMatches(
        persistMtx, cryptoMtx, pskReady, pendingConfirmation, generation, 7, keyCopy.bytes,
        [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& k) {
            ++persistCalls;
            savedGen = 7;
            savedKey = k;
            return true;
        },
        &writeFailed));
    {
        std::lock_guard<std::mutex> lk(cryptoMtx);
        if (confirmingGen.load(std::memory_order_acquire) == 7) {
            confirmingGen.store(0, std::memory_order_release);
        }
    }
    assert(!writeFailed);
    assert(persistCalls == 1);
    assert(savedGen == 7);
    assert(savedKey == makeKey(0x77));
    assert(!pendingConfirmation.load());
    assert(confirmingGen.load() == 0);

    std::printf("[PASS] Refresh between Wi-Fi claim and confirm enqueue never persists new generation\n");
}

void testQueuedConfirmFollowedBySingleClickCancelPreservesSavedKey() {
    nomi::ControlWorker worker;
    worker.start();
    nomi::WifiKeyOpTracker tracker;

    std::mutex persistMtx;
    std::mutex cryptoMtx;
    std::atomic<bool> pskReady{true};
    std::atomic<bool> pendingConfirmation{true};
    std::atomic<bool> persistFailed{false};
    std::atomic<uint64_t> generation{5};
    std::atomic<uint64_t> confirmingGen{0};
    auto currentPsk = makeKey(0x55);

    bool hasSavedKey = false;
    uint64_t savedGen = 0;
    std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> savedKey{};
    std::atomic<int> stateNotifyCount{0};

    auto waitForOpDone = [&](uint64_t reqId) {
        while (tracker.getStatus().completedRequestId < reqId) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return tracker.getStatus();
    };

    // Case 1: Confirm(5) queued first on ControlWorker, single-click cancel(5) queued behind it.
    // Confirm saves gen 5; queued cancel MUST NOT delete saved gen 5 and must trigger UI refresh.
    {
        std::mutex gateMtx;
        std::condition_variable gateCv;
        bool workerBlocked = false;
        bool releaseWorker = false;
        assert(worker.enqueue([&]() {
            std::unique_lock<std::mutex> lk(gateMtx);
            workerBlocked = true;
            gateCv.notify_all();
            gateCv.wait(lk, [&]() { return releaseWorker; });
        }));
        {
            std::unique_lock<std::mutex> lk(gateMtx);
            gateCv.wait(lk, [&]() { return workerBlocked; });
        }

        auto keyCopy = std::make_shared<nomi::SensitiveKey>();
        assert(nomi::preparePendingWifiKeyConfirmSnapshot(cryptoMtx, pskReady, pendingConfirmation, generation,
                                                          confirmingGen, currentPsk, 5, nullptr, keyCopy->bytes));
        assert(confirmingGen.load() == 5);
        assert(worker.enqueue([&, keyCopy]() {
            bool writeFailed = false;
            const bool persisted = nomi::persistConfirmedWifiKeyIfGenerationMatches(
                persistMtx, cryptoMtx, pskReady, pendingConfirmation, generation, 5, keyCopy->bytes,
                [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& k) {
                    hasSavedKey = true;
                    savedGen = 5;
                    savedKey = k;
                    return true;
                },
                &writeFailed);
            keyCopy->zeroNow();
            {
                std::lock_guard<std::mutex> lk(cryptoMtx);
                if (confirmingGen.load(std::memory_order_acquire) == 5) {
                    confirmingGen.store(0, std::memory_order_release);
                }
            }
            assert(persisted && !writeFailed);
            stateNotifyCount.fetch_add(1, std::memory_order_acq_rel);
        }));

        // Before confirm runs, UI still saw pending=true, gen=5 and dispatches single-click cancel(5)
        const int notifyBeforeCancel = stateNotifyCount.load(std::memory_order_acquire);
        const uint64_t cancelReq = nomi::dispatchWifiKeyOpOnWorker(
            worker, tracker, nomi::WifiKeyOpKind::CancelPendingPairing, []() {},
            [&]() { stateNotifyCount.fetch_add(1, std::memory_order_acq_rel); },
            [&](bool& /*outUsbSynced*/) {
                return nomi::cancelPendingWifiKeyIfUnconfirmed(persistMtx, cryptoMtx, pskReady, pendingConfirmation,
                                                               persistFailed, generation, confirmingGen, 5, [&]() {
                                                                   hasSavedKey = false;
                                                                   savedGen = 0;
                                                                   pskReady.store(false, std::memory_order_release);
                                                                   pendingConfirmation.store(false,
                                                                                             std::memory_order_release);
                                                                   generation.fetch_add(1, std::memory_order_acq_rel);
                                                               });
            });
        assert(cancelReq != 0);

        {
            std::lock_guard<std::mutex> lk(gateMtx);
            releaseWorker = true;
        }
        gateCv.notify_all();

        const auto st = waitForOpDone(cancelReq);
        assert(st.completedKind == nomi::WifiKeyOpKind::CancelPendingPairing);
        assert(!st.completedSuccess);
        assert(hasSavedKey);
        assert(savedGen == 5);
        assert(savedKey == makeKey(0x55));
        assert(pskReady.load());
        assert(!pendingConfirmation.load());
        assert(generation.load() == 5);
        assert(stateNotifyCount.load(std::memory_order_acquire) > notifyBeforeCancel);
    }

    // Case 2: Save failed (pendingConfirmation=true, persistFailed=true) -> single-click cancel(5) preserves key
    {
        pendingConfirmation.store(true, std::memory_order_release);
        persistFailed.store(true, std::memory_order_release);
        const bool cancelled = nomi::cancelPendingWifiKeyIfUnconfirmed(
            persistMtx, cryptoMtx, pskReady, pendingConfirmation, persistFailed, generation, confirmingGen, 5,
            [&]() { pskReady.store(false, std::memory_order_release); });
        assert(!cancelled);
        assert(pskReady.load());
        assert(persistFailed.load());
    }

    // Case 3: Generation moved to 6 -> stale single-click cancel(5) preserves generation 6
    {
        persistFailed.store(false, std::memory_order_release);
        pendingConfirmation.store(true, std::memory_order_release);
        currentPsk = makeKey(0x66);
        generation.store(6, std::memory_order_release);
        const bool cancelled = nomi::cancelPendingWifiKeyIfUnconfirmed(
            persistMtx, cryptoMtx, pskReady, pendingConfirmation, persistFailed, generation, confirmingGen, 5,
            [&]() { pskReady.store(false, std::memory_order_release); });
        assert(!cancelled);
        assert(pskReady.load());
        assert(pendingConfirmation.load());
        assert(generation.load() == 6);
    }

    // Case 4: Truly pending generation 6 (not confirming, not failed) -> single-click cancel(6) succeeds
    {
        const uint64_t cancelReq = nomi::dispatchWifiKeyOpOnWorker(
            worker, tracker, nomi::WifiKeyOpKind::CancelPendingPairing, []() {},
            [&]() { stateNotifyCount.fetch_add(1, std::memory_order_acq_rel); },
            [&](bool& /*outUsbSynced*/) {
                return nomi::cancelPendingWifiKeyIfUnconfirmed(persistMtx, cryptoMtx, pskReady, pendingConfirmation,
                                                               persistFailed, generation, confirmingGen, 6, [&]() {
                                                                   pskReady.store(false, std::memory_order_release);
                                                                   pendingConfirmation.store(false,
                                                                                             std::memory_order_release);
                                                                   generation.fetch_add(1, std::memory_order_acq_rel);
                                                               });
            });
        assert(cancelReq != 0);
        const auto st = waitForOpDone(cancelReq);
        assert(st.completedKind == nomi::WifiKeyOpKind::CancelPendingPairing);
        assert(st.completedSuccess);
        assert(!pskReady.load());
        assert(!pendingConfirmation.load());
        assert(generation.load() == 7);
    }

    worker.stop();
    std::printf("[PASS] Queued confirm followed by single-click cancel preserves saved key while true pending still "
                "cancels in one click\n");
}

void testQueuedConfirmFollowedByRefreshPreservesConfirmedConnection() {
    nomi::ControlWorker worker;
    worker.start();
    nomi::WifiKeyOpTracker tracker;

    std::mutex persistMtx;
    std::mutex cryptoMtx;
    std::atomic<bool> pskReady{true};
    std::atomic<bool> pendingConfirmation{true};
    std::atomic<bool> persistFailed{false};
    std::atomic<uint64_t> generation{5};
    std::atomic<uint64_t> confirmingGen{0};
    auto currentPsk = makeKey(0x55);

    bool hasSavedKey = false;
    uint64_t savedGen = 0;
    std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> savedKey{};
    std::atomic<int> disconnectCount{0};
    std::atomic<int> stateNotifyCount{0};

    auto waitForOpDone = [&](uint64_t reqId) {
        while (tracker.getStatus().completedRequestId < reqId) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return tracker.getStatus();
    };

    auto runRefreshOp = [&](uint64_t expectedGen, const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& nextPsk) {
        const bool applied =
            nomi::applyPendingWifiKeyIfEligible(persistMtx, cryptoMtx, pskReady, pendingConfirmation, persistFailed,
                                                generation, confirmingGen, expectedGen, [&]() {
                                                    currentPsk = nextPsk;
                                                    pskReady.store(true, std::memory_order_release);
                                                    pendingConfirmation.store(true, std::memory_order_release);
                                                    confirmingGen.store(0, std::memory_order_release);
                                                    persistFailed.store(false, std::memory_order_release);
                                                    generation.fetch_add(1, std::memory_order_acq_rel);
                                                });
        if (!applied) {
            return false;
        }
        disconnectCount.fetch_add(1, std::memory_order_acq_rel);
        return true;
    };

    // Case 1: Save(5) queued first on ControlWorker, Refresh(expectedGen=5) queued behind it while UI still sees
    // pending=true, gen=5. Refresh MUST be rejected, preserving saved=5, active=5, pending=0, disconnected=0, and
    // notifying UI; subsequent stale single-click cancel(5) also preserves saved=5 and ready=1.
    {
        std::mutex gateMtx;
        std::condition_variable gateCv;
        bool workerBlocked = false;
        bool releaseWorker = false;
        assert(worker.enqueue([&]() {
            std::unique_lock<std::mutex> lk(gateMtx);
            workerBlocked = true;
            gateCv.notify_all();
            gateCv.wait(lk, [&]() { return releaseWorker; });
        }));
        {
            std::unique_lock<std::mutex> lk(gateMtx);
            gateCv.wait(lk, [&]() { return workerBlocked; });
        }

        auto keyCopy = std::make_shared<nomi::SensitiveKey>();
        assert(nomi::preparePendingWifiKeyConfirmSnapshot(cryptoMtx, pskReady, pendingConfirmation, generation,
                                                          confirmingGen, currentPsk, 5, nullptr, keyCopy->bytes));
        assert(confirmingGen.load() == 5);
        assert(worker.enqueue([&, keyCopy]() {
            bool writeFailed = false;
            const bool persisted = nomi::persistConfirmedWifiKeyIfGenerationMatches(
                persistMtx, cryptoMtx, pskReady, pendingConfirmation, generation, 5, keyCopy->bytes,
                [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& k) {
                    hasSavedKey = true;
                    savedGen = 5;
                    savedKey = k;
                    return true;
                },
                &writeFailed);
            keyCopy->zeroNow();
            {
                std::lock_guard<std::mutex> lk(cryptoMtx);
                if (confirmingGen.load(std::memory_order_acquire) == 5) {
                    confirmingGen.store(0, std::memory_order_release);
                }
            }
            assert(persisted && !writeFailed);
            stateNotifyCount.fetch_add(1, std::memory_order_acq_rel);
        }));

        const int notifyBeforeRefresh = stateNotifyCount.load(std::memory_order_acquire);
        const uint64_t refreshReq = nomi::dispatchWifiKeyOpOnWorker(
            worker, tracker, nomi::WifiKeyOpKind::SetPairingCode, []() {},
            [&]() { stateNotifyCount.fetch_add(1, std::memory_order_acq_rel); },
            [&](bool& /*outUsbSynced*/) { return runRefreshOp(5, makeKey(0x66)); });
        assert(refreshReq != 0);

        {
            std::lock_guard<std::mutex> lk(gateMtx);
            releaseWorker = true;
        }
        gateCv.notify_all();

        const auto st = waitForOpDone(refreshReq);
        assert(st.completedKind == nomi::WifiKeyOpKind::SetPairingCode);
        assert(!st.completedSuccess);
        assert(hasSavedKey);
        assert(savedGen == 5);
        assert(savedKey == makeKey(0x55));
        assert(currentPsk == makeKey(0x55));
        assert(pskReady.load());
        assert(!pendingConfirmation.load());
        assert(generation.load() == 5);
        assert(disconnectCount.load() == 0);
        assert(stateNotifyCount.load(std::memory_order_acquire) > notifyBeforeRefresh);

        // Stale single-click cancel(5) must also leave confirmed pairing intact
        const bool cancelled = nomi::cancelPendingWifiKeyIfUnconfirmed(
            persistMtx, cryptoMtx, pskReady, pendingConfirmation, persistFailed, generation, confirmingGen, 5,
            [&]() { pskReady.store(false, std::memory_order_release); });
        assert(!cancelled);
        assert(pskReady.load());
        assert(savedGen == 5);
        assert(disconnectCount.load() == 0);
    }

    // Case 2: Confirming in-flight (confirmingGen == 5, pendingConfirmation == true) -> Refresh(5) rejected
    {
        pendingConfirmation.store(true, std::memory_order_release);
        persistFailed.store(false, std::memory_order_release);
        confirmingGen.store(5, std::memory_order_release);
        assert(!runRefreshOp(5, makeKey(0x67)));
        assert(generation.load() == 5);
        assert(currentPsk == makeKey(0x55));
        assert(disconnectCount.load() == 0);
        confirmingGen.store(0, std::memory_order_release);
    }

    // Case 3: Save failed (pendingConfirmation == true, persistFailed == true) -> Refresh(5) rejected
    {
        persistFailed.store(true, std::memory_order_release);
        assert(!runRefreshOp(5, makeKey(0x68)));
        assert(generation.load() == 5);
        assert(currentPsk == makeKey(0x55));
        assert(persistFailed.load());
        assert(disconnectCount.load() == 0);
        persistFailed.store(false, std::memory_order_release);
    }

    // Case 4: Generation moved to 6 -> stale Refresh(5) rejected; matching Refresh(6) succeeds
    {
        currentPsk = makeKey(0x66);
        generation.store(6, std::memory_order_release);
        pendingConfirmation.store(true, std::memory_order_release);
        assert(!runRefreshOp(5, makeKey(0x69)));
        assert(generation.load() == 6);
        assert(currentPsk == makeKey(0x66));
        assert(disconnectCount.load() == 0);

        assert(runRefreshOp(6, makeKey(0x77)));
        assert(generation.load() == 7);
        assert(currentPsk == makeKey(0x77));
        assert(pendingConfirmation.load());
        assert(disconnectCount.load() == 1);
    }

    // Case 5: First-time activation (expectedGen == 0) racing with USB first-sync -> rejected once USB paired
    {
        pskReady.store(false, std::memory_order_release);
        pendingConfirmation.store(false, std::memory_order_release);
        persistFailed.store(false, std::memory_order_release);
        confirmingGen.store(0, std::memory_order_release);
        generation.store(0, std::memory_order_release);
        const int discBefore = disconnectCount.load();

        const auto randomUsbKey = makeKey(0xA1);
        std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> outPsk{};
        bool newlyGenerated = false;
        std::wstring fp;
        assert(nomi::ensureOrGetWifiKeySplitLocked(
            persistMtx, cryptoMtx, pskReady, currentPsk, outPsk, newlyGenerated, fp,
            [&](std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& candidate) {
                candidate = randomUsbKey;
                return true;
            },
            [](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) { return std::wstring(L"USBFP001"); },
            [](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) {},
            [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& candidate, const std::wstring&) {
                currentPsk = candidate;
                pskReady.store(true, std::memory_order_release);
                pendingConfirmation.store(false, std::memory_order_release);
                generation.fetch_add(1, std::memory_order_acq_rel);
            }));
        assert(newlyGenerated);
        assert(outPsk == randomUsbKey);
        assert(generation.load() == 1);

        // Delayed first-activation (expectedGen == 0) MUST NOT overwrite the USB-provisioned key
        assert(!runRefreshOp(0, makeKey(0xB2)));
        assert(currentPsk == randomUsbKey);
        assert(pskReady.load());
        assert(!pendingConfirmation.load());
        assert(generation.load() == 1);
        assert(disconnectCount.load() == discBefore);
    }

    worker.stop();
    std::printf("[PASS] Queued confirm followed by refresh preserves confirmed connection and guards first activation "
                "against USB sync\n");
}

void testAutoAndMinimizedStartupFirstUsbUsesRandom256BitKey() {
    // 1. Default config is Auto; initial layout (both minimized and visible) shows Wi-Fi controls
    //    but MUST NOT auto-activate a 6-digit pairing code, so first USB plug-in generates a random 256-bit key.
    nomi::AppConfig defaultCfg;
    assert(defaultCfg.mode == nomi::ModePref::Auto);
    assert(nomi::shouldShowWifiControls(defaultCfg.mode));
    assert(!nomi::shouldAutoActivateWifiPairingForMode(defaultCfg.mode));

    const nomi::WindowLayout loAuto = nomi::computeWindowLayout(
        defaultCfg.mode, false, nomi::SetupBannerState{}, false, /*wifiPaired=*/false, false, nomi::SensorPanelConfig{},
        false, nomi::LayoutWidthHints{}, nomi::NoiseSuppressionMode::Off, false);
    assert(loAuto.showWifiUnpairedControls);

    std::mutex persistMtx;
    std::mutex cryptoMtx;
    std::atomic<bool> pskReady{false};
    std::atomic<bool> pendingConfirmation{false};
    std::atomic<bool> persistFailed{false};
    std::atomic<uint64_t> generation{0};
    std::atomic<uint64_t> confirmingGen{0};
    std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> currentPsk{};

    // Minimized startup (uiVisible = false) and visible startup (uiVisible = true) in default Auto mode:
    for (bool uiVisible : {false, true}) {
        if (nomi::shouldAutoActivateWifiPairingCode(defaultCfg.mode, loAuto.showWifiUnpairedControls, uiVisible,
                                                    pskReady.load(), false, false, false)) {
            assert(false && "Default Auto startup must never auto-activate 6-digit pairing code");
        }
    }
    assert(!pskReady.load());

    // First USB plug-in after default Auto / minimized startup MUST take the random 256-bit key generation path
    const auto randomUsbKey = makeKey(0xD4);
    std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN> usbSyncedPsk{};
    bool newlyGenerated = false;
    std::wstring fp;
    uint64_t outGen = 0;
    bool outWasPending = false;
    int randomGenCalls = 0;
    int persistCalls = 0;
    assert(nomi::ensureOrGetWifiKeySplitLocked(
        persistMtx, cryptoMtx, pskReady, currentPsk, usbSyncedPsk, newlyGenerated, fp,
        [&](std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& candidate) {
            ++randomGenCalls;
            candidate = randomUsbKey;
            return true;
        },
        [](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) { return std::wstring(L"RAND256F"); },
        [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) { ++persistCalls; },
        [&](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>& candidate, const std::wstring&) {
            currentPsk = candidate;
            pskReady.store(true, std::memory_order_release);
            pendingConfirmation.store(false, std::memory_order_release);
            generation.fetch_add(1, std::memory_order_acq_rel);
        },
        &generation, &pendingConfirmation, &outGen, &outWasPending));
    assert(randomGenCalls == 1);
    assert(persistCalls == 1);
    assert(newlyGenerated);
    assert(!outWasPending);
    assert(outGen == 1);
    assert(usbSyncedPsk == randomUsbKey);
    assert(currentPsk == randomUsbKey);

    // 2. Minimized startup in explicit Wifi mode also waits until UI is visible before auto-activating,
    //    while explicit user-initiated pairing in Auto mode still syncs that pending key when USB is plugged in.
    assert(!nomi::shouldAutoActivateWifiPairingCode(nomi::ModePref::Wifi, true, /*uiVisible=*/false, false, false,
                                                    false, false));
    assert(nomi::shouldAutoActivateWifiPairingCode(nomi::ModePref::Wifi, true, /*uiVisible=*/true, false, false, false,
                                                   false));

    pskReady.store(false, std::memory_order_release);
    pendingConfirmation.store(false, std::memory_order_release);
    generation.store(0, std::memory_order_release);
    const auto userCodeKey = makeKey(0xE5);
    assert(nomi::applyPendingWifiKeyIfEligible(persistMtx, cryptoMtx, pskReady, pendingConfirmation, persistFailed,
                                               generation, confirmingGen, 0, [&]() {
                                                   currentPsk = userCodeKey;
                                                   pskReady.store(true, std::memory_order_release);
                                                   pendingConfirmation.store(true, std::memory_order_release);
                                                   generation.fetch_add(1, std::memory_order_acq_rel);
                                               }));

    randomGenCalls = 0;
    assert(nomi::ensureOrGetWifiKeySplitLocked(
        persistMtx, cryptoMtx, pskReady, currentPsk, usbSyncedPsk, newlyGenerated, fp,
        [&](std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) {
            ++randomGenCalls;
            return true;
        },
        [](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) { return std::wstring(L"UNUSED"); },
        [](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&) {},
        [](const std::array<uint8_t, nomi::WIFI_CRYPTO_KEY_LEN>&, const std::wstring&) {}, &generation,
        &pendingConfirmation, &outGen, &outWasPending));
    assert(randomGenCalls == 0);
    assert(!newlyGenerated);
    assert(outWasPending);
    assert(outGen == 1);
    assert(usbSyncedPsk == userCodeKey);

    std::printf("[PASS] Default Auto and minimized startup preserve random 256-bit first USB key generation\n");
}

} // namespace

int main() {
    testSerializedOrderingAndOffCallerThreadDispatch();
    testCallerThreadLatencyUnderSlowKeyOps();
    testSplitMutexNonBlockingAudioReadersDuringSlowDpapiWrite();
    testEnsureOrGetWifiPskRaceFreeDoubleCheck();
    testSensitiveBufferZeroingAndCleanShutdownWait();
    testPersistConfirmedWifiKeyGenerationGuard();
    testUsbKeySyncDeferredConfirmAndRefreshRace();
    testWifiConfirmRefreshBetweenClaimAndEnqueueRejectsNewGen();
    testQueuedConfirmFollowedBySingleClickCancelPreservesSavedKey();
    testQueuedConfirmFollowedByRefreshPreservesConfirmedConnection();
    testAutoAndMinimizedStartupFirstUsbUsesRandom256BitKey();
    std::printf("ALL WIFI KEY OPS TESTS PASSED\n");
    return 0;
}
