// Regression tests and before/after benchmarks for:
//  1. Subnet broadcast caching, generation invalidation, and Wi-Fi discovery progressive backoff
//  2. Cache-first Bluetooth RFCOMM reconnect and bounded parallel RFCOMM fallback probing
//  3. Concurrent non-blocking ADB device probing with short per-device timeouts

#include "socket_test_utils.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using nomi::BtConnectPlanResult;
using nomi::buildUsbMetadataShellCommand;
using nomi::ConnectWaitStatus;
using nomi::kInvalidTransportSocket;
using nomi::kUsbMetaSeparator;
using nomi::parseUsbMetadataShellOutput;
using nomi::probeAdbCandidatesParallel;
using nomi::probeChannelsParallel;
using nomi::probeUsbMetadataBatchParallel;
using nomi::runBtConnectPlan;
using nomi::SubnetBroadcastCache;
using nomi::transportCloseSocket;
using nomi::transportIsInProgressOrWouldBlock;
using nomi::transportSetNonBlocking;
using nomi::TransportSocket;
using nomi::transportSteadyNowMs;
using nomi::transportWaitSocketConnectSlice;
using nomi::UsbDeviceInfo;
using nomi::UsbMetaProbeBackoff;
using nomi::WifiDiscoveryBackoff;
using nomi::test::sleepMs;

bool recvExactTest(TransportSocket s, void* dst, size_t len) {
    auto* p = static_cast<uint8_t*>(dst);
    size_t got = 0;
    while (got < len) {
        int r = recv(s, reinterpret_cast<char*>(p + got), static_cast<int>(len - got), 0);
        if (r <= 0) return false;
        got += static_cast<size_t>(r);
    }
    return true;
}

bool sendAllTest(TransportSocket s, const void* src, size_t len) {
    const auto* p = static_cast<const uint8_t*>(src);
    size_t sent = 0;
    while (sent < len) {
        int r = send(s, reinterpret_cast<const char*>(p + sent), static_cast<int>(len - sent),
                     nomi::test::kSendNoSignalFlag);
        if (r <= 0) return false;
        sent += static_cast<size_t>(r);
    }
    return true;
}

// Creates a connected loopback TCP socket pair whose client send buffer is filled
// so select(..., &wfds, ...) blocks until timeout/cancellation (simulating a stalled connect).
bool makeStalledWritableSocket(TransportSocket& outClient, TransportSocket& outPeer) {
    outClient = kInvalidTransportSocket;
    outPeer = kInvalidTransportSocket;

    sockaddr_in addr{};
    TransportSocket srv = nomi::test::bindLoopbackTcpListener(addr, 4);
    if (srv == kInvalidTransportSocket) return false;

    TransportSocket cli = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (cli == kInvalidTransportSocket) {
        transportCloseSocket(srv);
        return false;
    }
    // Limit the receive window before the handshake. A delayed ACK can otherwise drain
    // the entire first send and make a "stalled" channel writable during the probe.
    const int receiveBuf = 4096;
    const int sendBuf = 64 * 1024;
    if (setsockopt(srv, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&receiveBuf), sizeof(receiveBuf)) != 0 ||
        setsockopt(cli, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&sendBuf), sizeof(sendBuf)) != 0 ||
        connect(cli, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        transportCloseSocket(cli);
        transportCloseSocket(srv);
        return false;
    }
    TransportSocket peer = accept(srv, nullptr, nullptr);
    transportCloseSocket(srv);
    if (peer == kInvalidTransportSocket) {
        transportCloseSocket(cli);
        return false;
    }
    if (setsockopt(peer, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&receiveBuf), sizeof(receiveBuf)) != 0 ||
        !transportSetNonBlocking(cli, true)) {
        transportCloseSocket(cli);
        transportCloseSocket(peer);
        return false;
    }

    // Fill send buffer until non-blocking send returns EAGAIN/WSAEWOULDBLOCK
    std::vector<char> chunk(8192, 'X');
    bool sent = false;
    for (int i = 0; i < 512; ++i) {
        int n = send(cli, chunk.data(), static_cast<int>(chunk.size()), nomi::test::kSendNoSignalFlag);
        if (n > 0) {
            sent = true;
            continue;
        }
#ifdef _WIN32
        const bool blocked = n < 0 && WSAGetLastError() == WSAEWOULDBLOCK;
#else
        if (n < 0 && errno == EINTR) continue;
        const bool blocked = n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK);
#endif
        if (blocked && sent) {
            outClient = cli;
            outPeer = peer;
            return true;
        }
        break;
    }
    transportCloseSocket(cli);
    transportCloseSocket(peer);
    return false;
}

