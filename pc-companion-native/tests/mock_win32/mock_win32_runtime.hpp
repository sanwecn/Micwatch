#pragma once

#include <arpa/inet.h>
#include <netinet/tcp.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Basic Win32 types
using BOOL = int;
using BYTE = uint8_t;
using DWORD = uint32_t;
using ULONG = uint32_t;
using ULONGLONG = uint64_t;
using LONG = int32_t;
using LSTATUS = LONG;
using HRESULT = LONG;
using VOID = void;
using PVOID = void*;
using HANDLE = void*;
using HMODULE = void*;
using HDEVINFO = void*;
using HKEY = void*;
using SOCKET = int64_t;

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif
#ifndef WINAPI
#define WINAPI
#endif
#ifndef NETIOAPI_API_
#define NETIOAPI_API_
#endif

static inline const HANDLE INVALID_HANDLE_VALUE = reinterpret_cast<HANDLE>(static_cast<intptr_t>(-1));
static constexpr SOCKET INVALID_SOCKET = -1;
static constexpr int SOCKET_ERROR = -1;
static constexpr DWORD ERROR_SUCCESS = 0;
static constexpr DWORD NO_ERROR = 0;
static constexpr DWORD ERROR_IO_PENDING = 997;
static constexpr DWORD WAIT_OBJECT_0 = 0;
static constexpr DWORD INVALID_FILE_ATTRIBUTES = 0xFFFFFFFFu;
static constexpr DWORD FILE_ATTRIBUTE_DIRECTORY = 0x10u;
static constexpr DWORD FILE_ATTRIBUTE_NORMAL = 0x80u;
static constexpr DWORD GENERIC_READ = 0x80000000u;
static constexpr DWORD GENERIC_WRITE = 0x40000000u;
static constexpr DWORD FILE_SHARE_READ = 0x1u;
static constexpr DWORD FILE_SHARE_WRITE = 0x2u;
static constexpr DWORD OPEN_EXISTING = 3;
static constexpr DWORD CREATE_ALWAYS = 2;
static constexpr DWORD FILE_FLAG_OVERLAPPED = 0x40000000u;
static constexpr DWORD CREATE_NO_WINDOW = 0x08000000u;
static constexpr DWORD MAX_PATH = 260;
static constexpr int CSIDL_APPDATA = 0x001a;
static constexpr int CSIDL_LOCAL_APPDATA = 0x001c;
static constexpr DWORD KEY_READ = 0x20019u;
static constexpr DWORD REG_SZ = 1;
static constexpr DWORD REG_BINARY = 3;
static constexpr DWORD CP_UTF8 = 65001;
static constexpr DWORD DIGCF_PRESENT = 0x02;
static constexpr DWORD DIGCF_DEVICEINTERFACE = 0x10;
static constexpr int SD_BOTH = 2;
static constexpr int AF_BTH = 32;
static constexpr int BTHPROTO_RFCOMM = 3;
static constexpr int NS_BTH = 16;
static constexpr DWORD LUP_FLUSHCACHE = 0x1000;
static constexpr DWORD LUP_RETURN_ADDR = 0x0100;
static constexpr DWORD LUP_RETURN_NAME = 0x0010;
static constexpr ULONG GAA_FLAG_SKIP_ANYCAST = 0x02;
static constexpr ULONG GAA_FLAG_SKIP_MULTICAST = 0x04;
static constexpr ULONG GAA_FLAG_SKIP_DNS_SERVER = 0x08;
static constexpr int IfOperStatusUp = 1;
static constexpr DWORD IF_TYPE_SOFTWARE_LOOPBACK = 24;
static constexpr uint32_t INADDR_BROADCAST_HOST = 0xFFFFFFFFu;

static inline HKEY HKEY_LOCAL_MACHINE = reinterpret_cast<HKEY>(static_cast<intptr_t>(0x80000002));
static inline bool SUCCEEDED(HRESULT hr) { return hr >= 0; }

struct GUID {
    uint32_t Data1;
    uint16_t Data2;
    uint16_t Data3;
    uint8_t Data4[8];
};

struct WSADATA {
    uint16_t wVersion;
    uint16_t wHighVersion;
};

struct OVERLAPPED {
    HANDLE hEvent;
};
using LPOVERLAPPED = OVERLAPPED*;

struct SP_DEVICE_INTERFACE_DATA {
    DWORD cbSize;
};

