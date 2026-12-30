// Unit test & latency harness for non-blocking cancellable RFCOMM connect and bounded SDP-miss fallback.
// Build & run on Linux:
//   g++ -std=c++20 -O2 -Wall -Wextra -pthread pc-companion-native/tests/bt_connect_cancel_test.cpp -o /tmp/bt_connect_cancel_test && /tmp/bt_connect_cancel_test
// Build on Windows (MinGW):
//   x86_64-w64-mingw32-g++-posix -std=c++20 -O2 -Wall -Wextra pc-companion-native/tests/bt_connect_cancel_test.cpp -o /tmp/bt_connect_cancel_test.exe -lws2_32

#include "socket_test_utils.hpp"

#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace {

enum class ModePref { Auto, Usb, Wifi, WifiMic, Bluetooth };

// Harness mirroring NomiEngine's btSock_ publication, non-blocking select() connect,
// atomic socket close, cached channel, and bounded SDP-miss fallback logic.
class BtConnectHarness {
public:
    static constexpr uint64_t kPerChannelTimeoutMs = 1500ULL;
    static constexpr uint64_t kFallbackBudgetMs = 4000ULL;
    static constexpr uint64_t kSelectSliceMs = 100ULL;
    static constexpr int kFallbackMaxChannel = 12;

    std::atomic<bool> running{false};
    std::atomic<ModePref> mode{ModePref::Bluetooth};
    std::atomic<nomi::TransportSocket> btSock{nomi::kInvalidTransportSocket};
    std::atomic<uint64_t> btAddrAtomic{0};
    std::atomic<uint32_t> btTargetSeq{0};
    std::atomic<int> closeCount{0};
    std::atomic<int> socketCreateCount{0};

    std::mutex cfgMtx;
    uint64_t btAddr = 0;
    int btCachedChannel = 0;

    std::function<int(uint64_t)> sdpResolver;
    std::function<nomi::TransportSocket(int port, uint64_t timeoutMs, bool& immediateConnect, bool& simulatedStall)>
        socketOpener;
    std::vector<int> probedChannels;
    std::mutex probeMtx;
    std::vector<nomi::TransportSocket> peerSockets;
    std::mutex peerMtx;

    ~BtConnectHarness() {
        std::lock_guard<std::mutex> lk(peerMtx);
        for (nomi::TransportSocket p : peerSockets) {
            if (p != nomi::kInvalidTransportSocket) nomi::transportCloseSocket(p);
        }
        peerSockets.clear();
    }