void testWaitSocketConnectSlice() {
    // 1. Invalid socket fails immediately
    assert(transportWaitSocketConnectSlice(kInvalidTransportSocket, 50ULL) == ConnectWaitStatus::Failed);

    // 2. Connected loopback socket reports Connected
    {
        TransportSocket srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        assert(srv != kInvalidTransportSocket);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        assert(bind(srv, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
        assert(listen(srv, 4) == 0);
#ifdef _WIN32
        int len = static_cast<int>(sizeof(addr));
#else
        socklen_t len = static_cast<socklen_t>(sizeof(addr));
#endif
        assert(getsockname(srv, reinterpret_cast<sockaddr*>(&addr), &len) == 0);

        TransportSocket cli = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        assert(cli != kInvalidTransportSocket);
        assert(transportSetNonBlocking(cli, true));

        int rc = connect(cli, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        if (rc != 0) {
            assert(transportIsInProgressOrWouldBlock());
        }
        assert(transportWaitSocketConnectSlice(cli, 500ULL) == ConnectWaitStatus::Connected);

        TransportSocket peer = accept(srv, nullptr, nullptr);
        if (peer != kInvalidTransportSocket) transportCloseSocket(peer);
        transportCloseSocket(cli);
        transportCloseSocket(srv);
    }

    // 3. Stalled non-writable socket reports TimedOut
    {
        TransportSocket cli = kInvalidTransportSocket;
        TransportSocket peer = kInvalidTransportSocket;
        assert(makeStalledWritableSocket(cli, peer));

        const uint64_t t0 = transportSteadyNowMs();
        const ConnectWaitStatus status = transportWaitSocketConnectSlice(cli, 40ULL);
        const uint64_t elapsed = transportSteadyNowMs() - t0;
        assert(status == ConnectWaitStatus::TimedOut);
        assert(elapsed >= 20ULL && elapsed < 1000ULL);

        transportCloseSocket(cli);
        transportCloseSocket(peer);
    }

    // 4. Connection refused on a closed loopback port reports Failed
    {
        TransportSocket tmp = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        assert(tmp != kInvalidTransportSocket);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        assert(bind(tmp, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
#ifdef _WIN32
        int len = static_cast<int>(sizeof(addr));
#else
        socklen_t len = static_cast<socklen_t>(sizeof(addr));
#endif
        assert(getsockname(tmp, reinterpret_cast<sockaddr*>(&addr), &len) == 0);
        transportCloseSocket(tmp);

        TransportSocket cli = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        assert(cli != kInvalidTransportSocket);
        assert(transportSetNonBlocking(cli, true));

        int rc = connect(cli, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        assert(rc != 0);
        if (transportIsInProgressOrWouldBlock()) {
            ConnectWaitStatus status = ConnectWaitStatus::TimedOut;
            for (int attempt = 0; attempt < 6 && status == ConnectWaitStatus::TimedOut; ++attempt) {
                status = transportWaitSocketConnectSlice(cli, 500ULL);
            }
            assert(status == ConnectWaitStatus::Failed);
        }
        transportCloseSocket(cli);
    }

    std::printf("[PASS] transportWaitSocketConnectSlice connected, timed-out, and refused cases\n");
}

void testSubnetBroadcastCacheAndInvalidation() {
    SubnetBroadcastCache cache;
    std::atomic<uint32_t> gen{1};
    int fetchCount = 0;
    std::vector<uint32_t> nextResult = {0xFFFFFFFFu, 0xFF01A8C0u};

    auto fetcher = [&](const std::string& bindIp) -> std::vector<uint32_t> {
        ++fetchCount;
        if (bindIp == "10.0.0.5") {
            return {0xFF00000Au};
        }
        return nextResult;
    };

    // Initial fetch at t=1000 ms
    auto r0 = cache.getOrFetch("", 1000ULL, gen.load(), fetcher);
    assert(fetchCount == 1);
    assert(r0.size() == 2);

    // Steady-state idle hits within 15s TTL must NOT re-fetch
    for (uint64_t t = 2200ULL; t < 16000ULL; t += 1200ULL) {
        auto r = cache.getOrFetch("", t, gen.load(), fetcher);
        assert(r == r0);
    }
    assert(fetchCount == 1);

    // Expiry at exactly t = 1000 + 15000 = 16000 ms triggers a single fresh fetch
    auto r1 = cache.getOrFetch("", 16000ULL, gen.load(), fetcher);
    assert(fetchCount == 2);
    assert(r1 == r0);

    // Keyed by bindIp: switching bindIp immediately fetches
    auto rBind = cache.getOrFetch("10.0.0.5", 16100ULL, gen.load(), fetcher);
    assert(fetchCount == 3);
    assert(rBind.size() == 1 && rBind[0] == 0xFF00000Au);

    // Same bindIp within TTL hits cache
    auto rBind2 = cache.getOrFetch("10.0.0.5", 20000ULL, gen.load(), fetcher);
    assert(fetchCount == 3);
    assert(rBind2 == rBind);

    // Generation bump (simulating NotifyIpInterfaceChange / power resume / bind change) invalidates immediately
    gen.fetch_add(1, std::memory_order_acq_rel);
    nextResult = {0xFFFFFFFFu, 0xFF02A8C0u};
    auto rInvalidated = cache.getOrFetch("", 20050ULL, gen.load(), fetcher);
    assert(fetchCount == 4);
    assert(rInvalidated == nextResult);

    // Invalidation occurring mid-fetch must not poison the next call
    auto midInvalidateFetcher = [&](const std::string&) -> std::vector<uint32_t> {
        ++fetchCount;
        if (fetchCount == 5) {
            gen.fetch_add(1, std::memory_order_acq_rel);
            return {0x01010101u};
        }
        return {0x02020202u};
    };
    uint32_t preGen = gen.load();
    auto staleRes = cache.getOrFetch("192.168.50.10", 25000ULL, preGen, midInvalidateFetcher);
    assert(fetchCount == 5);
    assert(staleRes.size() == 1 && staleRes[0] == 0x01010101u);

    auto freshRes = cache.getOrFetch("192.168.50.10", 25010ULL, gen.load(), midInvalidateFetcher);
    assert(fetchCount == 6);
    assert(freshRes.size() == 1 && freshRes[0] == 0x02020202u);

    std::printf("[PASS] SubnetBroadcastCache TTL (15s), bindIp keying, and lock-free generation invalidation\n");
}

void testWifiDiscoveryProgressiveBackoff() {
    WifiDiscoveryBackoff backoff;

    // Broadcast mode: 1200 -> 2400 -> 4800 -> 8000 -> 8000
    assert(backoff.currentIntervalMs(false) == 1200ULL);
    backoff.onProbeSent();
    assert(backoff.currentIntervalMs(false) == 2400ULL);
    backoff.onProbeSent();
    assert(backoff.currentIntervalMs(false) == 4800ULL);
    backoff.onProbeSent();
    assert(backoff.currentIntervalMs(false) == 8000ULL);
    backoff.onProbeSent();
    assert(backoff.currentIntervalMs(false) == 8000ULL);

    // Immediate reset on interface change / wifiProbeSeq_ bump
    backoff.reset();
    assert(backoff.currentIntervalMs(false) == 1200ULL);

    // Manual IP mode: 800 -> 1600 -> 3200 -> 5000 -> 5000
    assert(backoff.currentIntervalMs(true) == 800ULL);
    backoff.onProbeSent();
    assert(backoff.currentIntervalMs(true) == 1600ULL);
    backoff.onProbeSent();
    assert(backoff.currentIntervalMs(true) == 3200ULL);
    backoff.onProbeSent();
    assert(backoff.currentIntervalMs(true) == 5000ULL);
    backoff.onProbeSent();
    assert(backoff.currentIntervalMs(true) == 5000ULL);

    backoff.reset();
    assert(backoff.currentIntervalMs(true) == 800ULL);

    std::printf("[PASS] WifiDiscoveryBackoff bounded progressive backoff & immediate reset\n");
}

void testBtCacheFirstAndFallbackPlan() {
    // 1. Valid btCachedChannel_ must connect with ZERO calls to resolveSdp()
    {
        int sdpCalls = 0;
        int parallelCalls = 0;
        std::vector<int> singleProbed;
        int consecutiveMisses = 2;

        auto connectSingle = [&](int ch, uint64_t) -> TransportSocket {
            singleProbed.push_back(ch);
            return static_cast<TransportSocket>(100 + ch);
        };
        auto resolveSdp = [&]() -> int {
            ++sdpCalls;
            return 7;
        };
        auto probeParallel = [&](const std::vector<int>&, uint64_t, uint64_t) -> std::pair<TransportSocket, int> {
            ++parallelCalls;
            return {kInvalidTransportSocket, 0};
        };
        auto isCancelled = []() { return false; };

        BtConnectPlanResult res = runBtConnectPlan(7, consecutiveMisses, 12, 1500ULL, 4000ULL, connectSingle,
                                                   resolveSdp, probeParallel, isCancelled);
        assert(res.sock == static_cast<TransportSocket>(107));
        assert(res.connectedPort == 7);
        assert(!res.attemptedSdp);
        assert(sdpCalls == 0);
        assert(parallelCalls == 0);
        assert(consecutiveMisses == 0);
        assert(singleProbed.size() == 1 && singleProbed[0] == 7);
    }

    // 2. Failed cached channel falls back to SDP; if SDP returns new channel 5, connects to 5
    {
        int sdpCalls = 0;
        std::vector<int> singleProbed;
        int consecutiveMisses = 0;

        auto connectSingle = [&](int ch, uint64_t) -> TransportSocket {
            singleProbed.push_back(ch);
            if (ch == 5) return static_cast<TransportSocket>(105);
            return kInvalidTransportSocket;
        };
        auto resolveSdp = [&]() -> int {
            ++sdpCalls;
            return 5;
        };
        auto probeParallel = [&](const std::vector<int>&, uint64_t, uint64_t) -> std::pair<TransportSocket, int> {
            assert(false && "Should not run parallel fallback when SDP succeeds");
            return {kInvalidTransportSocket, 0};
        };
        auto isCancelled = []() { return false; };

        BtConnectPlanResult res = runBtConnectPlan(7, consecutiveMisses, 12, 1500ULL, 4000ULL, connectSingle,
                                                   resolveSdp, probeParallel, isCancelled);
        assert(res.sock == static_cast<TransportSocket>(105));
        assert(res.connectedPort == 5);
        assert(res.attemptedSdp);
        assert(res.sdpChannel == 5);
        assert(sdpCalls == 1);
        assert(singleProbed.size() == 2 && singleProbed[0] == 7 && singleProbed[1] == 5);
    }

    // 3. Failed cached channel where SDP returns the same channel 7 does NOT redundantly retry 7
    {
        int sdpCalls = 0;
        std::vector<int> singleProbed;
        int consecutiveMisses = 0;

        auto connectSingle = [&](int ch, uint64_t) -> TransportSocket {
            singleProbed.push_back(ch);
            return kInvalidTransportSocket;
        };
        auto resolveSdp = [&]() -> int {
            ++sdpCalls;
            return 7;
        };
        auto probeParallel = [&](const std::vector<int>&, uint64_t, uint64_t) -> std::pair<TransportSocket, int> {
            return {kInvalidTransportSocket, 0};
        };
        auto isCancelled = []() { return false; };

        BtConnectPlanResult res = runBtConnectPlan(7, consecutiveMisses, 12, 1500ULL, 4000ULL, connectSingle,
                                                   resolveSdp, probeParallel, isCancelled);
        assert(res.sock == kInvalidTransportSocket);
        assert(res.attemptedSdp && res.sdpChannel == 7);
        assert(sdpCalls == 1);
        assert(singleProbed.size() == 1 && singleProbed[0] == 7);
    }

    // 4. SDP miss on first attempt runs parallel fallback excluding cachedCh; second miss skips 1..12 scan
    {
        int parallelCalls = 0;
        std::vector<int> parallelList;
        int consecutiveMisses = 0;

        auto connectSingle = [&](int, uint64_t) -> TransportSocket { return kInvalidTransportSocket; };
        auto resolveSdp = [&]() -> int { return 0; };
        auto probeParallel = [&](const std::vector<int>& channels, uint64_t,
                                 uint64_t) -> std::pair<TransportSocket, int> {
            ++parallelCalls;
            parallelList = channels;
            return {kInvalidTransportSocket, 0};
        };
        auto isCancelled = []() { return false; };

        BtConnectPlanResult res1 = runBtConnectPlan(7, consecutiveMisses, 12, 1500ULL, 4000ULL, connectSingle,
                                                    resolveSdp, probeParallel, isCancelled);
        assert(res1.sock == kInvalidTransportSocket);
        assert(consecutiveMisses == 1);
        assert(parallelCalls == 1);
        assert(parallelList.size() == 11);
        for (int ch : parallelList) {
            assert(ch != 7);
        }

        // Second consecutive miss skips 1..12 scan
        BtConnectPlanResult res2 = runBtConnectPlan(0, consecutiveMisses, 12, 1500ULL, 4000ULL, connectSingle,
                                                    resolveSdp, probeParallel, isCancelled);
        assert(res2.sock == kInvalidTransportSocket);
        assert(consecutiveMisses == 2);
        assert(parallelCalls == 1);
    }

    std::printf("[PASS] Bluetooth cache-first connect bypasses SDP and falls back cleanly\n");
}

void testParallelRfcommDiscoveryAndAbortLatency() {
    // Subtest A: Parallel discovery across channels 1..12 with bounded concurrency <= 4
    {
        sockaddr_in addr{};
        TransportSocket srv = nomi::test::bindLoopbackTcpListener(addr, 8);
        assert(srv != kInvalidTransportSocket);
        uint16_t listenPort = ntohs(addr.sin_port);

        std::vector<TransportSocket> peers;
        std::atomic<int> openCount{0};
        std::atomic<int> closeCount{0};
        std::atomic<int> curActive{0};
        std::atomic<int> peakActive{0};

        std::vector<int> channels = {1, 2, 3, 4, 5, 6, 8, 9, 10, 11, 12};
        auto openFn = [&](int ch, bool& immediateConnect) -> TransportSocket {
            immediateConnect = false;
            if (ch == 10) {
                TransportSocket s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
                assert(s != kInvalidTransportSocket);
                assert(transportSetNonBlocking(s, true));
                sockaddr_in dst{};
                dst.sin_family = AF_INET;
                dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                dst.sin_port = htons(listenPort);
                int rc = connect(s, reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
                if (rc == 0) {
                    immediateConnect = true;
                } else {
                    assert(nomi::transportIsInProgressOrWouldBlock());
                }
                openCount.fetch_add(1);
                int nowAct = curActive.fetch_add(1) + 1;
                int prevPeak = peakActive.load();
                while (nowAct > prevPeak && !peakActive.compare_exchange_weak(prevPeak, nowAct)) {
                }
                return s;
            }
            // Stalled non-writable socket simulating unresponsive RFCOMM channel
            TransportSocket cli = kInvalidTransportSocket;
            TransportSocket peer = kInvalidTransportSocket;
            assert(makeStalledWritableSocket(cli, peer));
            peers.push_back(peer);
            openCount.fetch_add(1);
            int nowAct = curActive.fetch_add(1) + 1;
            int prevPeak = peakActive.load();
            while (nowAct > prevPeak && !peakActive.compare_exchange_weak(prevPeak, nowAct)) {
            }
            return cli;
        };

        auto closeFn = [&](TransportSocket s) {
            curActive.fetch_sub(1);
            closeCount.fetch_add(1);
            transportCloseSocket(s);
        };

        const uint64_t t0 = transportSteadyNowMs();
        auto [winSock, winCh] =
            probeChannelsParallel(channels, 4000ULL, 150ULL, 4u, openFn, []() { return false; }, closeFn);
        const uint64_t elapsed = transportSteadyNowMs() - t0;

        assert(winSock != kInvalidTransportSocket);
        assert(winCh == 10);
        assert(openCount.load() >= 9); // Two batches of stalled channels precede channel 10.
        assert(peakActive.load() <= 4);
        assert(elapsed < 1000ULL);
        // All non-winning sockets must already be closed
        assert(curActive.load() == 1);
        assert(closeCount.load() + 1 == openCount.load());

        closeFn(winSock);
        assert(curActive.load() == 0);
        assert(closeCount.load() == openCount.load());

        for (TransportSocket p : peers) transportCloseSocket(p);
        transportCloseSocket(srv);
        std::printf("[PASS] Parallel RFCOMM fallback found ch=%d in %llu ms (peak concurrency=%d <= 4)\n", winCh,
                    static_cast<unsigned long long>(elapsed), peakActive.load());
    }

    // Subtest B: Cancellation during parallel RFCOMM fallback completes in < 200 ms with zero leaks
    {
        std::atomic<bool> cancelled{false};
        std::vector<TransportSocket> peers;
        std::mutex peerMtx;
        std::atomic<int> openCount{0};
        std::atomic<int> closeCount{0};
        std::atomic<bool> launchedBatch{false};

        std::vector<int> channels = {1, 2, 3, 4, 5, 6, 7, 8};
        auto openFn = [&](int, bool& immediateConnect) -> TransportSocket {
            immediateConnect = false;
            TransportSocket cli = kInvalidTransportSocket;
            TransportSocket peer = kInvalidTransportSocket;
            assert(makeStalledWritableSocket(cli, peer));
            {
                std::lock_guard<std::mutex> lk(peerMtx);
                peers.push_back(peer);
            }
            if (openCount.fetch_add(1) + 1 >= 4) {
                launchedBatch.store(true, std::memory_order_release);
            }
            return cli;
        };
        auto closeFn = [&](TransportSocket s) {
            closeCount.fetch_add(1);
            transportCloseSocket(s);
        };

        std::pair<TransportSocket, int> result{kInvalidTransportSocket, 0};
        std::thread worker([&]() {
            result = probeChannelsParallel(
                channels, 4000ULL, 1500ULL, 4u, openFn, [&]() { return cancelled.load(std::memory_order_acquire); },
                closeFn);
        });

        while (!launchedBatch.load(std::memory_order_acquire)) {
            sleepMs(5);
        }

        const uint64_t t0 = transportSteadyNowMs();
        cancelled.store(true, std::memory_order_release);
        worker.join();
        const uint64_t abortMs = transportSteadyNowMs() - t0;

        assert(result.first == kInvalidTransportSocket);
        assert(abortMs < 200ULL);
        assert(closeCount.load() == openCount.load());

        for (TransportSocket p : peers) transportCloseSocket(p);
        std::printf("[PASS] Parallel RFCOMM fallback abort latency: %llu ms (limit < 200 ms, closed=%d/%d)\n",
                    static_cast<unsigned long long>(abortMs), closeCount.load(), openCount.load());
    }
}

// Local mock ADB server listening on 127.0.0.1:<ephemeralPort> for real socket testing.
class MockAdbServer {
public:
    explicit MockAdbServer(std::string goodSerial, int stallMs = 2500)
        : goodSerial_(std::move(goodSerial)), stallMs_(stallMs) {
        sockaddr_in addr{};
        listenSock_ = nomi::test::bindLoopbackTcpListener(addr, 16);
        assert(listenSock_ != kInvalidTransportSocket);
        port_ = ntohs(addr.sin_port);

        running_.store(true);
        acceptThread_ = std::thread(&MockAdbServer::acceptLoop, this);
    }

    ~MockAdbServer() { stop(); }

    uint16_t port() const { return port_; }
    int closedUnresponsiveCount() const { return closedUnresponsive_.load(); }

    void stop() {
        if (!running_.exchange(false)) return;
        transportCloseSocket(listenSock_);
        listenSock_ = kInvalidTransportSocket;
        if (acceptThread_.joinable()) acceptThread_.join();
        std::vector<std::thread> toJoin;
        {
            std::lock_guard<std::mutex> lk(workerMtx_);
            toJoin.swap(workers_);
        }
        for (auto& t : toJoin) {
            if (t.joinable()) t.join();
        }
    }

private:
    static bool readAdbFrame(TransportSocket s, std::string& outReq) {
        char lenHex[5]{};
        if (!recvExactTest(s, lenHex, 4)) return false;
        unsigned long len = std::strtoul(lenHex, nullptr, 16);
        if (len > 4096) return false;
        outReq.assign(len, '\0');
        if (len > 0 && !recvExactTest(s, outReq.data(), len)) return false;
        return true;
    }

    void handleClient(TransportSocket cli) {
        std::string req1;
        if (!readAdbFrame(cli, req1)) {
            transportCloseSocket(cli);
            return;
        }
        const std::string prefix = "host:transport:";
        if (req1.rfind(prefix, 0) != 0) {
            sendAllTest(cli, "FAIL", 4);
            transportCloseSocket(cli);
            return;
        }
        std::string serial = req1.substr(prefix.size());

        if (serial.rfind("unresponsive-", 0) == 0) {
            // Stall until client closes the socket or stallMs_ elapses
            const uint64_t deadline = transportSteadyNowMs() + static_cast<uint64_t>(stallMs_);
            while (running_.load() && transportSteadyNowMs() < deadline) {
                fd_set rfds;
                FD_ZERO(&rfds);
                FD_SET(cli, &rfds);
                timeval tv{};
                tv.tv_sec = 0;
                tv.tv_usec = 20000;
#ifdef _WIN32
                int sel = select(0, &rfds, nullptr, nullptr, &tv);
#else
                int sel = select(static_cast<int>(cli) + 1, &rfds, nullptr, nullptr, &tv);
#endif
                if (sel > 0) {
                    char tmp = 0;
                    int r = recv(cli, &tmp, 1, 0);
                    if (r <= 0) {
                        closedUnresponsive_.fetch_add(1);
                        break;
                    }
                }
            }
            transportCloseSocket(cli);
            return;
        }

        if (serial == "phone-no-app") {
            sendAllTest(cli, "OKAY", 4);
            std::string req2;
            if (readAdbFrame(cli, req2)) {
                sendAllTest(cli, "FAIL", 4);
            }
            transportCloseSocket(cli);
            return;
        }

        if (serial == goodSerial_) {
            sendAllTest(cli, "OKAY", 4);
            std::string req2;
            if (readAdbFrame(cli, req2) && req2 == "tcp:19678") {
                sendAllTest(cli, "OKAY", 4);
                // Echo one small ping byte to prove the tunnel is live
                char ping[4]{};
                if (recvExactTest(cli, ping, 4)) {
                    sendAllTest(cli, "PONG", 4);
                }
            } else {
                sendAllTest(cli, "FAIL", 4);
            }
            transportCloseSocket(cli);
            return;
        }

        sendAllTest(cli, "FAIL", 4);
        transportCloseSocket(cli);
    }

    void acceptLoop() {
        while (running_.load()) {
            TransportSocket cli = accept(listenSock_, nullptr, nullptr);
            if (cli == kInvalidTransportSocket) {
                if (!running_.load()) break;
                sleepMs(10);
                continue;
            }
            std::lock_guard<std::mutex> lk(workerMtx_);
            workers_.emplace_back(&MockAdbServer::handleClient, this, cli);
        }
    }

    std::string goodSerial_;
    int stallMs_ = 2500;
    TransportSocket listenSock_ = kInvalidTransportSocket;
    uint16_t port_ = 0;
    std::atomic<bool> running_{false};
    std::atomic<int> closedUnresponsive_{0};
    std::thread acceptThread_;
    std::mutex workerMtx_;
    std::vector<std::thread> workers_;
};

uint64_t testConcurrentAdbProbing() {
    MockAdbServer server("watch-serial-ok", 2500);

    // Subtest A: 3 unresponsive ADB devices precede the watch -> connects in < 1000 ms
    uint64_t threeUnresponsiveElapsed = 0;
    {
        std::vector<std::string> candidates = {
            "unresponsive-1",
            "unresponsive-2",
            "unresponsive-3",
            "watch-serial-ok",
        };
        const uint64_t t0 = transportSteadyNowMs();
        auto [sock, serial] =
            probeAdbCandidatesParallel(candidates, server.port(), 19678, []() { return false; }, 500ULL, 4u);
        threeUnresponsiveElapsed = transportSteadyNowMs() - t0;

        assert(sock != kInvalidTransportSocket);
        assert(serial == "watch-serial-ok");
        assert(threeUnresponsiveElapsed < 1000ULL);

        // Verify winning socket is blocking and live
        assert(sendAllTest(sock, "PING", 4));
        char pong[5]{};
        assert(recvExactTest(sock, pong, 4));
        assert(std::memcmp(pong, "PONG", 4) == 0);
        transportCloseSocket(sock);

        // Wait briefly for server threads to observe immediate closure of the 3 unresponsive sockets
        for (int i = 0; i < 25 && server.closedUnresponsiveCount() < 3; ++i) {
            sleepMs(10);
        }
        assert(server.closedUnresponsiveCount() >= 3);

        std::printf("[PASS] Concurrent ADB probe (3 unresponsive + watch): connected in %llu ms (limit < 1000 ms)\n",
                    static_cast<unsigned long long>(threeUnresponsiveElapsed));
    }

    // Subtest B: 5 devices (4 unresponsive + watch) exceeds concurrency=4 -> batch 1 times out in 500 ms,
    // batch 2 connects to watch immediately -> total still < 1000 ms
    {
        std::vector<std::string> candidates = {
            "unresponsive-1", "unresponsive-2", "unresponsive-3", "unresponsive-4", "watch-serial-ok",
        };
        const uint64_t t0 = transportSteadyNowMs();
        auto [sock, serial] =
            probeAdbCandidatesParallel(candidates, server.port(), 19678, []() { return false; }, 500ULL, 4u);
        const uint64_t elapsed = transportSteadyNowMs() - t0;

        assert(sock != kInvalidTransportSocket);
        assert(serial == "watch-serial-ok");
        assert(elapsed >= 450ULL && elapsed < 1000ULL);
        transportCloseSocket(sock);

        std::printf("[PASS] Concurrent ADB probe (4 unresponsive + watch, maxConcurrency=4): connected in %llu ms\n",
                    static_cast<unsigned long long>(elapsed));
    }

    // Subtest C: Fast-rejecting phone + unresponsive devices + cancellation latency < 200 ms
    {
        std::vector<std::string> candidates = {
            "phone-no-app",
            "unresponsive-1",
            "unresponsive-2",
            "unresponsive-3",
        };
        std::atomic<bool> cancelled{false};
        std::pair<TransportSocket, std::string> res{kInvalidTransportSocket, ""};
        std::thread worker([&]() {
            res = probeAdbCandidatesParallel(
                candidates, server.port(), 19678, [&]() { return cancelled.load(std::memory_order_acquire); }, 2500ULL,
                4u);
        });
        sleepMs(60);
        const uint64_t t0 = transportSteadyNowMs();
        cancelled.store(true, std::memory_order_release);
        worker.join();
        const uint64_t abortMs = transportSteadyNowMs() - t0;

        assert(res.first == kInvalidTransportSocket);
        assert(abortMs < 200ULL);
        std::printf("[PASS] Concurrent ADB probe abort latency: %llu ms (limit < 200 ms)\n",
                    static_cast<unsigned long long>(abortMs));
    }

    server.stop();
    return threeUnresponsiveElapsed;
}

void testUsbMetadataParsingAndBackoff() {
    const std::string cmd = buildUsbMetadataShellCommand();
    assert(cmd.find("getprop ro.build.characteristics") != std::string::npos);
    assert(cmd.find(kUsbMetaSeparator) != std::string::npos);
    assert(cmd.find("getprop ro.product.model") != std::string::npos);

    UsbDeviceInfo info;
    // Wear OS watch with CRLF line endings
    assert(parseUsbMetadataShellOutput(
        "watch-1", std::string("nosdcard,watch\r\n") + kUsbMetaSeparator + "\r\nPixel Watch 2\r\n", info));
    assert(info.serial == "watch-1");
    assert(info.isWatch);
    assert(info.model == "Pixel Watch 2");

    // Phone with LF line endings
    assert(parseUsbMetadataShellOutput("phone-1", std::string("default\n") + kUsbMetaSeparator + "\nPixel 8\n", info));
    assert(info.serial == "phone-1");
    assert(!info.isWatch);
    assert(info.model == "Pixel 8");

    // Empty ro.product.model with valid sentinel must succeed with empty model
    assert(parseUsbMetadataShellOutput("watch-empty", std::string("watch\n") + kUsbMetaSeparator + "\n", info));
    assert(info.serial == "watch-empty");
    assert(info.isWatch);
    assert(info.model.empty());

    assert(parseUsbMetadataShellOutput("watch-empty-no-nl", std::string("watch\n") + kUsbMetaSeparator, info));
    assert(info.serial == "watch-empty-no-nl");
    assert(info.isWatch);
    assert(info.model.empty());

    // Missing sentinel must fail
    assert(!parseUsbMetadataShellOutput("broken-1", "watch\nPixel Watch 2\n", info));
    assert(!parseUsbMetadataShellOutput("broken-2", "", info));
    assert(
        !parseUsbMetadataShellOutput("broken-3", std::string("watch") + kUsbMetaSeparator + "\nPixel Watch\n", info));

    // Progressive retry backoff: 2s -> 4s -> 8s -> 16s -> 30s (capped)
    UsbMetaProbeBackoff backoff;
    uint64_t now = 10000ULL;
    assert(!backoff.shouldSkip("bad-1", now));
    assert(backoff.recordFailure("bad-1", now) == 2000ULL);
    assert(backoff.shouldSkip("bad-1", now + 1999ULL));
    assert(!backoff.shouldSkip("bad-1", now + 2000ULL));

    now += 2000ULL;
    assert(backoff.recordFailure("bad-1", now) == 4000ULL);
    assert(backoff.shouldSkip("bad-1", now + 3999ULL));
    assert(!backoff.shouldSkip("bad-1", now + 4000ULL));

    now += 4000ULL;
    assert(backoff.recordFailure("bad-1", now) == 8000ULL);
    now += 8000ULL;
    assert(backoff.recordFailure("bad-1", now) == 16000ULL);
    now += 16000ULL;
    assert(backoff.recordFailure("bad-1", now) == 30000ULL);
    now += 30000ULL;
    assert(backoff.recordFailure("bad-1", now) == 30000ULL);

    // retainOnly drops disconnected serials while keeping online ones
    backoff.recordFailure("bad-2", now);
    backoff.retainOnly({"bad-1"});
    assert(backoff.shouldSkip("bad-1", now + 1000ULL));
    assert(!backoff.shouldSkip("bad-2", now + 1000ULL));

    // clearSerial resets immediately
    backoff.clearSerial("bad-1");
    assert(!backoff.shouldSkip("bad-1", now + 1000ULL));
    assert(backoff.empty());

    std::printf("[PASS] USB metadata shell output parsing and UsbMetaProbeBackoff progression\n");
}

class MockAdbMetadataServer {
public:
    explicit MockAdbMetadataServer(int slowDelayMs) : slowDelayMs_(slowDelayMs) {
        listenSock_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        assert(listenSock_ != kInvalidTransportSocket);
        const int reuse = 1;
        setsockopt(listenSock_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(0);
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
        assert(bind(listenSock_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
        assert(listen(listenSock_, 32) == 0);
#ifdef _WIN32
        int len = static_cast<int>(sizeof(addr));
#else
        socklen_t len = static_cast<socklen_t>(sizeof(addr));
#endif
        assert(getsockname(listenSock_, reinterpret_cast<sockaddr*>(&addr), &len) == 0);
        port_ = ntohs(addr.sin_port);
        running_.store(true);
        acceptThread_ = std::thread(&MockAdbMetadataServer::acceptLoop, this);
    }

    ~MockAdbMetadataServer() { stop(); }

    uint16_t port() const { return port_; }

    int connectionCount(const std::string& serial) const {
        std::lock_guard<std::mutex> lk(statsMtx_);
        auto it = connCounts_.find(serial);
        return (it != connCounts_.end()) ? it->second : 0;
    }

    void stop() {
        if (!running_.exchange(false)) return;
        transportCloseSocket(listenSock_);
        listenSock_ = kInvalidTransportSocket;
        if (acceptThread_.joinable()) acceptThread_.join();
        std::vector<std::thread> toJoin;
        {
            std::lock_guard<std::mutex> lk(workerMtx_);
            toJoin.swap(workers_);
        }
        for (auto& t : toJoin) {
            if (t.joinable()) t.join();
        }
    }

private:
    static bool readAdbFrame(TransportSocket s, std::string& outReq) {
        char lenHex[5]{};
        if (!recvExactTest(s, lenHex, 4)) return false;
        unsigned long len = std::strtoul(lenHex, nullptr, 16);
        if (len > 4096) return false;
        outReq.assign(len, '\0');
        if (len > 0 && !recvExactTest(s, outReq.data(), len)) return false;
        return true;
    }

    void handleClient(TransportSocket cli) {
        std::string req1;
        if (!readAdbFrame(cli, req1)) {
            transportCloseSocket(cli);
            return;
        }
        const std::string prefix = "host:transport:";
        if (req1.rfind(prefix, 0) != 0) {
            sendAllTest(cli, "FAIL", 4);
            transportCloseSocket(cli);
            return;
        }
        const std::string serial = req1.substr(prefix.size());
        {
            std::lock_guard<std::mutex> lk(statsMtx_);
            connCounts_[serial] += 1;
        }

        if (serial.rfind("slow-", 0) == 0) {
            sendAllTest(cli, "OKAY", 4);
            std::string req2;
            if (readAdbFrame(cli, req2)) {
                sendAllTest(cli, "OKAY", 4);
                const uint64_t deadline = transportSteadyNowMs() + static_cast<uint64_t>(slowDelayMs_);
                while (running_.load() && transportSteadyNowMs() < deadline) {
                    fd_set rfds;
                    FD_ZERO(&rfds);
                    FD_SET(cli, &rfds);
                    timeval tv{};
                    tv.tv_sec = 0;
                    tv.tv_usec = 20000;
#ifdef _WIN32
                    int sel = select(0, &rfds, nullptr, nullptr, &tv);
#else
                    int sel = select(static_cast<int>(cli) + 1, &rfds, nullptr, nullptr, &tv);
#endif
                    if (sel > 0) {
                        char tmp = 0;
                        if (recv(cli, &tmp, 1, 0) <= 0) break;
                    }
                }
            }
            transportCloseSocket(cli);
            return;
        }

        sendAllTest(cli, "OKAY", 4);
        std::string req2;
        const std::string expectedShell = "shell:" + buildUsbMetadataShellCommand();
        if (!readAdbFrame(cli, req2) || req2 != expectedShell) {
            sendAllTest(cli, "FAIL", 4);
            transportCloseSocket(cli);
            return;
        }

        sendAllTest(cli, "OKAY", 4);
        std::string payload;
        if (serial == "watch-fast") {
            payload = std::string("nosdcard,watch\r\n") + kUsbMetaSeparator + "\r\nPixel Watch 3\r\n";
        } else if (serial == "phone-fast") {
            payload = std::string("default\n") + kUsbMetaSeparator + "\nPixel 9\n";
        } else if (serial == "watch-empty-model") {
            payload = std::string("watch\n") + kUsbMetaSeparator + "\n";
        } else if (serial == "broken-no-sep") {
            payload = "watch\nPixel Watch\n";
        }
        if (!payload.empty()) {
            sendAllTest(cli, payload.data(), payload.size());
        }
        transportCloseSocket(cli);
    }

    void acceptLoop() {
        while (running_.load()) {
            TransportSocket cli = accept(listenSock_, nullptr, nullptr);
            if (cli == kInvalidTransportSocket) {
                if (!running_.load()) break;
                sleepMs(10);
                continue;
            }
            std::lock_guard<std::mutex> lk(workerMtx_);
            workers_.emplace_back(&MockAdbMetadataServer::handleClient, this, cli);
        }
    }

    int slowDelayMs_ = 2500;
    TransportSocket listenSock_ = kInvalidTransportSocket;
    uint16_t port_ = 0;
    std::atomic<bool> running_{false};
    std::thread acceptThread_;
    std::mutex workerMtx_;
    std::vector<std::thread> workers_;
    mutable std::mutex statsMtx_;
    std::map<std::string, int> connCounts_;
};

void testParallelUsbMetadataProbing() {
    MockAdbMetadataServer server(2500);

    // Subtest A: 3 slow devices precede the watch -> watch callback fires immediately (< 1000 ms)
    // and each device uses exactly 1 ADB shell connection.
    {
        std::vector<std::string> serials = {"slow-1", "slow-2", "slow-3", "watch-fast"};
        std::map<std::string, UsbDeviceInfo> resolved;
        std::vector<std::string> failed;
        uint64_t watchResolvedMs = UINT64_MAX;
        const uint64_t t0 = transportSteadyNowMs();

        probeUsbMetadataBatchParallel(
            serials, server.port(), []() { return false; },
            [&](const std::string& serial, bool ok, const UsbDeviceInfo& info) {
                if (ok) {
                    resolved[serial] = info;
                    if (serial == "watch-fast") {
                        watchResolvedMs = transportSteadyNowMs() - t0;
                    }
                } else {
                    failed.push_back(serial);
                }
            },
            350ULL, 4u);

        assert(watchResolvedMs < 1000ULL);
        assert(resolved.size() == 1u);
        assert(resolved["watch-fast"].isWatch);
        assert(resolved["watch-fast"].model == "Pixel Watch 3");
        assert(failed.size() == 3u);
        for (const auto& s : serials) {
            assert(server.connectionCount(s) == 1);
        }

        std::printf(
            "[PASS] Parallel USB metadata probe (3 slow + watch): watch resolved in %llu ms with 1 shell conn/device\n",
            static_cast<unsigned long long>(watchResolvedMs));
    }

    // Subtest B: Empty model with valid sentinel succeeds; missing sentinel fails; phone parsed cleanly
    {
        std::vector<std::string> serials = {"phone-fast", "watch-empty-model", "broken-no-sep"};
        std::map<std::string, UsbDeviceInfo> resolved;
        std::vector<std::string> failed;

        probeUsbMetadataBatchParallel(
            serials, server.port(), []() { return false; },
            [&](const std::string& serial, bool ok, const UsbDeviceInfo& info) {
                if (ok) {
                    resolved[serial] = info;
                } else {
                    failed.push_back(serial);
                }
            },
            1500ULL, 4u);

        assert(resolved.size() == 2u);
        assert(!resolved["phone-fast"].isWatch);
        assert(resolved["phone-fast"].model == "Pixel 9");
        assert(resolved["watch-empty-model"].isWatch);
        assert(resolved["watch-empty-model"].model.empty());
        assert(failed.size() == 1u && failed[0] == "broken-no-sep");
        for (const auto& s : serials) {
            assert(server.connectionCount(s) == 1);
        }

        std::printf("[PASS] Parallel USB metadata probe: empty model accepted, missing sentinel rejected\n");
    }

    // Subtest C: Failure backoff suppresses immediate retries on subsequent tracker events
    {
        UsbMetaProbeBackoff backoff;
        std::vector<std::string> online = {"slow-backoff", "watch-fast"};
        std::map<std::string, UsbDeviceInfo> cache;

        auto runPass = [&](uint64_t nowMs) {
            std::vector<std::string> pending;
            for (const auto& s : online) {
                if (cache.find(s) == cache.end() && !backoff.shouldSkip(s, nowMs)) {
                    pending.push_back(s);
                }
            }
            probeUsbMetadataBatchParallel(
                pending, server.port(), []() { return false; },
                [&](const std::string& serial, bool ok, const UsbDeviceInfo& info) {
                    if (ok) {
                        backoff.clearSerial(serial);
                        cache[serial] = info;
                    } else {
                        backoff.recordFailure(serial, nowMs);
                    }
                },
                150ULL, 4u);
        };

        const uint64_t tStart = transportSteadyNowMs();
        runPass(tStart);
        assert(server.connectionCount("slow-backoff") == 1);
        assert(cache.count("watch-fast") == 1u);

        // Immediate retry (500 ms later) must be suppressed by 2 s backoff
        runPass(tStart + 500ULL);
        assert(server.connectionCount("slow-backoff") == 1);

        // After disconnect/replug (clearSerial), retry happens immediately
        backoff.clearSerial("slow-backoff");
        runPass(tStart + 600ULL);
        assert(server.connectionCount("slow-backoff") == 2);

        std::printf("[PASS] Parallel USB metadata probe: failure backoff suppresses immediate retries\n");
    }

    // Subtest D: Cancellation aborts active select() slots within 200 ms without reporting failures
    {
        std::vector<std::string> serials = {"slow-cancel-1", "slow-cancel-2", "slow-cancel-3"};
        std::atomic<bool> cancelled{false};
        std::atomic<int> callbacks{0};
        std::thread worker([&]() {
            probeUsbMetadataBatchParallel(
                serials, server.port(), [&]() { return cancelled.load(std::memory_order_acquire); },
                [&](const std::string&, bool, const UsbDeviceInfo&) { callbacks.fetch_add(1); }, 2500ULL, 4u);
        });
        sleepMs(60);
        const uint64_t t0 = transportSteadyNowMs();
        cancelled.store(true, std::memory_order_release);
        worker.join();
        const uint64_t abortMs = transportSteadyNowMs() - t0;

        assert(abortMs < 200ULL);
        assert(callbacks.load() == 0);
        std::printf("[PASS] Parallel USB metadata probe abort latency: %llu ms (limit < 200 ms)\n",
                    static_cast<unsigned long long>(abortMs));
    }

    server.stop();
}

void runBeforeAfterBenchmarks(uint64_t measuredParallelAdbMs) {
    // 1. Simulated 60-second idle Wi-Fi discovery window
    constexpr uint64_t kWindowMs = 60000ULL;
    const int beforeAdapterCalls = static_cast<int>(kWindowMs / 1200ULL); // 50 calls

    SubnetBroadcastCache cache;
    WifiDiscoveryBackoff backoff;
    int afterAdapterCalls = 0;
    uint64_t t = 0;
    while (t < kWindowMs) {
        cache.getOrFetch("", t, 1u, [&](const std::string&) {
            ++afterAdapterCalls;
            return std::vector<uint32_t>{0xFFFFFFFFu};
        });
        t += backoff.currentIntervalMs(false);
        backoff.onProbeSent();
    }
    assert(afterAdapterCalls <= 4);

    // 2. Bluetooth reconnect with valid btCachedChannel_ (simulated 400 ms SDP lookup)
    constexpr int kSimulatedSdpMs = 400;
    const uint64_t btBeforeStart = transportSteadyNowMs();
    sleepMs(kSimulatedSdpMs); // Old path: unconditional LUP_FLUSHCACHE SDP before cached channel
    const uint64_t btBeforeMs = transportSteadyNowMs() - btBeforeStart;

    int consecutiveMisses = 0;
    const uint64_t btAfterStart = transportSteadyNowMs();
    BtConnectPlanResult btAfterRes = runBtConnectPlan(
        7, consecutiveMisses, 12, 1500ULL, 4000ULL,
        [](int ch, uint64_t) { return static_cast<TransportSocket>(100 + ch); },
        []() {
            sleepMs(kSimulatedSdpMs);
            return 7;
        },
        [](const std::vector<int>&, uint64_t, uint64_t) { return std::make_pair(kInvalidTransportSocket, 0); },
        []() { return false; });
    const uint64_t btAfterMs = transportSteadyNowMs() - btAfterStart;
    assert(btAfterRes.sock != kInvalidTransportSocket && !btAfterRes.attemptedSdp);
    assert(btAfterMs < btBeforeMs);

    // 3. Multi-device USB ADB reconnect (3 unresponsive devices + watch)
    // Old path: 3 * 2500 ms = 7500 ms sequential timeout before reaching watch
    constexpr uint64_t adbBeforeMs = 3ULL * 2500ULL;
    assert(measuredParallelAdbMs < adbBeforeMs);

    std::printf("\n=== Before vs After Benchmark Summary ===\n");
    std::printf("  Idle GetAdaptersAddresses calls (60s): before=%d, after=%d (<= 1 per 15s)\n", beforeAdapterCalls,
                afterAdapterCalls);
    std::printf("  BT reconnect with cached channel:      before=%llu ms (with SDP), after=%llu ms (0 SDP calls)\n",
                static_cast<unsigned long long>(btBeforeMs), static_cast<unsigned long long>(btAfterMs));
    std::printf("  USB ADB probe (3 unresponsive+watch):  before=%llu ms (sequential), after=%llu ms (parallel)\n",
                static_cast<unsigned long long>(adbBeforeMs), static_cast<unsigned long long>(measuredParallelAdbMs));
}

} // namespace

int main() {
    nomi::test::ScopedWinsock wsaGuard;

    testWaitSocketConnectSlice();
    testSubnetBroadcastCacheAndInvalidation();
    testWifiDiscoveryProgressiveBackoff();
    testBtCacheFirstAndFallbackPlan();
    testParallelRfcommDiscoveryAndAbortLatency();
    uint64_t adbElapsedMs = testConcurrentAdbProbing();
    testUsbMetadataParsingAndBackoff();
    testParallelUsbMetadataProbing();
    runBeforeAfterBenchmarks(adbElapsedMs);

    std::printf("\nALL TRANSPORT PERF AND PARALLEL PROBE TESTS PASSED\n");
    return 0;
}
