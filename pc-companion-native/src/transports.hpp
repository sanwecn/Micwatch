#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <ws2bth.h>
#include <iphlpapi.h>
#include <setupapi.h>
#include <shlobj.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "protocol.hpp"
#include "wasapi_audio.hpp"

namespace nomi {

// {00001101-0000-1000-8000-00805F9B34FB} - Standard Bluetooth Serial Port Profile UUID
static const GUID kSppServiceUuid = {
    0x00001101, 0x0000, 0x1000, {0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB}
};

// {F72FE0D4-CBCB-407D-8814-9ED673D0DD6B} - Standard Android WinUSB ADB Device Interface GUID
static const GUID kAdbWinUsbInterfaceGuid = {
    0xF72FE0D4, 0xCBCB, 0x407D, {0x88, 0x14, 0x9E, 0xD6, 0x73, 0xD0, 0xDD, 0x6B}
};

inline std::vector<std::wstring> listPresentAdbUsbDevicePaths() {
    std::vector<std::wstring> paths;
    HDEVINFO hDevInfo = SetupDiGetClassDevsW(
        &kAdbWinUsbInterfaceGuid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (hDevInfo == INVALID_HANDLE_VALUE) return paths;

    SP_DEVICE_INTERFACE_DATA ifData{};
    ifData.cbSize = sizeof(ifData);
    for (DWORD idx = 0; SetupDiEnumDeviceInterfaces(hDevInfo, nullptr, &kAdbWinUsbInterfaceGuid, idx, &ifData); ++idx) {
        DWORD reqSize = 0;
        SetupDiGetDeviceInterfaceDetailW(hDevInfo, &ifData, nullptr, 0, &reqSize, nullptr);
        if (reqSize == 0) continue;
        std::vector<uint8_t> buf(reqSize, 0);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (SetupDiGetDeviceInterfaceDetailW(hDevInfo, &ifData, detail, reqSize, nullptr, nullptr)) {
            paths.emplace_back(detail->DevicePath);
        }
    }
    SetupDiDestroyDeviceInfoList(hDevInfo);
    return paths;
}

inline bool hasPresentAdbUsbDevice() {
    return !listPresentAdbUsbDevicePaths().empty();
}

/**
 * Resets and drains the WinUSB Bulk IN/OUT pipes on all present Android ADB USB interfaces.
 * Fixes the Windows xHCI + adb 37.x (LIBADBUSB) DATA0/DATA1 toggle desync & stale-FIFO bug
 * that leaves Wear OS / Qualcomm watches permanently stuck in 'offline' even after reboot.
 * Must be called while adb.exe is stopped so WinUsb_Initialize can open the interface.
 */
inline int resetAllAdbWinUsbPipes() {
    auto paths = listPresentAdbUsbDevicePaths();
    if (paths.empty()) return 0;

    HMODULE hWinUsb = LoadLibraryExW(L"winusb.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!hWinUsb) return 0;

#pragma pack(push, 1)
    struct UsbInterfaceDescriptor {
        uint8_t bLength;
        uint8_t bDescriptorType;
        uint8_t bInterfaceNumber;
        uint8_t bAlternateSetting;
        uint8_t bNumEndpoints;
        uint8_t bInterfaceClass;
        uint8_t bInterfaceSubClass;
        uint8_t bInterfaceProtocol;
        uint8_t iInterface;
    };
#pragma pack(pop)

    struct WinUsbPipeInfo {
        int PipeType; // 2 == UsbdPipeTypeBulk
        uint8_t PipeId;
        uint16_t MaximumPacketSize;
        uint8_t Interval;
    };

    using FnInit = BOOL(WINAPI*)(HANDLE, void**);
    using FnFree = BOOL(WINAPI*)(void*);
    using FnQueryIf = BOOL(WINAPI*)(void*, uint8_t, UsbInterfaceDescriptor*);
    using FnQueryPipe = BOOL(WINAPI*)(void*, uint8_t, uint8_t, WinUsbPipeInfo*);
    using FnSetPolicy = BOOL(WINAPI*)(void*, uint8_t, ULONG, ULONG, void*);
    using FnResetPipe = BOOL(WINAPI*)(void*, uint8_t);
    using FnAbortPipe = BOOL(WINAPI*)(void*, uint8_t);
    using FnWritePipe = BOOL(WINAPI*)(void*, uint8_t, uint8_t*, ULONG, ULONG*, LPOVERLAPPED);
    using FnReadPipe = BOOL(WINAPI*)(void*, uint8_t, uint8_t*, ULONG, ULONG*, LPOVERLAPPED);
    using FnGetOvl = BOOL(WINAPI*)(void*, LPOVERLAPPED, ULONG*, BOOL);

    auto pInit = reinterpret_cast<FnInit>(GetProcAddress(hWinUsb, "WinUsb_Initialize"));
    auto pFree = reinterpret_cast<FnFree>(GetProcAddress(hWinUsb, "WinUsb_Free"));
    auto pQueryIf = reinterpret_cast<FnQueryIf>(GetProcAddress(hWinUsb, "WinUsb_QueryInterfaceSettings"));
    auto pQueryPipe = reinterpret_cast<FnQueryPipe>(GetProcAddress(hWinUsb, "WinUsb_QueryPipe"));
    auto pSetPolicy = reinterpret_cast<FnSetPolicy>(GetProcAddress(hWinUsb, "WinUsb_SetPipePolicy"));
    auto pResetPipe = reinterpret_cast<FnResetPipe>(GetProcAddress(hWinUsb, "WinUsb_ResetPipe"));
    auto pAbortPipe = reinterpret_cast<FnAbortPipe>(GetProcAddress(hWinUsb, "WinUsb_AbortPipe"));
    auto pWritePipe = reinterpret_cast<FnWritePipe>(GetProcAddress(hWinUsb, "WinUsb_WritePipe"));
    auto pReadPipe = reinterpret_cast<FnReadPipe>(GetProcAddress(hWinUsb, "WinUsb_ReadPipe"));
    auto pGetOvl = reinterpret_cast<FnGetOvl>(GetProcAddress(hWinUsb, "WinUsb_GetOverlappedResult"));

    int resetCount = 0;
    if (pInit && pFree && pResetPipe) {
        for (const auto& path : paths) {
            HANDLE hDev = CreateFileW(
                path.c_str(),
                GENERIC_READ | GENERIC_WRITE,
                FILE_SHARE_READ | FILE_SHARE_WRITE,
                nullptr,
                OPEN_EXISTING,
                FILE_FLAG_OVERLAPPED,
                nullptr);
            if (hDev == INVALID_HANDLE_VALUE) continue;

            void* hUsb = nullptr;
            if (pInit(hDev, &hUsb) && hUsb) {
                std::vector<uint8_t> bulkIn;
                std::vector<uint8_t> bulkOut;
                if (pQueryIf && pQueryPipe) {
                    UsbInterfaceDescriptor ifDesc{};
                    if (pQueryIf(hUsb, 0, &ifDesc)) {
                        for (uint8_t i = 0; i < ifDesc.bNumEndpoints; ++i) {
                            WinUsbPipeInfo pi{};
                            if (pQueryPipe(hUsb, 0, i, &pi) && pi.PipeType == 2) {
                                if (pi.PipeId & 0x80) bulkIn.push_back(pi.PipeId);
                                else bulkOut.push_back(pi.PipeId);
                            }
                        }
                    }
                }
                if (bulkIn.empty()) bulkIn.push_back(0x81);
                if (bulkOut.empty()) bulkOut.push_back(0x01);

                // Phase 1: Reset all bulk endpoints (clears halt & syncs DATA0 toggle)
                for (uint8_t ep : bulkOut) pResetPipe(hUsb, ep);
                for (uint8_t ep : bulkIn) pResetPipe(hUsb, ep);

                if (pReadPipe && pGetOvl) {
                    HANDLE hEv = CreateEventW(nullptr, TRUE, FALSE, nullptr);
                    if (hEv) {
                        auto drainIn = [&](int maxChunks, ULONG timeoutMs) {
                            std::vector<uint8_t> trash(4096);
                            for (uint8_t ep : bulkIn) {
                                if (pSetPolicy) {
                                    pSetPolicy(hUsb, ep, 3 /* PIPE_TRANSFER_TIMEOUT */, sizeof(timeoutMs), &timeoutMs);
                                }
                                for (int k = 0; k < maxChunks; ++k) {
                                    ResetEvent(hEv);
                                    OVERLAPPED ov{};
                                    ov.hEvent = hEv;
                                    ULONG rd = 0;
                                    BOOL ok = pReadPipe(hUsb, ep, trash.data(), static_cast<ULONG>(trash.size()), &rd, &ov);
                                    if (!ok) {
                                        DWORD err = GetLastError();
                                        if (err == ERROR_IO_PENDING) {
                                            if (WaitForSingleObject(hEv, timeoutMs + 100) == WAIT_OBJECT_0) {
                                                if (!pGetOvl(hUsb, &ov, &rd, FALSE) || rd == 0) break;
                                            } else {
                                                if (pAbortPipe) pAbortPipe(hUsb, ep);
                                                WaitForSingleObject(hEv, 150);
                                                break;
                                            }
                                        } else {
                                            break;
                                        }
                                    } else if (rd == 0) {
                                        break;
                                    }
                                }
                            }
                        };

                        auto writeOut = [&](uint8_t ep, uint8_t* data, ULONG len) -> bool {
                            if (!pWritePipe) return false;
                            if (pSetPolicy) {
                                ULONG toMs = 250;
                                pSetPolicy(hUsb, ep, 3, sizeof(toMs), &toMs);
                            }
                            ResetEvent(hEv);
                            OVERLAPPED ov{};
                            ov.hEvent = hEv;
                            ULONG wr = 0;
                            BOOL ok = pWritePipe(hUsb, ep, data, len, &wr, &ov);
                            if (!ok) {
                                DWORD err = GetLastError();
                                if (err == ERROR_IO_PENDING) {
                                    if (WaitForSingleObject(hEv, 350) == WAIT_OBJECT_0) {
                                        return pGetOvl(hUsb, &ov, &wr, FALSE) && wr == len;
                                    }
                                    if (pAbortPipe) pAbortPipe(hUsb, ep);
                                    WaitForSingleObject(hEv, 150);
                                    return false;
                                }
                                return false;
                            }
                            return wr == len;
                        };

                        // Phase 2: Drain up to 256KB of stale PCM/A_WRTE audio frames left in watch Bulk IN FIFO
                        drainIn(64, 150);

                        // Phase 3: Send a fresh ADB CNXN ("host::\0") so watch adbd immediately tears down any
                        // half-open TCP audio stream and emits a clean AUTH challenge, then drain that challenge.
                        // Prevents adb.exe from reading leftover PCM audio as corrupted ADB headers on reconnect!
                        if (pWritePipe && !bulkOut.empty()) {
                            uint8_t payload[7] = {'h', 'o', 's', 't', ':', ':', '\0'};
                            uint32_t sum = 0;
                            for (uint8_t b : payload) sum += b;
                            uint32_t hdrWords[6] = {
                                0x4E584E43u,                 // A_CNXN
                                0x01000000u,                 // version
                                0x00040000u,                 // maxdata 256KB
                                static_cast<uint32_t>(sizeof(payload)),
                                sum,
                                0x4E584E43u ^ 0xFFFFFFFFu    // magic
                            };
                            uint8_t hdrBytes[24];
                            std::memcpy(hdrBytes, hdrWords, 24);
                            if (writeOut(bulkOut[0], hdrBytes, 24)) {
                                writeOut(bulkOut[0], payload, sizeof(payload));
                                // Drain adbd's CLSE/AUTH reply so adb.exe starts on a 100% clean packet boundary
                                drainIn(24, 220);
                            }
                        }

                        CloseHandle(hEv);
                    }
                }

                // Phase 4: Final pipe reset so adb.exe starts from a clean DATA0 state
                for (uint8_t ep : bulkOut) pResetPipe(hUsb, ep);
                for (uint8_t ep : bulkIn) pResetPipe(hUsb, ep);

                pFree(hUsb);
                ++resetCount;
            }
            CloseHandle(hDev);
        }
    }
    FreeLibrary(hWinUsb);
    return resetCount;
}

inline std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

inline bool recvExact(SOCKET s, void* dst, size_t len) {
    uint8_t* p = static_cast<uint8_t*>(dst);
    size_t got = 0;
    while (got < len) {
        int r = recv(s, reinterpret_cast<char*>(p + got), static_cast<int>(len - got), 0);
        if (r <= 0) return false;
        got += static_cast<size_t>(r);
    }
    return true;
}

inline bool sendAll(SOCKET s, const void* src, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(src);
    size_t sent = 0;
    while (sent < len) {
        int r = send(s, reinterpret_cast<const char*>(p + sent), static_cast<int>(len - sent), 0);
        if (r <= 0) return false;
        sent += static_cast<size_t>(r);
    }
    return true;
}

inline std::wstring getConfigDir() {
    wchar_t appData[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) {
        std::wstring dir = std::wstring(appData) + L"\\NomiWatchMic";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir;
    }
    return L".";
}

inline std::string loadLastWatchIp() {
    std::wstring path = getConfigDir() + L"\\last_ip.txt";
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return "";
    char buf[128]{};
    DWORD rd = 0;
    ReadFile(h, buf, sizeof(buf) - 1, &rd, nullptr);
    CloseHandle(h);
    std::string ip(buf, rd);
    while (!ip.empty() && (ip.back() == '\r' || ip.back() == '\n' || ip.back() == ' ')) {
        ip.pop_back();
    }
    return ip;
}

inline void saveLastWatchIp(const std::string& ip) {
    if (ip.empty()) return;
    std::wstring path = getConfigDir() + L"\\last_ip.txt";
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    WriteFile(h, ip.data(), static_cast<DWORD>(ip.size()), &wr, nullptr);
    CloseHandle(h);
}

/**
 * Zero-allocation buffered reader for the NM framed stream protocol (USB TCP & BT SPP).
 */
class FramedStreamParser {
public:
    static constexpr size_t kBufSize = 8192;

    void reset() { head_ = 0; tail_ = 0; }

    struct Packet {
        uint8_t type = 0;
        uint8_t flags = 0;
        uint8_t battery = 0;
        uint8_t srKhz = 0;
        uint16_t payloadLen = 0;
        const uint8_t* payload = nullptr;
    };

    // Blocks on socket recv only when buffer doesn't already hold a complete frame.
    bool nextPacket(SOCKET s, Packet& out) {
        while (true) {
            size_t avail = tail_ - head_;
            if (avail >= 8) {
                // Scan for magic 'N' 'M'
                while (tail_ - head_ >= 2) {
                    if (buf_[head_] == MAGIC_0 && buf_[head_ + 1] == MAGIC_1) break;
                    ++head_;
                }
                avail = tail_ - head_;
                if (avail >= 8) {
                    uint8_t type = buf_[head_ + 2];
                    uint8_t flags = buf_[head_ + 3];
                    uint8_t batt = buf_[head_ + 4];
                    uint8_t srKhz = buf_[head_ + 5];
                    uint16_t payLen = static_cast<uint16_t>((buf_[head_ + 6] << 8) | buf_[head_ + 7]);

                    if (payLen > 4096) {
                        // Desync: skip magic byte and rescan
                        ++head_;
                        continue;
                    }
                    if (avail >= 8 + payLen) {
                        out.type = type;
                        out.flags = flags;
                        out.battery = batt;
                        out.srKhz = srKhz;
                        out.payloadLen = payLen;
                        out.payload = buf_ + head_ + 8;
                        head_ += 8 + payLen;
                        return true;
                    }
                }
            }

            // Compact buffer before reading more bytes
            if (head_ > 0) {
                size_t rem = tail_ - head_;
                if (rem > 0) {
                    std::memmove(buf_, buf_ + head_, rem);
                }
                head_ = 0;
                tail_ = rem;
            }
            if (tail_ >= kBufSize) {
                head_ = 0;
                tail_ = 0;
            }

            int r = recv(s, reinterpret_cast<char*>(buf_ + tail_), static_cast<int>(kBufSize - tail_), 0);
            if (r <= 0) return false;
            tail_ += static_cast<size_t>(r);
        }
    }

private:
    uint8_t buf_[kBufSize]{};
    size_t head_ = 0;
    size_t tail_ = 0;
};

/**
 * Enumerate paired Bluetooth devices from Windows BTHPORT registry (fast, zero COM overhead).
 */
inline std::vector<BtDeviceInfo> listPairedBluetoothDevices() {
    std::vector<BtDeviceInfo> out;
    HKEY hRoot = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                      L"SYSTEM\\CurrentControlSet\\Services\\BTHPORT\\Parameters\\Devices",
                      0, KEY_READ, &hRoot) != ERROR_SUCCESS) {
        return out;
    }

    DWORD idx = 0;
    wchar_t subName[64];
    while (true) {
        DWORD nameLen = 64;
        if (RegEnumKeyExW(hRoot, idx++, subName, &nameLen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
            break;
        }
        if (nameLen != 12) continue;

        uint64_t addr = 0;
        bool validHex = true;
        for (DWORD i = 0; i < 12; ++i) {
            wchar_t c = subName[i];
            uint64_t nib = 0;
            if (c >= L'0' && c <= L'9') nib = c - L'0';
            else if (c >= L'a' && c <= L'f') nib = 10 + (c - L'a');
            else if (c >= L'A' && c <= L'F') nib = 10 + (c - L'A');
            else { validHex = false; break; }
            addr = (addr << 4) | nib;
        }
        if (!validHex) continue;

        wchar_t macBuf[32];
        swprintf_s(macBuf, L"%02X:%02X:%02X:%02X:%02X:%02X",
                   static_cast<unsigned>((addr >> 40) & 0xFF),
                   static_cast<unsigned>((addr >> 32) & 0xFF),
                   static_cast<unsigned>((addr >> 24) & 0xFF),
                   static_cast<unsigned>((addr >> 16) & 0xFF),
                   static_cast<unsigned>((addr >> 8) & 0xFF),
                   static_cast<unsigned>(addr & 0xFF));

        std::wstring devName = macBuf;
        HKEY hDev = nullptr;
        if (RegOpenKeyExW(hRoot, subName, 0, KEY_READ, &hDev) == ERROR_SUCCESS) {
            uint8_t raw[256]{};
            DWORD rawLen = sizeof(raw) - 1;
            DWORD type = 0;
            if (RegQueryValueExW(hDev, L"Name", nullptr, &type, raw, &rawLen) == ERROR_SUCCESS && rawLen > 0) {
                if (type == REG_BINARY) {
                    raw[rawLen] = 0;
                    std::string utf8(reinterpret_cast<const char*>(raw));
                    std::wstring w = utf8ToWide(utf8);
                    if (!w.empty()) devName = w;
                } else if (type == REG_SZ) {
                    devName = reinterpret_cast<const wchar_t*>(raw);
                }
            }
            RegCloseKey(hDev);
        }

        BtDeviceInfo info;
        info.name = devName;
        info.macStr = macBuf;
        info.btAddr = addr;
        out.push_back(info);
    }

    RegCloseKey(hRoot);
    return out;
}

/**
 * Enumerate active non-loopback local IPv4 network adapters for Bind IP selection.
 */
inline std::vector<NetAdapterInfo> listLocalIpv4Adapters() {
    std::vector<NetAdapterInfo> out;
    ULONG bufLen = 16384;
    std::vector<uint8_t> buf(bufLen);
    DWORD ret = GetAdaptersAddresses(
        AF_INET,
        GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
        nullptr,
        reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()),
        &bufLen);
    if (ret == ERROR_BUFFER_OVERFLOW && bufLen > 0) {
        buf.resize(bufLen);
        ret = GetAdaptersAddresses(
            AF_INET,
            GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
            nullptr,
            reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()),
            &bufLen);
    }
    if (ret != NO_ERROR) {
        return out;
    }