struct SP_DEVICE_INTERFACE_DETAIL_DATA_W {
    DWORD cbSize;
    wchar_t DevicePath[1];
};

struct STARTUPINFOW {
    DWORD cb;
};

struct PROCESS_INFORMATION {
    HANDLE hProcess;
    HANDLE hThread;
};

struct WIN32_FIND_DATAW {
    DWORD dwFileAttributes;
    wchar_t cFileName[MAX_PATH];
};

struct SOCKADDR_BTH {
    uint16_t addressFamily;
    uint64_t btAddr;
    GUID serviceClassId;
    ULONG port;
};

struct SOCKET_ADDRESS {
    sockaddr* lpSockaddr;
    int iSockaddrLength;
};

struct CSADDR_INFO {
    SOCKET_ADDRESS LocalAddr;
    SOCKET_ADDRESS RemoteAddr;
    int iSocketType;
    int iProtocol;
};

struct WSAQUERYSETW {
    DWORD dwSize;
    wchar_t* lpszServiceInstanceName;
    GUID* lpServiceClassId;
    void* lpVersion;
    wchar_t* lpszComment;
    DWORD dwNameSpace;
    GUID* lpNSProviderId;
    wchar_t* lpszContext;
    DWORD dwNumberOfProtocols;
    void* lpafpProtocols;
    wchar_t* lpszQueryString;
    DWORD dwNumberOfCsAddrs;
    CSADDR_INFO* lpcsaBuffer;
};

struct IP_ADAPTER_UNICAST_ADDRESS {
    IP_ADAPTER_UNICAST_ADDRESS* Next;
    SOCKET_ADDRESS Address;
    uint8_t OnLinkPrefixLength;
};

struct IP_ADAPTER_ADDRESSES {
    IP_ADAPTER_ADDRESSES* Next;
    int OperStatus;
    DWORD IfType;
    IP_ADAPTER_UNICAST_ADDRESS* FirstUnicastAddress;
};

struct MIB_IPINTERFACE_ROW {
    uint32_t Family;
};
using PMIB_IPINTERFACE_ROW = MIB_IPINTERFACE_ROW*;

enum MIB_NOTIFICATION_TYPE {
    MibParameterNotification = 0,
    MibAddInstance = 1,
    MibDeleteInstance = 2,
    MibInitialNotification = 3
};

using PIPINTERFACE_CHANGE_CALLBACK = VOID(NETIOAPI_API_*)(
    PVOID CallerContext,
    PMIB_IPINTERFACE_ROW Row,
    MIB_NOTIFICATION_TYPE NotificationType);

// Instrumented mock state
namespace mock_win32 {

struct MockDatagram {
    std::vector<uint8_t> data;
    sockaddr_in from{};
};

struct MockSocket {
    SOCKET fd = INVALID_SOCKET;
    int af = 0;
    int type = 0;
    int proto = 0;
    uint16_t boundPort = 0;
    uint16_t connectedPort = 0;
    DWORD rcvTimeoutMs = 0;
    bool closed = false;
    bool isAdbTrack = false;
    std::mutex mtx;
    std::condition_variable cv;
    std::deque<uint8_t> streamRx;
    std::deque<MockDatagram> dgramRx;
};

struct State {
    std::atomic<uint64_t> sleepCalls{0};
    std::atomic<uint64_t> setupDiCalls{0};
    std::atomic<uint64_t> getAdaptersCalls{0};
    std::atomic<uint64_t> notifyIpRegisterCalls{0};
    std::atomic<uint64_t> notifyIpCancelCalls{0};
    std::atomic<uint64_t> btSdpLookupCalls{0};
    std::atomic<uint64_t> wifiDiscSendtoCalls{0};
    std::atomic<uint64_t> wifiDiscRecvWakeups{0};
    std::atomic<uint64_t> wifiUplinkRecvWakeups{0};
    std::atomic<uint64_t> adbConnectAttempts{0};
    std::atomic<uint64_t> adbKillCommands{0};
    std::atomic<uint64_t> clockOffsetMs{0};

    std::atomic<bool> adbServerReachable{true};
    std::atomic<bool> presentAdbUsbDevice{false};
    std::atomic<bool> btConnectSucceeds{false};
    std::atomic<bool> usbStreamConnectSucceeds{false};

