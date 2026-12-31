#pragma once

#include "protocol.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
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
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace nomi {

#ifdef _WIN32
using TransportSocket = SOCKET;
inline constexpr TransportSocket kInvalidTransportSocket = INVALID_SOCKET;
#else
using TransportSocket = int;
inline constexpr TransportSocket kInvalidTransportSocket = -1;
#endif

inline uint64_t transportSteadyNowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

inline void transportCloseSocket(TransportSocket s) {
    if (s == kInvalidTransportSocket) return;
#ifdef _WIN32
    shutdown(s, SD_BOTH);
    closesocket(s);
#else
    shutdown(s, SHUT_RDWR);
    close(s);
#endif
}

inline bool transportSetNonBlocking(TransportSocket s, bool nonBlocking) {
#ifdef _WIN32
    u_long mode = nonBlocking ? 1UL : 0UL;
    return ioctlsocket(s, FIONBIO, &mode) == 0;
#else
    int flags = fcntl(s, F_GETFL, 0);
    if (flags < 0) return false;
    if (nonBlocking)
        flags |= O_NONBLOCK;
    else
        flags &= ~O_NONBLOCK;
    return fcntl(s, F_SETFL, flags) == 0;
#endif
}

inline bool transportIsInProgressOrWouldBlock() {
#ifdef _WIN32
    const int err = WSAGetLastError();
    return err == WSAEWOULDBLOCK || err == WSAEINPROGRESS;
#else
    const int err = errno;
    return err == EINPROGRESS || err == EWOULDBLOCK || err == EAGAIN || err == EINTR;
#endif
}

inline bool transportGetSocketError(TransportSocket s, int& outErr) {
    outErr = 0;
#ifdef _WIN32
    int len = static_cast<int>(sizeof(outErr));
    return getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&outErr), &len) == 0;
#else
    socklen_t len = static_cast<socklen_t>(sizeof(outErr));
    return getsockopt(s, SOL_SOCKET, SO_ERROR, &outErr, &len) == 0;
#endif
}

inline void transportSetSocketTimeouts(TransportSocket s, int timeoutMs) {
    if (s == kInvalidTransportSocket || timeoutMs < 0) return;
#ifdef _WIN32
    const DWORD to = static_cast<DWORD>(timeoutMs);
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&to), sizeof(to));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&to), sizeof(to));
#else
    timeval tv{};
    tv.tv_sec = timeoutMs / 1000;
    tv.tv_usec = (timeoutMs % 1000) * 1000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
}

enum class ConnectWaitStatus {
    Connected,
    TimedOut,
    Failed,
};

inline ConnectWaitStatus transportWaitSocketConnectSlice(TransportSocket s, uint64_t sliceMs) {
    if (s == kInvalidTransportSocket) return ConnectWaitStatus::Failed;
#ifndef _WIN32
    if (s < 0 || s >= FD_SETSIZE) return ConnectWaitStatus::Failed;
#endif

    fd_set wfds;
    fd_set efds;
    FD_ZERO(&wfds);
    FD_ZERO(&efds);
    FD_SET(s, &wfds);
    FD_SET(s, &efds);

    timeval tv{};
    tv.tv_sec = static_cast<long>(sliceMs / 1000ULL);
    tv.tv_usec = static_cast<long>((sliceMs % 1000ULL) * 1000ULL);

#ifdef _WIN32
    int sel = select(0, nullptr, &wfds, &efds, &tv);
#else
    int sel = select(static_cast<int>(s) + 1, nullptr, &wfds, &efds, &tv);
#endif
    if (sel < 0) return ConnectWaitStatus::Failed;
    if (sel == 0) return ConnectWaitStatus::TimedOut;

    int soErr = 0;
    if (FD_ISSET(s, &wfds) && !FD_ISSET(s, &efds) && transportGetSocketError(s, soErr) && soErr == 0) {
        return ConnectWaitStatus::Connected;
    }
    return ConnectWaitStatus::Failed;
}

/**
 * Thread-safe TTL + generation-invalidated cache for subnet broadcast targets,
 * keyed by active bindIp. Avoids repeated GetAdaptersAddresses() calls during
 * idle Wi-Fi discovery while refreshing immediately on interface/config changes.
 */
class SubnetBroadcastCache {
public:
    static constexpr uint64_t kTtlMs = 15000ULL;

    template <typename FetchFn>
    std::vector<uint32_t> getOrFetch(const std::string& bindIp, uint64_t nowMs, uint32_t currentGen,
                                     FetchFn&& fetchFn) {
        {
            std::lock_guard<std::mutex> lk(mtx_);
            const bool valid = hasEntry_ && cachedGen_ == currentGen && cachedBindIp_ == bindIp &&
                               nowMs >= cachedAtMs_ && (nowMs - cachedAtMs_) < kTtlMs;
            if (valid) {
                return cachedTargets_;
            }
        }

        std::vector<uint32_t> fresh = fetchFn(bindIp);
        {
            std::lock_guard<std::mutex> lk(mtx_);
            cachedBindIp_ = bindIp;
            cachedTargets_ = fresh;
            cachedAtMs_ = nowMs;
            cachedGen_ = currentGen;
            hasEntry_ = true;
        }
        return fresh;
    }

    void clear() {
        std::lock_guard<std::mutex> lk(mtx_);
        hasEntry_ = false;
        cachedBindIp_.clear();
        cachedTargets_.clear();
        cachedAtMs_ = 0;
        cachedGen_ = 0;
    }

private:
    std::mutex mtx_;
    bool hasEntry_ = false;
    std::string cachedBindIp_;
    std::vector<uint32_t> cachedTargets_;
    uint64_t cachedAtMs_ = 0;
    uint32_t cachedGen_ = 0;
};

