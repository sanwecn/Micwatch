// Unit test for manual Wi-Fi IP/port/adapter config validation and dynamic UDP uplink port fallback.
// Build & run on Linux:
//   g++ -std=c++20 -O2 -Wall -Wextra pc-companion-native/tests/wifi_config_and_fallback_test.cpp -o /tmp/wifi_config_and_fallback_test && /tmp/wifi_config_and_fallback_test

#include "../src/config.hpp"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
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

    // Invalid IPv4 strings must be rejected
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

    // Out-of-range and malformed ports must be rejected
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
    // 1. Occupy a UDP port on loopback to simulate another process holding the configured uplink port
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

    // 2. Attempt to bind PC uplink socket to the occupied port; expect failure, then fall back to port 0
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

    // 3. Simulate PC sending unicast NOMI_PC_HERE:<fallbackPort>:19680 to watch discovery socket
    SOCKET watchDisc = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    assert(watchDisc != INVALID_SOCKET);
    sockaddr_in watchDiscAddr{};
    watchDiscAddr.sin_family = AF_INET;
    watchDiscAddr.sin_port = htons(0);
    inet_pton(AF_INET, "127.0.0.1", &watchDiscAddr.sin_addr);
    assert(bind(watchDisc, reinterpret_cast<sockaddr*>(&watchDiscAddr), sizeof(watchDiscAddr)) == 0);
    socklen_t watchDiscLen = sizeof(watchDiscAddr);
    assert(getsockname(watchDisc, reinterpret_cast<sockaddr*>(&watchDiscAddr), &watchDiscLen) == 0);

    std::string pcHello = std::string(nomi::DISCOVER_PC_PREFIX)
                        + std::to_string(fallbackPort) + ":"
                        + std::to_string(nomi::UDP_DOWNLINK_PORT);
    SOCKET pcDisc = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    assert(pcDisc != INVALID_SOCKET);
    assert(sendto(pcDisc, pcHello.data(), static_cast<int>(pcHello.size()), 0,
                  reinterpret_cast<sockaddr*>(&watchDiscAddr), sizeof(watchDiscAddr)) == static_cast<int>(pcHello.size()));

    char discRx[128]{};
    int nDisc = recvfrom(watchDisc, discRx, sizeof(discRx) - 1, 0, nullptr, nullptr);
    assert(nDisc > 0);
    discRx[nDisc] = '\0';
    std::string receivedHello(discRx);
    assert(receivedHello == pcHello);

    // 4. Simulate watch parsing advertised uplink port and sending heartbeat packet to fallbackPort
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
    std::printf("[PASS] Dynamic UDP uplink port fallback (occupied=%u -> fallback=%u) + unicast probe\n",
                occupiedPort, fallbackPort);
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

#ifdef _WIN32
    WSACleanup();
#endif
    std::printf("ALL WIFI CONFIG AND FALLBACK TESTS PASSED\n");
    return 0;
}