    std::mutex mtx;
    std::condition_variable cv;
    SOCKET nextFd = 100;
    std::map<SOCKET, std::shared_ptr<MockSocket>> sockets;
    std::vector<DWORD> wifiDiscTimeouts;
    std::vector<DWORD> wifiUplinkTimeouts;
    PIPINTERFACE_CHANGE_CALLBACK ipCallback = nullptr;
    PVOID ipCallbackCtx = nullptr;
    std::string initialAdbTrackPayload;

    void reset() {
        sleepCalls = 0;
        setupDiCalls = 0;
        getAdaptersCalls = 0;
        notifyIpRegisterCalls = 0;
        notifyIpCancelCalls = 0;
        btSdpLookupCalls = 0;
        wifiDiscSendtoCalls = 0;
        wifiDiscRecvWakeups = 0;
        wifiUplinkRecvWakeups = 0;
        adbConnectAttempts = 0;
        adbKillCommands = 0;
        clockOffsetMs = 0;
        adbServerReachable = true;
        presentAdbUsbDevice = false;
        btConnectSucceeds = false;
        usbStreamConnectSucceeds = false;
        std::lock_guard<std::mutex> lk(mtx);
        sockets.clear();
        wifiDiscTimeouts.clear();
        wifiUplinkTimeouts.clear();
        ipCallback = nullptr;
        ipCallbackCtx = nullptr;
        initialAdbTrackPayload.clear();
    }

    void triggerIpInterfaceChange() {
        PIPINTERFACE_CHANGE_CALLBACK cb = nullptr;
        PVOID ctx = nullptr;
        {
            std::lock_guard<std::mutex> lk(mtx);
            cb = ipCallback;
            ctx = ipCallbackCtx;
        }
        if (cb) {
            MIB_IPINTERFACE_ROW row{};
            cb(ctx, &row, MibParameterNotification);
        }
    }

    void pushAdbTrackPayload(const std::string& payload) {
        char hdr[8];
        std::snprintf(hdr, sizeof(hdr), "%04x", static_cast<unsigned>(payload.size()));
        std::string frame = std::string(hdr, 4) + payload;
        std::lock_guard<std::mutex> lk(mtx);
        for (auto& [fd, sock] : sockets) {
            std::lock_guard<std::mutex> slk(sock->mtx);
            if (!sock->closed && sock->isAdbTrack) {
                for (char c : frame) sock->streamRx.push_back(static_cast<uint8_t>(c));
                sock->cv.notify_all();
            }
        }
    }

    void pushWifiUplinkPacket(const std::vector<uint8_t>& pkt, const char* fromIp = "192.168.1.50") {
        MockDatagram dg;
        dg.data = pkt;
        dg.from.sin_family = AF_INET;
        dg.from.sin_port = htons(19679);
        inet_pton(AF_INET, fromIp, &dg.from.sin_addr);
        std::lock_guard<std::mutex> lk(mtx);
        for (auto& [fd, sock] : sockets) {
            std::lock_guard<std::mutex> slk(sock->mtx);
            if (!sock->closed && sock->boundPort == 19679) {
                sock->dgramRx.push_back(dg);
                sock->cv.notify_all();
            }
        }
    }

    bool hasBoundSocket(uint16_t port) {
        std::lock_guard<std::mutex> lk(mtx);
        for (auto& [fd, sock] : sockets) {
            std::lock_guard<std::mutex> slk(sock->mtx);
            if (!sock->closed && sock->boundPort == port) return true;
        }
        return false;
    }

    bool hasActiveAdbTrackSocket() {
        std::lock_guard<std::mutex> lk(mtx);
        for (auto& [fd, sock] : sockets) {
            std::lock_guard<std::mutex> slk(sock->mtx);
            if (!sock->closed && sock->isAdbTrack) return true;
        }
        return false;
    }
};

inline State& state() {
    static State s;
    return s;
}

} // namespace mock_win32

inline uint16_t MAKEWORD(uint8_t a, uint8_t b) { return static_cast<uint16_t>(a | (b << 8)); }

inline ULONGLONG GetTickCount64() {
    static const auto t0 = std::chrono::steady_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    return static_cast<ULONGLONG>(ms) + 10000ULL + mock_win32::state().clockOffsetMs.load();
}

