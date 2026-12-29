// Microbenchmark comparing legacy per-packet Wi-Fi uplink IP filtering & peer check
// (inet_ntop + cfgMtx_ + std::string copy + statusMtx_) against the lock-free atomic IPv4 path.
// Build & run on Linux:
//   g++ -std=c++20 -O2 -Wall -Wextra -Werror -pthread pc-companion-native/tests/wifi_peer_hotpath_benchmark.cpp -o /tmp/wifi_peer_hotpath_benchmark && /tmp/wifi_peer_hotpath_benchmark

#include "../src/config.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <new>
#include <string>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#endif

namespace {

std::atomic<bool> gTrackAllocs{false};
std::atomic<uint64_t> gAllocCount{0};

} // namespace

void* operator new(std::size_t size) {
    if (gTrackAllocs.load(std::memory_order_relaxed)) {
        gAllocCount.fetch_add(1, std::memory_order_relaxed);
    }
    if (size == 0) size = 1;
    void* ptr = std::malloc(size);
    if (!ptr) throw std::bad_alloc();
    return ptr;
}

void operator delete(void* ptr) noexcept {
    std::free(ptr);
}

void operator delete(void* ptr, std::size_t) noexcept {
    std::free(ptr);
}

namespace {

struct LegacyHotPath {
    std::mutex cfgMtx_;
    std::string wifiManualIp_ = "192.168.100.123";

    std::mutex statusMtx_;
    std::string wifiPeerIp_ = "192.168.100.123";
    std::string lastWatchIp_ = "192.168.100.123";

    uint64_t lockAcquisitions = 0;

    void setWifiPeer(const std::string& ip) {
        if (ip.empty()) return;
        std::lock_guard<std::mutex> lk(statusMtx_);
        ++lockAcquisitions;
        if (wifiPeerIp_ != ip) {
            wifiPeerIp_ = ip;
            lastWatchIp_ = ip;
        }
    }

    bool processPacket(const sockaddr_in& from) {
        char ipBuf[64]{};
        inet_ntop(AF_INET, &from.sin_addr, ipBuf, sizeof(ipBuf));

        std::string manualIp;
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            ++lockAcquisitions;
            manualIp = wifiManualIp_;
        }
        if (!manualIp.empty() && manualIp != ipBuf) {
            return false;
        }

        setWifiPeer(ipBuf);
        return true;
    }
};

struct AtomicHotPath {
    std::atomic<uint32_t> wifiManualAddr_{0};
    std::atomic<uint32_t> wifiPeerAddr_{0};
    std::atomic<uint32_t> pendingSavePeerAddr_{0};

    std::mutex statusMtx_;
    std::string wifiPeerIp_;
    std::string lastWatchIp_;

    uint64_t lockAcquisitions = 0;

    void init(const std::string& ip) {
        uint32_t addr = nomi::parseManualIpv4Addr(ip);
        wifiManualAddr_.store(addr, std::memory_order_release);
        wifiPeerAddr_.store(addr, std::memory_order_release);
        wifiPeerIp_ = ip;
        lastWatchIp_ = ip;
    }

    void setWifiPeer(uint32_t peerAddr) {
        if (peerAddr == 0u || peerAddr == static_cast<uint32_t>(INADDR_NONE)) return;
        if (wifiPeerAddr_.load(std::memory_order_acquire) == peerAddr) return;

        char ipBuf[INET_ADDRSTRLEN]{};
        if (!nomi::formatIpv4Addr(peerAddr, ipBuf, sizeof(ipBuf))) return;

        bool isNew = false;
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            ++lockAcquisitions;
            if (wifiPeerAddr_.load(std::memory_order_relaxed) != peerAddr) {
                wifiPeerAddr_.store(peerAddr, std::memory_order_release);
                wifiPeerIp_ = ipBuf;
                lastWatchIp_ = ipBuf;
                isNew = true;
            }
        }
        if (isNew) {
            pendingSavePeerAddr_.store(peerAddr, std::memory_order_release);
        }
    }

    bool processPacket(const sockaddr_in& from) {
        uint32_t peerAddr = static_cast<uint32_t>(from.sin_addr.s_addr);
        uint32_t manualAddr = wifiManualAddr_.load(std::memory_order_acquire);
        if (!nomi::matchesManualIpv4Addr(manualAddr, peerAddr)) {
            return false;
        }
        if (wifiPeerAddr_.load(std::memory_order_acquire) != peerAddr) {
            setWifiPeer(peerAddr);
        }
        return true;
    }
};

} // namespace

int main() {
#ifdef _WIN32
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif

    constexpr uint64_t kIterations = 2000000;
    sockaddr_in from{};
    from.sin_family = AF_INET;
    assert(inet_pton(AF_INET, "192.168.100.123", &from.sin_addr) == 1);

    // Measure legacy path
    LegacyHotPath legacy;
    gAllocCount.store(0, std::memory_order_relaxed);
    gTrackAllocs.store(true, std::memory_order_release);
    auto t0 = std::chrono::steady_clock::now();
    uint64_t legacyAccepted = 0;
    for (uint64_t i = 0; i < kIterations; ++i) {
        if (legacy.processPacket(from)) {
            ++legacyAccepted;
        }
    }
    auto t1 = std::chrono::steady_clock::now();
    gTrackAllocs.store(false, std::memory_order_release);
    uint64_t legacyAllocs = gAllocCount.load(std::memory_order_relaxed);
    double legacyNs = std::chrono::duration<double, std::nano>(t1 - t0).count();

    // Measure atomic lock-free path
    AtomicHotPath atomicPath;
    atomicPath.init("192.168.100.123");
    gAllocCount.store(0, std::memory_order_relaxed);
    gTrackAllocs.store(true, std::memory_order_release);
    auto t2 = std::chrono::steady_clock::now();
    uint64_t atomicAccepted = 0;
    for (uint64_t i = 0; i < kIterations; ++i) {
        if (atomicPath.processPacket(from)) {
            ++atomicAccepted;
        }
    }
    auto t3 = std::chrono::steady_clock::now();
    gTrackAllocs.store(false, std::memory_order_release);
    uint64_t atomicAllocs = gAllocCount.load(std::memory_order_relaxed);
    double atomicNs = std::chrono::duration<double, std::nano>(t3 - t2).count();

    assert(legacyAccepted == kIterations);
    assert(atomicAccepted == kIterations);
    assert(legacy.lockAcquisitions == 2 * kIterations);
    assert(atomicPath.lockAcquisitions == 0);
    assert(atomicAllocs == 0);

    double legacyPerPkt = legacyNs / static_cast<double>(kIterations);
    double atomicPerPkt = atomicNs / static_cast<double>(kIterations);
    double speedup = legacyNs / (atomicNs > 0.0 ? atomicNs : 1.0);

    std::printf("Wi-Fi Uplink Steady-State Hot-Path Benchmark (%llu packets)\n",
                static_cast<unsigned long long>(kIterations));
    std::printf("  Legacy (inet_ntop + 2 mutexes + string): %.2f ns/pkt | locks=%llu | allocs=%llu\n", legacyPerPkt,
                static_cast<unsigned long long>(legacy.lockAcquisitions),
                static_cast<unsigned long long>(legacyAllocs));
    std::printf("  Atomic (lock-free uint32_t compare)    : %.2f ns/pkt | locks=%llu | allocs=%llu\n", atomicPerPkt,
                static_cast<unsigned long long>(atomicPath.lockAcquisitions),
                static_cast<unsigned long long>(atomicAllocs));
    std::printf("  Speedup: %.1fx\n", speedup);

#ifdef _WIN32
    WSACleanup();
#endif
    return 0;
}
