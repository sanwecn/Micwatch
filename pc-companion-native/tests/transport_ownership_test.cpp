// Unit and concurrency tests for atomic transport ownership token, monotonic session generation,
// Auto-mode USB preemption over Wi-Fi, rapid manual mode switches, cancelled connect windows,
// and generation-bound telemetry sessions.
//
// Build & run on Linux:
//   g++ -std=c++20 -O2 -Wall -Wextra -Werror -pthread pc-companion-native/tests/transport_ownership_test.cpp -o /tmp/transport_ownership_test && /tmp/transport_ownership_test

#include "../src/idle_wait_policy.hpp"
#include "../src/protocol.hpp"
#include "../src/transport_ownership.hpp"

#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>

namespace {

using nomi::ActiveTransport;
using nomi::BufferPreset;
using nomi::ModePref;
using nomi::TransportOwnership;
using nomi::TransportOwnershipToken;

struct FinishedTelemetryRecord {
    ActiveTransport transport = ActiveTransport::None;
    uint64_t sessionGen = 0ULL;
    bool expectedDisconnect = false;
    BufferPreset preset = BufferPreset::Balanced;
};

// Lightweight portable harness mirroring NomiEngine's shared audio state, atomic ownership token,
// transport loops (USB, Wi-Fi, Bluetooth), and generation-bound telemetry lifecycle.
class OwnershipEngineHarness {
public:
    std::atomic<bool> running{true};
    std::atomic<bool> paused{false};
    std::atomic<ModePref> mode{ModePref::Auto};

    TransportOwnership ownership;
    std::atomic<uint64_t> wifiOwnerToken{0ULL};
    std::mutex audioStateTransitionMtx;
    std::atomic<bool> usbConnected{false};
    std::atomic<bool> wifiConnected{false};
    std::atomic<bool> wifiDuplexActive{false};
    std::atomic<bool> btConnected{false};
    std::atomic<bool> lastDisconnectExpected{false};
    std::atomic<bool> wifiSessionActive{true};

    // Shared audio & meter state
    std::mutex audioMtx;
    uint32_t currentSampleRate = 0u;
    size_t micBufferSamples = 0u;
    uint64_t bufferOwnerGen = 0ULL;
    uint32_t clearMicBufferCalls = 0u;
    uint32_t resetDropoutStatsCalls = 0u;
    uint32_t sampleRateMismatchResets = 0u;
    uint32_t wifiPacketsPushedDuringUsb = 0u;
    uint32_t clearCallsByNonOwner = 0u;
    bool telemetrySuppressed = true;
    BufferPreset bufferPreset = BufferPreset::Balanced;
    std::atomic<float> micLevel{0.0f};
    std::atomic<float> spkLevel{0.0f};

    // Generation-bound telemetry session state
    std::mutex telemetryMtx;
    bool sessionTelemetryActive = false;
    uint64_t sessionTelemetryGen = 0ULL;
    uint64_t sessionTelemetryHighWaterGen = 0ULL;
    ActiveTransport sessionTransport = ActiveTransport::None;
    std::vector<FinishedTelemetryRecord> finishedSessions;

    bool isUsbOwned() const noexcept { return ownership.activeTransport() == ActiveTransport::Usb; }

    TransportOwnershipToken claim(ActiveTransport desired) noexcept {
        return ownership.claim(desired, running, paused, mode);
    }

    bool isStillActive(TransportOwnershipToken token) const noexcept {
        return ownership.isActive(token, running, paused, mode);
    }

    void beginTelemetrySession(ActiveTransport transport, uint64_t sessionGen) {
        if (sessionGen == 0ULL) return;
        const TransportOwnershipToken cur = ownership.current();
        if (cur.transport == ActiveTransport::None || cur.sessionGen != sessionGen) {
            return;
        }
        std::lock_guard<std::mutex> lk(telemetryMtx);
        if (sessionGen <= sessionTelemetryHighWaterGen) {
            return;
        }
        sessionTelemetryActive = true;
        sessionTelemetryGen = sessionGen;
        sessionTelemetryHighWaterGen = sessionGen;
        sessionTransport = transport;
    }

    void finishOrphanedTelemetrySessionBefore(uint64_t releasedGen, bool expected) {
        uint64_t orphanedGen = 0ULL;
        ActiveTransport orphanedTransport = ActiveTransport::None;
        {
            std::lock_guard<std::mutex> lk(telemetryMtx);
            if (sessionTelemetryActive && sessionTelemetryGen > 0ULL && sessionTelemetryGen < releasedGen) {
                orphanedGen = sessionTelemetryGen;
                orphanedTransport = sessionTransport;
            }
        }
        if (orphanedGen != 0ULL) {
            finishTelemetrySession(orphanedTransport, expected, orphanedGen);
        }
    }