inline void Sleep(DWORD ms) {
    mock_win32::state().sleepCalls.fetch_add(1);
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

inline int WSAStartup(uint16_t, WSADATA*) { return 0; }
inline int WSACleanup() { return 0; }

inline SOCKET mock_socket(int af, int type, int proto) {
    auto& st = mock_win32::state();
    std::lock_guard<std::mutex> lk(st.mtx);
    auto sock = std::make_shared<mock_win32::MockSocket>();
    sock->fd = st.nextFd++;
    sock->af = af;
    sock->type = type;
    sock->proto = proto;
    st.sockets[sock->fd] = sock;
    return sock->fd;
}

inline int mock_bind(SOCKET s, const sockaddr* addr, int) {
    auto& st = mock_win32::state();
    std::shared_ptr<mock_win32::MockSocket> sock;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        auto it = st.sockets.find(s);
        if (it == st.sockets.end()) return SOCKET_ERROR;
        sock = it->second;
    }
    if (addr && addr->sa_family == AF_INET) {
        auto* sin = reinterpret_cast<const sockaddr_in*>(addr);
        std::lock_guard<std::mutex> slk(sock->mtx);
        sock->boundPort = ntohs(sin->sin_port);
    }
    st.cv.notify_all();
    return 0;
}

inline int mock_connect(SOCKET s, const sockaddr* addr, int) {
    auto& st = mock_win32::state();
    std::shared_ptr<mock_win32::MockSocket> sock;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        auto it = st.sockets.find(s);
        if (it == st.sockets.end()) return SOCKET_ERROR;
        sock = it->second;
    }
    if (addr && addr->sa_family == AF_INET) {
        auto* sin = reinterpret_cast<const sockaddr_in*>(addr);
        uint16_t port = ntohs(sin->sin_port);
        if (port == 5037) {
            st.adbConnectAttempts.fetch_add(1);
            if (!st.adbServerReachable.load()) return SOCKET_ERROR;
            std::lock_guard<std::mutex> slk(sock->mtx);
            sock->connectedPort = port;
            return 0;
        }
    } else if (addr && addr->sa_family == AF_BTH) {
        if (!st.btConnectSucceeds.load()) return SOCKET_ERROR;
        return 0;
    }
    return SOCKET_ERROR;
}

inline int mock_setsockopt(SOCKET s, int level, int optname, const char* optval, int optlen) {
    auto& st = mock_win32::state();
    std::shared_ptr<mock_win32::MockSocket> sock;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        auto it = st.sockets.find(s);
        if (it == st.sockets.end()) return SOCKET_ERROR;
        sock = it->second;
    }
    if (level == SOL_SOCKET && optname == SO_RCVTIMEO && optval && optlen >= static_cast<int>(sizeof(DWORD))) {
        DWORD val = 0;
        std::memcpy(&val, optval, sizeof(DWORD));
        uint16_t port = 0;
        {
            std::lock_guard<std::mutex> slk(sock->mtx);
            sock->rcvTimeoutMs = val;
            port = sock->boundPort;
        }
        std::lock_guard<std::mutex> lk(st.mtx);
        if (port == 19678) st.wifiDiscTimeouts.push_back(val);
        if (port == 19679) st.wifiUplinkTimeouts.push_back(val);
    }
    return 0;
}

inline int mock_send(SOCKET s, const char* buf, int len, int) {
    auto& st = mock_win32::state();
    std::shared_ptr<mock_win32::MockSocket> sock;
    std::string initPay;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        auto it = st.sockets.find(s);
        if (it == st.sockets.end()) return SOCKET_ERROR;
        sock = it->second;
        initPay = st.initialAdbTrackPayload;
    }
    std::string req(buf, static_cast<size_t>(len));
    std::lock_guard<std::mutex> slk(sock->mtx);
    if (sock->closed) return SOCKET_ERROR;
    if (sock->connectedPort == 5037 && req.size() >= 4) {
        std::string cmd = req.substr(4);
        if (cmd == "host:track-devices") {
            sock->isAdbTrack = true;
            for (char c : std::string("OKAY")) sock->streamRx.push_back(static_cast<uint8_t>(c));
            char hdr[8];
            std::snprintf(hdr, sizeof(hdr), "%04x", static_cast<unsigned>(initPay.size()));
            for (int i = 0; i < 4; ++i) sock->streamRx.push_back(static_cast<uint8_t>(hdr[i]));
            for (char c : initPay) sock->streamRx.push_back(static_cast<uint8_t>(c));
            sock->cv.notify_all();
            st.cv.notify_all();
        } else if (cmd == "host:kill") {
            st.adbKillCommands.fetch_add(1);
            for (char c : std::string("OKAY")) sock->streamRx.push_back(static_cast<uint8_t>(c));
            sock->cv.notify_all();
        } else if (cmd.rfind("host:transport:", 0) == 0 || cmd.rfind("tcp:", 0) == 0) {
            std::string rep = st.usbStreamConnectSucceeds.load() ? "OKAY" : "FAIL";
            for (char c : rep) sock->streamRx.push_back(static_cast<uint8_t>(c));
            sock->cv.notify_all();
        }
    }
    return len;
}

