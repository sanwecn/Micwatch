// Unit test & latency harness for non-blocking cancellable RFCOMM connect and bounded SDP-miss fallback.
// Build & run on Linux:
//   g++ -std=c++20 -O2 -Wall -Wextra -pthread pc-companion-native/tests/bt_connect_cancel_test.cpp -o /tmp/bt_connect_cancel_test && /tmp/bt_connect_cancel_test
// Build on Windows (MinGW):
//   x86_64-w64-mingw32-g++-posix -std=c++20 -O2 -Wall -Wextra pc-companion-native/tests/bt_connect_cancel_test.cpp -o /tmp/bt_connect_cancel_test.exe -lws2_32

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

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
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
using SOCKET = int;
constexpr SOCKET INVALID_SOCKET = -1;
using ULONGLONG = uint64_t;
#endif

namespace {

enum class ModePref { Auto, Usb, Wifi, WifiMic, Bluetooth };

ULONGLONG nowMs() {
    using namespace std::chrono;
    return static_cast<ULONGLONG>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

void sleepMs(int ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

void rawCloseSocket(SOCKET s) {
#ifdef _WIN32
    shutdown(s, SD_BOTH);
    closesocket(s);
#else
    shutdown(s, SHUT_RDWR);
    close(s);
#endif
}

bool setNonBlocking(SOCKET s, bool nonBlocking) {
#ifdef _WIN32
    u_long mode = nonBlocking ? 1UL : 0UL;
    return ioctlsocket(s, FIONBIO, &mode) == 0;
#else
    int flags = fcntl(s, F_GETFL, 0);
    if (flags < 0) return false;
    if (nonBlocking) flags |= O_NONBLOCK;
    else flags &= ~O_NONBLOCK;
    return fcntl(s, F_SETFL, flags) == 0;
#endif
}

// Harness mirroring NomiEngine's btSock_ publication, non-blocking select() connect,
// atomic socket close, cached channel, and bounded SDP-miss fallback logic.
class BtConnectHarness {
public:
    static constexpr ULONGLONG kPerChannelTimeoutMs = 1500ULL;
    static constexpr ULONGLONG kFallbackBudgetMs = 4000ULL;
    static constexpr ULONGLONG kSelectSliceMs = 100ULL;
    static constexpr int kFallbackMaxChannel = 12;

    std::atomic<bool> running{false};
    std::atomic<ModePref> mode{ModePref::Bluetooth};
    std::atomic<SOCKET> btSock{INVALID_SOCKET};
    std::atomic<uint64_t> btAddrAtomic{0};
    std::atomic<uint32_t> btTargetSeq{0};
    std::atomic<int> closeCount{0};
    std::atomic<int> socketCreateCount{0};

    std::mutex cfgMtx;
    uint64_t btAddr = 0;
    int btCachedChannel = 0;

    std::function<int(uint64_t)> sdpResolver;
    std::function<SOCKET(int port, ULONGLONG timeoutMs, bool& immediateConnect, bool& simulatedStall)> socketOpener;
    std::vector<int> probedChannels;
    std::mutex probeMtx;
    std::vector<SOCKET> peerSockets;
    std::mutex peerMtx;

    ~BtConnectHarness() {
        std::lock_guard<std::mutex> lk(peerMtx);
        for (SOCKET p : peerSockets) {
            if (p != INVALID_SOCKET) rawCloseSocket(p);
        }
        peerSockets.clear();
    }

    SOCKET makeBlockingSelectSocket() {
#ifdef _WIN32
        SOCKET srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (srv == INVALID_SOCKET) return INVALID_SOCKET;
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        if (bind(srv, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || listen(srv, 1) != 0) {
            rawCloseSocket(srv);
            return INVALID_SOCKET;
        }
        int len = sizeof(addr);
        getsockname(srv, reinterpret_cast<sockaddr*>(&addr), &len);
        SOCKET cli = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (cli == INVALID_SOCKET || connect(cli, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
            if (cli != INVALID_SOCKET) rawCloseSocket(cli);
            rawCloseSocket(srv);
            return INVALID_SOCKET;
        }
        SOCKET peer = accept(srv, nullptr, nullptr);
        rawCloseSocket(srv);
        if (peer == INVALID_SOCKET) {
            rawCloseSocket(cli);
            return INVALID_SOCKET;
        }
        {
            std::lock_guard<std::mutex> lk(peerMtx);
            peerSockets.push_back(peer);
        }
        return cli;
#else
        int sv[2] = {-1, -1};
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) return INVALID_SOCKET;
        {
            std::lock_guard<std::mutex> lk(peerMtx);
            peerSockets.push_back(sv[1]);
        }
        return sv[0];
#endif
    }

    void closeSocketAtomic(std::atomic<SOCKET>& s) {
        SOCKET cur = s.exchange(INVALID_SOCKET);
        if (cur != INVALID_SOCKET) {
            closeCount.fetch_add(1, std::memory_order_relaxed);
            rawCloseSocket(cur);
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

    bool isBtConnectCancelled(uint64_t expectedAddr, uint32_t expectedSeq, SOCKET expectedSock) const {
        if (!running.load(std::memory_order_acquire)) return true;
        if (mode.load(std::memory_order_acquire) != ModePref::Bluetooth) return true;
        if (btAddrAtomic.load(std::memory_order_acquire) != expectedAddr) return true;
        if (btTargetSeq.load(std::memory_order_acquire) != expectedSeq) return true;
        if (expectedSock != INVALID_SOCKET && btSock.load(std::memory_order_acquire) != expectedSock) return true;
        return false;
    }

    // Real non-blocking select() connect over an OS socket (loopback pipe/socketpair or TCP).
    SOCKET connectNonBlockingCancellable(uint64_t addr, uint32_t targetSeq, int port, ULONGLONG timeoutMs) {
        if (timeoutMs == 0 || isBtConnectCancelled(addr, targetSeq, INVALID_SOCKET)) {
            return INVALID_SOCKET;
        }

        {
            std::lock_guard<std::mutex> lk(probeMtx);
            probedChannels.push_back(port);
        }

        closeSocketAtomic(btSock);
        bool immediateConnect = false;
        bool simulatedStall = false;
        SOCKET s = socketOpener(port, timeoutMs, immediateConnect, simulatedStall);
        if (s == INVALID_SOCKET) return INVALID_SOCKET;
        socketCreateCount.fetch_add(1, std::memory_order_relaxed);

        // Publish before connect() so stop()/setMode()/setBluetoothTarget() can cancel immediately.
        btSock.store(s, std::memory_order_release);
        if (isBtConnectCancelled(addr, targetSeq, s)) {
            closeSocketAtomic(btSock);
            return INVALID_SOCKET;
        }

        if (!setNonBlocking(s, true)) {
            closeSocketAtomic(btSock);
            return INVALID_SOCKET;
        }

        bool connected = immediateConnect;
        if (!connected && simulatedStall) {
            const ULONGLONG deadline = nowMs() + timeoutMs;
            while (!isBtConnectCancelled(addr, targetSeq, s)) {
                const ULONGLONG now = nowMs();
                if (now >= deadline) break;
                const ULONGLONG remMs = deadline - now;
                const ULONGLONG sliceMs = (remMs < kSelectSliceMs) ? remMs : kSelectSliceMs;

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
            return INVALID_SOCKET;
        }

        if (!setNonBlocking(s, false)) {
            closeSocketAtomic(btSock);
            return INVALID_SOCKET;
        }

        if (isBtConnectCancelled(addr, targetSeq, s)) {
            closeSocketAtomic(btSock);
            return INVALID_SOCKET;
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
        if (isBtConnectCancelled(addr, targetSeq, INVALID_SOCKET)) {
            return 0;
        }

        SOCKET connectedSock = INVALID_SOCKET;
        int connectedPort = 0;

        if (ch > 0) {
            consecutiveSdpMisses = 0;
            connectedSock = connectNonBlockingCancellable(addr, targetSeq, ch, kPerChannelTimeoutMs);
            if (connectedSock != INVALID_SOCKET) connectedPort = ch;
        } else {
            ++consecutiveSdpMisses;
            const ULONGLONG fallbackDeadline = nowMs() + kFallbackBudgetMs;

            if (cachedCh > 0 && !isBtConnectCancelled(addr, targetSeq, INVALID_SOCKET)) {
                const ULONGLONG now = nowMs();
                if (now < fallbackDeadline) {
                    const ULONGLONG remMs = fallbackDeadline - now;
                    const ULONGLONG chTimeout = (remMs < kPerChannelTimeoutMs) ? remMs : kPerChannelTimeoutMs;
                    connectedSock = connectNonBlockingCancellable(addr, targetSeq, cachedCh, chTimeout);
                    if (connectedSock != INVALID_SOCKET) connectedPort = cachedCh;
                }
            }

            if (connectedSock == INVALID_SOCKET && consecutiveSdpMisses == 1) {
                for (int port = 1; port <= kFallbackMaxChannel; ++port) {
                    if (port == cachedCh) continue;
                    if (isBtConnectCancelled(addr, targetSeq, INVALID_SOCKET)) break;
                    const ULONGLONG now = nowMs();
                    if (now >= fallbackDeadline) break;
                    const ULONGLONG remMs = fallbackDeadline - now;
                    const ULONGLONG chTimeout = (remMs < kPerChannelTimeoutMs) ? remMs : kPerChannelTimeoutMs;
                    connectedSock = connectNonBlockingCancellable(addr, targetSeq, port, chTimeout);
                    if (connectedSock != INVALID_SOCKET) {
                        connectedPort = port;
                        break;
                    }
                }
            }
        }

        if (connectedSock != INVALID_SOCKET) {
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
    h.socketOpener = [&h](int, ULONGLONG, bool& immediate, bool& stall) {
        immediate = false;
        stall = true;
        return h.makeBlockingSelectSocket();
    };

    int misses = 0;
    std::thread worker([&]() {
        h.runConnectCycle(misses);
    });

    // Wait until the connect attempt has published btSock
    while (h.btSock.load(std::memory_order_acquire) == INVALID_SOCKET) {
        sleepMs(5);
    }

    const ULONGLONG t0 = nowMs();
    h.stop();
    worker.join();
    const ULONGLONG elapsed = nowMs() - t0;

    std::printf("[PASS] stop() abort latency: %llu ms (limit < 200 ms)\n",
                static_cast<unsigned long long>(elapsed));
    assert(elapsed < 200ULL);
    assert(h.btSock.load() == INVALID_SOCKET);
    assert(h.closeCount.load() == h.socketCreateCount.load());
}

void testSetModeAbortLatency() {
    BtConnectHarness h;
    h.running.store(true);
    h.mode.store(ModePref::Bluetooth);
    h.setBluetoothTarget(0x112233445566ULL);
    h.sdpResolver = [](uint64_t) { return 0; };
    h.socketOpener = [&h](int, ULONGLONG, bool& immediate, bool& stall) {
        immediate = false;
        stall = true;
        return h.makeBlockingSelectSocket();
    };

    int misses = 0;
    std::thread worker([&]() {
        h.runConnectCycle(misses);
    });

    while (h.btSock.load(std::memory_order_acquire) == INVALID_SOCKET) {
        sleepMs(5);
    }

    const ULONGLONG t0 = nowMs();
    h.setMode(ModePref::Usb);
    worker.join();
    const ULONGLONG elapsed = nowMs() - t0;

    std::printf("[PASS] setMode() abort latency: %llu ms (limit < 200 ms)\n",
                static_cast<unsigned long long>(elapsed));
    assert(elapsed < 200ULL);
    assert(h.btSock.load() == INVALID_SOCKET);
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
    h.socketOpener = [&h](int, ULONGLONG, bool& immediate, bool& stall) {
        immediate = false;
        stall = true;
        return h.makeBlockingSelectSocket();
    };

    int misses = 0;
    std::thread worker([&]() {
        h.runConnectCycle(misses);
    });

    while (h.btSock.load(std::memory_order_acquire) == INVALID_SOCKET) {
        sleepMs(5);
    }

    const ULONGLONG t0 = nowMs();
    h.setBluetoothTarget(0xAABBCCDDEEFFULL);
    worker.join();
    const ULONGLONG elapsed = nowMs() - t0;

    int cachedAfter = -1;
    {
        std::lock_guard<std::mutex> lk(h.cfgMtx);
        cachedAfter = h.btCachedChannel;
    }

    std::printf("[PASS] setBluetoothTarget() abort latency: %llu ms (limit < 200 ms), cachedChannel=%d\n",
                static_cast<unsigned long long>(elapsed), cachedAfter);
    assert(elapsed < 200ULL);
    assert(cachedAfter == 0);
    assert(h.btSock.load() == INVALID_SOCKET);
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
    h.socketOpener = [&h](int, ULONGLONG, bool& immediate, bool& stall) {
        immediate = false;
        stall = true;
        return h.makeBlockingSelectSocket();
    };

    int misses = 0;
    const ULONGLONG t0 = nowMs();
    int connected = h.runConnectCycle(misses);
    const ULONGLONG elapsed = nowMs() - t0;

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
    const ULONGLONG t1 = nowMs();
    connected = h.runConnectCycle(misses);
    const ULONGLONG elapsed2 = nowMs() - t1;

    assert(connected == 0);
    assert(misses == 2);
    assert(h.probedChannels.empty());
    assert(elapsed2 < 100ULL);
    std::printf("[PASS] Consecutive SDP miss #2 skipped 1..12 scan in %llu ms\n",
                static_cast<unsigned long long>(elapsed2));
}

} // namespace

int main() {
#ifdef _WIN32
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif

    testStopAbortLatency();
    testSetModeAbortLatency();
    testSetBluetoothTargetAbortAndCacheClear();
    testCachedChannelFirstAndBoundedFallbackBudget();

#ifdef _WIN32
    WSACleanup();
#endif
    std::printf("ALL TESTS PASSED\n");
    return 0;
}