/**
 * Bounded progressive backoff controller for idle Wi-Fi discovery probes.
 * Starts at 1200 ms (or 800 ms with manual IP) and doubles up to a cap while
 * disconnected, resetting immediately on probe kicks, interface changes, or
 * discovery restarts.
 */
class WifiDiscoveryBackoff {
public:
    static constexpr uint64_t kInitialBroadcastMs = 1200ULL;
    static constexpr uint64_t kMaxBroadcastMs = 8000ULL;
    static constexpr uint64_t kInitialManualMs = 800ULL;
    static constexpr uint64_t kMaxManualMs = 5000ULL;

    uint64_t currentIntervalMs(bool hasManualIp) const {
        const uint64_t base = hasManualIp ? kInitialManualMs : kInitialBroadcastMs;
        const uint64_t cap = hasManualIp ? kMaxManualMs : kMaxBroadcastMs;
        const uint32_t shift = (idleSteps_ < 4u) ? idleSteps_ : 4u;
        const uint64_t scaled = base << shift;
        return (scaled < cap) ? scaled : cap;
    }

    void onProbeSent() {
        if (idleSteps_ < 4u) {
            ++idleSteps_;
        }
    }

    void reset() { idleSteps_ = 0; }

private:
    uint32_t idleSteps_ = 0;
};

struct BtConnectPlanResult {
    TransportSocket sock = kInvalidTransportSocket;
    int connectedPort = 0;
    int sdpChannel = 0;
    bool attemptedSdp = false;
};

/**
 * Cache-first Bluetooth RFCOMM connection planner:
 *  1. If cachedCh > 0, attempt direct connect on cachedCh first (zero SDP calls on hit).
 *  2. Only invoke resolveSdp() when cachedCh == 0 or direct cached connect fails.
 *  3. If SDP returns a valid channel != cachedCh, connect directly to it.
 *  4. If SDP misses (returns 0), increment consecutiveSdpMisses; on the first miss,
 *     run bounded parallel fallback probing across channels 1..maxChannel (excluding cachedCh).
 */
template <typename ConnectSingleFn, typename ResolveSdpFn, typename ProbeParallelFn, typename IsCancelledFn>
BtConnectPlanResult runBtConnectPlan(int cachedCh, int& consecutiveSdpMisses, int maxFallbackChannel,
                                     uint64_t perChannelTimeoutMs, uint64_t fallbackBudgetMs,
                                     ConnectSingleFn&& connectSingle, ResolveSdpFn&& resolveSdp,
                                     ProbeParallelFn&& probeParallel, IsCancelledFn&& isCancelled) {
    BtConnectPlanResult res{};

    if (cachedCh > 0 && !isCancelled()) {
        TransportSocket s = connectSingle(cachedCh, perChannelTimeoutMs);
        if (s != kInvalidTransportSocket) {
            consecutiveSdpMisses = 0;
            res.sock = s;
            res.connectedPort = cachedCh;
            return res;
        }
    }

    if (isCancelled()) {
        return res;
    }

    res.attemptedSdp = true;
    const int ch = resolveSdp();
    res.sdpChannel = ch;
    if (isCancelled()) {
        return res;
    }

    if (ch > 0) {
        consecutiveSdpMisses = 0;
        if (ch != cachedCh) {
            TransportSocket s = connectSingle(ch, perChannelTimeoutMs);
            if (s != kInvalidTransportSocket) {
                res.sock = s;
                res.connectedPort = ch;
            }
        }
        return res;
    }

    ++consecutiveSdpMisses;
    if (consecutiveSdpMisses == 1 && !isCancelled()) {
        std::vector<int> fallbackChannels;
        fallbackChannels.reserve(static_cast<size_t>(maxFallbackChannel));
        for (int port = 1; port <= maxFallbackChannel; ++port) {
            if (port != cachedCh) {
                fallbackChannels.push_back(port);
            }
        }
        if (!fallbackChannels.empty()) {
            auto [sock, port] = probeParallel(fallbackChannels, fallbackBudgetMs, perChannelTimeoutMs);
            if (sock != kInvalidTransportSocket) {
                consecutiveSdpMisses = 0;
                res.sock = sock;
                res.connectedPort = port;
            }
        }
    }
    return res;
}

/**
 * Bounded parallel non-blocking socket connector using a single select() loop.
 *
 * openNonBlockingFn(int channel, bool& immediateConnect) -> TransportSocket:
 *   Creates a non-blocking socket and initiates connect().
 *   - Returns kInvalidTransportSocket if socket creation or connect failed immediately.
 *   - Sets immediateConnect = true if connect() succeeded synchronously.
 *   - Sets immediateConnect = false if connect() is pending (WSAEWOULDBLOCK / EINPROGRESS).
 *
 * On first successful connection, closes all other active probe sockets immediately
 * and returns {winningSocket, winningChannel}. Respects isCancelled() within ~50 ms.
 */
