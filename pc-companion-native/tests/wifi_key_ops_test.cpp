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

#include "../src/protocol.hpp"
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

void testBuildKeySyncPayload() {
    std::array<uint8_t, 32> psk{};
    for (size_t i = 0; i < psk.size(); ++i) {
        psk[i] = static_cast<uint8_t>(0xA0u + i);
    }

    // 1. Empty or whitespace-only label -> backward-compatible 32-byte payload
    {
        auto payload = nomi::buildKeySyncPayload(psk, "");
        assert(payload.size() == 32);
        assert(std::memcmp(payload.data(), psk.data(), 32) == 0);

        auto wsPayload = nomi::buildKeySyncPayload(psk, " \t\r\n ");
        assert(wsPayload.size() == 32);
        assert(std::memcmp(wsPayload.data(), psk.data(), 32) == 0);
    }

    // 2. Normal ASCII hostname appended directly after the 32-byte PSK
    {
        auto payload = nomi::buildKeySyncPayload(psk, "Studio-PC");
        assert(payload.size() == 32 + 9);
        assert(std::memcmp(payload.data(), psk.data(), 32) == 0);
        std::string label(reinterpret_cast<const char*>(payload.data() + 32), payload.size() - 32);
        assert(label == "Studio-PC");
    }

    // 3. Control characters and redundant whitespace are sanitized
    {
        auto payload = nomi::buildKeySyncPayload(psk, "  My\tPC\r\n01  ");
        assert(payload.size() == 32 + 8);
        std::string label(reinterpret_cast<const char*>(payload.data() + 32), payload.size() - 32);
        assert(label == "My PC 01");
    }

    // 4. Multi-byte UTF-8 label truncated at valid codepoint boundary <= 48 bytes
    {
        // "A" (1 byte) + 20 * "机" (3 bytes each = 60 bytes) -> max 1 + 15*3 = 46 bytes
        std::string utf8Host = "A";
        for (int i = 0; i < 20; ++i) {
            utf8Host += "\xE6\x9C\xBA";
        }
        auto payload = nomi::buildKeySyncPayload(psk, utf8Host);
        assert(payload.size() <= nomi::KEY_SYNC_MAX_PAYLOAD_LEN);
        assert(payload.size() == 32 + 46);
        // Verify last byte is not an incomplete UTF-8 lead/continuation mismatch
        size_t labelLen = payload.size() - 32;
        assert(labelLen == 1 + 15 * 3);
        assert(payload[32] == 'A');
        assert(payload[32 + labelLen - 3] == 0xE6);
        assert(payload[32 + labelLen - 2] == 0x9C);
        assert(payload[32 + labelLen - 1] == 0xBA);
    }

    std::printf("[PASS] buildKeySyncPayload backward-compatible 32-byte and bounded UTF-8 hostname\n");
}

} // namespace

int main() {
    testSerializedOrderingAndOffCallerThreadDispatch();
    testCallerThreadLatencyUnderSlowKeyOps();
    testSplitMutexNonBlockingAudioReadersDuringSlowDpapiWrite();
    testEnsureOrGetWifiPskRaceFreeDoubleCheck();
    testSensitiveBufferZeroingAndCleanShutdownWait();
    testBuildKeySyncPayload();
    std::printf("ALL WIFI KEY OPS TESTS PASSED\n");
    return 0;
}