    auto* addrs = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
    for (auto* aa = addrs; aa != nullptr; aa = aa->Next) {
        if (aa->OperStatus != IfOperStatusUp) continue;
        if (aa->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        std::wstring name = (aa->FriendlyName && aa->FriendlyName[0] != L'\0')
                          ? std::wstring(aa->FriendlyName)
                          : L"Network Adapter";
        for (auto* ua = aa->FirstUnicastAddress; ua != nullptr; ua = ua->Next) {
            if (!ua->Address.lpSockaddr || ua->Address.lpSockaddr->sa_family != AF_INET) continue;
            auto* sin = reinterpret_cast<sockaddr_in*>(ua->Address.lpSockaddr);
            char ipBuf[INET_ADDRSTRLEN]{};
            if (!inet_ntop(AF_INET, &sin->sin_addr, ipBuf, sizeof(ipBuf))) continue;
            if (std::strncmp(ipBuf, "127.", 4) == 0 || std::strcmp(ipBuf, "0.0.0.0") == 0) continue;
            std::wstring ipW = utf8ToWide(ipBuf);
            bool dup = false;
            for (const auto& existing : out) {
                if (existing.ip == ipW) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                out.push_back(NetAdapterInfo{name, ipW});
            }
        }
    }
    return out;
}

/**
 * Native Windows SDP lookup for Bluetooth SPP RFCOMM channel (~0.3s instead of 60-135s brute scan).
 */
inline int resolveBluetoothSppChannel(const std::wstring& macStr) {
    WSAQUERYSETW qs{};
    qs.dwSize = sizeof(qs);
    GUID sppGuid = kSppServiceUuid;
    qs.lpServiceClassId = &sppGuid;
    qs.dwNameSpace = NS_BTH;
    std::wstring ctx = L"(" + macStr + L")";
    qs.lpszContext = ctx.data();

    HANDLE hLookup = nullptr;
    DWORD flags = LUP_FLUSHCACHE | LUP_RETURN_ADDR | LUP_RETURN_NAME;
    if (WSALookupServiceBeginW(&qs, flags, &hLookup) != 0) {
        return 0;
    }

    int port = 0;
    std::vector<uint8_t> buf(4096);
    while (true) {
        DWORD sz = static_cast<DWORD>(buf.size());
        auto* res = reinterpret_cast<WSAQUERYSETW*>(buf.data());
        if (WSALookupServiceNextW(hLookup, flags, &sz, res) != 0) {
            break;
        }
        if (res->dwNumberOfCsAddrs > 0 && res->lpcsaBuffer && res->lpcsaBuffer[0].RemoteAddr.lpSockaddr) {
            auto* bth = reinterpret_cast<const SOCKADDR_BTH*>(res->lpcsaBuffer[0].RemoteAddr.lpSockaddr);
            if (bth->port > 0 && bth->port <= 30) {
                port = static_cast<int>(bth->port);
                break;
            }
        }
    }
    WSALookupServiceEnd(hLookup);
    return port;
}

/**
 * Main native 3-mode audio & transport engine.
 */
class NomiEngine {
public:
    NomiEngine() {
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
        lastWatchIp_ = loadLastWatchIp();
    }

