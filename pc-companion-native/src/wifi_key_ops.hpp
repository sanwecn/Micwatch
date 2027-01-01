#pragma once

#include "control_worker.hpp"
#include "protocol.hpp"
#include "wifi_crypto.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

namespace nomi {

/**
 * RAII wrapper for sensitive pairing-code strings that always scrubs memory
 * via crypto_detail::secureZero on explicit zeroNow() and on destruction
 * (including ControlWorker::stop() cancellation of unstarted tasks).
 */
struct SensitiveString {
    std::string value;

    explicit SensitiveString(const std::string& src) : value(src) {}
    SensitiveString() = default;

    SensitiveString(const SensitiveString&) = delete;
    SensitiveString& operator=(const SensitiveString&) = delete;
    SensitiveString(SensitiveString&&) = delete;
    SensitiveString& operator=(SensitiveString&&) = delete;

    ~SensitiveString() { zeroNow(); }

    void zeroNow() {
        if (!value.empty()) {
            crypto_detail::secureZero(value.data(), value.size());
            value.clear();
        }
    }
};

/**
 * RAII wrapper for temporary 256-bit Wi-Fi PSK buffers that always scrubs
 * key bytes via crypto_detail::secureZero on every exit path.
 */
struct SensitiveKey {
    std::array<uint8_t, WIFI_CRYPTO_KEY_LEN> bytes{};

    SensitiveKey() = default;

    SensitiveKey(const SensitiveKey&) = delete;
    SensitiveKey& operator=(const SensitiveKey&) = delete;
    SensitiveKey(SensitiveKey&&) = delete;
    SensitiveKey& operator=(SensitiveKey&&) = delete;

    ~SensitiveKey() { zeroNow(); }

    void zeroNow() { crypto_detail::secureZero(bytes.data(), bytes.size()); }
};

/**
 * Thread-safe tracker for in-flight and completed asynchronous Wi-Fi key
 * operations with monotonic request IDs and duplicate-submission rejection.
 */
class WifiKeyOpTracker {
public:
    uint64_t beginOperation(WifiKeyOpKind kind) {
        if (kind == WifiKeyOpKind::None) {
            return 0;
        }
        std::lock_guard<std::mutex> lk(mtx_);
        if (status_.inFlight) {
            return 0;
        }
        const uint64_t reqId = ++nextRequestId_;
        status_.inFlight = true;
        status_.activeKind = kind;
        status_.activeRequestId = reqId;
        return reqId;
    }

    void finishOperation(uint64_t reqId, WifiKeyOpKind kind, bool success, bool usbSynced = false) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (status_.inFlight && status_.activeRequestId == reqId) {
            status_.inFlight = false;
            status_.activeKind = WifiKeyOpKind::None;
            status_.activeRequestId = 0;
        }
        if (reqId >= status_.completedRequestId) {
            status_.completedRequestId = reqId;
            status_.completedKind = kind;
            status_.completedSuccess = success;
            status_.completedUsbSynced = usbSynced;
        }
    }

    void cancelIfInFlight(uint64_t reqId = 0) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (status_.inFlight && (reqId == 0 || status_.activeRequestId == reqId)) {
            status_.inFlight = false;
            status_.activeKind = WifiKeyOpKind::None;
            status_.activeRequestId = 0;
        }
    }

    WifiKeyOpStatus getStatus() const {
        std::lock_guard<std::mutex> lk(mtx_);
        return status_;
    }

private:
    mutable std::mutex mtx_;
    uint64_t nextRequestId_ = 0;
    WifiKeyOpStatus status_;
};

/**
 * Split-mutex persistence helpers enforcing strict lock order:
 *   wifiKeyPersistMtx_ (outer, serializes DPAPI/disk I/O)
 *     -> wifiCryptoMtx_ (inner, short in-memory key swap only)
 *
 * Read/audio/status paths acquire ONLY wifiCryptoMtx_ and never touch wifiKeyPersistMtx_.
 */
template <typename PersistFn, typename CommitLockedFn>
inline void persistAndSwapWifiKey(std::mutex& persistMtx, std::mutex& cryptoMtx, PersistFn&& persistFn,
                                  CommitLockedFn&& commitLockedFn) {
    std::lock_guard<std::mutex> persistLk(persistMtx);
    persistFn();
    {
        std::lock_guard<std::mutex> cryptoLk(cryptoMtx);
        commitLockedFn();
    }
}