template <typename OpenNonBlockingFn, typename IsCancelledFn, typename CloseSocketFn>
std::pair<TransportSocket, int> probeChannelsParallel(const std::vector<int>& channels, uint64_t totalBudgetMs,
                                                      uint64_t perChannelTimeoutMs, size_t maxConcurrency,
                                                      OpenNonBlockingFn&& openNonBlockingFn,
                                                      IsCancelledFn&& isCancelled, CloseSocketFn&& closeSocketFn) {
    constexpr uint64_t kSelectSliceMs = 50ULL;
    if (channels.empty() || totalBudgetMs == 0 || perChannelTimeoutMs == 0 || isCancelled()) {
        return {kInvalidTransportSocket, 0};
    }
    const size_t concurrency = (maxConcurrency > 0) ? maxConcurrency : 1u;

    struct Slot {
        TransportSocket sock = kInvalidTransportSocket;
        int channel = 0;
        uint64_t deadlineMs = 0;
    };

    std::vector<Slot> active;
    active.reserve(concurrency);

    auto closeAllActive = [&]() {
        for (auto& slot : active) {
            if (slot.sock != kInvalidTransportSocket) {
                closeSocketFn(slot.sock);
                slot.sock = kInvalidTransportSocket;
            }
        }
        active.clear();
    };

    const uint64_t budgetDeadline = transportSteadyNowMs() + totalBudgetMs;
    size_t nextIdx = 0;

    while (!isCancelled()) {
        const uint64_t now = transportSteadyNowMs();
        if (now >= budgetDeadline) break;

        // Fill up to maxConcurrency slots
        while (active.size() < concurrency && nextIdx < channels.size() && !isCancelled()) {
            const uint64_t curNow = transportSteadyNowMs();
            if (curNow >= budgetDeadline) break;

            const int ch = channels[nextIdx++];
            bool immediateConnect = false;
            TransportSocket s = openNonBlockingFn(ch, immediateConnect);
            if (s == kInvalidTransportSocket) {
                continue;
            }
            if (immediateConnect) {
                closeAllActive();
                if (isCancelled()) {
                    closeSocketFn(s);
                    return {kInvalidTransportSocket, 0};
                }
                return {s, ch};
            }
            const uint64_t remBudget = budgetDeadline - curNow;
            const uint64_t slotTo = (remBudget < perChannelTimeoutMs) ? remBudget : perChannelTimeoutMs;
            active.push_back(Slot{s, ch, curNow + slotTo});
        }

        if (active.empty()) {
            if (nextIdx >= channels.size()) break;
            continue;
        }

        const uint64_t selectNow = transportSteadyNowMs();
        if (selectNow >= budgetDeadline) break;

        auto nearestIt = std::min_element(active.begin(), active.end(),
                                          [](const Slot& a, const Slot& b) { return a.deadlineMs < b.deadlineMs; });
        const uint64_t nearestDeadline = (nearestIt != active.end() && nearestIt->deadlineMs < budgetDeadline)
                                             ? nearestIt->deadlineMs
                                             : budgetDeadline;
        uint64_t waitMs = (nearestDeadline > selectNow) ? (nearestDeadline - selectNow) : 0ULL;
        if (waitMs > kSelectSliceMs) waitMs = kSelectSliceMs;

        fd_set wfds;
        fd_set efds;
        FD_ZERO(&wfds);
        FD_ZERO(&efds);
#ifndef _WIN32
        TransportSocket maxFd = 0;
#endif
        for (const auto& slot : active) {
            FD_SET(slot.sock, &wfds);
            FD_SET(slot.sock, &efds);
#ifndef _WIN32
            if (slot.sock > maxFd) maxFd = slot.sock;
#endif
        }

        timeval tv{};
        tv.tv_sec = static_cast<long>(waitMs / 1000ULL);
        tv.tv_usec = static_cast<long>((waitMs % 1000ULL) * 1000ULL);

#ifdef _WIN32
        int sel = select(0, nullptr, &wfds, &efds, &tv);
#else
        int sel = select(static_cast<int>(maxFd) + 1, nullptr, &wfds, &efds, &tv);
#endif
        if (isCancelled()) {
            closeAllActive();
            return {kInvalidTransportSocket, 0};
        }

        const uint64_t afterNow = transportSteadyNowMs();
        if (sel > 0) {
            for (size_t i = 0; i < active.size();) {
                const TransportSocket s = active[i].sock;
                const bool writable = FD_ISSET(s, &wfds) != 0;
                const bool errored = FD_ISSET(s, &efds) != 0;
                if (writable || errored) {
                    int soErr = 0;
                    if (writable && !errored && transportGetSocketError(s, soErr) && soErr == 0) {
                        const int winCh = active[i].channel;
                        active[i].sock = kInvalidTransportSocket;
                        closeAllActive();
                        if (isCancelled()) {
                            closeSocketFn(s);
                            return {kInvalidTransportSocket, 0};
                        }
                        return {s, winCh};
                    }
                    closeSocketFn(s);
                    active.erase(active.begin() + static_cast<std::ptrdiff_t>(i));
                    continue;
                }
                ++i;
            }
        } else if (sel < 0) {
            closeAllActive();
            return {kInvalidTransportSocket, 0};
        }

        // Expire any timed-out slots
        for (size_t i = 0; i < active.size();) {
            if (afterNow >= active[i].deadlineMs) {
                closeSocketFn(active[i].sock);
                active.erase(active.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            ++i;
        }
    }

    closeAllActive();
    return {kInvalidTransportSocket, 0};
}

inline std::string formatAdbRequest(const std::string& req) {
    char hdr[8];
    std::snprintf(hdr, sizeof(hdr), "%04x", static_cast<unsigned>(req.size()));
    return std::string(hdr, 4) + req;
}

namespace detail {

inline constexpr uint64_t kParallelAdbSelectSliceMs = 50ULL;
#ifdef _WIN32
inline constexpr int kParallelAdbSendFlags = 0;
#else
inline constexpr int kParallelAdbSendFlags = MSG_NOSIGNAL;
#endif

enum class AdbProbePhase {
    Connecting,
    SendingTransport,
    ReadingTransportResp,
    SendingService,
    ReadingServiceResp,
    ReadingOutput,
};

enum class AdbHandshakeAction {
    StopWithSuccess,
    ReadOutputToEof,
};

struct AdbProbeSlot {
    TransportSocket sock = kInvalidTransportSocket;
    std::string serial;
    AdbProbePhase phase = AdbProbePhase::Connecting;
    std::string txBuf;
    size_t txPos = 0;
    char rxBuf[4]{};
    size_t rxPos = 0;
    std::string output;
    uint64_t deadlineMs = 0;
};

template <typename IsCancelledFn, typename OnHandshakeReadyFn, typename OnOutputCompleteFn, typename OnSlotFailedFn>
void runParallelAdbProbes(const std::vector<std::string>& serials, uint16_t adbPort, const std::string& serviceReq,
                          IsCancelledFn&& isCancelled, uint64_t perDeviceTimeoutMs, size_t maxConcurrency,
                          size_t maxOutputBytes, OnHandshakeReadyFn&& onHandshakeReady,
                          OnOutputCompleteFn&& onOutputComplete, OnSlotFailedFn&& onSlotFailed) {
    const size_t concurrency = (maxConcurrency > 0) ? maxConcurrency : 1u;
    std::vector<AdbProbeSlot> active;
    active.reserve(concurrency);

    auto closeAllActive = [&]() {
        for (auto& slot : active) {
            if (slot.sock != kInvalidTransportSocket) {
                transportCloseSocket(slot.sock);
                slot.sock = kInvalidTransportSocket;
            }
        }
        active.clear();
    };

    auto openSlot = [&](const std::string& serial, AdbProbeSlot& out) -> bool {
        if (serial.empty()) return false;
        TransportSocket s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == kInvalidTransportSocket) return false;

        const int flag = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&flag), sizeof(flag));
        if (!transportSetNonBlocking(s, true)) {
            transportCloseSocket(s);
            return false;
        }

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(adbPort);
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

        int rc = connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        if (rc != 0 && !transportIsInProgressOrWouldBlock()) {
            transportCloseSocket(s);
            return false;
        }

        out.sock = s;
        out.serial = serial;
        out.txBuf = formatAdbRequest("host:transport:" + serial);
        out.txPos = 0;
        out.rxPos = 0;
        out.output.clear();
        out.phase = (rc == 0) ? AdbProbePhase::SendingTransport : AdbProbePhase::Connecting;
        out.deadlineMs = transportSteadyNowMs() + perDeviceTimeoutMs;
        return true;
    };

    size_t nextIdx = 0;
    while (!isCancelled()) {
        while (active.size() < concurrency && nextIdx < serials.size() && !isCancelled()) {
            const std::string& serial = serials[nextIdx++];
            AdbProbeSlot slot;
            if (openSlot(serial, slot)) {
                active.push_back(std::move(slot));
            } else if (!isCancelled()) {
                onSlotFailed(serial);
            }
        }

        if (active.empty()) {
            if (nextIdx >= serials.size()) break;
            continue;
        }

        const uint64_t now = transportSteadyNowMs();
        auto nearestIt =
            std::min_element(active.begin(), active.end(),
                             [](const AdbProbeSlot& a, const AdbProbeSlot& b) { return a.deadlineMs < b.deadlineMs; });
        const uint64_t nearestDeadline = nearestIt->deadlineMs;
        uint64_t waitMs = (nearestDeadline > now) ? (nearestDeadline - now) : 0ULL;
        if (waitMs > kParallelAdbSelectSliceMs) waitMs = kParallelAdbSelectSliceMs;

        fd_set rfds;
        fd_set wfds;
        fd_set efds;
        FD_ZERO(&rfds);
        FD_ZERO(&wfds);
        FD_ZERO(&efds);
#ifndef _WIN32
        TransportSocket maxFd = 0;
#endif
        for (const auto& slot : active) {
            FD_SET(slot.sock, &efds);
            if (slot.phase == AdbProbePhase::Connecting || slot.phase == AdbProbePhase::SendingTransport ||
                slot.phase == AdbProbePhase::SendingService) {
                FD_SET(slot.sock, &wfds);
            } else {
                FD_SET(slot.sock, &rfds);
            }
#ifndef _WIN32
            if (slot.sock > maxFd) maxFd = slot.sock;
#endif
        }

        timeval tv{};
        tv.tv_sec = static_cast<long>(waitMs / 1000ULL);
        tv.tv_usec = static_cast<long>((waitMs % 1000ULL) * 1000ULL);

#ifdef _WIN32
        int sel = select(0, &rfds, &wfds, &efds, &tv);
#else
        int sel = select(static_cast<int>(maxFd) + 1, &rfds, &wfds, &efds, &tv);
#endif
        if (isCancelled()) {
            closeAllActive();
            return;
        }
        if (sel < 0) {
#ifndef _WIN32
            if (errno == EINTR) continue;
#endif
            closeAllActive();
            return;
        }

        const uint64_t afterNow = transportSteadyNowMs();
        for (size_t i = 0; i < active.size();) {
            auto& slot = active[i];
            const TransportSocket s = slot.sock;
            bool failed = false;
            bool cleanEof = false;

            if (sel > 0) {
                if (FD_ISSET(s, &efds)) {
                    failed = true;
                } else if (slot.phase == AdbProbePhase::Connecting && FD_ISSET(s, &wfds)) {
                    int soErr = 0;
                    if (!transportGetSocketError(s, soErr) || soErr != 0) {
                        failed = true;
                    } else {
                        slot.phase = AdbProbePhase::SendingTransport;
                    }
                }

                if (!failed &&
                    (slot.phase == AdbProbePhase::SendingTransport || slot.phase == AdbProbePhase::SendingService) &&
                    FD_ISSET(s, &wfds)) {
                    int n = send(s, slot.txBuf.data() + slot.txPos, static_cast<int>(slot.txBuf.size() - slot.txPos),
                                 kParallelAdbSendFlags);
                    if (n > 0) {
                        slot.txPos += static_cast<size_t>(n);
                        if (slot.txPos == slot.txBuf.size()) {
                            slot.rxPos = 0;
                            slot.phase = (slot.phase == AdbProbePhase::SendingTransport)
                                             ? AdbProbePhase::ReadingTransportResp
                                             : AdbProbePhase::ReadingServiceResp;
                        }
                    } else if (n == 0 || !transportIsInProgressOrWouldBlock()) {
                        failed = true;
                    }
                }

                if (!failed &&
                    (slot.phase == AdbProbePhase::ReadingTransportResp ||
                     slot.phase == AdbProbePhase::ReadingServiceResp) &&
                    FD_ISSET(s, &rfds)) {
                    int n = recv(s, slot.rxBuf + slot.rxPos, static_cast<int>(4u - slot.rxPos), 0);
                    if (n > 0) {
                        slot.rxPos += static_cast<size_t>(n);
                        if (slot.rxPos == 4u) {
                            if (std::memcmp(slot.rxBuf, "OKAY", 4) != 0) {
                                failed = true;
                            } else if (slot.phase == AdbProbePhase::ReadingTransportResp) {
                                slot.txBuf = serviceReq;
                                slot.txPos = 0;
                                slot.phase = AdbProbePhase::SendingService;
                            } else {
                                if (onHandshakeReady(slot) == AdbHandshakeAction::StopWithSuccess) {
                                    closeAllActive();
                                    return;
                                }
                                slot.phase = AdbProbePhase::ReadingOutput;
                            }
                        }
                    } else if (n == 0 || !transportIsInProgressOrWouldBlock()) {
                        failed = true;
                    }
                }

                if (!failed && slot.phase == AdbProbePhase::ReadingOutput && FD_ISSET(s, &rfds)) {
                    char buf[256];
                    int n = recv(s, buf, static_cast<int>(sizeof(buf)), 0);
                    if (n > 0) {
                        if (slot.output.size() + static_cast<size_t>(n) > maxOutputBytes) {
                            failed = true;
                        } else {
                            slot.output.append(buf, static_cast<size_t>(n));
                        }
                    } else if (n == 0) {
                        cleanEof = true;
                    } else if (!transportIsInProgressOrWouldBlock()) {
                        failed = true;
                    }
                }
            }

            if (cleanEof) {
                std::string finishedSerial = std::move(slot.serial);
                std::string finishedOutput = std::move(slot.output);
                transportCloseSocket(s);
                active.erase(active.begin() + static_cast<std::ptrdiff_t>(i));
                if (!isCancelled()) {
                    onOutputComplete(std::move(finishedSerial), std::move(finishedOutput));
                }
                continue;
            }

            if (failed || afterNow >= slot.deadlineMs) {
                std::string failedSerial = std::move(slot.serial);
                transportCloseSocket(s);
                active.erase(active.begin() + static_cast<std::ptrdiff_t>(i));
                if (!isCancelled()) {
                    onSlotFailed(failedSerial);
                }
                continue;
            }
            ++i;
        }
    }

    closeAllActive();
}

} // namespace detail

