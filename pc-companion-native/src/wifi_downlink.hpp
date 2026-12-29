#pragma once

#include "protocol.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#endif

namespace nomi {

static constexpr float kWifiDownlinkRmsThreshold = 0.0045f;
static constexpr uint64_t kWifiDownlinkMeterDecayMs = 220ULL;
static constexpr uint64_t kWifiDownlinkHeartbeatIntervalMs = 350ULL;

enum class WifiDownlinkFrameKind : uint8_t {
    Audio = 0,
    HeartbeatCheck = 1,
};

struct WifiDownlinkFrame {
    static constexpr size_t kPcmSamples = 320;
    static constexpr size_t kPcmBytes = kPcmSamples * sizeof(int16_t);

    int16_t pcm[kPcmSamples]{};
    WifiDownlinkFrameKind kind = WifiDownlinkFrameKind::HeartbeatCheck;
    float rms = 0.0f;
    uint64_t timestampMs = 0;
};

/**
 * Fixed-capacity, zero-allocation, lock-free SPSC downlink frame queue.
 * Capacity must be a power of two (default 16 frames = 320 ms max at 50 Hz).
 * On overflow, the oldest unread frame is dropped so downlink latency stays bounded.
 * Uses an atomic slot-index ring with exclusive slot ownership so producer writes and
 * consumer copies have a strict happens-before relationship with zero data races.
 */
template <size_t Capacity = 16> class WifiDownlinkQueue {
    static_assert(Capacity >= 2 && (Capacity & (Capacity - 1)) == 0 && Capacity <= 240,
                  "WifiDownlinkQueue capacity must be a power of two in [2, 240]");

public:
    static constexpr size_t kCap = Capacity;
    static constexpr size_t kRingSlots = Capacity * 2;
    static constexpr size_t kRingMask = kRingSlots - 1;
    // Capacity queued + 1 producer write + 1 consumer read + 1 concurrent clear + 1 spare
    static constexpr size_t kPoolSlots = Capacity + 4;

    void push(const WifiDownlinkFrame& frame) {
        const uint64_t w = writeIdx_.load(std::memory_order_relaxed);
        uint64_t r = readIdx_.load(std::memory_order_acquire);

        if (w >= r && (w - r) >= kCap) {
            const uint8_t oldSlot = ring_[static_cast<size_t>(r & kRingMask)].load(std::memory_order_acquire);
            if (readIdx_.compare_exchange_strong(r, r + 1, std::memory_order_acq_rel, std::memory_order_acquire)) {
                slotInUse_[oldSlot].store(false, std::memory_order_release);
                overflowDrops_.fetch_add(1, std::memory_order_relaxed);
            }
        }

        const uint8_t slot = acquireFreeSlot();
        slots_[slot] = frame;
        ring_[static_cast<size_t>(w & kRingMask)].store(slot, std::memory_order_release);
        writeIdx_.store(w + 1, std::memory_order_release);
    }

    bool pop(WifiDownlinkFrame& out) {
        while (true) {
            uint64_t r = readIdx_.load(std::memory_order_acquire);
            const uint64_t w = writeIdx_.load(std::memory_order_acquire);
            if (r >= w) {
                return false;
            }
            const uint8_t slot = ring_[static_cast<size_t>(r & kRingMask)].load(std::memory_order_acquire);
            if (readIdx_.compare_exchange_strong(r, r + 1, std::memory_order_acq_rel, std::memory_order_acquire)) {
                out = slots_[slot];
                slotInUse_[slot].store(false, std::memory_order_release);
                return true;
            }
        }
    }

    void clear() {
        while (true) {
            uint64_t r = readIdx_.load(std::memory_order_acquire);
            const uint64_t w = writeIdx_.load(std::memory_order_acquire);
            if (r >= w) {
                break;
            }
            const uint8_t slot = ring_[static_cast<size_t>(r & kRingMask)].load(std::memory_order_acquire);
            if (readIdx_.compare_exchange_strong(r, r + 1, std::memory_order_acq_rel, std::memory_order_acquire)) {
                slotInUse_[slot].store(false, std::memory_order_release);
            }
        }
    }

    size_t size() const {
        const uint64_t r = readIdx_.load(std::memory_order_acquire);
        const uint64_t w = writeIdx_.load(std::memory_order_acquire);
        return (w > r) ? static_cast<size_t>(w - r) : 0;
    }

    bool empty() const { return size() == 0; }

    uint32_t overflowDrops() const { return overflowDrops_.load(std::memory_order_relaxed); }

private:
    uint8_t acquireFreeSlot() {
        while (true) {
            for (size_t i = 0; i < kPoolSlots; ++i) {
                const size_t idx = (allocCursor_ + i) % kPoolSlots;
                if (!slotInUse_[idx].load(std::memory_order_acquire)) {
                    slotInUse_[idx].store(true, std::memory_order_relaxed);
                    allocCursor_ = (idx + 1) % kPoolSlots;
                    return static_cast<uint8_t>(idx);
                }
            }
        }
    }

    WifiDownlinkFrame slots_[kPoolSlots]{};
    std::atomic<bool> slotInUse_[kPoolSlots]{};
    std::atomic<uint8_t> ring_[kRingSlots]{};
    size_t allocCursor_ = 0;
    std::atomic<uint64_t> writeIdx_{0};
    std::atomic<uint64_t> readIdx_{0};
    std::atomic<uint32_t> overflowDrops_{0};
};

inline uint32_t parseIpv4NetworkOrder(const std::string& ip) {
    if (ip.empty()) return 0;
    in_addr addr{};
    if (inet_pton(AF_INET, ip.c_str(), &addr) != 1) {
        return 0;
    }
    uint32_t netOrder = 0;
    static_assert(sizeof(addr) >= sizeof(netOrder), "in_addr must hold 32-bit IPv4 address");
    std::memcpy(&netOrder, &addr, sizeof(netOrder));
    return netOrder;
}

inline bool fillIpv4Sockaddr(uint32_t ipv4NetOrder, uint16_t port, sockaddr_in& dstOut) {
    if (ipv4NetOrder == 0u || ipv4NetOrder == static_cast<uint32_t>(INADDR_NONE)) return false;
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);
    std::memcpy(&dst.sin_addr, &ipv4NetOrder, sizeof(ipv4NetOrder));
    dstOut = dst;
    return true;
}