/**
 * Race-free double-checked provisioning helper for ensureOrGetWifiPsk.
 *
 * 1. Fast path: checks wifiPskReady_ under wifiCryptoMtx_ only (never touches persistMtx).
 * 2. Slow path: generates candidate key + fingerprint outside both locks, acquires
 *    persistMtx, re-checks wifiPskReady_ under wifiCryptoMtx_ before disk write so a
 *    concurrent user key is never clobbered on disk, runs persistFn strictly outside
 *    wifiCryptoMtx_, then re-acquires wifiCryptoMtx_ and re-checks wifiPskReady_ before
 *    committing the candidate key into memory.
 * 3. Always zeros candidatePsk via SensitiveKey RAII on every exit path.
 */
template <typename GenerateFn, typename FingerprintFn, typename PersistFn, typename CommitLockedFn>
inline bool ensureOrGetWifiKeySplitLocked(
    std::mutex& persistMtx, std::mutex& cryptoMtx, const std::atomic<bool>& pskReady,
    const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& currentPsk, std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& outPsk,
    bool& outNewlyGenerated, std::wstring& outCommittedFingerprint, GenerateFn&& generateFn,
    FingerprintFn&& fingerprintFn, PersistFn&& persistFn, CommitLockedFn&& commitLockedFn,
    const std::atomic<uint64_t>* generation = nullptr, const std::atomic<bool>* pendingConfirmation = nullptr,
    uint64_t* outGeneration = nullptr, bool* outWasPending = nullptr) {
    outNewlyGenerated = false;
    outCommittedFingerprint.clear();
    if (outGeneration) {
        *outGeneration = 0;
    }
    if (outWasPending) {
        *outWasPending = false;
    }

    auto captureSnapshotMetaLocked = [&]() {
        if (outGeneration && generation) {
            *outGeneration = generation->load(std::memory_order_acquire);
        }
        if (outWasPending && pendingConfirmation) {
            *outWasPending = pendingConfirmation->load(std::memory_order_acquire);
        }
    };

    // Fast path: already paired -> never touch persistMtx or disk
    {
        std::lock_guard<std::mutex> cryptoLk(cryptoMtx);
        if (pskReady.load(std::memory_order_acquire)) {
            outPsk = currentPsk;
            captureSnapshotMetaLocked();
            return true;
        }
    }

    // Generate candidate key & fingerprint strictly outside both mutexes
    SensitiveKey candidatePsk;
    if (!generateFn(candidatePsk.bytes)) {
        return false;
    }
    std::wstring candidateFp = fingerprintFn(candidatePsk.bytes);

    {
        std::lock_guard<std::mutex> persistLk(persistMtx);

        // First re-check under persistMtx -> cryptoMtx before touching disk
        {
            std::lock_guard<std::mutex> cryptoLk(cryptoMtx);
            if (pskReady.load(std::memory_order_acquire)) {
                outPsk = currentPsk;
                captureSnapshotMetaLocked();
                return true;
            }
        }

        // Persist DPAPI file strictly outside wifiCryptoMtx_
        persistFn(candidatePsk.bytes);

        // Re-check under wifiCryptoMtx_ after persistence before in-memory swap
        {
            std::lock_guard<std::mutex> cryptoLk(cryptoMtx);
            if (!pskReady.load(std::memory_order_acquire)) {
                commitLockedFn(candidatePsk.bytes, candidateFp);
                outNewlyGenerated = true;
                outCommittedFingerprint = candidateFp;
            }
            outPsk = currentPsk;
            captureSnapshotMetaLocked();
        }
    }
    return true;
}

/**
 * Helper for dispatching a serialized Wi-Fi key operation onto ControlWorker
 * with monotonic request tracking and start/finish state notifications.
 */
template <typename EnsureStartedFn, typename NotifyStateChangedFn, typename WorkerTaskFn>
inline uint64_t dispatchWifiKeyOpOnWorker(ControlWorker& worker, WifiKeyOpTracker& tracker, WifiKeyOpKind kind,
                                          EnsureStartedFn&& ensureStartedFn, NotifyStateChangedFn notifyStateChangedFn,
                                          WorkerTaskFn&& workerTaskFn) {
    const uint64_t reqId = tracker.beginOperation(kind);
    if (reqId == 0) {
        return 0;
    }
    notifyStateChangedFn();
    ensureStartedFn();

    auto notifyForWorker = notifyStateChangedFn;
    auto taskForWorker = std::forward<WorkerTaskFn>(workerTaskFn);
    const bool queued = worker.enqueue(
        [&tracker, reqId, kind, notify = std::move(notifyForWorker), task = std::move(taskForWorker)]() mutable {
            bool usbSynced = false;
            const bool ok = task(usbSynced);
            tracker.finishOperation(reqId, kind, ok, usbSynced);
            notify();
        });
    if (!queued) {
        tracker.cancelIfInFlight(reqId);
        notifyStateChangedFn();
        return 0;
    }
    return reqId;
}