/**
 * Bounded parallel non-blocking ADB device prober.
 *
 * Probes attached ADB serial candidates concurrently (up to maxConcurrency, default 4)
 * by connecting to 127.0.0.1:<adbPort> and performing:
 *   1. host:transport:<serial> -> expect "OKAY"
 *   2. <targetService>         -> expect "OKAY" (e.g. "localabstract:nomi_watchmic_usb")
 *
 * Each candidate has a short per-device timeout (default 500 ms). As soon as any
 * candidate completes both handshakes, all other probe sockets are closed immediately
 * and the winning socket is restored to blocking mode with postConnectTimeoutMs.
 */
template <typename IsCancelledFn>
std::pair<TransportSocket, std::string>
probeAdbCandidatesParallel(const std::vector<std::string>& candidates, uint16_t adbPort,
                           const std::string& targetService, IsCancelledFn&& isCancelled,
                           uint64_t perDeviceTimeoutMs = 500ULL, size_t maxConcurrency = 4u,
                           int postConnectTimeoutMs = 2500) {
    if (candidates.empty() || targetService.empty() || isCancelled()) {
        return {kInvalidTransportSocket, ""};
    }

    const std::string serviceReq = formatAdbRequest(targetService);
    TransportSocket winSock = kInvalidTransportSocket;
    std::string winSerial;

    detail::runParallelAdbProbes(
        candidates, adbPort, serviceReq, isCancelled, perDeviceTimeoutMs, maxConcurrency, 0u,
        [&](detail::AdbProbeSlot& slot) {
            winSock = slot.sock;
            winSerial = std::move(slot.serial);
            slot.sock = kInvalidTransportSocket;
            return detail::AdbHandshakeAction::StopWithSuccess;
        },
        [](std::string&&, std::string&&) {}, [](const std::string&) {});

    if (winSock == kInvalidTransportSocket) {
        return {kInvalidTransportSocket, ""};
    }
    if (isCancelled() || !transportSetNonBlocking(winSock, false)) {
        transportCloseSocket(winSock);
        return {kInvalidTransportSocket, ""};
    }
    transportSetSocketTimeouts(winSock, postConnectTimeoutMs);
    return {winSock, std::move(winSerial)};
}

