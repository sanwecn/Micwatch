// Unit test for manual Wi-Fi IP/port/adapter config validation and dynamic UDP uplink port fallback.

#include "../src/config.hpp"

#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using socklen_t = int;
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using SOCKET = int;
constexpr SOCKET INVALID_SOCKET = -1;
#endif

namespace {

void closeSock(SOCKET s) {
    if (s == INVALID_SOCKET) return;
#ifdef _WIN32
    closesocket(s);
#else
    close(s);
#endif
}

void testIpv4Validation() {
    std::wstring norm;
    assert(nomi::parseOptionalIpv4(L"", norm) && norm.empty());
    assert(nomi::parseOptionalIpv4(L"   \t  ", norm) && norm.empty());
    assert(nomi::parseOptionalIpv4(L"192.168.1.50", norm) && norm == L"192.168.1.50");
    assert(nomi::parseOptionalIpv4(L" 10.24.0.8 ", norm) && norm == L"10.24.0.8");
    assert(nomi::parseOptionalIpv4(L"172.16.254.1", norm) && norm == L"172.16.254.1");

    assert(!nomi::parseOptionalIpv4(L"999.1.1.1", norm));
    assert(!nomi::parseOptionalIpv4(L"192.168.1", norm));
    assert(!nomi::parseOptionalIpv4(L"192.168.1.50:19679", norm));
    assert(!nomi::parseOptionalIpv4(L"not-an-ip", norm));
    assert(!nomi::parseOptionalIpv4(L"::1", norm));
    assert(!nomi::parseOptionalIpv4(L"192.168.1.1\u4e2d", norm));

    assert(nomi::parseOptionalIpv4OrDefault(L"bad-ip").empty());
    assert(nomi::parseOptionalIpv4OrDefault(L"192.168.0.10") == L"192.168.0.10");
    std::printf("[PASS] IPv4 validation via inet_pton\n");
}

void testPortValidation() {
    uint16_t port = 0;
    assert(nomi::parseWifiPort(L"", nomi::UDP_UPLINK_PORT, port) && port == nomi::UDP_UPLINK_PORT);
    assert(nomi::parseWifiPort(L"  ", nomi::UDP_UPLINK_PORT, port) && port == nomi::UDP_UPLINK_PORT);
    assert(nomi::parseWifiPort(L"1024", nomi::UDP_UPLINK_PORT, port) && port == 1024);
    assert(nomi::parseWifiPort(L"19679", nomi::UDP_UPLINK_PORT, port) && port == 19679);
    assert(nomi::parseWifiPort(L"65535", nomi::UDP_UPLINK_PORT, port) && port == 65535);
    assert(nomi::parseWifiPort(L" 24000 ", nomi::UDP_UPLINK_PORT, port) && port == 24000);

    assert(!nomi::parseWifiPort(L"1023", nomi::UDP_UPLINK_PORT, port));
    assert(!nomi::parseWifiPort(L"0", nomi::UDP_UPLINK_PORT, port));
    assert(!nomi::parseWifiPort(L"65536", nomi::UDP_UPLINK_PORT, port));
    assert(!nomi::parseWifiPort(L"999999", nomi::UDP_UPLINK_PORT, port));
    assert(!nomi::parseWifiPort(L"-1", nomi::UDP_UPLINK_PORT, port));
    assert(!nomi::parseWifiPort(L"19679abc", nomi::UDP_UPLINK_PORT, port));
    assert(!nomi::parseWifiPort(L"abc", nomi::UDP_UPLINK_PORT, port));

    assert(nomi::parseWifiPortOrDefault(L"80") == nomi::UDP_UPLINK_PORT);
    assert(nomi::parseWifiPortOrDefault(L"25000") == 25000);
    std::printf("[PASS] Wi-Fi port range validation (1024..65535)\n");
}

void testBindAdapterSelection() {
    std::vector<nomi::NetAdapterInfo> adapters = {
        {L"Wi-Fi", L"192.168.1.20"},
        {L"Ethernet", L"10.0.0.5"},
    };
    assert(nomi::resolveBindAdapterSelection(adapters, L"") == 0);
    assert(nomi::resolveBindAdapterSelection(adapters, L"192.168.1.20") == 1);
    assert(nomi::resolveBindAdapterSelection(adapters, L"10.0.0.5") == 2);
    assert(nomi::resolveBindAdapterSelection(adapters, L"172.20.10.2") == -1);
    std::printf("[PASS] Bind adapter selection resolution\n");
}

void testDynamicUplinkPortFallbackAndUnicastDiscovery() {
    SOCKET blocker = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    assert(blocker != INVALID_SOCKET);
    sockaddr_in blockerAddr{};
    blockerAddr.sin_family = AF_INET;
    blockerAddr.sin_port = htons(0);
    inet_pton(AF_INET, "127.0.0.1", &blockerAddr.sin_addr);
    assert(bind(blocker, reinterpret_cast<sockaddr*>(&blockerAddr), sizeof(blockerAddr)) == 0);
    socklen_t blockerLen = sizeof(blockerAddr);
    assert(getsockname(blocker, reinterpret_cast<sockaddr*>(&blockerAddr), &blockerLen) == 0);
    uint16_t occupiedPort = ntohs(blockerAddr.sin_port);
    assert(occupiedPort >= 1024);

    SOCKET pcUplink = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    assert(pcUplink != INVALID_SOCKET);
    sockaddr_in uplinkAddr{};
    uplinkAddr.sin_family = AF_INET;
    uplinkAddr.sin_port = htons(occupiedPort);
    inet_pton(AF_INET, "127.0.0.1", &uplinkAddr.sin_addr);
    assert(bind(pcUplink, reinterpret_cast<sockaddr*>(&uplinkAddr), sizeof(uplinkAddr)) != 0);

    uplinkAddr.sin_port = htons(0);
    assert(bind(pcUplink, reinterpret_cast<sockaddr*>(&uplinkAddr), sizeof(uplinkAddr)) == 0);
    socklen_t uplinkLen = sizeof(uplinkAddr);
    assert(getsockname(pcUplink, reinterpret_cast<sockaddr*>(&uplinkAddr), &uplinkLen) == 0);
    uint16_t fallbackPort = ntohs(uplinkAddr.sin_port);
    assert(fallbackPort >= 1024 && fallbackPort != occupiedPort);

    SOCKET watchDisc = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    assert(watchDisc != INVALID_SOCKET);
    sockaddr_in watchDiscAddr{};
    watchDiscAddr.sin_family = AF_INET;
    watchDiscAddr.sin_port = htons(0);
    inet_pton(AF_INET, "127.0.0.1", &watchDiscAddr.sin_addr);
    assert(bind(watchDisc, reinterpret_cast<sockaddr*>(&watchDiscAddr), sizeof(watchDiscAddr)) == 0);
    socklen_t watchDiscLen = sizeof(watchDiscAddr);
    assert(getsockname(watchDisc, reinterpret_cast<sockaddr*>(&watchDiscAddr), &watchDiscLen) == 0);

    std::string pcHello = std::string(nomi::DISCOVER_PC_PREFIX) + std::to_string(fallbackPort) + ":" +
                          std::to_string(nomi::UDP_DOWNLINK_PORT);
    SOCKET pcDisc = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    assert(pcDisc != INVALID_SOCKET);
    assert(sendto(pcDisc, pcHello.data(), static_cast<int>(pcHello.size()), 0,
                  reinterpret_cast<sockaddr*>(&watchDiscAddr),
                  sizeof(watchDiscAddr)) == static_cast<int>(pcHello.size()));

    char discRx[128]{};
    int nDisc = recvfrom(watchDisc, discRx, sizeof(discRx) - 1, 0, nullptr, nullptr);
    assert(nDisc > 0);
    discRx[nDisc] = '\0';
    std::string receivedHello(discRx);
    assert(receivedHello == pcHello);

    size_t prefixLen = std::strlen(nomi::DISCOVER_PC_PREFIX);
    size_t colonPos = receivedHello.find(':', prefixLen);
    assert(colonPos != std::string::npos);
    uint16_t parsedPort = static_cast<uint16_t>(std::stoi(receivedHello.substr(prefixLen, colonPos - prefixLen)));
    assert(parsedPort == fallbackPort);

    sockaddr_in pcUplinkDst{};
    pcUplinkDst.sin_family = AF_INET;
    pcUplinkDst.sin_port = htons(parsedPort);
    inet_pton(AF_INET, "127.0.0.1", &pcUplinkDst.sin_addr);
    uint8_t hb[6] = {nomi::TYPE_HEARTBEAT, 0, 88, 16, 0, 1};
    assert(sendto(watchDisc, reinterpret_cast<const char*>(hb), sizeof(hb), 0,
                  reinterpret_cast<sockaddr*>(&pcUplinkDst), sizeof(pcUplinkDst)) == 6);

    uint8_t uplinkRx[32]{};
    int nUplink = recvfrom(pcUplink, reinterpret_cast<char*>(uplinkRx), sizeof(uplinkRx), 0, nullptr, nullptr);
    assert(nUplink == 6);
    assert(uplinkRx[0] == nomi::TYPE_HEARTBEAT && uplinkRx[2] == 88);

    closeSock(pcDisc);
    closeSock(watchDisc);
    closeSock(pcUplink);
    closeSock(blocker);
    std::printf("[PASS] Dynamic UDP uplink port fallback (occupied=%u -> fallback=%u) + unicast probe\n", occupiedPort,
                fallbackPort);
}

uint32_t ipv4Net(const char* ip) {
    in_addr addr{};
    assert(inet_pton(AF_INET, ip, &addr) == 1);
    return static_cast<uint32_t>(addr.s_addr);
}

void testManualIpv4AddrMatching() {
    uint32_t watchA = ipv4Net("192.168.1.50");
    uint32_t watchB = ipv4Net("192.168.1.51");
    uint32_t watchC = ipv4Net("10.24.0.8");

    // Empty manual IP => 0 sentinel => allow any peer
    assert(nomi::parseManualIpv4Addr("") == 0u);
    assert(nomi::matchesManualIpv4Addr(0u, watchA));
    assert(nomi::matchesManualIpv4Addr(0u, watchB));
    assert(nomi::matchesManualIpv4Addr(0u, watchC));

    // Valid manual IP => exact network-order match only
    uint32_t manualA = nomi::parseManualIpv4Addr("192.168.1.50");
    assert(manualA == watchA);
    assert(nomi::matchesManualIpv4Addr(manualA, watchA));
    assert(!nomi::matchesManualIpv4Addr(manualA, watchB));
    assert(!nomi::matchesManualIpv4Addr(manualA, watchC));

    // Non-empty invalid manual IP or 0.0.0.0 => INADDR_NONE => reject all packets
    const uint32_t kInvalid = static_cast<uint32_t>(INADDR_NONE);
    assert(nomi::parseManualIpv4Addr("not-an-ip") == kInvalid);
    assert(nomi::parseManualIpv4Addr("999.1.1.1") == kInvalid);
    assert(nomi::parseManualIpv4Addr("192.168.1.50:19679") == kInvalid);
    assert(nomi::parseManualIpv4Addr("::1") == kInvalid);
    assert(nomi::parseManualIpv4Addr("0.0.0.0") == kInvalid);
    assert(!nomi::matchesManualIpv4Addr(kInvalid, watchA));
    assert(!nomi::matchesManualIpv4Addr(kInvalid, watchB));
    assert(!nomi::matchesManualIpv4Addr(kInvalid, kInvalid));
    assert(!nomi::matchesManualIpv4Addr(kInvalid, 0u));

    // Formatting round-trip
    char buf[INET_ADDRSTRLEN]{};
    assert(nomi::formatIpv4Addr(watchA, buf, sizeof(buf)));
    assert(std::string(buf) == "192.168.1.50");
    assert(nomi::formatIpv4Addr(watchC, buf, sizeof(buf)));
    assert(std::string(buf) == "10.24.0.8");
    assert(!nomi::formatIpv4Addr(watchA, nullptr, sizeof(buf)));
    assert(!nomi::formatIpv4Addr(watchA, buf, 0));

    std::printf("[PASS] Atomic IPv4 manual filter parsing, matching, and invalid rejection\n");
}

struct PeerTrackingHarness {
    std::atomic<uint32_t> wifiManualAddr_{0};
    std::atomic<uint32_t> wifiPeerAddr_{0};
    std::atomic<uint32_t> pendingSavePeerAddr_{0};