/**
 * Race-free split-mutex helper to persist a pending-confirmation Wi-Fi PSK once the
 * watch completes its first authenticated handshake (or USB key sync).
 *
 * Enforces lock order wifiKeyPersistMtx_ -> wifiCryptoMtx_:
 * 1. Re-checks generation & readiness under wifiCryptoMtx_ before disk I/O so an
 *    unpair/rotation/refresh that happened after handshake never gets clobbered on disk.
 * 2. Runs persistFn strictly outside wifiCryptoMtx_ and checks its bool return value.
 * 3. Only if persistFn succeeds AND the same generation is still active, clears
 *    pendingConfirmation and returns true. If persistFn fails while the generation is
 *    still active, keeps pendingConfirmation untouched, sets *outWriteFailed = true,
 *    and returns false so callers can report a retryable error.
 */
template <typename PersistFn>
inline bool
persistConfirmedWifiKeyIfGenerationMatches(std::mutex& persistMtx, std::mutex& cryptoMtx,
                                           const std::atomic<bool>& pskReady, std::atomic<bool>& pendingConfirmation,
                                           const std::atomic<uint64_t>& generation, uint64_t expectedGeneration,
                                           const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& keyToPersist,
                                           PersistFn&& persistFn, bool* outWriteFailed = nullptr) {
    if (outWriteFailed) {
        *outWriteFailed = false;
    }
    std::lock_guard<std::mutex> persistLk(persistMtx);
    {
        std::lock_guard<std::mutex> cryptoLk(cryptoMtx);
        if (!pskReady.load(std::memory_order_acquire) ||
            generation.load(std::memory_order_acquire) != expectedGeneration) {
            return false;
        }
    }

    const bool writeOk = static_cast<bool>(persistFn(keyToPersist));

    {
        std::lock_guard<std::mutex> cryptoLk(cryptoMtx);
        if (!pskReady.load(std::memory_order_acquire) ||
            generation.load(std::memory_order_acquire) != expectedGeneration) {
            return false;
        }
        if (!writeOk) {
            if (outWriteFailed) {
                *outWriteFailed = true;
            }
            return false;
        }
        pendingConfirmation.store(false, std::memory_order_release);
        return true;
    }
}

/**
 * USB key-sync helper that binds pending-key confirmation strictly to a successful
 * TYPE_KEY_SYNC send and the exact PSK generation that was transmitted.
 *
 * 1. Snapshots the PSK, its generation, and pending status via snapshotKeyFn.
 * 2. Sends TYPE_KEY_SYNC outside all locks via sendKeyFn.
 * 3. Only if sendKeyFn returns true AND generation still matches under cryptoMtx,
 *    runs onSyncSuccessLockedFn and (if the transmitted key was pending) schedules
 *    generation-bound persistence via scheduleConfirmFn.
 * 4. Always scrubs the temporary PSK copy via SensitiveKey RAII.
 */
template <typename SnapshotKeyFn, typename SendKeyFn, typename OnSyncSuccessLockedFn, typename ScheduleConfirmFn>
inline bool syncUsbWifiKeyWithDeferredConfirm(std::mutex& cryptoMtx, const std::atomic<uint64_t>& generation,
                                              const std::atomic<bool>& pskReady,
                                              const std::atomic<bool>& pendingConfirmation,
                                              SnapshotKeyFn&& snapshotKeyFn, SendKeyFn&& sendKeyFn,
                                              OnSyncSuccessLockedFn&& onSyncSuccessLockedFn,
                                              ScheduleConfirmFn&& scheduleConfirmFn) {
    SensitiveKey pskCopy;
    uint64_t sentGeneration = 0;
    bool sentWasPending = false;
    if (!snapshotKeyFn(pskCopy.bytes, sentGeneration, sentWasPending)) {
        return false;
    }

    const bool synced = static_cast<bool>(sendKeyFn(pskCopy.bytes));
    if (!synced) {
        pskCopy.zeroNow();
        return false;
    }

    bool shouldConfirm = false;
    {
        std::lock_guard<std::mutex> cryptoLk(cryptoMtx);
        if (pskReady.load(std::memory_order_acquire) && generation.load(std::memory_order_acquire) == sentGeneration) {
            onSyncSuccessLockedFn();
            shouldConfirm = sentWasPending && pendingConfirmation.load(std::memory_order_acquire);
        }
    }

    if (shouldConfirm) {
        scheduleConfirmFn(sentGeneration, pskCopy.bytes);
    }
    pskCopy.zeroNow();
    return true;
}