template <typename IsCancelledFn>
std::pair<TransportSocket, std::string>
probeAdbCandidatesParallel(const std::vector<std::string>& candidates, uint16_t adbPort, uint16_t watchTcpPort,
                           IsCancelledFn&& isCancelled, uint64_t perDeviceTimeoutMs = 500ULL,
                           size_t maxConcurrency = 4u, int postConnectTimeoutMs = 2500) {
    return probeAdbCandidatesParallel(candidates, adbPort, "tcp:" + std::to_string(watchTcpPort),
                                      std::forward<IsCancelledFn>(isCancelled), perDeviceTimeoutMs, maxConcurrency,
                                      postConnectTimeoutMs);
}

/**
 * Returns true if the comma-separated `ro.build.characteristics` value contains
 * the Wear OS `watch` token (case-insensitive, trimmed).
 */
inline bool isWearOsCharacteristics(const std::string& characteristics) {
    size_t pos = 0;
    while (pos <= characteristics.size()) {
        size_t comma = characteristics.find(',', pos);
        size_t end = (comma == std::string::npos) ? characteristics.size() : comma;
        std::string token = characteristics.substr(pos, end - pos);
        size_t first = 0;
        while (first < token.size() && std::isspace(static_cast<unsigned char>(token[first]))) {
            ++first;
        }
        size_t last = token.size();
        while (last > first && std::isspace(static_cast<unsigned char>(token[last - 1]))) {
            --last;
        }
        token = token.substr(first, last - first);
        std::transform(token.begin(), token.end(), token.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        if (token == "watch") {
            return true;
        }
        if (comma == std::string::npos) {
            break;
        }
        pos = comma + 1;
    }
    return false;
}

/**
 * Sanitizes an ADB `ro.product.model` output line by stripping control characters,
 * trimming leading/trailing whitespace, and capping length.
 */
inline std::string sanitizeUsbModelName(const std::string& raw) {
    constexpr size_t kMaxModelLen = 64u;
    std::string cleaned;
    cleaned.reserve(std::min<size_t>(raw.size(), kMaxModelLen));
    for (unsigned char ch : raw) {
        if (ch == '\r' || ch == '\n') {
            if (!cleaned.empty()) {
                break;
            }
            continue;
        }
        if (ch >= 0x20u && ch != 0x7Fu) {
            cleaned.push_back(static_cast<char>(ch));
            if (cleaned.size() >= kMaxModelLen) {
                break;
            }
        }
    }
    size_t start = 0;
    while (start < cleaned.size() && std::isspace(static_cast<unsigned char>(cleaned[start]))) {
        ++start;
    }
    size_t end = cleaned.size();
    while (end > start && std::isspace(static_cast<unsigned char>(cleaned[end - 1]))) {
        --end;
    }
    return cleaned.substr(start, end - start);
}

inline constexpr const char* kUsbMetaSeparator = "__MICWATCH_META_SEP__";

/**
 * Builds a single `adb shell` command that fetches `ro.build.characteristics`
 * and `ro.product.model` separated by a sentinel line so each USB device only
 * requires one ADB shell round trip.
 */
inline std::string buildUsbMetadataShellCommand() {
    return std::string("getprop ro.build.characteristics; echo ") + kUsbMetaSeparator + "; getprop ro.product.model";
}

/**
 * Parses the combined output of `buildUsbMetadataShellCommand()`.
 * Returns false if the sentinel line is missing; an empty `ro.product.model`
 * after a valid sentinel succeeds with an empty model string.
 */
inline bool parseUsbMetadataShellOutput(const std::string& serial, const std::string& rawOutput,
                                        UsbDeviceInfo& outInfo) {
    if (serial.empty()) return false;
    const size_t sepLen = std::strlen(kUsbMetaSeparator);
    size_t pos = 0;
    while (pos <= rawOutput.size()) {
        const size_t nl = rawOutput.find('\n', pos);
        const size_t lineEnd = (nl == std::string::npos) ? rawOutput.size() : nl;
        size_t trimmedEnd = lineEnd;
        while (trimmedEnd > pos && rawOutput[trimmedEnd - 1] == '\r') {
            --trimmedEnd;
        }
        if ((trimmedEnd - pos) == sepLen && rawOutput.compare(pos, sepLen, kUsbMetaSeparator) == 0) {
            const std::string charsRaw = rawOutput.substr(0, pos);
            const std::string modelRaw = (nl == std::string::npos) ? std::string() : rawOutput.substr(nl + 1);
            outInfo.serial = serial;
            outInfo.model = sanitizeUsbModelName(modelRaw);
            outInfo.isWatch = isWearOsCharacteristics(charsRaw);
            return true;
        }
        if (nl == std::string::npos) {
            break;
        }
        pos = nl + 1;
    }
    return false;
}

/**
 * Per-serial progressive retry backoff for failed USB metadata probes.
 * Starts at 2 s and doubles up to a 30 s cap to prevent repeated waterfalls on
 * every `host:track-devices` event for unresponsive devices.
 */
class UsbMetaProbeBackoff {
public:
    static constexpr uint64_t kInitialBackoffMs = 2000ULL;
    static constexpr uint64_t kMaxBackoffMs = 30000ULL;

    bool shouldSkip(const std::string& serial, uint64_t nowMs = transportSteadyNowMs()) const {
        auto it = entries_.find(serial);
        return it != entries_.end() && nowMs < it->second.retryAfterMs;
    }

    uint64_t recordFailure(const std::string& serial, uint64_t nowMs = transportSteadyNowMs()) {
        Entry& entry = entries_[serial];
        ++entry.failures;
        const uint32_t shift = (entry.failures > 1u) ? std::min<uint32_t>(entry.failures - 1u, 4u) : 0u;
        const uint64_t delayMs = std::min<uint64_t>(kInitialBackoffMs << shift, kMaxBackoffMs);
        entry.retryAfterMs = nowMs + delayMs;
        return delayMs;
    }

    void clearSerial(const std::string& serial) { entries_.erase(serial); }

    void retainOnly(const std::vector<std::string>& onlineSerials) {
        for (auto it = entries_.begin(); it != entries_.end();) {
            if (std::find(onlineSerials.begin(), onlineSerials.end(), it->first) == onlineSerials.end()) {
                it = entries_.erase(it);
            } else {
                ++it;
            }
        }
    }

    void clear() { entries_.clear(); }
    bool empty() const { return entries_.empty(); }
    size_t size() const { return entries_.size(); }

private:
    struct Entry {
        uint32_t failures = 0;
        uint64_t retryAfterMs = 0;
    };

    std::map<std::string, Entry> entries_;
};

/**
 * Bounded parallel non-blocking ADB USB metadata prober.
 *
 * Probes attached ADB serials concurrently (up to maxConcurrency, default 4)
 * with a single combined `adb shell` query per device and a per-device timeout
 * (default 1500 ms). Invokes `onDeviceResult(serial, ok, info)` immediately as
 * each slot reaches clean EOF or fails, without waiting for slower slots.
 */
template <typename IsCancelledFn, typename OnDeviceResultFn>
void probeUsbMetadataBatchParallel(const std::vector<std::string>& serials, uint16_t adbPort,
                                   IsCancelledFn&& isCancelled, OnDeviceResultFn&& onDeviceResult,
                                   uint64_t perDeviceTimeoutMs = 1500ULL, size_t maxConcurrency = 4u) {
    constexpr size_t kMaxOutputBytes = 2048u;

    if (serials.empty() || isCancelled()) {
        return;
    }

    const std::string shellReq = formatAdbRequest("shell:" + buildUsbMetadataShellCommand());
    detail::runParallelAdbProbes(
        serials, adbPort, shellReq, isCancelled, perDeviceTimeoutMs, maxConcurrency, kMaxOutputBytes,
        [](detail::AdbProbeSlot&) { return detail::AdbHandshakeAction::ReadOutputToEof; },
        [&](std::string&& finishedSerial, std::string&& finishedOutput) {
            UsbDeviceInfo info;
            const bool ok = parseUsbMetadataShellOutput(finishedSerial, finishedOutput, info);
            onDeviceResult(finishedSerial, ok, info);
        },
        [&](const std::string& failedSerial) { onDeviceResult(failedSerial, false, UsbDeviceInfo{}); });
}

struct UsbTargetResolution {
    std::string serial;
    bool matchedSaved = false;
    bool isWatch = false;
    bool savedOffline = false;
};

/**
 * Pure USB target resolver:
 * - If `savedSerial` is non-empty and online, selects it explicitly (even if not a Wear OS watch).
 * - Otherwise (Auto mode, or `savedSerial` is offline), selects the first online Wear OS watch
 *   (`isWatch == true`). Returns an empty serial if no watch is online in Auto mode so phones
 *   do not trigger false `watchAppMissing` banners or accidental APK sideloading.
 */
inline UsbTargetResolution resolveUsbTarget(const std::vector<UsbDeviceInfo>& devices, const std::string& savedSerial) {
    UsbTargetResolution out;
    if (!savedSerial.empty()) {
        auto it = std::find_if(devices.begin(), devices.end(),
                               [&savedSerial](const UsbDeviceInfo& dev) { return dev.serial == savedSerial; });
        if (it != devices.end()) {
            out.serial = it->serial;
            out.matchedSaved = true;
            out.isWatch = it->isWatch;
            return out;
        }
        out.savedOffline = true;
    }
    auto watchIt = std::find_if(devices.begin(), devices.end(), [](const UsbDeviceInfo& dev) { return dev.isWatch; });
    if (watchIt != devices.end()) {
        out.serial = watchIt->serial;
        out.isWatch = true;
    }
    return out;
}

// Installation must never follow a fallback device when a selected watch goes offline.
inline std::string resolveApkInstallTarget(const std::vector<UsbDeviceInfo>& devices, const std::string& saved) {
    const auto target = resolveUsbTarget(devices, saved);
    if (target.savedOffline || !target.isWatch) return {};
    if (saved.empty() &&
        std::count_if(devices.begin(), devices.end(), [](const UsbDeviceInfo& d) { return d.isWatch; }) != 1)
        return {};
    return target.serial;
}

inline ApkInstallTargetIssue diagnoseApkInstallTargetIssue(const std::vector<UsbDeviceInfo>& devices,
                                                           const std::string& saved) {
    if (!resolveApkInstallTarget(devices, saved).empty()) {
        return ApkInstallTargetIssue::None;
    }
    const auto target = resolveUsbTarget(devices, saved);
    if (target.savedOffline) {
        return ApkInstallTargetIssue::SavedWatchOffline;
    }
    if (saved.empty()) {
        const auto watchCount =
            std::count_if(devices.begin(), devices.end(), [](const UsbDeviceInfo& d) { return d.isWatch; });
        if (watchCount > 1) {
            return ApkInstallTargetIssue::MultipleWatches;
        }
    }
    return ApkInstallTargetIssue::NoOnlineWatch;
}

enum class AdbInstallErrorKind : uint8_t {
    Generic = 0,
    Timeout = 1,
    Unauthorized = 2,
    InsufficientStorage = 3,
    UpdateIncompatible = 4,
    VersionDowngrade = 5,
    OlderSdk = 6,
};

inline bool containsAsciiCaseInsensitive(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) return true;
    if (haystack.size() < needle.size()) return false;
    auto toLowerAscii = [](unsigned char c) -> unsigned char {
        return (c >= 'A' && c <= 'Z') ? static_cast<unsigned char>(c - 'A' + 'a') : c;
    };
    const size_t limit = haystack.size() - needle.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (toLowerAscii(static_cast<unsigned char>(haystack[i + j])) !=
                toLowerAscii(static_cast<unsigned char>(needle[j]))) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

inline bool adbInstallOutputIndicatesFailure(std::string_view output) {
    if (output.empty()) return false;
    if (containsAsciiCaseInsensitive(output, "INSTALL_FAILED_") ||
        containsAsciiCaseInsensitive(output, "INSTALL_PARSE_FAILED_") ||
        containsAsciiCaseInsensitive(output, "Failure [") ||
        containsAsciiCaseInsensitive(output, "device unauthorized")) {
        return true;
    }
    size_t pos = 0;
    while (pos < output.size()) {
        const size_t end = output.find('\n', pos);
        std::string_view line = (end == std::string_view::npos) ? output.substr(pos) : output.substr(pos, end - pos);
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t' || line.front() == '\r')) {
            line.remove_prefix(1);
        }
        if (line.size() >= 7 && containsAsciiCaseInsensitive(line.substr(0, 7), "failure")) {
            if (line.size() == 7 || line[7] == ' ' || line[7] == ':' || line[7] == '[') {
                return true;
            }
        }
        if (end == std::string_view::npos) break;
        pos = end + 1;
    }
    return false;
}

