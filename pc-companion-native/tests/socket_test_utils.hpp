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

} // namespace nomi::test