    std::mutex statusMtx_;
    std::string wifiPeerIp_;
    std::string lastWatchIp_;

    size_t statusLockCount = 0;
    size_t formatCount = 0;
    size_t discWakeCount = 0;
    std::vector<std::string> persistedIps;

    void setManualIp(const std::string& manualIp) {
        wifiManualAddr_.store(nomi::parseManualIpv4Addr(manualIp), std::memory_order_release);
    }

    void setWifiPeer(uint32_t peerAddr) {
        if (peerAddr == 0u || peerAddr == static_cast<uint32_t>(INADDR_NONE)) return;
        if (wifiPeerAddr_.load(std::memory_order_acquire) == peerAddr) return;

        char ipBuf[INET_ADDRSTRLEN]{};
        ++formatCount;
        if (!nomi::formatIpv4Addr(peerAddr, ipBuf, sizeof(ipBuf))) return;

        bool isNew = false;
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            ++statusLockCount;
            if (wifiPeerAddr_.load(std::memory_order_relaxed) != peerAddr) {
                wifiPeerAddr_.store(peerAddr, std::memory_order_release);
                wifiPeerIp_ = ipBuf;
                lastWatchIp_ = ipBuf;
                isNew = true;
            }
        }
        if (isNew) {
            pendingSavePeerAddr_.store(peerAddr, std::memory_order_release);
            ++discWakeCount;
        }
    }