inline AdbInstallErrorKind classifyAdbInstallError(std::string_view output, bool timedOut = false) {
    if (timedOut) {
        return AdbInstallErrorKind::Timeout;
    }
    if (containsAsciiCaseInsensitive(output, "INSTALL_FAILED_UPDATE_INCOMPATIBLE") ||
        containsAsciiCaseInsensitive(output, "signatures do not match")) {
        return AdbInstallErrorKind::UpdateIncompatible;
    }
    if (containsAsciiCaseInsensitive(output, "INSTALL_FAILED_INSUFFICIENT_STORAGE") ||
        containsAsciiCaseInsensitive(output, "no space left on device")) {
        return AdbInstallErrorKind::InsufficientStorage;
    }
    if (containsAsciiCaseInsensitive(output, "device unauthorized") ||
        containsAsciiCaseInsensitive(output, "unauthorized")) {
        return AdbInstallErrorKind::Unauthorized;
    }
    if (containsAsciiCaseInsensitive(output, "INSTALL_FAILED_VERSION_DOWNGRADE")) {
        return AdbInstallErrorKind::VersionDowngrade;
    }
    if (containsAsciiCaseInsensitive(output, "INSTALL_FAILED_OLDER_SDK")) {
        return AdbInstallErrorKind::OlderSdk;
    }
    return AdbInstallErrorKind::Generic;
}