    void finishTelemetrySession(ActiveTransport transport, bool expected, uint64_t sessionGen) {
        if (sessionGen == 0ULL) return;
        std::lock_guard<std::mutex> lk(telemetryMtx);
        if (!sessionTelemetryActive || sessionTelemetryGen != sessionGen) {
            return;
        }
        sessionTelemetryActive = false;
        sessionTelemetryGen = 0ULL;
        finishedSessions.push_back(FinishedTelemetryRecord{
            (transport != ActiveTransport::None) ? transport : sessionTransport,
            sessionGen,
            expected,
            bufferPreset,
        });
    }

    void clearMicBufferGuarded(TransportOwnershipToken caller, bool allowUnownedCleanup = false) {
        std::lock_guard<std::mutex> lk(audioMtx);
        if (micBufferSamples > 0u && bufferOwnerGen > caller.sessionGen) {
            ++clearCallsByNonOwner;
        } else if (!allowUnownedCleanup && bufferOwnerGen > caller.sessionGen) {
            ++clearCallsByNonOwner;
        }
        micBufferSamples = 0u;
        bufferOwnerGen = 0ULL;
        ++clearMicBufferCalls;
    }

    void resetDropoutStatsGuarded() {
        std::lock_guard<std::mutex> lk(audioMtx);
        ++resetDropoutStatsCalls;
    }

    void setTelemetrySuppressedGuarded(bool suppressed) {
        std::lock_guard<std::mutex> lk(audioMtx);
        telemetrySuppressed = suppressed;
    }

    void pushMicPcm(TransportOwnershipToken caller, uint32_t sampleRate, size_t samples, float level) {
        std::lock_guard<std::mutex> lk(audioMtx);
        if (nomi::isWifiTransport(caller.transport) && ownership.activeTransport() == ActiveTransport::Usb) {
            ++wifiPacketsPushedDuringUsb;
        }
        if (currentSampleRate != 0u && currentSampleRate != sampleRate) {
            ++sampleRateMismatchResets;
            micBufferSamples = 0u;
        }
        currentSampleRate = sampleRate;
        micBufferSamples += samples;
        bufferOwnerGen = caller.sessionGen;
        telemetrySuppressed = false;
        micLevel.store(level, std::memory_order_relaxed);
    }

    // Mirrors NomiEngine::disconnectWifi(bool expected)
    bool disconnectWifi(bool expected) {
        wifiSessionActive.store(false, std::memory_order_release);
        const bool duplexWasActive = wifiDuplexActive.exchange(false, std::memory_order_acq_rel);
        const TransportOwnershipToken token =
            nomi::unpackTransportOwnership(wifiOwnerToken.exchange(0ULL, std::memory_order_acq_rel));
        const bool wasWifiConnected = wifiConnected.exchange(false, std::memory_order_acq_rel);
        bool releasedOwnership = false;
        {
            std::lock_guard<std::mutex> transitionLk(audioStateTransitionMtx);
            releasedOwnership = token.valid() && ownership.releaseWifiSession(token.sessionGen);
            if (releasedOwnership) {
                lastDisconnectExpected.store(expected, std::memory_order_release);
                setTelemetrySuppressedGuarded(true);
                clearMicBufferGuarded(token, /*allowUnownedCleanup=*/true);
                resetDropoutStatsGuarded();
                micLevel.store(0.0f, std::memory_order_relaxed);
            }
        }
        if (wasWifiConnected || releasedOwnership) {
            spkLevel.store(0.0f, std::memory_order_relaxed);
            if (releasedOwnership) {
                finishTelemetrySession(duplexWasActive ? ActiveTransport::WifiDuplex : ActiveTransport::WifiMic,
                                       expected, token.sessionGen);
                finishOrphanedTelemetrySessionBefore(token.sessionGen, true);
            }
        }
        return releasedOwnership;
    }

    // Mirrors NomiEngine::usbStreamLoop() first-packet claim + preemption
    TransportOwnershipToken usbClaimAndPreemptWifi() {
        if (!running.load(std::memory_order_acquire) || paused.load(std::memory_order_acquire) ||
            !nomi::isUsbAllowed(mode.load(std::memory_order_acquire))) {
            return TransportOwnershipToken{};
        }
        TransportOwnershipToken token = claim(ActiveTransport::Usb);
        if (!token.valid()) {
            return TransportOwnershipToken{};
        }
        usbConnected.exchange(true, std::memory_order_acq_rel);
        disconnectWifi(true);
        {
            std::lock_guard<std::mutex> transitionLk(audioStateTransitionMtx);
            if (!isStillActive(token)) {
                return token;
            }
            lastDisconnectExpected.store(false, std::memory_order_release);
            clearMicBufferGuarded(token);
            resetDropoutStatsGuarded();
            setTelemetrySuppressedGuarded(false);
            beginTelemetrySession(ActiveTransport::Usb, token.sessionGen);
        }
        return token;
    }

    bool usbHandlePacket(TransportOwnershipToken token, size_t samples, float level) {
        if (!isStillActive(token)) {
            return false;
        }
        pushMicPcm(token, 48000u, samples, level);
        return true;
    }

