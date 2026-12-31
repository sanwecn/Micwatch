#pragma once

#include "idle_wait_policy.hpp"
#include "protocol.hpp"

#include <atomic>
#include <cstdint>

namespace nomi {

struct TransportOwnershipToken {
    ActiveTransport transport = ActiveTransport::None;
    uint64_t sessionGen = 0ULL;

    constexpr bool valid() const noexcept { return transport != ActiveTransport::None && sessionGen != 0ULL; }

    constexpr bool operator==(const TransportOwnershipToken& other) const noexcept = default;
    constexpr bool operator!=(const TransportOwnershipToken& other) const noexcept = default;
};

inline constexpr uint64_t kTransportOwnershipKindMask = 0xFULL;
inline constexpr unsigned kTransportOwnershipGenShift = 4u;
inline constexpr uint64_t kTransportOwnershipMaxGen = (UINT64_MAX >> kTransportOwnershipGenShift);

inline constexpr bool isWifiTransport(ActiveTransport transport) noexcept {
    return transport == ActiveTransport::WifiDuplex || transport == ActiveTransport::WifiMic;
}

inline constexpr bool isTransportAllowedForMode(ActiveTransport desired, ModePref mode,
                                                bool usbCurrentlyActive) noexcept {
    switch (desired) {
    case ActiveTransport::Usb:
        return isUsbAllowed(mode);
    case ActiveTransport::WifiDuplex:
    case ActiveTransport::WifiMic:
        return isWifiAllowed(mode, usbCurrentlyActive);
    case ActiveTransport::Bluetooth:
        return mode == ModePref::Bluetooth;
    case ActiveTransport::None:
    default:
        return false;
    }
}

inline constexpr uint64_t packTransportOwnership(ActiveTransport transport, uint64_t sessionGen) noexcept {
    const uint64_t kindBits = static_cast<uint64_t>(static_cast<uint8_t>(transport)) & kTransportOwnershipKindMask;
    return (sessionGen << kTransportOwnershipGenShift) | kindBits;
}

inline constexpr uint64_t packTransportOwnership(TransportOwnershipToken token) noexcept {
    return packTransportOwnership(token.transport, token.sessionGen);
}

inline constexpr ActiveTransport unpackTransportOwnershipKind(uint64_t raw) noexcept {
    const uint64_t kindBits = raw & kTransportOwnershipKindMask;
    switch (kindBits) {
    case static_cast<uint64_t>(ActiveTransport::Usb):
        return ActiveTransport::Usb;
    case static_cast<uint64_t>(ActiveTransport::WifiDuplex):
        return ActiveTransport::WifiDuplex;
    case static_cast<uint64_t>(ActiveTransport::WifiMic):
        return ActiveTransport::WifiMic;
    case static_cast<uint64_t>(ActiveTransport::Bluetooth):
        return ActiveTransport::Bluetooth;
    case static_cast<uint64_t>(ActiveTransport::None):
    default:
        return ActiveTransport::None;
    }
}

inline constexpr uint64_t unpackTransportOwnershipGen(uint64_t raw) noexcept {
    return raw >> kTransportOwnershipGenShift;
}

inline constexpr TransportOwnershipToken unpackTransportOwnership(uint64_t raw) noexcept {
    return TransportOwnershipToken{unpackTransportOwnershipKind(raw), unpackTransportOwnershipGen(raw)};
}

/**
 * Single lock-free atomic transport ownership state combining the active transport
 * and a strictly monotonic session generation counter.
 *
 * Bit layout of state_:
 *   bits [3:0]  : ActiveTransport (None, Usb, WifiDuplex, WifiMic, Bluetooth)
 *   bits [63:4] : monotonic transportSessionGen_ (starts at 0; first valid claim is 1)
 */
class TransportOwnership {
public:
    static_assert(std::atomic<uint64_t>::is_always_lock_free, "TransportOwnership requires lock-free 64-bit atomics");

    TransportOwnershipToken current() const noexcept {
        return unpackTransportOwnership(state_.load(std::memory_order_acquire));
    }

    ActiveTransport activeTransport() const noexcept {
        return unpackTransportOwnershipKind(state_.load(std::memory_order_acquire));
    }

    uint64_t sessionGen() const noexcept { return unpackTransportOwnershipGen(state_.load(std::memory_order_acquire)); }

    bool isOwnedBy(TransportOwnershipToken token) const noexcept {
        if (!token.valid()) return false;
        return state_.load(std::memory_order_acquire) == packTransportOwnership(token);
    }

    bool isOwnedByWifiGen(uint64_t sessionGen) const noexcept {
        if (sessionGen == 0ULL) return false;
        const TransportOwnershipToken cur = current();
        return isWifiTransport(cur.transport) && cur.sessionGen == sessionGen;
    }