inline int mock_recv(SOCKET s, char* buf, int len, int) {
    auto& st = mock_win32::state();
    std::shared_ptr<mock_win32::MockSocket> sock;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        auto it = st.sockets.find(s);
        if (it == st.sockets.end()) return SOCKET_ERROR;
        sock = it->second;
    }
    std::unique_lock<std::mutex> slk(sock->mtx);
    auto pred = [&] { return sock->closed || !sock->streamRx.empty(); };
    if (sock->rcvTimeoutMs == 0) {
        sock->cv.wait(slk, pred);
    } else {
        if (!sock->cv.wait_for(slk, std::chrono::milliseconds(sock->rcvTimeoutMs), pred)) {
            return SOCKET_ERROR;
        }
    }
    if (sock->closed) return 0;
    int got = 0;
    while (got < len && !sock->streamRx.empty()) {
        buf[got++] = static_cast<char>(sock->streamRx.front());
        sock->streamRx.pop_front();
    }
    return got;
}

inline int mock_sendto(SOCKET s, const char*, int len, int, const sockaddr* to, int) {
    auto& st = mock_win32::state();
    if (to && to->sa_family == AF_INET) {
        auto* sin = reinterpret_cast<const sockaddr_in*>(to);
        if (ntohs(sin->sin_port) == 19678) {
            st.wifiDiscSendtoCalls.fetch_add(1);
            st.cv.notify_all();
        }
    }
    (void)s;
    return len;
}

inline int mock_recvfrom(SOCKET s, char* buf, int len, int, sockaddr* from, int* fromlen) {
    auto& st = mock_win32::state();
    std::shared_ptr<mock_win32::MockSocket> sock;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        auto it = st.sockets.find(s);
        if (it == st.sockets.end()) return SOCKET_ERROR;
        sock = it->second;
    }
    std::unique_lock<std::mutex> slk(sock->mtx);
    uint16_t port = sock->boundPort;
    auto pred = [&] { return sock->closed || !sock->dgramRx.empty(); };
    bool ready = false;
    if (sock->rcvTimeoutMs == 0) {
        sock->cv.wait(slk, pred);
        ready = true;
    } else {
        ready = sock->cv.wait_for(slk, std::chrono::milliseconds(sock->rcvTimeoutMs), pred);
    }
    if (port == 19678) st.wifiDiscRecvWakeups.fetch_add(1);
    if (port == 19679) st.wifiUplinkRecvWakeups.fetch_add(1);
    if (!ready || sock->closed || sock->dgramRx.empty()) return SOCKET_ERROR;
    auto dg = std::move(sock->dgramRx.front());
    sock->dgramRx.pop_front();
    int n = static_cast<int>(std::min<size_t>(static_cast<size_t>(len), dg.data.size()));
    std::memcpy(buf, dg.data.data(), static_cast<size_t>(n));
    if (from && fromlen && *fromlen >= static_cast<int>(sizeof(sockaddr_in))) {
        std::memcpy(from, &dg.from, sizeof(sockaddr_in));
        *fromlen = sizeof(sockaddr_in);
    }
    return n;
}

inline int mock_shutdown(SOCKET s, int) {
    auto& st = mock_win32::state();
    std::shared_ptr<mock_win32::MockSocket> sock;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        auto it = st.sockets.find(s);
        if (it == st.sockets.end()) return 0;
        sock = it->second;
    }
    {
        std::lock_guard<std::mutex> slk(sock->mtx);
        sock->closed = true;
    }
    sock->cv.notify_all();
    return 0;
}

inline int closesocket(SOCKET s) {
    auto& st = mock_win32::state();
    std::shared_ptr<mock_win32::MockSocket> sock;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        auto it = st.sockets.find(s);
        if (it == st.sockets.end()) return 0;
        sock = it->second;
        st.sockets.erase(it);
    }
    {
        std::lock_guard<std::mutex> slk(sock->mtx);
        sock->closed = true;
    }
    sock->cv.notify_all();
    return 0;
}