    nomi::TransportSocket makeBlockingSelectSocket() {
#ifdef _WIN32
        nomi::TransportSocket srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (srv == nomi::kInvalidTransportSocket) return nomi::kInvalidTransportSocket;
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        if (bind(srv, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || listen(srv, 1) != 0) {
            nomi::transportCloseSocket(srv);
            return nomi::kInvalidTransportSocket;
        }
        int len = sizeof(addr);
        getsockname(srv, reinterpret_cast<sockaddr*>(&addr), &len);
        nomi::TransportSocket cli = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (cli == nomi::kInvalidTransportSocket ||
            connect(cli, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
            if (cli != nomi::kInvalidTransportSocket) nomi::transportCloseSocket(cli);
            nomi::transportCloseSocket(srv);
            return nomi::kInvalidTransportSocket;
        }
        nomi::TransportSocket peer = accept(srv, nullptr, nullptr);
        nomi::transportCloseSocket(srv);
        if (peer == nomi::kInvalidTransportSocket) {
            nomi::transportCloseSocket(cli);
            return nomi::kInvalidTransportSocket;
        }
        {
            std::lock_guard<std::mutex> lk(peerMtx);
            peerSockets.push_back(peer);
        }
        return cli;
#else
        int sv[2] = {-1, -1};
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) return nomi::kInvalidTransportSocket;
        {
            std::lock_guard<std::mutex> lk(peerMtx);
            peerSockets.push_back(sv[1]);
        }
        return sv[0];
#endif
    }

    void closeSocketAtomic(std::atomic<nomi::TransportSocket>& s) {
        nomi::TransportSocket cur = s.exchange(nomi::kInvalidTransportSocket);
        if (cur != nomi::kInvalidTransportSocket) {
            closeCount.fetch_add(1, std::memory_order_relaxed);
            nomi::transportCloseSocket(cur);
        }
    }

    void setBluetoothTarget(uint64_t addr) {
        {
            std::lock_guard<std::mutex> lk(cfgMtx);
            btAddr = addr;
            btCachedChannel = 0;
            btAddrAtomic.store(addr, std::memory_order_release);
            btTargetSeq.fetch_add(1, std::memory_order_acq_rel);
        }
        closeSocketAtomic(btSock);
    }

    void setMode(ModePref m) {
        mode.store(m, std::memory_order_release);
        if (m != ModePref::Bluetooth) {
            closeSocketAtomic(btSock);
        }
    }

    void stop() {
        running.store(false, std::memory_order_release);
        closeSocketAtomic(btSock);
    }

    bool isBtConnectCancelled(uint64_t expectedAddr, uint32_t expectedSeq, nomi::TransportSocket expectedSock) const {
        if (!running.load(std::memory_order_acquire)) return true;
        if (mode.load(std::memory_order_acquire) != ModePref::Bluetooth) return true;
        if (btAddrAtomic.load(std::memory_order_acquire) != expectedAddr) return true;
        if (btTargetSeq.load(std::memory_order_acquire) != expectedSeq) return true;
        if (expectedSock != nomi::kInvalidTransportSocket && btSock.load(std::memory_order_acquire) != expectedSock)
            return true;
        return false;
    }

    // Real non-blocking select() connect over an OS socket (loopback pipe/socketpair or TCP).
    nomi::TransportSocket connectNonBlockingCancellable(uint64_t addr, uint32_t targetSeq, int port,
                                                        uint64_t timeoutMs) {
        if (timeoutMs == 0 || isBtConnectCancelled(addr, targetSeq, nomi::kInvalidTransportSocket)) {
            return nomi::kInvalidTransportSocket;
        }

        {
            std::lock_guard<std::mutex> lk(probeMtx);
            probedChannels.push_back(port);
        }

        closeSocketAtomic(btSock);
        bool immediateConnect = false;
        bool simulatedStall = false;
        nomi::TransportSocket s = socketOpener(port, timeoutMs, immediateConnect, simulatedStall);
        if (s == nomi::kInvalidTransportSocket) return nomi::kInvalidTransportSocket;
        socketCreateCount.fetch_add(1, std::memory_order_relaxed);

        // Publish before connect() so stop()/setMode()/setBluetoothTarget() can cancel immediately.
        btSock.store(s, std::memory_order_release);
        if (isBtConnectCancelled(addr, targetSeq, s)) {
            closeSocketAtomic(btSock);
            return nomi::kInvalidTransportSocket;
        }

        if (!nomi::transportSetNonBlocking(s, true)) {
            closeSocketAtomic(btSock);
            return nomi::kInvalidTransportSocket;
        }

        bool connected = immediateConnect;
        if (!connected && simulatedStall) {
            const uint64_t deadline = nomi::transportSteadyNowMs() + timeoutMs;
            while (!isBtConnectCancelled(addr, targetSeq, s)) {
                const uint64_t now = nomi::transportSteadyNowMs();
                if (now >= deadline) break;
                const uint64_t remMs = deadline - now;
                const uint64_t sliceMs = (remMs < kSelectSliceMs) ? remMs : kSelectSliceMs;

                fd_set rfds;
                fd_set efds;
                FD_ZERO(&rfds);
                FD_ZERO(&efds);
                FD_SET(s, &rfds);
                FD_SET(s, &efds);

                timeval tv{};
                tv.tv_sec = static_cast<long>(sliceMs / 1000ULL);
                tv.tv_usec = static_cast<long>((sliceMs % 1000ULL) * 1000ULL);

                int sel = select(static_cast<int>(s) + 1, &rfds, nullptr, &efds, &tv);
                if (isBtConnectCancelled(addr, targetSeq, s)) break;
                if (sel < 0) break;
                if (sel == 0) continue;
                break;
            }
        }

        if (!connected || isBtConnectCancelled(addr, targetSeq, s)) {
            closeSocketAtomic(btSock);
            return nomi::kInvalidTransportSocket;
        }

        if (!nomi::transportSetNonBlocking(s, false)) {
            closeSocketAtomic(btSock);
            return nomi::kInvalidTransportSocket;
        }

        if (isBtConnectCancelled(addr, targetSeq, s)) {
            closeSocketAtomic(btSock);
            return nomi::kInvalidTransportSocket;
        }

        return s;
    }

    // Mirrors one connect cycle of btStreamLoop().
    int runConnectCycle(int& consecutiveSdpMisses) {
        uint64_t addr = 0;
        int cachedCh = 0;
        uint32_t targetSeq = 0;
        {
            std::lock_guard<std::mutex> lk(cfgMtx);
            addr = btAddr;
            cachedCh = btCachedChannel;
            targetSeq = btTargetSeq.load(std::memory_order_acquire);
        }

        int ch = sdpResolver(addr);
        if (isBtConnectCancelled(addr, targetSeq, nomi::kInvalidTransportSocket)) {
            return 0;
        }

        nomi::TransportSocket connectedSock = nomi::kInvalidTransportSocket;
        int connectedPort = 0;

        if (ch > 0) {
            consecutiveSdpMisses = 0;
            connectedSock = connectNonBlockingCancellable(addr, targetSeq, ch, kPerChannelTimeoutMs);
            if (connectedSock != nomi::kInvalidTransportSocket) connectedPort = ch;
        } else {
            ++consecutiveSdpMisses;
            const uint64_t fallbackDeadline = nomi::transportSteadyNowMs() + kFallbackBudgetMs;

            if (cachedCh > 0 && !isBtConnectCancelled(addr, targetSeq, nomi::kInvalidTransportSocket)) {
                const uint64_t now = nomi::transportSteadyNowMs();
                if (now < fallbackDeadline) {
                    const uint64_t remMs = fallbackDeadline - now;
                    const uint64_t chTimeout = (remMs < kPerChannelTimeoutMs) ? remMs : kPerChannelTimeoutMs;
                    connectedSock = connectNonBlockingCancellable(addr, targetSeq, cachedCh, chTimeout);
                    if (connectedSock != nomi::kInvalidTransportSocket) connectedPort = cachedCh;
                }
            }

            if (connectedSock == nomi::kInvalidTransportSocket && consecutiveSdpMisses == 1) {
                for (int port = 1; port <= kFallbackMaxChannel; ++port) {
                    if (port == cachedCh) continue;
                    if (isBtConnectCancelled(addr, targetSeq, nomi::kInvalidTransportSocket)) break;
                    const uint64_t now = nomi::transportSteadyNowMs();
                    if (now >= fallbackDeadline) break;
                    const uint64_t remMs = fallbackDeadline - now;
                    const uint64_t chTimeout = (remMs < kPerChannelTimeoutMs) ? remMs : kPerChannelTimeoutMs;
                    connectedSock = connectNonBlockingCancellable(addr, targetSeq, port, chTimeout);
                    if (connectedSock != nomi::kInvalidTransportSocket) {
                        connectedPort = port;
                        break;
                    }
                }
            }
        }

        if (connectedSock != nomi::kInvalidTransportSocket) {
            consecutiveSdpMisses = 0;
            std::lock_guard<std::mutex> lk(cfgMtx);
            if (btAddr == addr) {
                btCachedChannel = connectedPort;
            }
            closeSocketAtomic(btSock);
            return connectedPort;
        }
        return 0;
    }
};

void testStopAbortLatency() {
    BtConnectHarness h;
    h.running.store(true);
    h.mode.store(ModePref::Bluetooth);
    h.setBluetoothTarget(0x112233445566ULL);
    h.sdpResolver = [](uint64_t) { return 0; };
    h.socketOpener = [&h](int, uint64_t, bool& immediate, bool& stall) {
        immediate = false;
        stall = true;
        return h.makeBlockingSelectSocket();
    };

    int misses = 0;
    std::thread worker([&]() { h.runConnectCycle(misses); });

    // Wait until the connect attempt has published btSock
    while (h.btSock.load(std::memory_order_acquire) == nomi::kInvalidTransportSocket) {
        nomi::test::sleepMs(5);
    }

    const uint64_t t0 = nomi::transportSteadyNowMs();
    h.stop();
    worker.join();
    const uint64_t elapsed = nomi::transportSteadyNowMs() - t0;

    std::printf("[PASS] stop() abort latency: %llu ms (limit < 200 ms)\n", static_cast<unsigned long long>(elapsed));
    assert(elapsed < 200ULL);
    assert(h.btSock.load() == nomi::kInvalidTransportSocket);
    assert(h.closeCount.load() == h.socketCreateCount.load());
}

void testSetModeAbortLatency() {
    BtConnectHarness h;
    h.running.store(true);
    h.mode.store(ModePref::Bluetooth);
    h.setBluetoothTarget(0x112233445566ULL);
    h.sdpResolver = [](uint64_t) { return 0; };
    h.socketOpener = [&h](int, uint64_t, bool& immediate, bool& stall) {
        immediate = false;
        stall = true;
        return h.makeBlockingSelectSocket();
    };

    int misses = 0;
    std::thread worker([&]() { h.runConnectCycle(misses); });

    while (h.btSock.load(std::memory_order_acquire) == nomi::kInvalidTransportSocket) {
        nomi::test::sleepMs(5);
    }

    const uint64_t t0 = nomi::transportSteadyNowMs();
    h.setMode(ModePref::Usb);
    worker.join();
    const uint64_t elapsed = nomi::transportSteadyNowMs() - t0;

    std::printf("[PASS] setMode() abort latency: %llu ms (limit < 200 ms)\n", static_cast<unsigned long long>(elapsed));
    assert(elapsed < 200ULL);
    assert(h.btSock.load() == nomi::kInvalidTransportSocket);
    assert(h.closeCount.load() == h.socketCreateCount.load());
}

void testSetBluetoothTargetAbortAndCacheClear() {
    BtConnectHarness h;
    h.running.store(true);
    h.mode.store(ModePref::Bluetooth);
    h.setBluetoothTarget(0x112233445566ULL);
    {
        std::lock_guard<std::mutex> lk(h.cfgMtx);
        h.btCachedChannel = 7;
    }
    h.sdpResolver = [](uint64_t) { return 0; };
    h.socketOpener = [&h](int, uint64_t, bool& immediate, bool& stall) {
        immediate = false;
        stall = true;
        return h.makeBlockingSelectSocket();
    };

    int misses = 0;
    std::thread worker([&]() { h.runConnectCycle(misses); });

    while (h.btSock.load(std::memory_order_acquire) == nomi::kInvalidTransportSocket) {
        nomi::test::sleepMs(5);
    }

    const uint64_t t0 = nomi::transportSteadyNowMs();
    h.setBluetoothTarget(0xAABBCCDDEEFFULL);
    worker.join();
    const uint64_t elapsed = nomi::transportSteadyNowMs() - t0;

    int cachedAfter = -1;
    {
        std::lock_guard<std::mutex> lk(h.cfgMtx);
        cachedAfter = h.btCachedChannel;
    }

    std::printf("[PASS] setBluetoothTarget() abort latency: %llu ms (limit < 200 ms), cachedChannel=%d\n",
                static_cast<unsigned long long>(elapsed), cachedAfter);
    assert(elapsed < 200ULL);
    assert(cachedAfter == 0);
    assert(h.btSock.load() == nomi::kInvalidTransportSocket);
    assert(h.closeCount.load() == h.socketCreateCount.load());
}

void testCachedChannelFirstAndBoundedFallbackBudget() {
    BtConnectHarness h;
    h.running.store(true);
    h.mode.store(ModePref::Bluetooth);
    h.setBluetoothTarget(0x112233445566ULL);
    {
        std::lock_guard<std::mutex> lk(h.cfgMtx);
        h.btCachedChannel = 7;
    }
    h.sdpResolver = [](uint64_t) { return 0; };
    h.socketOpener = [&h](int, uint64_t, bool& immediate, bool& stall) {
        immediate = false;
        stall = true;
        return h.makeBlockingSelectSocket();
    };

    int misses = 0;
    const uint64_t t0 = nomi::transportSteadyNowMs();
    int connected = h.runConnectCycle(misses);
    const uint64_t elapsed = nomi::transportSteadyNowMs() - t0;

    assert(connected == 0);
    assert(misses == 1);
    assert(!h.probedChannels.empty());
    assert(h.probedChannels[0] == 7); // Cached channel tried first!
    // Must respect 4000 ms total budget (allow small scheduling slack)
    assert(elapsed >= 3800ULL && elapsed <= 4500ULL);
    // Must not have scanned all 12 channels
    assert(h.probedChannels.size() <= 4);
    assert(h.closeCount.load() == h.socketCreateCount.load());

    std::printf("[PASS] SDP-miss fallback: cached ch=%d first, probed %zu channels in %llu ms (budget 4000 ms)\n",
                h.probedChannels[0], h.probedChannels.size(), static_cast<unsigned long long>(elapsed));

    // Second consecutive SDP miss while unreachable: skip 1..12 scan (only cached ch if any)
    h.probedChannels.clear();
    {
        std::lock_guard<std::mutex> lk(h.cfgMtx);
        h.btCachedChannel = 0;
    }
    const uint64_t t1 = nomi::transportSteadyNowMs();
    connected = h.runConnectCycle(misses);
    const uint64_t elapsed2 = nomi::transportSteadyNowMs() - t1;

    assert(connected == 0);
    assert(misses == 2);
    assert(h.probedChannels.empty());
    assert(elapsed2 < 100ULL);
    std::printf("[PASS] Consecutive SDP miss #2 skipped 1..12 scan in %llu ms\n",
                static_cast<unsigned long long>(elapsed2));
}

} // namespace

int main() {
    nomi::test::ScopedWinsock wsaGuard;

    testStopAbortLatency();
    testSetModeAbortLatency();
    testSetBluetoothTargetAbortAndCacheClear();
    testCachedChannelFirstAndBoundedFallbackBudget();

    std::printf("ALL TESTS PASSED\n");
    return 0;
}