    bool usbTeardown(TransportOwnershipToken token, bool expected) {
        const bool prevUsb = usbConnected.exchange(false, std::memory_order_acq_rel);
        bool releasedOwnership = false;
        {
            std::lock_guard<std::mutex> transitionLk(audioStateTransitionMtx);
            releasedOwnership = ownership.release(token);
            if (releasedOwnership) {
                lastDisconnectExpected.store(expected, std::memory_order_release);
                micLevel.store(0.0f, std::memory_order_relaxed);
                setTelemetrySuppressedGuarded(true);
                clearMicBufferGuarded(token, /*allowUnownedCleanup=*/true);
                resetDropoutStatsGuarded();
            }
        }
        if (releasedOwnership) {
            if (prevUsb) {
                finishTelemetrySession(ActiveTransport::Usb, expected, token.sessionGen);
            }
            finishOrphanedTelemetrySessionBefore(token.sessionGen, true);
        }
        return releasedOwnership;
    }

    // Mirrors NomiEngine::processUplinkPacket() post-decrypt ownership check
    bool wifiProcessDecryptedUplink(bool wantDuplex, size_t samples, float level) {
        const ModePref m = mode.load(std::memory_order_acquire);
        const ActiveTransport desiredWifi = wantDuplex ? ActiveTransport::WifiDuplex : ActiveTransport::WifiMic;

        TransportOwnershipToken token = nomi::unpackTransportOwnership(wifiOwnerToken.load(std::memory_order_acquire));
        bool newlyClaimed = false;

        if (token.valid() && ownership.isOwnedBy(token)) {
            if (!running.load(std::memory_order_acquire) || paused.load(std::memory_order_acquire) ||
                !nomi::isWifiAllowed(m, isUsbOwned())) {
                disconnectWifi(true);
                return false;
            }
            if (desiredWifi != token.transport) {
                const uint64_t prevPacked = nomi::packTransportOwnership(token);
                if (!ownership.updateTransportPreservingGen(token, desiredWifi)) {
                    if (wifiConnected.load(std::memory_order_acquire)) {
                        disconnectWifi(true);
                    }
                    return false;
                }
                uint64_t expectedPacked = prevPacked;
                const uint64_t nextPacked = nomi::packTransportOwnership(token);
                if (!wifiOwnerToken.compare_exchange_strong(expectedPacked, nextPacked, std::memory_order_acq_rel,
                                                            std::memory_order_acquire)) {
                    (void)ownership.releaseWifiSession(token.sessionGen);
                    return false;
                }
            }
        } else {
            if (wifiConnected.load(std::memory_order_acquire)) {
                disconnectWifi(true);
                return false;
            }
            if (!wifiSessionActive.load(std::memory_order_acquire)) {
                return false;
            }
            token = claim(desiredWifi);
            if (!token.valid()) {
                return false;
            }
            wifiOwnerToken.store(nomi::packTransportOwnership(token), std::memory_order_release);
            newlyClaimed = true;
        }

        if (newlyClaimed || !wifiConnected.load(std::memory_order_acquire)) {
            bool wifiConnectAborted = false;
            bool releasedOnAbort = false;
            {
                std::lock_guard<std::mutex> transitionLk(audioStateTransitionMtx);
                if (!isStillActive(token)) {
                    wifiConnectAborted = true;
                    uint64_t expectedPacked = nomi::packTransportOwnership(token);
                    wifiOwnerToken.compare_exchange_strong(expectedPacked, 0ULL, std::memory_order_acq_rel,
                                                           std::memory_order_acquire);
                    releasedOnAbort = ownership.releaseWifiSession(token.sessionGen);
                } else {
                    wifiConnected.store(true, std::memory_order_release);
                    lastDisconnectExpected.store(false, std::memory_order_release);
                    clearMicBufferGuarded(token);
                    resetDropoutStatsGuarded();
                    setTelemetrySuppressedGuarded(false);
                    beginTelemetrySession(desiredWifi, token.sessionGen);
                }
            }
            if (wifiConnectAborted) {
                if (releasedOnAbort) {
                    finishOrphanedTelemetrySessionBefore(token.sessionGen, true);
                }
                return false;
            }
            wifiDuplexActive.store(wantDuplex, std::memory_order_release);
        } else if (wantDuplex != wifiDuplexActive.load(std::memory_order_acquire)) {
            wifiDuplexActive.store(wantDuplex, std::memory_order_release);
        }

        if (!isStillActive(token)) {
            return false;
        }

        pushMicPcm(token, 16000u, samples, level);
        return true;
    }