    ~NomiEngine() {
        stop();
        WSACleanup();
    }

    void refreshDevices(std::vector<AudioDeviceInfo>& outputs,
                        std::vector<AudioDeviceInfo>& loopbacks,
                        std::vector<BtDeviceInfo>& btDevices) {
        bool vbCableFound = false;
        audio_.enumerateDevices(outputs, loopbacks, vbCableFound);
        btDevices = listPairedBluetoothDevices();
        vbCableFound_.store(vbCableFound);
    }

    void start(const std::wstring& outputDeviceId, const std::wstring& loopbackDeviceId) {
        stop();
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            loopbackDeviceId_ = loopbackDeviceId;
        }
        audio_.start(outputDeviceId);
        // Zero overhead in USB/BT: WASAPI Loopback is only started while Wi-Fi necklace mode is connected!
        running_.store(true);

        adbTrackerThread_ = std::thread(&NomiEngine::adbTrackerLoop, this);
        adbWatchdogThread_ = std::thread(&NomiEngine::adbWatchdogLoop, this);
        usbStreamThread_ = std::thread(&NomiEngine::usbStreamLoop, this);
        wifiDiscThread_ = std::thread(&NomiEngine::wifiDiscoveryLoop, this);
        wifiUplinkThread_ = std::thread(&NomiEngine::wifiUplinkLoop, this);
        btThread_ = std::thread(&NomiEngine::btStreamLoop, this);
    }

    void stop() {
        running_.store(false);
        closeSocketAtomic(adbTrackSock_);
        closeSocketAtomic(usbStreamSock_);
        closeSocketAtomic(wifiDiscSock_);
        closeSocketAtomic(wifiUplinkSock_);
        closeSocketAtomic(wifiDownlinkSock_);
        closeSocketAtomic(btSock_);

        if (adbTrackerThread_.joinable()) adbTrackerThread_.join();
        if (adbWatchdogThread_.joinable()) adbWatchdogThread_.join();
        if (usbStreamThread_.joinable()) usbStreamThread_.join();
        if (wifiDiscThread_.joinable()) wifiDiscThread_.join();
        if (wifiUplinkThread_.joinable()) wifiUplinkThread_.join();
        if (btThread_.joinable()) btThread_.join();

        audio_.stop();
    }

    void setMode(ModePref mode) {
        mode_.store(mode);
        // Kick active sockets that shouldn't stay open in the new mode
        if (mode == ModePref::Wifi || mode == ModePref::WifiMic || mode == ModePref::Bluetooth) {
            closeSocketAtomic(usbStreamSock_);
        }
        if (mode != ModePref::Bluetooth) {
            closeSocketAtomic(btSock_);
        }
        if (mode == ModePref::Usb || mode == ModePref::Bluetooth) {
            disconnectWifi();
        } else if (mode == ModePref::WifiMic && wifiConnected_.load()) {
            // Immediately stop PC speaker loopback when switching to Wi-Fi no-speaker mode
            if (wifiDuplexActive_.exchange(false)) {
                audio_.stopLoopback();
                spkLevel_.store(0.0f);
            }
        }
        if (mode == ModePref::Usb || mode == ModePref::Auto) {
            // Wake USB stream loop immediately from any backoff sleep
            usbKick_.fetch_add(1);
            if (!adbReachable_.load()) {
                closeSocketAtomic(adbTrackSock_);
            }
        }
    }

    void reconnectUsb() {
        lastAdbStartAttemptMs_.store(0);
        lastAdbRecoveryMs_.store(0);
        offlineSinceMs_.store(0);
        ghostUsbSinceMs_.store(0);
        adbRecoveryAttempts_.store(0);
        if (!usbConnected_.load()) {
            forceAdbRestartRequested_.store(true);
        }
        usbKick_.fetch_add(1);
        closeSocketAtomic(usbStreamSock_);
        closeSocketAtomic(adbTrackSock_);
    }

    void onSystemUsbOrPowerEvent() {
        // Called from WM_DEVICECHANGE / WM_POWERBROADCAST (non-blocking!)
        usbKick_.fetch_add(1);
        if (!usbConnected_.load()) {
            // Allow immediate watchdog evaluation on USB plug/unplug or sleep wake
            lastAdbRecoveryMs_.store(0);
            if (ghostUsbSinceMs_.load() > 0) {
                ghostUsbSinceMs_.store(1);
            }
        }
    }

    void setOutputDevice(const std::wstring& devId) {
        audio_.setOutputDevice(devId);
    }

    void setLoopbackDevice(const std::wstring& devId) {
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            loopbackDeviceId_ = devId;
        }
        audio_.setLoopbackDevice(devId);
    }

    void setBluetoothTarget(uint64_t btAddr, const std::wstring& macStr) {
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            btAddr_ = btAddr;
            btMacStr_ = macStr;
            btCachedChannel_ = 0;
            btAddrAtomic_.store(btAddr, std::memory_order_release);
            btTargetSeq_.fetch_add(1, std::memory_order_acq_rel);
        }
        closeSocketAtomic(btSock_);
    }

    void setWifiConfig(const std::string& manualIp, uint16_t uplinkPort, const std::string& bindIp) {
        uint16_t normalizedPort = (uplinkPort >= 1024 && uplinkPort <= 65535) ? uplinkPort : UDP_UPLINK_PORT;
        bool bindChanged = false;
        bool manualChanged = false;
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            bindChanged = (wifiConfiguredUplinkPort_ != normalizedPort) || (wifiBindIp_ != bindIp);
            manualChanged = (wifiManualIp_ != manualIp);
            wifiManualIp_ = manualIp;
            wifiConfiguredUplinkPort_ = normalizedPort;
            wifiBindIp_ = bindIp;
        }
        if (bindChanged) {
            wifiBindSeq_.fetch_add(1, std::memory_order_acq_rel);
            wifiProbeSeq_.fetch_add(1, std::memory_order_acq_rel);
            disconnectWifi();
            closeSocketAtomic(wifiDiscSock_);
            closeSocketAtomic(wifiUplinkSock_);
            closeSocketAtomic(wifiDownlinkSock_);
        } else if (manualChanged) {
            wifiProbeSeq_.fetch_add(1, std::memory_order_acq_rel);
            if (!manualIp.empty() && wifiConnected_.load()) {
                std::string curPeer;
                {
                    std::lock_guard<std::mutex> lk(statusMtx_);
                    curPeer = wifiPeerIp_;
                }
                if (!curPeer.empty() && curPeer != manualIp) {
                    disconnectWifi();
                }
            }
        }
    }

    void setMicGain(float g) { micGain_.store(std::clamp(g, 0.2f, 4.0f)); }
    void setSpeakerGain(float g) { audio_.speakerGain.store(std::clamp(g, 0.1f, 2.5f)); }
    void setNoiseGate(bool en) { noiseGate_.store(en); }
    void setEchoInterlock(bool en) { echoInterlock_.store(en); }

    bool sendStreamPacket(SOCKET s, uint8_t type, uint8_t flags, uint8_t byte4, uint8_t srKhz) {
        if (s == INVALID_SOCKET) return false;
        std::lock_guard<std::mutex> lk(ctrlWriteMtx_);
        uint8_t pkt[8] = {MAGIC_0, MAGIC_1, type, flags, byte4, srKhz, 0, 0};
        return sendAll(s, pkt, sizeof(pkt));
    }

    void toggleWatchMute() {
        bool nextMuted = !muted_.load();
        muted_.store(nextMuted);
        uint8_t flags = nextMuted ? FLAG_MUTED : 0;

        // Send over USB or BT stream if connected
        SOCKET sUsb = usbStreamSock_.load();
        if (usbConnected_.load() && sUsb != INVALID_SOCKET) {
            sendStreamPacket(sUsb, TYPE_CTRL, flags, 0, 48);
            return;
        }
        SOCKET sBt = btSock_.load();
        if (btConnected_.load() && sBt != INVALID_SOCKET) {
            sendStreamPacket(sBt, TYPE_CTRL, flags, 0, 16);
            return;
        }
        // Send over Wi-Fi UDP downlink
        if (wifiConnected_.load()) {
            sendWifiControl(flags);
        }
    }

    EngineStatus getStatus() {
        EngineStatus st;
        st.vbcableFound = vbCableFound_.load();
        st.battery = battery_.load();
        st.muted = muted_.load();
        st.micLevel = micLevel_.load();
        st.spkLevel = spkLevel_.load();
        st.bufferMs = audio_.getBufferMs();
        st.wifiUplinkPort = activeWifiUplinkPort_.load(std::memory_order_acquire);
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            st.wifiError = wifiError_;
        }

        if (usbConnected_.load()) {
            st.connected = true;
            st.transport = L"USB 有线 (48kHz · 10ms)";
            std::lock_guard<std::mutex> lk(statusMtx_);
            st.detail = L"直连 5037 · " + utf8ToWide(activeUsbSerial_);
        } else if (wifiConnected_.load()) {
            st.connected = true;
            bool duplex = wifiDuplexActive_.load();
            st.transport = duplex ? L"Wi-Fi 项链全双工 (16kHz)" : L"Wi-Fi 无外放纯麦 (16kHz)";
            std::lock_guard<std::mutex> lk(statusMtx_);
            st.detail = (duplex ? L"双向音频 · " : L"仅收音(无外放) · ") + utf8ToWide(wifiPeerIp_);
            if (st.wifiUplinkPort != 0 && st.wifiUplinkPort != UDP_UPLINK_PORT) {
                st.detail += L" :" + std::to_wstring(st.wifiUplinkPort);
            }
        } else if (btConnected_.load()) {
            st.connected = true;
            st.transport = L"蓝牙 SPP 纯麦 (16kHz)";
            std::lock_guard<std::mutex> lk(statusMtx_);
            st.detail = L"已连接 · " + btMacStr_;
        } else {
            st.connected = false;
            st.transport = L"未连接";
            ModePref m = mode_.load();
            if (m == ModePref::Usb) {
                std::lock_guard<std::mutex> lk(statusMtx_);
                if (!adbReachable_.load()) {
                    st.detail = L"正在拉起 ADB 服务 (127.0.0.1:5037)...";
                } else if (!usbSerials_.empty()) {
                    st.detail = L"已识别 USB (" + utf8ToWide(usbSerials_[0]) + L")，等待手表进入 USB 模式...";
                } else if (!usbDiagState_.empty()) {
                    st.detail = usbDiagState_;
                } else {
                    st.detail = L"等待 USB 底座连接...";
                }
            } else if (m == ModePref::Wifi || m == ModePref::WifiMic) {
                if (!st.wifiError.empty()) {
                    st.detail = st.wifiError;
                } else {
                    std::string manualIp;
                    {
                        std::lock_guard<std::mutex> lk(cfgMtx_);
                        manualIp = wifiManualIp_;
                    }
                    if (!manualIp.empty()) {
                        st.detail = (m == ModePref::Wifi ? L"直连手表 " : L"直连手表(无外放) ")
                                  + utf8ToWide(manualIp) + L"...";
                    } else {
                        st.detail = (m == ModePref::Wifi)
                                  ? L"局域网搜索手表 Wi-Fi..."
                                  : L"局域网搜索手表 Wi-Fi (无外放)...";
                    }
                    if (wifiPortFallbackActive_.load(std::memory_order_acquire) && st.wifiUplinkPort >= 1024) {
                        st.detail += L" (动态端口 " + std::to_wstring(st.wifiUplinkPort) + L")";
                    }
                }
            }
            else if (m == ModePref::Bluetooth) st.detail = L"等待蓝牙 SPP 连接...";
            else {
                std::lock_guard<std::mutex> lk(statusMtx_);
                if (!usbSerials_.empty()) {
                    st.detail = L"已识别 USB (" + utf8ToWide(usbSerials_[0]) + L") · 监听 USB / Wi-Fi...";
                } else if (!usbDiagState_.empty()) {
                    st.detail = usbDiagState_;
                } else if (!st.wifiError.empty()) {
                    st.detail = st.wifiError;
                } else {
                    st.detail = L"自动监听 USB 底座 / Wi-Fi...";
                }
            }
        }
        return st;
    }