inline StrId adbInstallErrorToStrId(AdbInstallErrorKind kind) {
    switch (kind) {
    case AdbInstallErrorKind::Timeout:
        return StrId::ErrWatchApkTimeout;
    case AdbInstallErrorKind::Unauthorized:
        return StrId::ErrWatchApkUnauthorized;
    case AdbInstallErrorKind::InsufficientStorage:
        return StrId::ErrWatchApkInsufficientStorage;
    case AdbInstallErrorKind::UpdateIncompatible:
        return StrId::ErrWatchApkUpdateIncompatible;
    case AdbInstallErrorKind::VersionDowngrade:
        return StrId::ErrWatchApkVersionDowngrade;
    case AdbInstallErrorKind::OlderSdk:
        return StrId::ErrWatchApkOlderSdk;
    case AdbInstallErrorKind::Generic:
    default:
        return StrId::ErrWatchApkInstallFail;
    }
}

inline std::string summarizeAdbOutputForDiag(std::string_view output, size_t maxBytes = 240) {
    std::string out;
    out.reserve(std::min(output.size(), maxBytes + 3));
    bool prevSpace = true;
    bool truncated = false;
    for (char ch : output) {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (ch == '\r' || ch == '\n' || ch == '\t' || ch == ' ') {
            if (!prevSpace) {
                if (out.size() >= maxBytes) {
                    truncated = true;
                    break;
                }
                out.push_back(' ');
                prevSpace = true;
            }
        } else if (u >= 0x20u && u != 0x7Fu) {
            if (out.size() >= maxBytes) {
                truncated = true;
                break;
            }
            out.push_back(ch);
            prevSpace = false;
        }
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    if (truncated && !out.empty()) {
        out += "...";
    }
    return out;
}

/**
 * Builds ordered USB stream probe candidates:
 * - If `savedSerial` is non-empty and online, probes only `savedSerial`.
 * - Otherwise (Auto or saved serial offline), prefers all online Wear OS watches (`isWatch == true`)
 *   with `lastGoodSerial` promoted to index 0 if present. If no watches have been identified yet
 *   (e.g. metadata probe still in flight on a single-watch setup), falls back to all online serials
 *   with `lastGoodSerial` promoted to index 0.
 */
inline std::vector<std::string> buildUsbStreamCandidates(const std::vector<UsbDeviceInfo>& devices,
                                                         const std::string& savedSerial,
                                                         const std::string& lastGoodSerial) {
    if (!savedSerial.empty() && std::any_of(devices.begin(), devices.end(), [&savedSerial](const UsbDeviceInfo& dev) {
            return dev.serial == savedSerial;
        })) {
        return {savedSerial};
    }

    std::vector<std::string> watches;
    watches.reserve(devices.size());
    for (const auto& dev : devices) {
        if (dev.isWatch) {
            watches.push_back(dev.serial);
        }
    }

    std::vector<std::string> candidates;
    if (!watches.empty()) {
        candidates = std::move(watches);
    } else {
        candidates.reserve(devices.size());
        std::transform(devices.begin(), devices.end(), std::back_inserter(candidates),
                       [](const UsbDeviceInfo& dev) { return dev.serial; });
    }

    if (!lastGoodSerial.empty()) {
        auto it = std::find(candidates.begin(), candidates.end(), lastGoodSerial);
        if (it != candidates.end() && it != candidates.begin()) {
            std::rotate(candidates.begin(), it, it + 1);
        }
    }
    return candidates;
}

} // namespace nomi