    /**
     * Atomically verifies running_, !paused_, and mode_ allowance before advancing
     * transportSessionGen_ and claiming activeTransport_.
     *
     * Performs a post-CAS re-verification and rolls back its own token if a concurrent
     * mode switch, pause, or shutdown invalidated the claim during the CAS window.
     */
    TransportOwnershipToken claim(ActiveTransport desired, const std::atomic<bool>& running,
                                  const std::atomic<bool>& paused, const std::atomic<ModePref>& mode) noexcept {
        if (desired == ActiveTransport::None) {
            return TransportOwnershipToken{};
        }

        uint64_t cur = state_.load(std::memory_order_acquire);
        for (;;) {
            if (!running.load(std::memory_order_acquire) || paused.load(std::memory_order_acquire)) {
                return TransportOwnershipToken{};
            }
            const ModePref curMode = mode.load(std::memory_order_acquire);
            const ActiveTransport curTransport = unpackTransportOwnershipKind(cur);
            if (!isTransportAllowedForMode(desired, curMode, curTransport == ActiveTransport::Usb)) {
                return TransportOwnershipToken{};
            }

            const uint64_t curGen = unpackTransportOwnershipGen(cur);
            const uint64_t nextGen = (curGen < kTransportOwnershipMaxGen) ? (curGen + 1ULL) : 1ULL;
            const uint64_t next = packTransportOwnership(desired, nextGen);

            if (state_.compare_exchange_weak(cur, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
                const TransportOwnershipToken claimed{desired, nextGen};
                const bool stillAllowed =
                    running.load(std::memory_order_acquire) && !paused.load(std::memory_order_acquire) &&
                    isTransportAllowedForMode(desired, mode.load(std::memory_order_acquire), false);
                if (!stillAllowed) {
                    (void)release(claimed);
                    return TransportOwnershipToken{};
                }
                if (state_.load(std::memory_order_acquire) != next) {
                    return TransportOwnershipToken{};
                }
                return claimed;
            }
        }
    }

    /**
     * Atomically switches an active Wi-Fi token between WifiDuplex and WifiMic
     * while preserving the same monotonic sessionGen.
     */
    bool updateTransportPreservingGen(TransportOwnershipToken& token, ActiveTransport nextTransport) noexcept {
        if (!token.valid() || !isWifiTransport(token.transport) || !isWifiTransport(nextTransport)) {
            return false;
        }
        if (token.transport == nextTransport) {
            return isOwnedBy(token);
        }
        uint64_t expected = packTransportOwnership(token);
        const uint64_t desired = packTransportOwnership(nextTransport, token.sessionGen);
        if (state_.compare_exchange_strong(expected, desired, std::memory_order_acq_rel, std::memory_order_acquire)) {
            token.transport = nextTransport;
            return true;
        }
        return false;
    }

    /**
     * Releases ownership only if the current atomic state still matches token exactly.
     * Preserves the monotonic sessionGen counter in the released (None, sessionGen) state.
     */
    bool release(TransportOwnershipToken token) noexcept {
        if (!token.valid()) return false;
        uint64_t expected = packTransportOwnership(token);
        const uint64_t desired = packTransportOwnership(ActiveTransport::None, token.sessionGen);
        return state_.compare_exchange_strong(expected, desired, std::memory_order_acq_rel, std::memory_order_acquire);
    }

    /**
     * Releases Wi-Fi ownership (either WifiDuplex or WifiMic) only if the current atomic
     * state is still a Wi-Fi transport with the matching sessionGen.
     */
    bool releaseWifiSession(uint64_t sessionGen) noexcept {
        if (sessionGen == 0ULL) return false;
        uint64_t cur = state_.load(std::memory_order_acquire);
        for (;;) {
            const TransportOwnershipToken curToken = unpackTransportOwnership(cur);
            if (!isWifiTransport(curToken.transport) || curToken.sessionGen != sessionGen) {
                return false;
            }
            const uint64_t desired = packTransportOwnership(ActiveTransport::None, curToken.sessionGen);
            if (state_.compare_exchange_weak(cur, desired, std::memory_order_acq_rel, std::memory_order_acquire)) {
                return true;
            }
        }
    }

    /**
     * Verifies that token is still the active owner and permitted by running_/paused_/mode_.
     */
    bool isActive(TransportOwnershipToken token, const std::atomic<bool>& running, const std::atomic<bool>& paused,
                  const std::atomic<ModePref>& mode) const noexcept {
        if (!token.valid()) return false;
        if (!running.load(std::memory_order_acquire) || paused.load(std::memory_order_acquire)) {
            return false;
        }
        if (!isTransportAllowedForMode(token.transport, mode.load(std::memory_order_acquire), false)) {
            return false;
        }
        return isOwnedBy(token);
    }

private:
    std::atomic<uint64_t> state_{0ULL};
};

} // namespace nomi