private:
    static void closeSocketAtomic(std::atomic<SOCKET>& s) {
        SOCKET cur = s.exchange(INVALID_SOCKET);
        if (cur != INVALID_SOCKET) {
            shutdown(cur, SD_BOTH);
            closesocket(cur);
        }
    }

    static SOCKET connectLoopbackPort(uint16_t port, int timeoutMs = 1500) {
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) return INVALID_SOCKET;
        int flag = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&flag), sizeof(flag));
        DWORD to = static_cast<DWORD>(timeoutMs);
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&to), sizeof(to));
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&to), sizeof(to));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
        if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
            closesocket(s);
            return INVALID_SOCKET;
        }
        return s;
    }

    static bool adbSendRequest(SOCKET s, const std::string& req) {
        char hdr[8];
        snprintf(hdr, sizeof(hdr), "%04x", static_cast<unsigned>(req.size()));
        std::string full = std::string(hdr, 4) + req;
        if (!sendAll(s, full.data(), full.size())) return false;
        char resp[4]{};
        if (!recvExact(s, resp, 4)) return false;
        return std::memcmp(resp, "OKAY", 4) == 0;
    }

    static bool adbSendHostCommand(const std::string& req, int timeoutMs = 1500) {
        SOCKET s = connectLoopbackPort(ADB_SERVER_PORT, timeoutMs);
        if (s == INVALID_SOCKET) return false;
        bool ok = adbSendRequest(s, req);
        shutdown(s, SD_BOTH);
        closesocket(s);
        return ok;
    }

    void restartAdbServerCleanly() {
        adbRestarting_.store(true);
        adbSendHostCommand("host:kill", 1000);
        closeSocketAtomic(adbTrackSock_);
        closeSocketAtomic(usbStreamSock_);
        adbReachable_.store(false);
        // Wait until adb.exe releases port 5037 and its WinUSB handle
        for (int i = 0; i < 12 && running_.load(); ++i) {
            Sleep(100);
            SOCKET probe = connectLoopbackPort(ADB_SERVER_PORT, 150);
            if (probe == INVALID_SOCKET) break;
            closesocket(probe);
        }
        if (running_.load()) {
            resetAllAdbWinUsbPipes();
            Sleep(200);
        }
        lastAdbStartAttemptMs_.store(0);
        ensureAdbServer();
        adbRestarting_.store(false);
        usbKick_.fetch_add(1);
    }

    static bool isPhysicalUsbSerial(const std::string& serial) {
        if (serial.empty()) return false;
        // Ignore TCP/IP wireless ADB (ip:port) and mDNS TLS wireless ADB (._adb-tls-connect._tcp)
        if (serial.find(':') != std::string::npos) return false;
        if (serial.find("._tcp") != std::string::npos) return false;
        return true;
    }

    void sleepUsbBackoff(int totalMs, uint32_t observedKick) {
        for (int elapsed = 0; elapsed < totalMs && running_.load(); elapsed += 50) {
            if (usbKick_.load() != observedKick) break;
            Sleep(50);
        }
    }

    // Rate-limited ADB server launcher: ONLY called when 127.0.0.1:5037 is unreachable (0 polling when up!).
    void ensureAdbServer() {
        ULONGLONG now = GetTickCount64();
        ULONGLONG prev = lastAdbStartAttemptMs_.load();
        if (prev != 0 && (now - prev) < 8000) return;
        if (!lastAdbStartAttemptMs_.compare_exchange_strong(prev, now)) return;

        std::vector<std::wstring> candidates;
        wchar_t exePath[MAX_PATH]{};
        if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
            std::wstring dir(exePath);
            size_t slash = dir.find_last_of(L"\\/");
            if (slash != std::wstring::npos) {
                dir = dir.substr(0, slash);
                candidates.push_back(dir + L"\\adb.exe");
                candidates.push_back(dir + L"\\..\\..\\tools\\android-sdk\\platform-tools\\adb.exe");
                candidates.push_back(dir + L"\\..\\tools\\android-sdk\\platform-tools\\adb.exe");
            }
        }
        wchar_t localAppData[MAX_PATH]{};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, localAppData))) {
            std::wstring lad(localAppData);
            candidates.push_back(lad + L"\\Android\\Sdk\\platform-tools\\adb.exe");
            // Check WinGet Google.PlatformTools package installation
            WIN32_FIND_DATAW fd{};
            std::wstring wingetGlob = lad + L"\\Microsoft\\WinGet\\Packages\\Google.PlatformTools*";
            HANDLE hFind = FindFirstFileW(wingetGlob.c_str(), &fd);
            if (hFind != INVALID_HANDLE_VALUE) {
                do {
                    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                        candidates.push_back(lad + L"\\Microsoft\\WinGet\\Packages\\" + fd.cFileName + L"\\platform-tools\\adb.exe");
                    }
                } while (FindNextFileW(hFind, &fd));
                FindClose(hFind);
            }
        }
        candidates.push_back(L"C:\\platform-tools\\adb.exe");
        candidates.push_back(L"adb.exe");

        for (const auto& path : candidates) {
            if (path != L"adb.exe" && GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
                continue;
            }
            std::wstring cmd = L"\"" + path + L"\" start-server";
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE,
                               CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
                WaitForSingleObject(pi.hProcess, 4500);
                CloseHandle(pi.hProcess);
                CloseHandle(pi.hThread);
                break;
            }
        }
    }

    /**
     * Direct TCP 127.0.0.1:5037 host:track-devices push subscriber.
     * Replaces 2,400 adb.exe subprocesses/hour with ZERO subprocesses!
     */
    void adbTrackerLoop() {
        while (running_.load()) {
            if (adbRestarting_.load()) {
                Sleep(100);
                continue;
            }
            SOCKET s = connectLoopbackPort(ADB_SERVER_PORT, 2000);
            if (s == INVALID_SOCKET) {
                adbReachable_.store(false);
                if (!adbRestarting_.load()) {
                    ensureAdbServer();
                }
                for (int i = 0; i < 15 && running_.load(); ++i) Sleep(100);
                continue;
            }
            // Disable recv timeout on track-devices so we sleep with 0% CPU until USB plug/unplug
            DWORD noTimeout = 0;
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&noTimeout), sizeof(noTimeout));
            adbTrackSock_.store(s);
            adbReachable_.store(true);

            if (adbSendRequest(s, "host:track-devices")) {
                while (running_.load()) {
                    char lenHex[5]{};
                    if (!recvExact(s, lenHex, 4)) break;
                    size_t len = strtoul(lenHex, nullptr, 16);
                    std::string payload(len, '\0');
                    if (len > 0 && !recvExact(s, payload.data(), len)) break;

                    // Collect ALL physical USB serials (supports phone + watch plugged in simultaneously)
                    std::vector<std::string> foundUsb;
                    std::wstring diag;
                    bool hasOfflineUsb = false;
                    bool hasUnauthorizedUsb = false;
                    size_t start = 0;
                    while (start < payload.size()) {
                        size_t nl = payload.find('\n', start);
                        std::string line = (nl == std::string::npos)
                            ? payload.substr(start) : payload.substr(start, nl - start);
                        start = (nl == std::string::npos) ? payload.size() : nl + 1;
                        if (line.empty()) continue;
                        size_t tab = line.find('\t');
                        if (tab == std::string::npos) continue;
                        std::string serial = line.substr(0, tab);
                        std::string state = line.substr(tab + 1);
                        while (!state.empty() && (state.back() == '\r' || state.back() == ' ')) state.pop_back();
                        if (!isPhysicalUsbSerial(serial)) continue;

                        if (state == "device") {
                            foundUsb.push_back(serial);
                        } else if (state == "unauthorized") {
                            hasUnauthorizedUsb = true;
                            if (diag.empty()) diag = L"USB 设备未授权，请在手表上允许 USB 调试";
                        } else if (state == "offline") {
                            hasOfflineUsb = true;
                            if (diag.empty()) diag = L"USB 设备离线，正在自动重连...";
                        }
                    }

                    ULONGLONG nowMs = GetTickCount64();
                    if (!foundUsb.empty()) {
                        offlineSinceMs_.store(0);
                        ghostUsbSinceMs_.store(0);
                        adbRecoveryAttempts_.store(0);
                    } else if (hasOfflineUsb) {
                        ULONGLONG expected = 0;
                        offlineSinceMs_.compare_exchange_strong(expected, nowMs);
                        ghostUsbSinceMs_.store(0);
                    } else {
                        offlineSinceMs_.store(0);
                    }
                    hasOfflineUsb_.store(hasOfflineUsb);
                    hasUnauthorizedUsb_.store(hasUnauthorizedUsb);

                    bool listChanged = false;
                    bool activeGone = false;
                    {
                        std::lock_guard<std::mutex> lk(statusMtx_);
                        if (usbSerials_ != foundUsb) {
                            usbSerials_ = foundUsb;
                            listChanged = true;
                        }
                        if (!diag.empty() || !usbDiagState_.empty()) {
                            // Preserve persistent offline guidance if watchdog escalated it
                            if (!(hasOfflineUsb && adbRecoveryAttempts_.load() >= 2)) {
                                usbDiagState_ = diag;
                            }
                        }
                        if (!activeUsbSerial_.empty()
                            && std::find(foundUsb.begin(), foundUsb.end(), activeUsbSerial_) == foundUsb.end()) {
                            activeGone = true;
                        }
                    }
                    if (activeGone) {
                        // Active USB watch removed or switched port -> break USB audio socket immediately
                        closeSocketAtomic(usbStreamSock_);
                    }
                    if (listChanged) {
                        usbKick_.fetch_add(1);
                    }
                }
            }

            closeSocketAtomic(adbTrackSock_);
            adbReachable_.store(false);
            hasOfflineUsb_.store(false);
            hasUnauthorizedUsb_.store(false);
            {
                std::lock_guard<std::mutex> lk(statusMtx_);
                usbSerials_.clear();
                if (adbRecoveryAttempts_.load() < 2) {
                    usbDiagState_.clear();
                }
            }
            closeSocketAtomic(usbStreamSock_);
            for (int i = 0; i < 10 && running_.load(); ++i) Sleep(100);
        }
    }

    /**
     * Zero-subprocess ADB USB health watchdog:
     * 1. Handles manual refresh requests (host:reconnect-offline / clean ADB restart).
     * 2. Recovers 'offline' USB devices automatically (host:reconnect-offline -> ADB server restart -> actionable hint).
     * 3. Detects ADB 37.x LIBADBUSB hotplug bug where Windows sees a present WinUSB ADB interface
     *    yet adb reports 0 USB devices, and automatically restarts the wedged adb server.
     */
    void adbWatchdogLoop() {
        while (running_.load()) {
            for (int i = 0; i < 10 && running_.load(); ++i) {
                if (forceAdbRestartRequested_.load()) break;
                Sleep(100);
            }
            if (!running_.load()) break;

            ModePref m = mode_.load();
            if (m != ModePref::Auto && m != ModePref::Usb) {
                ghostUsbSinceMs_.store(0);
                continue;
            }

            if (forceAdbRestartRequested_.exchange(false)) {
                if (!usbConnected_.load()) {
                    if (hasOfflineUsb_.load() || hasPresentAdbUsbDevice()) {
                        {
                            std::lock_guard<std::mutex> lk(statusMtx_);
                            usbDiagState_ = L"正在重置 WinUSB 通道与 ADB 服务...";
                        }
                        restartAdbServerCleanly();
                    }
                }
                continue;
            }

            if (usbConnected_.load() || !adbReachable_.load()) {
                ghostUsbSinceMs_.store(0);
                continue;
            }

            bool hasOnlineUsb = false;
            {
                std::lock_guard<std::mutex> lk(statusMtx_);
                hasOnlineUsb = !usbSerials_.empty();
            }
            if (hasOnlineUsb || hasUnauthorizedUsb_.load()) {
                ghostUsbSinceMs_.store(0);
                continue;
            }

            ULONGLONG now = GetTickCount64();

            // Case A: ADB sees physical watch as 'offline' -> reset WinUSB bulk pipes + restart ADB
            // (Avoid repeated host:reconnect-offline on adb 37.x LIBADBUSB which drops the device!)
            if (hasOfflineUsb_.load()) {
                ghostUsbSinceMs_.store(0);
                ULONGLONG since = offlineSinceMs_.load();
                ULONGLONG lastRec = lastAdbRecoveryMs_.load();
                int attempts = adbRecoveryAttempts_.load();

                if (since > 0 && (now - since) >= 2200) {
                    if (attempts < 2 && (lastRec == 0 || (now - lastRec) >= 12000)) {
                        lastAdbRecoveryMs_.store(now);
                        adbRecoveryAttempts_.store(attempts + 1);
                        {
                            std::lock_guard<std::mutex> lk(statusMtx_);
                            usbDiagState_ = L"USB 设备离线，正在重置 WinUSB 通道并重连 ADB...";
                        }
                        restartAdbServerCleanly();
                    } else if (attempts >= 2 && (now - lastRec) >= 6000) {
                        {
                            std::lock_guard<std::mutex> lk(statusMtx_);
                            usbDiagState_ = L"手表 ADB 仍离线，请重插底座或在手表重开「ADB调试」";
                        }
                        // Retry gently every 45s with full WinUSB pipe reset (never thrash!)
                        if ((now - lastRec) >= 45000) {
                            lastAdbRecoveryMs_.store(now);
                            restartAdbServerCleanly();
                        }
                    }
                }
                continue;
            }

            // Case B: ADB reports 0 USB devices, check if Windows PnP actually sees a WinUSB ADB interface
            if (hasPresentAdbUsbDevice()) {
                ULONGLONG expected = 0;
                ghostUsbSinceMs_.compare_exchange_strong(expected, now);
                ULONGLONG since = ghostUsbSinceMs_.load();
                ULONGLONG lastRec = lastAdbRecoveryMs_.load();
                int attempts = adbRecoveryAttempts_.load();
                ULONGLONG cooldown = (attempts == 0) ? 3000 : 45000;
                if ((since == 1 || (now - since) >= 3000) && (lastRec == 0 || (now - lastRec) >= cooldown)) {
                    lastAdbRecoveryMs_.store(now);
                    ghostUsbSinceMs_.store(now);
                    adbRecoveryAttempts_.store(attempts + 1);
                    {
                        std::lock_guard<std::mutex> lk(statusMtx_);
                        usbDiagState_ = L"检测到 USB 底座但 ADB 未识别，正在重置 WinUSB 与 ADB...";
                    }
                    restartAdbServerCleanly();
                } else if (attempts >= 2 && (now - lastRec) >= 6000) {
                    std::lock_guard<std::mutex> lk(statusMtx_);
                    usbDiagState_ = L"手表 ADB 无响应，请重插底座或在手表重开「ADB调试」";
                }
            } else {
                ghostUsbSinceMs_.store(0);
                adbRecoveryAttempts_.store(0);
                std::lock_guard<std::mutex> lk(statusMtx_);
                if (!usbDiagState_.empty() && !hasOfflineUsb_.load() && !hasUnauthorizedUsb_.load()) {
                    usbDiagState_.clear();
                }
            }
        }
    }

    /**
     * Direct ADB 5037 USB audio transport: host:transport:<serial> + tcp:19681.
     * Zero `adb forward`, zero subprocesses, single buffered recv() loop!
     */
    void usbStreamLoop() {
        FramedStreamParser parser;
        while (running_.load()) {
            uint32_t kick = usbKick_.load();
            ModePref m = mode_.load();
            if (m != ModePref::Auto && m != ModePref::Usb) {
                sleepUsbBackoff(200, kick);
                continue;
            }

            std::vector<std::string> candidates;
            std::string preferred;
            {
                std::lock_guard<std::mutex> lk(statusMtx_);
                candidates = usbSerials_;
                preferred = lastGoodWatchSerial_;
            }
            if (candidates.empty()) {
                sleepUsbBackoff(200, kick);
                continue;
            }

            // Prioritize last known watch serial when multiple USB Android devices are plugged in
            if (!preferred.empty()) {
                auto it = std::find(candidates.begin(), candidates.end(), preferred);
                if (it != candidates.end() && it != candidates.begin()) {
                    std::rotate(candidates.begin(), it, it + 1);
                }
            }

            SOCKET s = INVALID_SOCKET;
            std::string connectedSerial;
            for (const auto& serial : candidates) {
                if (!running_.load()) break;
                ModePref curM = mode_.load();
                if (curM != ModePref::Auto && curM != ModePref::Usb) break;

                SOCKET trySock = connectLoopbackPort(ADB_SERVER_PORT, 2500);
                if (trySock == INVALID_SOCKET) {
                    break;
                }
                bool ready = adbSendRequest(trySock, "host:transport:" + serial)
                          && adbSendRequest(trySock, "tcp:" + std::to_string(TCP_USB_PORT));
                if (ready) {
                    s = trySock;
                    connectedSerial = serial;
                    break;
                }
                closesocket(trySock);
            }

            if (s == INVALID_SOCKET) {
                // Watch is on USB dock (e.g. charging in Wi-Fi mode or still starting USB service), back off gently
                sleepUsbBackoff(800, kick);
                continue;
            }

            {
                std::lock_guard<std::mutex> lk(statusMtx_);
                activeUsbSerial_ = connectedSerial;
            }
            usbStreamSock_.store(s);
            // Send an initial keepalive heartbeat so the watch confirms this fresh PC session immediately
            if (!sendStreamPacket(s, TYPE_HEARTBEAT, 0, 0, 48)) {
                closeSocketAtomic(usbStreamSock_);
                sleepUsbBackoff(400, kick);
                continue;
            }

            parser.reset();
            bool verified = false;
            ULONGLONG lastHbSentMs = GetTickCount64();

            FramedStreamParser::Packet pkt;
            while (running_.load() && (mode_.load() == ModePref::Auto || mode_.load() == ModePref::Usb)) {
                if (!parser.nextPacket(s, pkt)) break;

                if (!verified) {
                    verified = true;
                    // Relax steady-state recv timeout (5s) & enable keepalive so brief watch stalls don't drop USB
                    DWORD steadyTo = 5000;
                    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&steadyTo), sizeof(steadyTo));
                    BOOL ka = TRUE;
                    setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<const char*>(&ka), sizeof(ka));
                    {
                        std::lock_guard<std::mutex> lk(statusMtx_);
                        lastGoodWatchSerial_ = connectedSerial;
                    }
                    // USB verified -> preempt Wi-Fi if active
                    disconnectWifi();
                    usbConnected_.store(true);
                    audio_.clearMicBuffer();
                }

                // Periodic 1s keepalive heartbeat to watch (allows fast dead-socket detection on watch)
                ULONGLONG now = GetTickCount64();
                if (now - lastHbSentMs >= 1000) {
                    lastHbSentMs = now;
                    if (!sendStreamPacket(s, TYPE_HEARTBEAT, 0, 0, 48)) {
                        break;
                    }
                }

                battery_.store(pkt.battery);
                muted_.store((pkt.flags & FLAG_MUTED) != 0);

                if (pkt.type == TYPE_MIC_AUDIO && pkt.payloadLen >= 2) {
                    uint32_t sr = (pkt.srKhz > 0) ? (static_cast<uint32_t>(pkt.srKhz) * 1000u) : 48000u;
                    float lvl = 0.0f;
                    audio_.pushWatchMicPcm(
                        reinterpret_cast<const int16_t*>(pkt.payload),
                        pkt.payloadLen / 2,
                        sr,
                        false, // USB ultra-low-latency path (~14ms target buffer)
                        micGain_.load(std::memory_order_relaxed),
                        noiseGate_.load(std::memory_order_relaxed),
                        lvl);
                    micLevel_.store(lvl, std::memory_order_relaxed);
                } else if (pkt.type == TYPE_HEARTBEAT) {
                    micLevel_.store(0.0f, std::memory_order_relaxed);
                }
            }

            closeSocketAtomic(usbStreamSock_);
            {
                std::lock_guard<std::mutex> lk(statusMtx_);
                activeUsbSerial_.clear();
            }
            if (verified) {
                usbConnected_.store(false);
                micLevel_.store(0.0f);
                audio_.clearMicBuffer();
            }
            sleepUsbBackoff(350, usbKick_.load());
        }
    }

    /**
     * Collect IPv4 subnet broadcast targets via Windows IP Helper API (no 8.8.8.8 hack!).
     * When bindIp is specified, restricts subnet broadcast targets to that adapter.
     */
    static std::vector<uint32_t> getSubnetBroadcasts(const std::string& bindIp = "") {
        std::vector<uint32_t> targets;
        in_addr filterAddr{};
        bool hasFilter = !bindIp.empty() && (inet_pton(AF_INET, bindIp.c_str(), &filterAddr) == 1);
        if (!hasFilter) {
            targets.push_back(INADDR_BROADCAST);
        }

        ULONG bufLen = 16384;
        std::vector<uint8_t> buf(bufLen);
        DWORD ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                         nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &bufLen);
        if (ret == ERROR_BUFFER_OVERFLOW && bufLen > 0) {
            buf.resize(bufLen);
            ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                       nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &bufLen);
        }
        if (ret == NO_ERROR) {
            auto* addrs = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
            for (auto* aa = addrs; aa != nullptr; aa = aa->Next) {
                if (aa->OperStatus != IfOperStatusUp) continue;
                if (aa->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
                for (auto* ua = aa->FirstUnicastAddress; ua != nullptr; ua = ua->Next) {
                    if (!ua->Address.lpSockaddr || ua->Address.lpSockaddr->sa_family != AF_INET) continue;
                    auto* sin = reinterpret_cast<sockaddr_in*>(ua->Address.lpSockaddr);
                    if (hasFilter && sin->sin_addr.s_addr != filterAddr.s_addr) continue;
                    uint32_t ip = ntohl(sin->sin_addr.s_addr);
                    uint8_t prefix = ua->OnLinkPrefixLength;
                    if (prefix > 0 && prefix < 32) {
                        uint32_t mask = 0xFFFFFFFFu << (32 - prefix);
                        uint32_t bcast = htonl(ip | (~mask));
                        if (std::find(targets.begin(), targets.end(), bcast) == targets.end()) {
                            targets.push_back(bcast);
                        }
                    }
                }
            }
        }
        if (targets.empty()) {
            targets.push_back(INADDR_BROADCAST);
        }
        return targets;
    }

    void sleepWifiCancellable(int totalMs, uint32_t expectedBindSeq) const {
        constexpr int kSliceMs = 50;
        int remaining = totalMs;
        while (remaining > 0 && running_.load(std::memory_order_acquire)
               && wifiBindSeq_.load(std::memory_order_acquire) == expectedBindSeq) {
            int step = (remaining < kSliceMs) ? remaining : kSliceMs;
            Sleep(static_cast<DWORD>(step));
            remaining -= step;
        }
    }

    static bool fillBindIpv4Addr(const std::string& bindIp, sockaddr_in& outAddr) {
        if (bindIp.empty()) {
            outAddr.sin_addr.s_addr = INADDR_ANY;
            return true;
        }
        return inet_pton(AF_INET, bindIp.c_str(), &outAddr.sin_addr) == 1;
    }

    void wifiDiscoveryLoop() {
        char rxBuf[256];

        while (running_.load(std::memory_order_acquire)) {
            uint32_t bindSeq = wifiBindSeq_.load(std::memory_order_acquire);
            std::string bindIp;
            {
                std::lock_guard<std::mutex> lk(cfgMtx_);
                bindIp = wifiBindIp_;
            }

            SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (s == INVALID_SOCKET) {
                sleepWifiCancellable(1000, bindSeq);
                continue;
            }
            BOOL bcast = TRUE;
            setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&bcast), sizeof(bcast));
            DWORD to = 400;
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&to), sizeof(to));

            sockaddr_in bindAddr{};
            bindAddr.sin_family = AF_INET;
            bindAddr.sin_port = htons(UDP_DISCOVERY_PORT);
            if (!fillBindIpv4Addr(bindIp, bindAddr)) {
                bindAddr.sin_addr.s_addr = INADDR_ANY;
            }
            if (bind(s, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) != 0) {
                // If port 19678 is busy, still bind to the selected adapter on an ephemeral port
                // so outbound unicast/broadcast probes route over the chosen interface.
                if (!bindIp.empty()) {
                    bindAddr.sin_port = htons(0);
                    bind(s, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr));
                }
            }
            wifiDiscSock_.store(s, std::memory_order_release);

            ULONGLONG lastProbeMs = 0;
            uint32_t lastProbeSeq = wifiProbeSeq_.load(std::memory_order_acquire);

            while (running_.load(std::memory_order_acquire)
                   && wifiBindSeq_.load(std::memory_order_acquire) == bindSeq) {
                ModePref m = mode_.load();
                bool allowWifi = (m == ModePref::Wifi) || (m == ModePref::WifiMic)
                              || (m == ModePref::Auto && !usbConnected_.load());
                bool needDiscovery = allowWifi && !wifiConnected_.load();

                if (!needDiscovery) {
                    // Zero broadcasts & zero CPU when connected or in USB/BT mode!
                    Sleep(200);
                    continue;
                }

                std::string manualIp;
                uint16_t configuredPort = UDP_UPLINK_PORT;
                {
                    std::lock_guard<std::mutex> lk(cfgMtx_);
                    manualIp = wifiManualIp_;
                    configuredPort = wifiConfiguredUplinkPort_;
                }
                uint16_t activePort = activeWifiUplinkPort_.load(std::memory_order_acquire);
                uint16_t advertisedPort = (activePort >= 1024) ? activePort : configuredPort;
                std::string pcHello = std::string(DISCOVER_PC_PREFIX)
                                    + std::to_string(advertisedPort) + ":"
                                    + std::to_string(UDP_DOWNLINK_PORT);

                uint32_t curProbeSeq = wifiProbeSeq_.load(std::memory_order_acquire);
                bool forceProbe = (curProbeSeq != lastProbeSeq);
                if (forceProbe) {
                    lastProbeSeq = curProbeSeq;
                }

                ULONGLONG now = GetTickCount64();
                ULONGLONG probeIntervalMs = manualIp.empty() ? 1200ULL : 800ULL;
                if (forceProbe || lastProbeMs == 0 || (now - lastProbeMs) >= probeIntervalMs) {
                    lastProbeMs = now;
                    if (!manualIp.empty()) {
                        // Direct unicast probe to user-configured watch IP (works across VLANs/VPNs)
                        sockaddr_in dst{};
                        dst.sin_family = AF_INET;
                        dst.sin_port = htons(UDP_DISCOVERY_PORT);
                        if (inet_pton(AF_INET, manualIp.c_str(), &dst.sin_addr) == 1) {
                            sendto(s, pcHello.data(), static_cast<int>(pcHello.size()), 0,
                                   reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
                        }
                    } else {
                        // Zero-configuration UDP broadcast discovery
                        auto bcasts = getSubnetBroadcasts(bindIp);
                        for (uint32_t ipNet : bcasts) {
                            sockaddr_in dst{};
                            dst.sin_family = AF_INET;
                            dst.sin_port = htons(UDP_DISCOVERY_PORT);
                            dst.sin_addr.s_addr = ipNet;
                            sendto(s, pcHello.data(), static_cast<int>(pcHello.size()), 0,
                                   reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
                        }
                        // Also unicast directly to last known watch IP (handles routers blocking broadcast)
                        std::string cachedIp;
                        {
                            std::lock_guard<std::mutex> lk(statusMtx_);
                            cachedIp = lastWatchIp_;
                        }
                        if (!cachedIp.empty()) {
                            sockaddr_in dst{};
                            dst.sin_family = AF_INET;
                            dst.sin_port = htons(UDP_DISCOVERY_PORT);
                            if (inet_pton(AF_INET, cachedIp.c_str(), &dst.sin_addr) == 1) {
                                sendto(s, pcHello.data(), static_cast<int>(pcHello.size()), 0,
                                       reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
                            }
                        }
                    }
                }

                sockaddr_in from{};
                int fromLen = sizeof(from);
                int n = recvfrom(s, rxBuf, sizeof(rxBuf) - 1, 0, reinterpret_cast<sockaddr*>(&from), &fromLen);
                if (n > 0) {
                    rxBuf[n] = '\0';
                    if (std::strncmp(rxBuf, DISCOVER_WATCH_PREFIX, std::strlen(DISCOVER_WATCH_PREFIX)) == 0) {
                        char ipBuf[64]{};
                        inet_ntop(AF_INET, &from.sin_addr, ipBuf, sizeof(ipBuf));
                        if (manualIp.empty() || manualIp == ipBuf) {
                            // Reply immediately via unicast so watch pairs in <10ms
                            from.sin_port = htons(UDP_DISCOVERY_PORT);
                            sendto(s, pcHello.data(), static_cast<int>(pcHello.size()), 0,
                                   reinterpret_cast<sockaddr*>(&from), sizeof(from));
                            setWifiPeer(ipBuf);
                        }
                    }
                }
            }
            closeSocketAtomic(wifiDiscSock_);
        }
    }

    void setWifiPeer(const std::string& ip) {
        if (ip.empty()) return;
        bool isNew = false;
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            if (wifiPeerIp_ != ip) {
                wifiPeerIp_ = ip;
                lastWatchIp_ = ip;
                isNew = true;
            }
        }
        if (isNew) {
            saveLastWatchIp(ip);
        }
    }

    void disconnectWifi() {
        wifiDuplexActive_.store(false);
        if (wifiConnected_.exchange(false)) {
            audio_.stopLoopback();
            micLevel_.store(0.0f);
            spkLevel_.store(0.0f);
        }
    }

    void sendWifiHeartbeat() {
        SOCKET s = wifiDownlinkSock_.load();
        if (s == INVALID_SOCKET) return;
        std::string ip;
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            ip = wifiPeerIp_;
        }
        if (ip.empty()) return;
        sockaddr_in dst{};
        dst.sin_family = AF_INET;
        dst.sin_port = htons(UDP_DOWNLINK_PORT);
        if (inet_pton(AF_INET, ip.c_str(), &dst.sin_addr) != 1) return;

        uint16_t seq = wifiDownSeq_.fetch_add(1);
        uint8_t pkt[6] = {
            TYPE_HEARTBEAT, 0, 0, 16,
            static_cast<uint8_t>((seq >> 8) & 0xFF),
            static_cast<uint8_t>(seq & 0xFF)
        };
        sendto(s, reinterpret_cast<const char*>(pkt), sizeof(pkt), 0,
               reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
    }

    void sendWifiControl(uint8_t flags) {
        SOCKET s = wifiDownlinkSock_.load();
        if (s == INVALID_SOCKET) return;
        std::string ip;
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            ip = wifiPeerIp_;
        }
        if (ip.empty()) return;
        sockaddr_in dst{};
        dst.sin_family = AF_INET;
        dst.sin_port = htons(UDP_DOWNLINK_PORT);
        if (inet_pton(AF_INET, ip.c_str(), &dst.sin_addr) != 1) return;

        uint16_t seq = wifiDownSeq_.fetch_add(1);
        uint8_t pkt[6] = {
            TYPE_CTRL, flags, 0, 16,
            static_cast<uint8_t>((seq >> 8) & 0xFF),
            static_cast<uint8_t>(seq & 0xFF)
        };
        sendto(s, reinterpret_cast<const char*>(pkt), sizeof(pkt), 0,
               reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
    }

    void onLoopbackFrame(const int16_t* pcm16k, size_t samples, float rms) {
        if (!wifiConnected_.load() || !wifiDuplexActive_.load()) return;
        SOCKET s = wifiDownlinkSock_.load();
        if (s == INVALID_SOCKET) return;

        std::string ip;
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            ip = wifiPeerIp_;
        }
        if (ip.empty()) return;

        sockaddr_in dst{};
        dst.sin_family = AF_INET;
        dst.sin_port = htons(UDP_DOWNLINK_PORT);
        if (inet_pton(AF_INET, ip.c_str(), &dst.sin_addr) != 1) return;

        ULONGLONG now = GetTickCount64();
        if (pcm16k && samples == 320 && rms > 0.0045f) {
            uint16_t seq = wifiDownSeq_.fetch_add(1);
            uint8_t pkt[6 + 640];
            pkt[0] = TYPE_SPK_AUDIO;
            pkt[1] = 0;
            pkt[2] = 0;
            pkt[3] = 16;
            pkt[4] = static_cast<uint8_t>((seq >> 8) & 0xFF);
            pkt[5] = static_cast<uint8_t>(seq & 0xFF);
            std::memcpy(pkt + 6, pcm16k, 640);
            sendto(s, reinterpret_cast<const char*>(pkt), sizeof(pkt), 0,
                   reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
            lastDownlinkActiveMs_.store(now, std::memory_order_relaxed);
            lastDownlinkSentMs_.store(now, std::memory_order_relaxed);
            spkLevel_.store(std::min(1.0f, rms * 4.2f), std::memory_order_relaxed);
        } else {
            if (now - lastDownlinkActiveMs_.load(std::memory_order_relaxed) > 220) {
                spkLevel_.store(0.0f, std::memory_order_relaxed);
            }
            if (now - lastDownlinkSentMs_.load(std::memory_order_relaxed) >= 350) {
                lastDownlinkSentMs_.store(now, std::memory_order_relaxed);
                uint16_t seq = wifiDownSeq_.fetch_add(1);
                uint8_t pkt[6] = {
                    TYPE_HEARTBEAT, 0, 0, 16,
                    static_cast<uint8_t>((seq >> 8) & 0xFF),
                    static_cast<uint8_t>(seq & 0xFF)
                };
                sendto(s, reinterpret_cast<const char*>(pkt), sizeof(pkt), 0,
                       reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
            }
        }
    }

    void setWifiError(const std::wstring& err) {
        std::lock_guard<std::mutex> lk(statusMtx_);
        wifiError_ = err;
    }

    void wifiUplinkLoop() {
        uint8_t rxBuf[2048];

        while (running_.load(std::memory_order_acquire)) {
            uint32_t bindSeq = wifiBindSeq_.load(std::memory_order_acquire);
            uint16_t desiredPort = UDP_UPLINK_PORT;
            std::string bindIp;
            {
                std::lock_guard<std::mutex> lk(cfgMtx_);
                desiredPort = wifiConfiguredUplinkPort_;
                bindIp = wifiBindIp_;
            }

            SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (s == INVALID_SOCKET) {
                int err = WSAGetLastError();
                activeWifiUplinkPort_.store(0, std::memory_order_release);
                wifiPortFallbackActive_.store(false, std::memory_order_release);
                setWifiError(L"Wi-Fi 上行 Socket 创建失败 (WSA " + std::to_wstring(err) + L")");
                sleepWifiCancellable(1000, bindSeq);
                continue;
            }
            DWORD to = 400;
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&to), sizeof(to));

            sockaddr_in bindAddr{};
            bindAddr.sin_family = AF_INET;
            bindAddr.sin_port = htons(desiredPort);
            if (!fillBindIpv4Addr(bindIp, bindAddr)) {
                closesocket(s);
                activeWifiUplinkPort_.store(0, std::memory_order_release);
                wifiPortFallbackActive_.store(false, std::memory_order_release);
                setWifiError(L"Wi-Fi 绑定网卡 IP 无效: " + utf8ToWide(bindIp));
                sleepWifiCancellable(1000, bindSeq);
                continue;
            }

            uint16_t actualPort = desiredPort;
            bool usedFallback = false;
            if (bind(s, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) != 0) {
                // Configured port is busy or unavailable: fall back to an OS-assigned ephemeral UDP port.
                bindAddr.sin_port = htons(0);
                if (bind(s, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) != 0) {
                    int err = WSAGetLastError();
                    closesocket(s);
                    activeWifiUplinkPort_.store(0, std::memory_order_release);
                    wifiPortFallbackActive_.store(false, std::memory_order_release);
                    setWifiError(L"Wi-Fi 端口绑定失败 (WSA " + std::to_wstring(err) + L")，请检查网卡或防火墙");
                    sleepWifiCancellable(1000, bindSeq);
                    continue;
                }
                sockaddr_in boundAddr{};
                int boundLen = sizeof(boundAddr);
                if (getsockname(s, reinterpret_cast<sockaddr*>(&boundAddr), &boundLen) == 0) {
                    actualPort = ntohs(boundAddr.sin_port);
                }
                usedFallback = (actualPort != desiredPort);
            }

            activeWifiUplinkPort_.store(actualPort, std::memory_order_release);
            wifiPortFallbackActive_.store(usedFallback, std::memory_order_release);
            setWifiError(L"");
            wifiUplinkSock_.store(s, std::memory_order_release);
            // Notify discovery loop immediately so NOMI_PC_HERE advertises the bound port
            wifiProbeSeq_.fetch_add(1, std::memory_order_acq_rel);

            SOCKET dlSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (dlSock != INVALID_SOCKET && !bindIp.empty()) {
                sockaddr_in dlBind{};
                dlBind.sin_family = AF_INET;
                dlBind.sin_port = htons(0);
                if (fillBindIpv4Addr(bindIp, dlBind)) {
                    bind(dlSock, reinterpret_cast<sockaddr*>(&dlBind), sizeof(dlBind));
                }
            }
            wifiDownlinkSock_.store(dlSock, std::memory_order_release);

            ULONGLONG lastRxMs = 0;

            while (running_.load(std::memory_order_acquire)
                   && wifiBindSeq_.load(std::memory_order_acquire) == bindSeq) {
                sockaddr_in from{};
                int fromLen = sizeof(from);
                int n = recvfrom(s, reinterpret_cast<char*>(rxBuf), sizeof(rxBuf), 0,
                                 reinterpret_cast<sockaddr*>(&from), &fromLen);

                ULONGLONG now = GetTickCount64();
                ModePref m = mode_.load();
                bool allowWifi = (m == ModePref::Wifi) || (m == ModePref::WifiMic)
                              || (m == ModePref::Auto && !usbConnected_.load());

                if (n < 6 || !allowWifi) {
                    if (wifiConnected_.load() && (!allowWifi || (now - lastRxMs > 6500))) {
                        disconnectWifi();
                    }
                    continue;
                }

                char ipBuf[64]{};
                inet_ntop(AF_INET, &from.sin_addr, ipBuf, sizeof(ipBuf));
                setWifiPeer(ipBuf);
                lastRxMs = now;

                uint8_t type = rxBuf[0];
                uint8_t flags = rxBuf[1];
                uint8_t batt = rxBuf[2];
                uint8_t srKhz = rxBuf[3];
                bool wantDuplex = (m != ModePref::WifiMic) && ((flags & FLAG_DUPLEX) != 0);

                if (!wifiConnected_.exchange(true)) {
                    audio_.clearMicBuffer();
                    if (wantDuplex) {
                        wifiDuplexActive_.store(true);
                        std::wstring lbId;
                        {
                            std::lock_guard<std::mutex> lk(cfgMtx_);
                            lbId = loopbackDeviceId_;
                        }
                        audio_.startLoopback(lbId, [this](const int16_t* pcm, size_t cnt, float rms) {
                            onLoopbackFrame(pcm, cnt, rms);
                        });
                    } else {
                        wifiDuplexActive_.store(false);
                        spkLevel_.store(0.0f);
                        sendWifiHeartbeat();
                        lastDownlinkSentMs_.store(now, std::memory_order_relaxed);
                    }
                } else if (wantDuplex != wifiDuplexActive_.load()) {
                    if (wantDuplex) {
                        wifiDuplexActive_.store(true);
                        std::wstring lbId;
                        {
                            std::lock_guard<std::mutex> lk(cfgMtx_);
                            lbId = loopbackDeviceId_;
                        }
                        audio_.startLoopback(lbId, [this](const int16_t* pcm, size_t cnt, float rms) {
                            onLoopbackFrame(pcm, cnt, rms);
                        });
                    } else {
                        wifiDuplexActive_.store(false);
                        audio_.stopLoopback();
                        spkLevel_.store(0.0f);
                    }
                }

                // In Wi-Fi no-speaker mode (loopback stopped), send lightweight 6-byte keepalive every 1.2s
                // so the watch's 6.5s peer watchdog stays alive with zero PC audio capture overhead.
                if (!wantDuplex && (now - lastDownlinkSentMs_.load(std::memory_order_relaxed)) >= 1200) {
                    lastDownlinkSentMs_.store(now, std::memory_order_relaxed);
                    sendWifiHeartbeat();
                }

                battery_.store(batt);
                muted_.store((flags & FLAG_MUTED) != 0);

                if (type == TYPE_MIC_AUDIO && n > 6) {
                    bool echoBlocked = wantDuplex
                                    && echoInterlock_.load(std::memory_order_relaxed)
                                    && ((now - lastDownlinkActiveMs_.load(std::memory_order_relaxed)) < 420);
                    if (echoBlocked) {
                        micLevel_.store(0.0f, std::memory_order_relaxed);
                    } else {
                        uint32_t sr = (srKhz > 0) ? (static_cast<uint32_t>(srKhz) * 1000u) : 16000u;
                        float lvl = 0.0f;
                        audio_.pushWatchMicPcm(
                            reinterpret_cast<const int16_t*>(rxBuf + 6),
                            static_cast<size_t>(n - 6) / 2,
                            sr,
                            true,
                            micGain_.load(std::memory_order_relaxed),
                            noiseGate_.load(std::memory_order_relaxed),
                            lvl);
                        micLevel_.store(lvl, std::memory_order_relaxed);
                    }
                } else if (type == TYPE_HEARTBEAT) {
                    micLevel_.store(0.0f, std::memory_order_relaxed);
                }
            }

            disconnectWifi();
            closeSocketAtomic(wifiDownlinkSock_);
            closeSocketAtomic(wifiUplinkSock_);
        }
    }

    bool isBtConnectCancelled(uint64_t expectedAddr, uint32_t expectedSeq, SOCKET expectedSock) const {
        if (!running_.load(std::memory_order_acquire)) return true;
        if (mode_.load(std::memory_order_acquire) != ModePref::Bluetooth) return true;
        if (btAddrAtomic_.load(std::memory_order_acquire) != expectedAddr) return true;
        if (btTargetSeq_.load(std::memory_order_acquire) != expectedSeq) return true;
        if (expectedSock != INVALID_SOCKET && btSock_.load(std::memory_order_acquire) != expectedSock) return true;
        return false;
    }

    void sleepBtCancellable(int totalMs, bool requireBtMode, uint64_t expectedAddr = 0, uint32_t expectedSeq = 0) const {
        constexpr int kSliceMs = 50;
        int remaining = totalMs;
        while (remaining > 0) {
            if (!running_.load(std::memory_order_acquire)) return;
            if (requireBtMode && mode_.load(std::memory_order_acquire) != ModePref::Bluetooth) return;
            if (expectedAddr != 0) {
                if (btAddrAtomic_.load(std::memory_order_acquire) != expectedAddr ||
                    btTargetSeq_.load(std::memory_order_acquire) != expectedSeq) {
                    return;
                }
            }
            int step = (remaining < kSliceMs) ? remaining : kSliceMs;
            Sleep(static_cast<DWORD>(step));
            remaining -= step;
        }
    }

    SOCKET connectBtRfcommCancellable(uint64_t addr, uint32_t targetSeq, int port, ULONGLONG timeoutMs) {
        constexpr ULONGLONG kSelectSliceMs = 100ULL;
        if (timeoutMs == 0 || isBtConnectCancelled(addr, targetSeq, INVALID_SOCKET)) {
            return INVALID_SOCKET;
        }

        closeSocketAtomic(btSock_);
        SOCKET s = socket(AF_BTH, SOCK_STREAM, BTHPROTO_RFCOMM);
        if (s == INVALID_SOCKET) {
            return INVALID_SOCKET;
        }

        // Publish before connect() so stop()/setMode()/setBluetoothTarget() can cancel immediately.
        btSock_.store(s, std::memory_order_release);
        if (isBtConnectCancelled(addr, targetSeq, s)) {
            closeSocketAtomic(btSock_);
            return INVALID_SOCKET;
        }

        u_long nonBlocking = 1;
        if (ioctlsocket(s, FIONBIO, &nonBlocking) != 0) {
            closeSocketAtomic(btSock_);
            return INVALID_SOCKET;
        }

        SOCKADDR_BTH sa{};
        sa.addressFamily = AF_BTH;
        sa.btAddr = addr;
        sa.port = static_cast<ULONG>(port);

        bool connected = false;
        int rc = connect(s, reinterpret_cast<sockaddr*>(&sa), sizeof(sa));
        if (rc == 0) {
            connected = true;
        } else {
            int err = WSAGetLastError();
            if (err == WSAEWOULDBLOCK || err == WSAEINPROGRESS) {
                const ULONGLONG deadline = GetTickCount64() + timeoutMs;
                while (!isBtConnectCancelled(addr, targetSeq, s)) {
                    const ULONGLONG now = GetTickCount64();
                    if (now >= deadline) break;
                    const ULONGLONG remMs = deadline - now;
                    const ULONGLONG sliceMs = (remMs < kSelectSliceMs) ? remMs : kSelectSliceMs;

                    fd_set wfds;
                    fd_set efds;
                    FD_ZERO(&wfds);
                    FD_ZERO(&efds);
                    FD_SET(s, &wfds);
                    FD_SET(s, &efds);

                    timeval tv{};
                    tv.tv_sec = static_cast<long>(sliceMs / 1000ULL);
                    tv.tv_usec = static_cast<long>((sliceMs % 1000ULL) * 1000ULL);

                    int sel = select(0, nullptr, &wfds, &efds, &tv);
                    if (isBtConnectCancelled(addr, targetSeq, s)) break;
                    if (sel < 0) break;
                    if (sel == 0) continue;

                    int soErr = 0;
                    int soLen = sizeof(soErr);
                    if (getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soErr), &soLen) == 0 &&
                        soErr == 0 &&
                        FD_ISSET(s, &wfds) &&
                        !FD_ISSET(s, &efds)) {
                        connected = true;
                    }
                    break;
                }
            }
        }

        if (!connected || isBtConnectCancelled(addr, targetSeq, s)) {
            closeSocketAtomic(btSock_);
            return INVALID_SOCKET;
        }

        u_long blocking = 0;
        if (ioctlsocket(s, FIONBIO, &blocking) != 0) {
            closeSocketAtomic(btSock_);
            return INVALID_SOCKET;
        }

        DWORD to = 2500;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&to), sizeof(to));

        if (isBtConnectCancelled(addr, targetSeq, s)) {
            closeSocketAtomic(btSock_);
            return INVALID_SOCKET;
        }

        return s;
    }

    /**
     * Native Bluetooth SPP RFCOMM stream using SDP lookup (~0.3s connect) with
     * non-blocking cancellable connect and bounded SDP-miss fallback.
     */
    void btStreamLoop() {
        constexpr ULONGLONG kPerChannelTimeoutMs = 1500ULL;
        constexpr ULONGLONG kFallbackBudgetMs = 4000ULL;
        constexpr int kFallbackMaxChannel = 12;

        FramedStreamParser parser;
        uint64_t lastTargetAddr = 0;
        uint32_t lastTargetSeq = 0;
        int consecutiveSdpMisses = 0;

        while (running_.load(std::memory_order_acquire)) {
            if (mode_.load(std::memory_order_acquire) != ModePref::Bluetooth) {
                sleepBtCancellable(200, false);
                continue;
            }

            uint64_t addr = 0;
            std::wstring mac;
            int cachedCh = 0;
            uint32_t targetSeq = 0;
            {
                std::lock_guard<std::mutex> lk(cfgMtx_);
                addr = btAddr_;
                mac = btMacStr_;
                cachedCh = btCachedChannel_;
                targetSeq = btTargetSeq_.load(std::memory_order_acquire);
            }
            if (addr == 0) {
                sleepBtCancellable(300, true);
                continue;
            }

            if (addr != lastTargetAddr || targetSeq != lastTargetSeq) {
                lastTargetAddr = addr;
                lastTargetSeq = targetSeq;
                consecutiveSdpMisses = 0;
            }

            // Step 1: Fast native Windows SDP query (~0.3s)
            int ch = resolveBluetoothSppChannel(mac);
            if (isBtConnectCancelled(addr, targetSeq, INVALID_SOCKET)) {
                continue;
            }

            SOCKET connectedSock = INVALID_SOCKET;
            int connectedPort = 0;

            if (ch > 0) {
                consecutiveSdpMisses = 0;
                connectedSock = connectBtRfcommCancellable(addr, targetSeq, ch, kPerChannelTimeoutMs);
                if (connectedSock != INVALID_SOCKET) {
                    connectedPort = ch;
                }
            } else {
                ++consecutiveSdpMisses;
                const ULONGLONG fallbackDeadline = GetTickCount64() + kFallbackBudgetMs;

                // Try the cached working channel first on SDP miss.
                if (cachedCh > 0 && !isBtConnectCancelled(addr, targetSeq, INVALID_SOCKET)) {
                    const ULONGLONG now = GetTickCount64();
                    if (now < fallbackDeadline) {
                        const ULONGLONG remMs = fallbackDeadline - now;
                        const ULONGLONG chTimeout = (remMs < kPerChannelTimeoutMs) ? remMs : kPerChannelTimeoutMs;
                        connectedSock = connectBtRfcommCancellable(addr, targetSeq, cachedCh, chTimeout);
                        if (connectedSock != INVALID_SOCKET) {
                            connectedPort = cachedCh;
                        }
                    }
                }

                // Only run a bounded 1..12 fallback probe on the initial SDP miss;
                // skip repeated scans while the watch stays unreachable.
                if (connectedSock == INVALID_SOCKET && consecutiveSdpMisses == 1) {
                    for (int port = 1; port <= kFallbackMaxChannel; ++port) {
                        if (port == cachedCh) continue;
                        if (isBtConnectCancelled(addr, targetSeq, INVALID_SOCKET)) break;
                        const ULONGLONG now = GetTickCount64();
                        if (now >= fallbackDeadline) break;
                        const ULONGLONG remMs = fallbackDeadline - now;
                        const ULONGLONG chTimeout = (remMs < kPerChannelTimeoutMs) ? remMs : kPerChannelTimeoutMs;
                        connectedSock = connectBtRfcommCancellable(addr, targetSeq, port, chTimeout);
                        if (connectedSock != INVALID_SOCKET) {
                            connectedPort = port;
                            break;
                        }
                    }
                }
            }

            if (connectedSock == INVALID_SOCKET) {
                int backoffMs = 1500;
                if (ch == 0) {
                    if (consecutiveSdpMisses <= 1) backoffMs = 2000;
                    else if (consecutiveSdpMisses == 2) backoffMs = 3500;
                    else backoffMs = 5000;
                }
                sleepBtCancellable(backoffMs, true, addr, targetSeq);
                continue;
            }

            consecutiveSdpMisses = 0;
            if (connectedPort > 0) {
                std::lock_guard<std::mutex> lk(cfgMtx_);
                if (btAddr_ == addr) {
                    btCachedChannel_ = connectedPort;
                }
            }

            parser.reset();
            btConnected_.store(true);
            audio_.clearMicBuffer();

            FramedStreamParser::Packet pkt;
            while (running_.load(std::memory_order_acquire) &&
                   mode_.load(std::memory_order_acquire) == ModePref::Bluetooth &&
                   btSock_.load(std::memory_order_acquire) == connectedSock) {
                if (!parser.nextPacket(connectedSock, pkt)) break;
                battery_.store(pkt.battery);
                muted_.store((pkt.flags & FLAG_MUTED) != 0);

                if (pkt.type == TYPE_MIC_AUDIO && pkt.payloadLen >= 2) {
                    uint32_t sr = (pkt.srKhz > 0) ? (static_cast<uint32_t>(pkt.srKhz) * 1000u) : 16000u;
                    float lvl = 0.0f;
                    audio_.pushWatchMicPcm(
                        reinterpret_cast<const int16_t*>(pkt.payload),
                        pkt.payloadLen / 2,
                        sr,
                        true,
                        micGain_.load(std::memory_order_relaxed),
                        noiseGate_.load(std::memory_order_relaxed),
                        lvl);
                    micLevel_.store(lvl, std::memory_order_relaxed);
                } else if (pkt.type == TYPE_HEARTBEAT) {
                    micLevel_.store(0.0f, std::memory_order_relaxed);
                }
            }

            closeSocketAtomic(btSock_);
            btConnected_.store(false);
            micLevel_.store(0.0f);
            audio_.clearMicBuffer();
            sleepBtCancellable(500, true, addr, targetSeq);
        }
    }

    WasapiAudioSystem audio_;

    std::atomic<bool> running_{false};
    std::atomic<ModePref> mode_{ModePref::Auto};
    std::atomic<ULONGLONG> lastAdbStartAttemptMs_{0};
    std::atomic<ULONGLONG> lastAdbRecoveryMs_{0};
    std::atomic<ULONGLONG> offlineSinceMs_{0};
    std::atomic<ULONGLONG> ghostUsbSinceMs_{0};
    std::atomic<int> adbRecoveryAttempts_{0};
    std::atomic<bool> hasOfflineUsb_{false};
    std::atomic<bool> hasUnauthorizedUsb_{false};
    std::atomic<bool> forceAdbRestartRequested_{false};
    std::atomic<bool> adbRestarting_{false};
    std::atomic<bool> adbReachable_{false};
    std::atomic<uint32_t> usbKick_{0};

    std::atomic<bool> usbConnected_{false};
    std::atomic<bool> wifiConnected_{false};
    std::atomic<bool> wifiDuplexActive_{false};
    std::atomic<bool> btConnected_{false};
    std::atomic<bool> vbCableFound_{false};

    std::atomic<int> battery_{-1};
    std::atomic<bool> muted_{false};
    std::atomic<float> micLevel_{0.0f};
    std::atomic<float> spkLevel_{0.0f};
    std::atomic<float> micGain_{1.0f};
    std::atomic<bool> noiseGate_{false};
    std::atomic<bool> echoInterlock_{true};

    std::atomic<uint16_t> wifiDownSeq_{0};
    std::atomic<uint16_t> activeWifiUplinkPort_{UDP_UPLINK_PORT};
    std::atomic<bool> wifiPortFallbackActive_{false};
    std::atomic<uint32_t> wifiBindSeq_{0};
    std::atomic<uint32_t> wifiProbeSeq_{0};
    std::atomic<ULONGLONG> lastDownlinkActiveMs_{0};
    std::atomic<ULONGLONG> lastDownlinkSentMs_{0};
    std::mutex ctrlWriteMtx_;

    std::atomic<SOCKET> adbTrackSock_{INVALID_SOCKET};
    std::atomic<SOCKET> usbStreamSock_{INVALID_SOCKET};
    std::atomic<SOCKET> wifiDiscSock_{INVALID_SOCKET};
    std::atomic<SOCKET> wifiUplinkSock_{INVALID_SOCKET};
    std::atomic<SOCKET> wifiDownlinkSock_{INVALID_SOCKET};
    std::atomic<SOCKET> btSock_{INVALID_SOCKET};
    std::atomic<uint64_t> btAddrAtomic_{0};
    std::atomic<uint32_t> btTargetSeq_{0};

    std::mutex cfgMtx_;
    std::wstring loopbackDeviceId_;
    uint64_t btAddr_ = 0;
    std::wstring btMacStr_;
    int btCachedChannel_ = 0;
    std::string wifiManualIp_;
    uint16_t wifiConfiguredUplinkPort_ = UDP_UPLINK_PORT;
    std::string wifiBindIp_;

    std::mutex statusMtx_;
    std::vector<std::string> usbSerials_;
    std::string activeUsbSerial_;
    std::string lastGoodWatchSerial_;
    std::wstring usbDiagState_;
    std::wstring wifiError_;
    std::string wifiPeerIp_;
    std::string lastWatchIp_;

    std::thread adbTrackerThread_;
    std::thread adbWatchdogThread_;
    std::thread usbStreamThread_;
    std::thread wifiDiscThread_;
    std::thread wifiUplinkThread_;
    std::thread btThread_;
};

} // namespace nomi