/**
 * Lock-free cached IPv4 peer address in network byte order (0 = unset/invalid).
 */
class AtomicIpv4Peer {
public:
    bool updateFromString(const std::string& ip) {
        const uint32_t parsed = parseIpv4NetworkOrder(ip);
        ipv4Net_.store(parsed, std::memory_order_release);
        return parsed != 0;
    }

    void clear() { ipv4Net_.store(0, std::memory_order_release); }

    uint32_t load() const { return ipv4Net_.load(std::memory_order_acquire); }

    bool fillSockaddr(uint16_t port, sockaddr_in& dstOut) const {
        return fillIpv4Sockaddr(ipv4Net_.load(std::memory_order_acquire), port, dstOut);
    }

private:
    std::atomic<uint32_t> ipv4Net_{0};
};

/**
 * Enforces the 0.0045 RMS threshold, 220 ms speaker meter decay, and 350 ms heartbeat
 * cadence on a dequeued Wi-Fi downlink frame.
 */
template <typename SendFn>
inline void processWifiDownlinkFrame(const WifiDownlinkFrame& frame, std::atomic<uint64_t>& lastDownlinkActiveMs,
                                     std::atomic<uint64_t>& lastDownlinkSentMs, std::atomic<float>& spkLevel,
                                     SendFn&& sendPacket) {
    const uint64_t now = frame.timestampMs;
    if (frame.kind == WifiDownlinkFrameKind::Audio && frame.rms > kWifiDownlinkRmsThreshold) {
        sendPacket(TYPE_SPK_AUDIO, static_cast<uint8_t>(0), reinterpret_cast<const uint8_t*>(frame.pcm),
                   WifiDownlinkFrame::kPcmBytes);
        lastDownlinkActiveMs.store(now, std::memory_order_relaxed);
        lastDownlinkSentMs.store(now, std::memory_order_relaxed);
        spkLevel.store(std::min(1.0f, frame.rms * 4.2f), std::memory_order_relaxed);
    } else {
        const uint64_t lastActive = lastDownlinkActiveMs.load(std::memory_order_relaxed);
        if (now >= lastActive && (now - lastActive) > kWifiDownlinkMeterDecayMs) {
            spkLevel.store(0.0f, std::memory_order_relaxed);
        }
        const uint64_t lastSent = lastDownlinkSentMs.load(std::memory_order_relaxed);
        if (now >= lastSent && (now - lastSent) >= kWifiDownlinkHeartbeatIntervalMs) {
            lastDownlinkSentMs.store(now, std::memory_order_relaxed);
            sendPacket(TYPE_HEARTBEAT, static_cast<uint8_t>(0), nullptr, 0);
        }
    }
}

} // namespace nomi