// Redirect socket API calls in transports.hpp to our instrumented mock versions
#define socket mock_socket
#define bind mock_bind
#define connect mock_connect
#define setsockopt mock_setsockopt
#define send mock_send
#define recv mock_recv
#define sendto mock_sendto
#define recvfrom mock_recvfrom
#define shutdown mock_shutdown

// SetupAPI mocks
inline HDEVINFO SetupDiGetClassDevsW(const GUID*, const wchar_t*, HANDLE, DWORD) {
    mock_win32::state().setupDiCalls.fetch_add(1);
    mock_win32::state().cv.notify_all();
    return reinterpret_cast<HDEVINFO>(static_cast<intptr_t>(1));
}
inline BOOL SetupDiEnumDeviceInterfaces(HDEVINFO, void*, const GUID*, DWORD idx, SP_DEVICE_INTERFACE_DATA*) {
    return (idx == 0 && mock_win32::state().presentAdbUsbDevice.load()) ? TRUE : FALSE;
}
inline BOOL SetupDiGetDeviceInterfaceDetailW(
    HDEVINFO, SP_DEVICE_INTERFACE_DATA*, SP_DEVICE_INTERFACE_DETAIL_DATA_W* detail,
    DWORD detailSize, DWORD* reqSize, void*) {
    static const wchar_t kPath[] = L"\\\\?\\usb#mock_adb";
    DWORD needed = static_cast<DWORD>(sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W) + sizeof(kPath));
    if (reqSize) *reqSize = needed;
    if (!detail || detailSize < needed) return FALSE;
    std::memcpy(detail->DevicePath, kPath, sizeof(kPath));
    return TRUE;
}
inline BOOL SetupDiDestroyDeviceInfoList(HDEVINFO) { return TRUE; }

// IP Helper mocks
inline ULONG GetAdaptersAddresses(ULONG, ULONG, PVOID, IP_ADAPTER_ADDRESSES* out, ULONG* bufLen) {
    mock_win32::state().getAdaptersCalls.fetch_add(1);
    mock_win32::state().cv.notify_all();
    if (!out || !bufLen || *bufLen < sizeof(IP_ADAPTER_ADDRESSES) + sizeof(IP_ADAPTER_UNICAST_ADDRESS) + sizeof(sockaddr_in)) {
        return 111;
    }
    auto* base = reinterpret_cast<uint8_t*>(out);
    auto* aa = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(base);
    auto* ua = reinterpret_cast<IP_ADAPTER_UNICAST_ADDRESS*>(base + sizeof(IP_ADAPTER_ADDRESSES));
    auto* sin = reinterpret_cast<sockaddr_in*>(base + sizeof(IP_ADAPTER_ADDRESSES) + sizeof(IP_ADAPTER_UNICAST_ADDRESS));
    std::memset(sin, 0, sizeof(*sin));
    sin->sin_family = AF_INET;
    inet_pton(AF_INET, "192.168.1.10", &sin->sin_addr);
    ua->Next = nullptr;
    ua->Address.lpSockaddr = reinterpret_cast<sockaddr*>(sin);
    ua->Address.iSockaddrLength = sizeof(*sin);
    ua->OnLinkPrefixLength = 24;
    aa->Next = nullptr;
    aa->OperStatus = IfOperStatusUp;
    aa->IfType = 6;
    aa->FirstUnicastAddress = ua;
    return NO_ERROR;
}

inline DWORD NotifyIpInterfaceChange(
    uint16_t, PIPINTERFACE_CHANGE_CALLBACK cb, PVOID ctx, BOOL, HANDLE* handle) {
    auto& st = mock_win32::state();
    st.notifyIpRegisterCalls.fetch_add(1);
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        st.ipCallback = cb;
        st.ipCallbackCtx = ctx;
    }
    if (handle) *handle = reinterpret_cast<HANDLE>(static_cast<intptr_t>(0x1234));
    return NO_ERROR;
}

inline DWORD CancelMibChangeNotify2(HANDLE) {
    auto& st = mock_win32::state();
    st.notifyIpCancelCalls.fetch_add(1);
    std::lock_guard<std::mutex> lk(st.mtx);
    st.ipCallback = nullptr;
    st.ipCallbackCtx = nullptr;
    return NO_ERROR;
}