    // Mirrors NomiEngine::btStreamLoop() claim, packet check, and guarded teardown
    TransportOwnershipToken btClaimAfterConnect() {
        TransportOwnershipToken token = claim(ActiveTransport::Bluetooth);
        if (!token.valid()) {
            return TransportOwnershipToken{};
        }
        bool btAborted = false;
        bool releasedOnAbort = false;
        {
            std::lock_guard<std::mutex> transitionLk(audioStateTransitionMtx);
            if (!isStillActive(token)) {
                btAborted = true;
                releasedOnAbort = ownership.release(token);
            } else {
                btConnected.exchange(true, std::memory_order_acq_rel);
                lastDisconnectExpected.store(false, std::memory_order_release);
                clearMicBufferGuarded(token);
                resetDropoutStatsGuarded();
                setTelemetrySuppressedGuarded(false);
                beginTelemetrySession(ActiveTransport::Bluetooth, token.sessionGen);
            }
        }
        if (btAborted) {
            if (releasedOnAbort) {
                finishOrphanedTelemetrySessionBefore(token.sessionGen, true);
            }
            return TransportOwnershipToken{};
        }
        return token;
    }

    bool btHandlePacket(TransportOwnershipToken token, size_t samples, float level) {
        if (!isStillActive(token)) {
            return false;
        }
        pushMicPcm(token, 16000u, samples, level);
        return true;
    }