/**
 * Validates that an explicit PSK generation is still active and pending confirmation,
 * snapshots the key bytes for async persistence, and marks confirmingGeneration so a
 * concurrent single-click cancel cannot race and delete the pairing being saved.
 *
 * Never falls back to the current generation when expectedGeneration == 0.
 */
inline bool preparePendingWifiKeyConfirmSnapshot(
    std::mutex& cryptoMtx, const std::atomic<bool>& pskReady, const std::atomic<bool>& pendingConfirmation,
    const std::atomic<uint64_t>& generation, std::atomic<uint64_t>& confirmingGeneration,
    const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& currentPsk, uint64_t expectedGeneration,
    const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>* expectedKey, std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& outKeyCopy) {
    if (expectedGeneration == 0) {
        return false;
    }
    std::lock_guard<std::mutex> cryptoLk(cryptoMtx);
    if (!pskReady.load(std::memory_order_acquire) || !pendingConfirmation.load(std::memory_order_acquire) ||
        generation.load(std::memory_order_acquire) != expectedGeneration) {
        return false;
    }
    outKeyCopy = (expectedKey != nullptr) ? *expectedKey : currentPsk;
    confirmingGeneration.store(expectedGeneration, std::memory_order_release);
    return true;
}

/**
 * Cancels a single-click pending Wi-Fi pairing ONLY if the exact expectedGeneration is still
 * active, unconfirmed, not currently being persisted, and not in a save-failed state.
 * Enforces lock order wifiKeyPersistMtx_ -> wifiCryptoMtx_.
 */
template <typename ClearLockedFn>
inline bool
cancelPendingWifiKeyIfUnconfirmed(std::mutex& persistMtx, std::mutex& cryptoMtx, const std::atomic<bool>& pskReady,
                                  const std::atomic<bool>& pendingConfirmation, const std::atomic<bool>& persistFailed,
                                  const std::atomic<uint64_t>& generation,
                                  const std::atomic<uint64_t>& confirmingGeneration, uint64_t expectedGeneration,
                                  ClearLockedFn&& clearLockedFn) {
    if (expectedGeneration == 0) {
        return false;
    }
    std::lock_guard<std::mutex> persistLk(persistMtx);
    std::lock_guard<std::mutex> cryptoLk(cryptoMtx);
    if (!pskReady.load(std::memory_order_acquire) || !pendingConfirmation.load(std::memory_order_acquire) ||
        persistFailed.load(std::memory_order_acquire) ||
        generation.load(std::memory_order_acquire) != expectedGeneration ||
        confirmingGeneration.load(std::memory_order_acquire) == expectedGeneration) {
        return false;
    }
    clearLockedFn();
    return true;
}

/**
 * Applies a transient pending Wi-Fi pairing PSK ONLY if the precondition matches:
 * - expectedGeneration == 0 (first activation): requires !pskReady (still unpaired),
 *   preventing races with concurrent USB first-time random key provisioning.
 * - expectedGeneration > 0 (refresh): requires pskReady && pendingConfirmation &&
 *   !persistFailed && generation == expectedGeneration &&
 *   confirmingGeneration != expectedGeneration.
 *
 * Enforces lock order wifiKeyPersistMtx_ -> wifiCryptoMtx_.
 */
template <typename ApplyLockedFn>
inline bool
applyPendingWifiKeyIfEligible(std::mutex& persistMtx, std::mutex& cryptoMtx, const std::atomic<bool>& pskReady,
                              const std::atomic<bool>& pendingConfirmation, const std::atomic<bool>& persistFailed,
                              const std::atomic<uint64_t>& generation,
                              const std::atomic<uint64_t>& confirmingGeneration, uint64_t expectedGeneration,
                              ApplyLockedFn&& applyLockedFn) {
    std::lock_guard<std::mutex> persistLk(persistMtx);
    std::lock_guard<std::mutex> cryptoLk(cryptoMtx);
    if (expectedGeneration == 0) {
        if (pskReady.load(std::memory_order_acquire)) {
            return false;
        }
    } else {
        if (!pskReady.load(std::memory_order_acquire) || !pendingConfirmation.load(std::memory_order_acquire) ||
            persistFailed.load(std::memory_order_acquire) ||
            generation.load(std::memory_order_acquire) != expectedGeneration ||
            confirmingGeneration.load(std::memory_order_acquire) == expectedGeneration) {
            return false;
        }
    }
    applyLockedFn();
    return true;
}

} // namespace nomi