    bool onUplinkPacket(uint32_t peerAddr) {
        uint32_t manualAddr = wifiManualAddr_.load(std::memory_order_acquire);
        if (!nomi::matchesManualIpv4Addr(manualAddr, peerAddr)) {
            return false;
        }
        if (wifiPeerAddr_.load(std::memory_order_acquire) != peerAddr) {
            setWifiPeer(peerAddr);
        }
        return true;
    }

    void flushPendingSaveWatchIp() {
        uint32_t addrToSave = pendingSavePeerAddr_.exchange(0u, std::memory_order_acq_rel);
        if (addrToSave == 0u || addrToSave == static_cast<uint32_t>(INADDR_NONE)) return;
        char ipBuf[INET_ADDRSTRLEN]{};
        if (nomi::formatIpv4Addr(addrToSave, ipBuf, sizeof(ipBuf))) {
            persistedIps.emplace_back(ipBuf);
        }
    }

    void stop() { flushPendingSaveWatchIp(); }
};

void testPeerChangeDetectionAndDeferredPersistence() {
    PeerTrackingHarness h;
    uint32_t peer1 = ipv4Net("192.168.1.50");
    uint32_t peer2 = ipv4Net("192.168.1.60");
    uint32_t peer3 = ipv4Net("192.168.1.70");

    // Invalid peer addresses are ignored
    h.setWifiPeer(0u);
    h.setWifiPeer(static_cast<uint32_t>(INADDR_NONE));
    assert(h.wifiPeerAddr_.load() == 0u);
    assert(h.pendingSavePeerAddr_.load() == 0u);
    assert(h.statusLockCount == 0);
    assert(h.discWakeCount == 0);

    // First packet from peer1 updates peer state, defers persistence, and wakes discovery loop
    assert(h.onUplinkPacket(peer1));
    assert(h.wifiPeerAddr_.load() == peer1);
    assert(h.wifiPeerIp_ == "192.168.1.50");
    assert(h.lastWatchIp_ == "192.168.1.50");
    assert(h.pendingSavePeerAddr_.load() == peer1);
    assert(h.statusLockCount == 1);
    assert(h.formatCount == 1);
    assert(h.discWakeCount == 1);
    assert(h.persistedIps.empty());

    // Steady-state 50 Hz packets from same peer acquire zero locks and format zero strings
    for (int i = 0; i < 500; ++i) {
        assert(h.onUplinkPacket(peer1));
    }
    assert(h.statusLockCount == 1);
    assert(h.formatCount == 1);
    assert(h.discWakeCount == 1);
    assert(h.persistedIps.empty());

    // Discovery loop flush persists once and clears pending address
    h.flushPendingSaveWatchIp();
    assert(h.persistedIps.size() == 1);
    assert(h.persistedIps[0] == "192.168.1.50");
    assert(h.pendingSavePeerAddr_.load() == 0u);

    // Subsequent flush with no peer change is a no-op
    h.flushPendingSaveWatchIp();
    assert(h.persistedIps.size() == 1);

    // Rapid peer changes coalesce to the latest peer and flush on stop()
    assert(h.onUplinkPacket(peer2));
    assert(h.onUplinkPacket(peer3));
    assert(h.wifiPeerIp_ == "192.168.1.70");
    assert(h.pendingSavePeerAddr_.load() == peer3);
    assert(h.discWakeCount == 3);
    assert(h.persistedIps.size() == 1);

    h.stop();
    assert(h.persistedIps.size() == 2);
    assert(h.persistedIps[1] == "192.168.1.70");
    assert(h.pendingSavePeerAddr_.load() == 0u);

    // Manual IP filter rejects mismatched peers without mutating peer state
    h.setManualIp("192.168.1.70");
    assert(!h.onUplinkPacket(peer2));
    assert(h.wifiPeerAddr_.load() == peer3);
    assert(h.pendingSavePeerAddr_.load() == 0u);

    // Invalid manual IP rejects all peers
    h.setManualIp("invalid-ip");
    assert(!h.onUplinkPacket(peer3));
    assert(!h.onUplinkPacket(peer1));

    std::printf("[PASS] Peer change detection, zero steady-state locks, and deferred persistence flush\n");
}

} // namespace

int main() {
#ifdef _WIN32
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif

    testIpv4Validation();
    testPortValidation();
    testBindAdapterSelection();
    testDynamicUplinkPortFallbackAndUnicastDiscovery();
    testManualIpv4AddrMatching();
    testPeerChangeDetectionAndDeferredPersistence();

#ifdef _WIN32
    WSACleanup();
#endif
    std::printf("ALL WIFI CONFIG AND FALLBACK TESTS PASSED\n");
    return 0;
}