// Bluetooth SDP lookup mock
inline int WSALookupServiceBeginW(WSAQUERYSETW*, DWORD, HANDLE* hLookup) {
    mock_win32::state().btSdpLookupCalls.fetch_add(1);
    mock_win32::state().cv.notify_all();
    if (hLookup) *hLookup = reinterpret_cast<HANDLE>(static_cast<intptr_t>(1));
    return SOCKET_ERROR;
}
inline int WSALookupServiceNextW(HANDLE, DWORD, DWORD*, WSAQUERYSETW*) { return SOCKET_ERROR; }
inline int WSALookupServiceEnd(HANDLE) { return 0; }

// Misc Win32 mocks
inline HMODULE LoadLibraryW(const wchar_t*) { return nullptr; }
inline void* GetProcAddress(HMODULE, const char*) { return nullptr; }
inline BOOL FreeLibrary(HMODULE) { return TRUE; }
inline HANDLE CreateFileW(const wchar_t*, DWORD, DWORD, void*, DWORD, DWORD, HANDLE) { return INVALID_HANDLE_VALUE; }
inline BOOL ReadFile(HANDLE, void*, DWORD, DWORD*, LPOVERLAPPED) { return FALSE; }
inline BOOL WriteFile(HANDLE, const void*, DWORD, DWORD*, LPOVERLAPPED) { return FALSE; }
inline BOOL CloseHandle(HANDLE) { return TRUE; }
inline HANDLE CreateEventW(void*, BOOL, BOOL, const wchar_t*) { return nullptr; }
inline BOOL ResetEvent(HANDLE) { return TRUE; }
inline DWORD WaitForSingleObject(HANDLE, DWORD) { return WAIT_OBJECT_0; }
inline DWORD GetLastError() { return 0; }
inline HRESULT SHGetFolderPathW(HANDLE, int, HANDLE, DWORD, wchar_t*) { return -1; }
inline BOOL CreateDirectoryW(const wchar_t*, void*) { return TRUE; }
inline DWORD GetModuleFileNameW(HMODULE, wchar_t*, DWORD) { return 0; }
inline DWORD GetFileAttributesW(const wchar_t*) { return INVALID_FILE_ATTRIBUTES; }
inline HANDLE FindFirstFileW(const wchar_t*, WIN32_FIND_DATAW*) { return INVALID_HANDLE_VALUE; }
inline BOOL FindNextFileW(HANDLE, WIN32_FIND_DATAW*) { return FALSE; }
inline BOOL FindClose(HANDLE) { return TRUE; }
inline BOOL CreateProcessW(const wchar_t*, wchar_t*, void*, void*, BOOL, DWORD, void*, const wchar_t*, STARTUPINFOW*, PROCESS_INFORMATION*) { return FALSE; }
inline LSTATUS RegOpenKeyExW(HKEY, const wchar_t*, DWORD, DWORD, HKEY*) { return 2; }
inline LSTATUS RegEnumKeyExW(HKEY, DWORD, wchar_t*, DWORD*, DWORD*, wchar_t*, DWORD*, void*) { return 2; }
inline LSTATUS RegQueryValueExW(HKEY, const wchar_t*, DWORD*, DWORD*, BYTE*, DWORD*) { return 2; }
inline LSTATUS RegCloseKey(HKEY) { return ERROR_SUCCESS; }

inline int MultiByteToWideChar(DWORD, DWORD, const char* src, int srcLen, wchar_t* dst, int dstLen) {
    if (!src || srcLen == 0) return 0;
    if (srcLen < 0) srcLen = static_cast<int>(std::strlen(src));
    if (!dst || dstLen == 0) return srcLen;
    int n = std::min(srcLen, dstLen);
    for (int i = 0; i < n; ++i) dst[i] = static_cast<wchar_t>(static_cast<unsigned char>(src[i]));
    return n;
}

inline int WideCharToMultiByte(DWORD, DWORD, const wchar_t* src, int srcLen, char* dst, int dstLen, const char*, BOOL*) {
    if (!src || srcLen == 0) return 0;
    if (srcLen < 0) srcLen = static_cast<int>(std::wcslen(src));
    if (!dst || dstLen == 0) return srcLen;
    int n = std::min(srcLen, dstLen);
    for (int i = 0; i < n; ++i) dst[i] = static_cast<char>(src[i] & 0x7F);
    return n;
}

template <size_t N, typename... Args>
inline int swprintf_s(wchar_t (&buf)[N], const wchar_t* fmt, Args... args) {
    return std::swprintf(buf, N, fmt, args...);
}