    bool btTeardown(TransportOwnershipToken token, bool expected) {
        const bool wasBtConnected = btConnected.exchange(false, std::memory_order_acq_rel);
        bool releasedOwnership = false;
        {
            std::lock_guard<std::mutex> transitionLk(audioStateTransitionMtx);
            releasedOwnership = ownership.release(token);
            if (releasedOwnership) {
                lastDisconnectExpected.store(expected, std::memory_order_release);
                micLevel.store(0.0f, std::memory_order_relaxed);
                setTelemetrySuppressedGuarded(true);
                clearMicBufferGuarded(token, /*allowUnownedCleanup=*/true);
                resetDropoutStatsGuarded();
            }
        }
        if (releasedOwnership) {
            if (wasBtConnected) {
                finishTelemetrySession(ActiveTransport::Bluetooth, expected, token.sessionGen);
            }
            finishOrphanedTelemetrySessionBefore(token.sessionGen, true);
        }
        return releasedOwnership;
    }
};

void testAtomicClaimModePauseAndMonotonicGeneration() {
    std::atomic<bool> running{false};
    std::atomic<bool> paused{false};
    std::atomic<ModePref> mode{ModePref::Auto};
    TransportOwnership ownership;

    // Cannot claim when running_ is false
    assert(!ownership.claim(ActiveTransport::Usb, running, paused, mode).valid());
    assert(!ownership.claim(ActiveTransport::WifiDuplex, running, paused, mode).valid());
    assert(!ownership.claim(ActiveTransport::Bluetooth, running, paused, mode).valid());
    assert(ownership.sessionGen() == 0ULL);

    running.store(true);
    paused.store(true);
    // Cannot claim when paused_ is true
    assert(!ownership.claim(ActiveTransport::Usb, running, paused, mode).valid());
    assert(!ownership.claim(ActiveTransport::WifiMic, running, paused, mode).valid());
    assert(ownership.sessionGen() == 0ULL);

    paused.store(false);
    // In Auto mode: Bluetooth rejected; Wi-Fi allowed; USB allowed and preempts Wi-Fi
    assert(!ownership.claim(ActiveTransport::Bluetooth, running, paused, mode).valid());
    const TransportOwnershipToken wifiTok = ownership.claim(ActiveTransport::WifiDuplex, running, paused, mode);
    assert(wifiTok.valid());
    assert(wifiTok.transport == ActiveTransport::WifiDuplex);
    assert(wifiTok.sessionGen == 1ULL);
    assert(ownership.isOwnedBy(wifiTok));

    // USB preempts Wi-Fi in Auto mode with strictly greater generation
    const TransportOwnershipToken usbTok = ownership.claim(ActiveTransport::Usb, running, paused, mode);
    assert(usbTok.valid());
    assert(usbTok.transport == ActiveTransport::Usb);
    assert(usbTok.sessionGen == 2ULL);
    assert(ownership.isOwnedBy(usbTok));
    assert(!ownership.isOwnedBy(wifiTok));

    // While USB owns Auto mode, Wi-Fi claim must be rejected atomically
    assert(!ownership.claim(ActiveTransport::WifiDuplex, running, paused, mode).valid());
    assert(!ownership.claim(ActiveTransport::WifiMic, running, paused, mode).valid());
    assert(ownership.isOwnedBy(usbTok));

    // Stale Wi-Fi release must fail and leave USB intact
    assert(!ownership.release(wifiTok));
    assert(!ownership.releaseWifiSession(wifiTok.sessionGen));
    assert(ownership.isOwnedBy(usbTok));

    // USB release transitions to (None, 2), preserving monotonic sessionGen
    assert(ownership.release(usbTok));
    assert(ownership.activeTransport() == ActiveTransport::None);
    assert(ownership.sessionGen() == 2ULL);
    assert(!ownership.release(usbTok)); // Double release must fail

    // ModePref::Usb rejects Wi-Fi and Bluetooth
    mode.store(ModePref::Usb);
    assert(!ownership.claim(ActiveTransport::WifiDuplex, running, paused, mode).valid());
    assert(!ownership.claim(ActiveTransport::Bluetooth, running, paused, mode).valid());
    const TransportOwnershipToken usbTok2 = ownership.claim(ActiveTransport::Usb, running, paused, mode);
    assert(usbTok2.valid() && usbTok2.sessionGen == 3ULL);

    // ModePref::Wifi and WifiMic reject USB and Bluetooth, allow Wi-Fi
    mode.store(ModePref::WifiMic);
    assert(!ownership.claim(ActiveTransport::Usb, running, paused, mode).valid());
    assert(!ownership.claim(ActiveTransport::Bluetooth, running, paused, mode).valid());
    const TransportOwnershipToken wifiMicTok = ownership.claim(ActiveTransport::WifiMic, running, paused, mode);
    assert(wifiMicTok.valid() && wifiMicTok.sessionGen == 4ULL);

    // ModePref::Bluetooth rejects USB and Wi-Fi, allows Bluetooth
    mode.store(ModePref::Bluetooth);
    assert(!ownership.claim(ActiveTransport::Usb, running, paused, mode).valid());
    assert(!ownership.claim(ActiveTransport::WifiDuplex, running, paused, mode).valid());
    const TransportOwnershipToken btTok = ownership.claim(ActiveTransport::Bluetooth, running, paused, mode);
    assert(btTok.valid() && btTok.sessionGen == 5ULL);

    std::printf("[PASS] Atomic claim gating (running/paused/mode) and monotonic transportSessionGen_\n");
}

void testAutoModeUsbPreemptionOverActiveWifiAcrossPresets() {
    const BufferPreset presets[] = {BufferPreset::Low, BufferPreset::Balanced, BufferPreset::Stable};
    for (BufferPreset preset : presets) {
        OwnershipEngineHarness h;
        h.mode.store(ModePref::Auto);
        h.bufferPreset = preset;

        // 1. Wi-Fi connects and streams 16 kHz audio
        assert(h.wifiProcessDecryptedUplink(/*wantDuplex=*/true, 320u, 0.35f));
        assert(h.ownership.activeTransport() == ActiveTransport::WifiDuplex);
        const uint64_t wifiGen = h.ownership.sessionGen();
        assert(wifiGen == 1ULL);
        assert(h.wifiConnected.load());
        assert(h.currentSampleRate == 16000u);
        assert(h.sessionTelemetryActive && h.sessionTelemetryGen == wifiGen);

        // 2. USB plugs in under Auto mode: claims ownership BEFORE disconnectWifi(true)
        const TransportOwnershipToken usbTok = h.usbClaimAndPreemptWifi();
        assert(usbTok.valid());
        assert(usbTok.sessionGen == 2ULL);
        assert(h.isUsbOwned());
        assert(!nomi::isWifiAllowed(ModePref::Auto, h.isUsbOwned()));
        assert(!h.wifiConnected.load());

        // USB starts pushing 48 kHz audio
        assert(h.usbHandlePacket(usbTok, 480u, 0.62f));
        const uint32_t clearsAfterUsbConnect = h.clearMicBufferCalls;
        const uint32_t resetsAfterUsbConnect = h.resetDropoutStatsCalls;
        const uint32_t rateResetsAfterUsbConnect = h.sampleRateMismatchResets;
        assert(h.currentSampleRate == 48000u);
        assert(h.micBufferSamples == 480u);
        assert(h.sessionTelemetryActive && h.sessionTelemetryGen == usbTok.sessionGen);
        assert(h.sessionTransport == ActiveTransport::Usb);

        // 3. In-flight decrypted 16 kHz Wi-Fi packet arrives after USB claimed ownership
        h.wifiSessionActive.store(true, std::memory_order_release);
        assert(!h.wifiProcessDecryptedUplink(/*wantDuplex=*/true, 320u, 0.15f));

        // Zero 16 kHz packets pushed into 48 kHz USB stream, zero unintended clears/resets
        assert(h.wifiPacketsPushedDuringUsb == 0u);
        assert(h.sampleRateMismatchResets == rateResetsAfterUsbConnect);
        assert(h.clearMicBufferCalls == clearsAfterUsbConnect);
        assert(h.resetDropoutStatsCalls == resetsAfterUsbConnect);
        assert(h.clearCallsByNonOwner == 0u);
        assert(h.micBufferSamples == 480u);
        assert(h.micLevel.load() > 0.5f);
        assert(!h.telemetrySuppressed);
        assert(h.sessionTelemetryActive && h.sessionTelemetryGen == usbTok.sessionGen);

        // 4. Delayed disconnectWifi(true) (e.g. from controlWorker_ or wifiUplinkLoop) must not wipe USB
        assert(!h.disconnectWifi(true));
        assert(h.clearMicBufferCalls == clearsAfterUsbConnect);
        assert(h.resetDropoutStatsCalls == resetsAfterUsbConnect);
        assert(h.micBufferSamples == 480u);
        assert(h.micLevel.load() > 0.5f);
        assert(!h.telemetrySuppressed);
        assert(h.sessionTelemetryActive && h.sessionTelemetryGen == usbTok.sessionGen);

        // 5. USB disconnects cleanly and finishes its own telemetry session
        assert(h.usbTeardown(usbTok, /*expected=*/false));
        assert(!h.sessionTelemetryActive);
        assert(h.finishedSessions.size() == 1u);
        assert(h.finishedSessions[0].transport == ActiveTransport::Usb);
        assert(h.finishedSessions[0].sessionGen == usbTok.sessionGen);
        assert(!h.finishedSessions[0].expectedDisconnect);
        assert(h.finishedSessions[0].preset == preset);
    }

    std::printf("[PASS] Auto-mode USB preemption over active Wi-Fi across Low, Balanced, and Stable presets\n");
}

void testRapidManualSwitchesGuardDelayedTeardown() {
    OwnershipEngineHarness h;

    // 1. Start on USB
    h.mode.store(ModePref::Usb);
    const TransportOwnershipToken usbTok = h.usbClaimAndPreemptWifi();
    assert(usbTok.valid());
    assert(h.usbHandlePacket(usbTok, 480u, 0.50f));

    // 2. Switch to Wi-Fi Mic; Wi-Fi completes handshake and claims gen=2 BEFORE USB finishes unwinding
    h.mode.store(ModePref::WifiMic);
    h.wifiSessionActive.store(true, std::memory_order_release);
    assert(h.wifiProcessDecryptedUplink(/*wantDuplex=*/false, 320u, 0.45f));
    const uint64_t wifiGen = h.ownership.sessionGen();
    assert(wifiGen == 2ULL);
    assert(h.ownership.activeTransport() == ActiveTransport::WifiMic);
    const uint32_t clearsBeforeUsbExit = h.clearMicBufferCalls;
    const uint32_t resetsBeforeUsbExit = h.resetDropoutStatsCalls;

    // Stale USB packet must be rejected; delayed USB teardown must NOT touch Wi-Fi stream
    assert(!h.usbHandlePacket(usbTok, 480u, 0.99f));
    assert(!h.usbTeardown(usbTok, /*expected=*/true));
    assert(h.clearMicBufferCalls == clearsBeforeUsbExit);
    assert(h.resetDropoutStatsCalls == resetsBeforeUsbExit);
    assert(h.micBufferSamples == 320u);
    assert(h.micLevel.load() > 0.4f);
    assert(!h.telemetrySuppressed);
    assert(h.sessionTelemetryActive && h.sessionTelemetryGen == wifiGen);

    // 3. Switch to Bluetooth; BT claims gen=3 BEFORE Wi-Fi disconnects
    h.mode.store(ModePref::Bluetooth);
    const TransportOwnershipToken btTok = h.btClaimAfterConnect();
    assert(btTok.valid() && btTok.sessionGen == 3ULL);
    assert(h.btHandlePacket(btTok, 320u, 0.70f));
    const uint32_t clearsBeforeWifiExit = h.clearMicBufferCalls;
    const uint32_t resetsBeforeWifiExit = h.resetDropoutStatsCalls;

    // Delayed Wi-Fi teardown must NOT clear BT buffer, dropout stats, micLevel, or telemetry
    assert(!h.disconnectWifi(true));
    assert(h.clearMicBufferCalls == clearsBeforeWifiExit);
    assert(h.resetDropoutStatsCalls == resetsBeforeWifiExit);
    assert(h.micBufferSamples == 320u);
    assert(h.micLevel.load() > 0.6f);
    assert(!h.telemetrySuppressed);
    assert(h.sessionTelemetryActive && h.sessionTelemetryGen == btTok.sessionGen);

    // 4. Switch back to USB; USB claims gen=4 BEFORE BT unwinds
    h.mode.store(ModePref::Usb);
    const TransportOwnershipToken usbTok2 = h.usbClaimAndPreemptWifi();
    assert(usbTok2.valid() && usbTok2.sessionGen == 4ULL);
    assert(h.usbHandlePacket(usbTok2, 480u, 0.80f));
    const uint32_t clearsBeforeBtExit = h.clearMicBufferCalls;
    const uint32_t resetsBeforeBtExit = h.resetDropoutStatsCalls;

    // Stale BT packet rejected and delayed BT teardown leaves USB completely intact
    assert(!h.btHandlePacket(btTok, 320u, 0.11f));
    assert(!h.btTeardown(btTok, /*expected=*/true));
    assert(h.clearMicBufferCalls == clearsBeforeBtExit);
    assert(h.resetDropoutStatsCalls == resetsBeforeBtExit);
    assert(h.micBufferSamples == 480u);
    assert(h.micLevel.load() > 0.7f);
    assert(!h.telemetrySuppressed);
    assert(h.sessionTelemetryActive && h.sessionTelemetryGen == usbTok2.sessionGen);

    // Direct generation-bound finishTelemetrySession check: stale gens cannot close gen=4
    h.finishTelemetrySession(ActiveTransport::Usb, true, usbTok.sessionGen);
    h.finishTelemetrySession(ActiveTransport::WifiMic, true, wifiGen);
    h.finishTelemetrySession(ActiveTransport::Bluetooth, true, btTok.sessionGen);
    assert(h.sessionTelemetryActive && h.sessionTelemetryGen == usbTok2.sessionGen);
    assert(h.finishedSessions.empty());

    // Current owner (USB gen=4) finishes its own session cleanly
    assert(h.usbTeardown(usbTok2, /*expected=*/true));
    assert(!h.sessionTelemetryActive);
    assert(h.finishedSessions.size() == 1u);
    assert(h.finishedSessions[0].transport == ActiveTransport::Usb);
    assert(h.finishedSessions[0].sessionGen == 4ULL);
    assert(h.finishedSessions[0].expectedDisconnect);

    std::printf("[PASS] Rapid manual switches guard delayed USB/Wi-Fi/BT teardown and telemetry\n");
}

void testCancelledUsbFirstPacketAndBtConnectWindows() {
    OwnershipEngineHarness h;

    // Scenario A: USB was waiting on first packet, user switches to Wi-Fi and Wi-Fi starts streaming
    h.mode.store(ModePref::Wifi);
    assert(h.wifiProcessDecryptedUplink(/*wantDuplex=*/true, 320u, 0.55f));
    const uint64_t wifiGen = h.ownership.sessionGen();
    const uint32_t clearsBeforeUsbCancel = h.clearMicBufferCalls;
    const uint32_t resetsBeforeUsbCancel = h.resetDropoutStatsCalls;

    // Cancelled USB first-packet read attempts to claim -> must abort cleanly without touching Wi-Fi
    const TransportOwnershipToken cancelledUsb = h.usbClaimAndPreemptWifi();
    assert(!cancelledUsb.valid());
    assert(h.ownership.activeTransport() == ActiveTransport::WifiDuplex);
    assert(h.ownership.sessionGen() == wifiGen);
    assert(h.wifiConnected.load());
    assert(h.clearMicBufferCalls == clearsBeforeUsbCancel);
    assert(h.resetDropoutStatsCalls == resetsBeforeUsbCancel);
    assert(h.micBufferSamples == 320u);
    assert(h.micLevel.load() > 0.5f);
    assert(h.sessionTelemetryActive && h.sessionTelemetryGen == wifiGen);

    // Scenario B: Bluetooth connect finishes right after user switched mode to Usb and USB is streaming
    h.mode.store(ModePref::Usb);
    const TransportOwnershipToken usbTok = h.usbClaimAndPreemptWifi();
    assert(usbTok.valid());
    assert(h.usbHandlePacket(usbTok, 480u, 0.65f));
    const uint32_t clearsBeforeBtCancel = h.clearMicBufferCalls;
    const uint32_t resetsBeforeBtCancel = h.resetDropoutStatsCalls;

    const TransportOwnershipToken cancelledBt = h.btClaimAfterConnect();
    assert(!cancelledBt.valid());
    assert(!h.btConnected.load());
    assert(h.ownership.isOwnedBy(usbTok));
    assert(h.clearMicBufferCalls == clearsBeforeBtCancel);
    assert(h.resetDropoutStatsCalls == resetsBeforeBtCancel);
    assert(h.micBufferSamples == 480u);
    assert(h.micLevel.load() > 0.6f);
    assert(h.sessionTelemetryActive && h.sessionTelemetryGen == usbTok.sessionGen);

    std::printf("[PASS] Cancelled USB first-packet read and BT connect window leave active stream untouched\n");
}

void testWifiSubTransportUpdatePreservesGeneration() {
    OwnershipEngineHarness h;
    h.mode.store(ModePref::Wifi);

    assert(h.wifiProcessDecryptedUplink(/*wantDuplex=*/true, 320u, 0.40f));
    const uint64_t gen = h.ownership.sessionGen();
    auto owner = h.ownership.current();
    assert(!h.ownership.updateTransportPreservingGen(owner, ActiveTransport::Usb));
    assert(!h.ownership.updateTransportPreservingGen(owner, ActiveTransport::Bluetooth));
    assert(h.ownership.isOwnedBy(owner));
    assert(h.ownership.activeTransport() == ActiveTransport::WifiDuplex);

    // Switch to WifiMic mode: sub-transport updates in-place preserving sessionGen
    h.mode.store(ModePref::WifiMic);
    assert(h.wifiProcessDecryptedUplink(/*wantDuplex=*/false, 320u, 0.42f));
    assert(h.ownership.activeTransport() == ActiveTransport::WifiMic);
    assert(h.ownership.sessionGen() == gen);
    assert(h.sessionTelemetryActive && h.sessionTelemetryGen == gen);

    // Release via disconnectWifi() matches the updated WifiMic token with the same generation
    assert(h.disconnectWifi(true));
    assert(h.ownership.activeTransport() == ActiveTransport::None);
    assert(h.ownership.sessionGen() == gen);
    assert(!h.sessionTelemetryActive);
    assert(h.finishedSessions.size() == 1u);
    assert(h.finishedSessions[0].transport == ActiveTransport::WifiMic);
    assert(h.finishedSessions[0].sessionGen == gen);

    std::printf("[PASS] Wi-Fi duplex <-> mic-only sub-transport update preserves generation\n");
}

void testConcurrentModeSwitchAndPreemptionStress() {
    OwnershipEngineHarness h;
    h.running.store(true);
    h.paused.store(false);
    h.mode.store(ModePref::Auto);

    std::atomic<bool> stopStress{false};
    std::atomic<uint64_t> maxSeenGen{0ULL};

    auto recordGen = [&](uint64_t g) {
        uint64_t prev = maxSeenGen.load(std::memory_order_relaxed);
        while (g > prev && !maxSeenGen.compare_exchange_weak(prev, g, std::memory_order_relaxed)) {
        }
    };

    std::thread uiThread([&]() {
        const ModePref modes[] = {ModePref::Auto, ModePref::Usb, ModePref::Wifi, ModePref::WifiMic,
                                  ModePref::Bluetooth};
        for (int i = 0; i < 400; ++i) {
            h.mode.store(modes[i % 5], std::memory_order_release);
            if ((i % 25) == 0) {
                h.paused.store(true, std::memory_order_release);
                std::this_thread::yield();
                h.paused.store(false, std::memory_order_release);
            }
            if ((i % 7) == 0) {
                h.wifiSessionActive.store(true, std::memory_order_release);
            }
            std::this_thread::yield();
        }
        stopStress.store(true, std::memory_order_release);
    });

    std::thread usbThread([&]() {
        while (!stopStress.load(std::memory_order_acquire)) {
            TransportOwnershipToken tok = h.usbClaimAndPreemptWifi();
            if (tok.valid()) {
                recordGen(tok.sessionGen);
                for (int p = 0; p < 5; ++p) {
                    if (!h.usbHandlePacket(tok, 480u, 0.5f)) break;
                    std::this_thread::yield();
                }
                h.usbTeardown(tok, true);
            }
            std::this_thread::yield();
        }
    });

    std::thread wifiThread([&]() {
        while (!stopStress.load(std::memory_order_acquire)) {
            h.wifiSessionActive.store(true, std::memory_order_release);
            const bool duplex = (h.mode.load(std::memory_order_acquire) != ModePref::WifiMic);
            if (h.wifiProcessDecryptedUplink(duplex, 320u, 0.4f)) {
                recordGen(h.ownership.sessionGen());
            }
            if (!nomi::isWifiAllowed(h.mode.load(std::memory_order_acquire), h.isUsbOwned())) {
                h.disconnectWifi(true);
            }
            std::this_thread::yield();
        }
        h.disconnectWifi(true);
    });

    std::thread btThread([&]() {
        while (!stopStress.load(std::memory_order_acquire)) {
            TransportOwnershipToken tok = h.btClaimAfterConnect();
            if (tok.valid()) {
                recordGen(tok.sessionGen);
                for (int p = 0; p < 5; ++p) {
                    if (!h.btHandlePacket(tok, 320u, 0.3f)) break;
                    std::this_thread::yield();
                }
                h.btTeardown(tok, true);
            }
            std::this_thread::yield();
        }
    });

    uiThread.join();
    usbThread.join();
    wifiThread.join();
    btThread.join();

    assert(h.clearCallsByNonOwner == 0u);
    assert(h.ownership.activeTransport() == ActiveTransport::None);
    assert(h.ownership.sessionGen() >= maxSeenGen.load());
    assert(!h.sessionTelemetryActive);

    std::printf("[PASS] Concurrent mode-switch & preemption stress (maxGen=%llu, nonOwnerClears=%u)\n",
                static_cast<unsigned long long>(h.ownership.sessionGen()), h.clearCallsByNonOwner);
}

} // namespace

int main() {
    testAtomicClaimModePauseAndMonotonicGeneration();
    testAutoModeUsbPreemptionOverActiveWifiAcrossPresets();
    testRapidManualSwitchesGuardDelayedTeardown();
    testCancelledUsbFirstPacketAndBtConnectWindows();
    testWifiSubTransportUpdatePreservesGeneration();
    testConcurrentModeSwitchAndPreemptionStress();
    std::printf("ALL TRANSPORT OWNERSHIP TESTS PASSED\n");
    return 0;
}
