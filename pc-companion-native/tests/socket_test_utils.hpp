#pragma once

#include "../src/transport_helpers.hpp"

#include <chrono>
#include <thread>

namespace nomi::test {

class ScopedWinsock {
public:
    ScopedWinsock() {
#ifdef _WIN32
        WSADATA wsa{};
        initialized_ = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
#endif
    }

    ~ScopedWinsock() {
#ifdef _WIN32
        if (initialized_) {
            WSACleanup();
        }
#endif
    }

    ScopedWinsock(const ScopedWinsock&) = delete;
    ScopedWinsock& operator=(const ScopedWinsock&) = delete;

private:
#ifdef _WIN32
    bool initialized_ = false;
#endif
};

inline void sleepMs(int ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

#ifdef _WIN32
inline constexpr int kSendNoSignalFlag = 0;
#else
inline constexpr int kSendNoSignalFlag = MSG_NOSIGNAL;
#endif

inline nomi::TransportSocket bindLoopbackTcpListener(sockaddr_in& outAddr, int backlog = 8) {
    outAddr = {};
    nomi::TransportSocket s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == nomi::kInvalidTransportSocket) return nomi::kInvalidTransportSocket;

    outAddr.sin_family = AF_INET;
    outAddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    outAddr.sin_port = 0;
    if (bind(s, reinterpret_cast<sockaddr*>(&outAddr), sizeof(outAddr)) != 0 || listen(s, backlog) != 0) {
        nomi::transportCloseSocket(s);
        return nomi::kInvalidTransportSocket;
    }
#ifdef _WIN32
    int len = static_cast<int>(sizeof(outAddr));
#else
    socklen_t len = static_cast<socklen_t>(sizeof(outAddr));
#endif
    if (getsockname(s, reinterpret_cast<sockaddr*>(&outAddr), &len) != 0) {
        nomi::transportCloseSocket(s);
        return nomi::kInvalidTransportSocket;
    }
    return s;
}

inline nomi::TransportSocket bindLoopbackUdpSocket(sockaddr_in& outAddr) {
    outAddr = {};
    nomi::TransportSocket s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == nomi::kInvalidTransportSocket) return nomi::kInvalidTransportSocket;

    outAddr.sin_family = AF_INET;
    outAddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    outAddr.sin_port = 0;
    if (bind(s, reinterpret_cast<sockaddr*>(&outAddr), sizeof(outAddr)) != 0) {
        nomi::transportCloseSocket(s);
        return nomi::kInvalidTransportSocket;
    }
#ifdef _WIN32
    int len = static_cast<int>(sizeof(outAddr));
#else
    socklen_t len = static_cast<socklen_t>(sizeof(outAddr));
#endif
    if (getsockname(s, reinterpret_cast<sockaddr*>(&outAddr), &len) != 0) {
        nomi::transportCloseSocket(s);
        return nomi::kInvalidTransportSocket;
    }
    return s;
}

} // namespace nomi::test
