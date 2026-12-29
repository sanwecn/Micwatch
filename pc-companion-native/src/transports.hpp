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
#include <knownfolders.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <numeric>
#include <string>
#include <thread>
#include <vector>

#include "diagnostics.hpp"
#include "idle_wait_policy.hpp"
#include "monitor_logic.hpp"
#include "protocol.hpp"
#include "setup_logic.hpp"
#include "ui_layout.hpp"
#include "wasapi_audio.hpp"

namespace nomi {

// {00001101-0000-1000-8000-00805F9B34FB} - Standard Bluetooth Serial Port Profile UUID
static const GUID kSppServiceUuid = {0x00001101, 0x0000, 0x1000, {0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB}};

// {F72FE0D4-CBCB-407D-8814-9ED673D0DD6B} - Standard Android WinUSB ADB Device Interface GUID
static const GUID kAdbWinUsbInterfaceGuid = {
    0xF72FE0D4, 0xCBCB, 0x407D, {0x88, 0x14, 0x9E, 0xD6, 0x73, 0xD0, 0xDD, 0x6B}};

inline std::vector<std::wstring> listPresentAdbUsbDevicePaths() {
    std::vector<std::wstring> paths;
    HDEVINFO hDevInfo =
        SetupDiGetClassDevsW(&kAdbWinUsbInterfaceGuid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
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
            HANDLE hDev = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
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
                                if (pi.PipeId & 0x80)
                                    bulkIn.push_back(pi.PipeId);
                                else
                                    bulkOut.push_back(pi.PipeId);
                            }
                        }
                    }
                }
                if (bulkIn.empty()) bulkIn.push_back(0x81);
                if (bulkOut.empty()) bulkOut.push_back(0x01);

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
                                    BOOL ok =
                                        pReadPipe(hUsb, ep, trash.data(), static_cast<ULONG>(trash.size()), &rd, &ov);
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

                        drainIn(64, 150);

                        if (pWritePipe && !bulkOut.empty()) {
                            uint8_t payload[7] = {'h', 'o', 's', 't', ':', ':', '\0'};
                            uint32_t sum = std::accumulate(std::begin(payload), std::end(payload), 0u);
                            const uint32_t hdrWords[6] = {0x4E584E43u, 0x01000000u,
                                                          0x00040000u, static_cast<uint32_t>(sizeof(payload)),
                                                          sum,         0x4E584E43u ^ 0xFFFFFFFFu};
                            uint8_t hdrBytes[24];
                            std::memcpy(hdrBytes, hdrWords, 24);
                            if (writeOut(bulkOut[0], hdrBytes, 24)) {
                                writeOut(bulkOut[0], payload, sizeof(payload));
                                drainIn(24, 220);
                            }
                        }

                        CloseHandle(hEv);
                    }
                }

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

inline std::wstring getKnownFolderPath(REFKNOWNFOLDERID folderId) {
    PWSTR rawPath = nullptr;
    HRESULT hr = SHGetKnownFolderPath(folderId, 0, nullptr, &rawPath);
    std::wstring path;
    if (SUCCEEDED(hr) && rawPath != nullptr) {
        path = rawPath;
    }
    CoTaskMemFree(rawPath);
    return path;
}

inline std::wstring getConfigDir() {
    std::wstring appData = getKnownFolderPath(FOLDERID_RoamingAppData);
    if (!appData.empty()) {
        std::wstring dir = appData + L"\\NomiWatchMic";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir;
    }
    return L".";
}

inline std::string loadLastWatchIp() {
    std::wstring path = getConfigDir() + L"\\last_ip.txt";
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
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

    void reset() {
        head_ = 0;
        tail_ = 0;
    }

    struct Packet {
        uint8_t type = 0;
        uint8_t flags = 0;
        uint8_t battery = 0;
        uint8_t srKhz = 0;
        uint16_t payloadLen = 0;
        const uint8_t* payload = nullptr;
    };

    bool nextPacket(SOCKET s, Packet& out) {
        while (true) {
            size_t avail = tail_ - head_;
            if (avail >= 8) {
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
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\BTHPORT\\Parameters\\Devices", 0,
                      KEY_READ, &hRoot) != ERROR_SUCCESS) {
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
            if (c >= L'0' && c <= L'9')
                nib = c - L'0';
            else if (c >= L'a' && c <= L'f')
                nib = 10 + (c - L'a');
            else if (c >= L'A' && c <= L'F')
                nib = 10 + (c - L'A');
            else {
                validHex = false;
                break;
            }
            addr = (addr << 4) | nib;
        }
        if (!validHex) continue;

        wchar_t macBuf[32];
        swprintf_s(macBuf, L"%02X:%02X:%02X:%02X:%02X:%02X", static_cast<unsigned>((addr >> 40) & 0xFF),
                   static_cast<unsigned>((addr >> 32) & 0xFF), static_cast<unsigned>((addr >> 24) & 0xFF),
                   static_cast<unsigned>((addr >> 16) & 0xFF), static_cast<unsigned>((addr >> 8) & 0xFF),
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
    DWORD ret =
        GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                             nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &bufLen);
    if (ret == ERROR_BUFFER_OVERFLOW && bufLen > 0) {
        buf.resize(bufLen);
        ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                   nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &bufLen);
    }
    if (ret != NO_ERROR) {
        return out;
    }

    auto* addrs = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
    for (auto* aa = addrs; aa != nullptr; aa = aa->Next) {
        if (aa->OperStatus != IfOperStatusUp) continue;
        if (aa->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        std::wstring name =
            (aa->FriendlyName && aa->FriendlyName[0] != L'\0') ? std::wstring(aa->FriendlyName) : L"Network Adapter";
        for (auto* ua = aa->FirstUnicastAddress; ua != nullptr; ua = ua->Next) {
            if (!ua->Address.lpSockaddr || ua->Address.lpSockaddr->sa_family != AF_INET) continue;
            auto* sin = reinterpret_cast<sockaddr_in*>(ua->Address.lpSockaddr);
            char ipBuf[INET_ADDRSTRLEN]{};
            if (!inet_ntop(AF_INET, &sin->sin_addr, ipBuf, sizeof(ipBuf))) continue;
            if (std::strncmp(ipBuf, "127.", 4) == 0 || std::strcmp(ipBuf, "0.0.0.0") == 0) continue;
            std::wstring ipW = utf8ToWide(ipBuf);
            bool dup =
                std::any_of(out.begin(), out.end(), [&](const NetAdapterInfo& existing) { return existing.ip == ipW; });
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
 * Main native 4-mode audio & transport engine.
 */
class NomiEngine {
public:
    NomiEngine() {
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
        wifiDiscWakeEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        wifiUplinkWakeEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        lastWatchIp_ = loadLastWatchIp();
        audio_.setDiagnostics(&diag_);
    }

    ~NomiEngine() {
        setNotificationWindow(nullptr, 0, 0);
        stop();
        if (wifiDiscWakeEvent_) {
            CloseHandle(wifiDiscWakeEvent_);
            wifiDiscWakeEvent_ = nullptr;
        }
        if (wifiUplinkWakeEvent_) {
            CloseHandle(wifiUplinkWakeEvent_);
            wifiUplinkWakeEvent_ = nullptr;
        }
        WSACleanup();
    }

    void setNotificationWindow(HWND hwnd, UINT stateChangedMsg, UINT audioDevicesChangedMsg) {
        stateChangedMsg_.store(stateChangedMsg, std::memory_order_release);
        notifyHwnd_.store(hwnd, std::memory_order_release);
        audio_.setNotificationWindow(hwnd, audioDevicesChangedMsg);
    }

    void refreshDevices(std::vector<AudioDeviceInfo>& outputs, std::vector<AudioDeviceInfo>& loopbacks,
                        std::vector<BtDeviceInfo>& btDevices) {
        bool vbCableFound = false;
        audio_.enumerateDevices(outputs, loopbacks, vbCableFound);
        btDevices = listPairedBluetoothDevices();
        if (vbCableFound_.exchange(vbCableFound) != vbCableFound) {
            notifyStateChanged();
        }
    }

    bool isVbCableFound() const { return vbCableFound_.load(); }

    void start(const std::wstring& outputDeviceId, const std::wstring& loopbackDeviceId) {
        stop();
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            loopbackDeviceId_ = loopbackDeviceId;
        }
        localMonitorEnabled_.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lbLk(wifiLoopbackMtx_);
            wifiLoopbackRunning_ = false;
        }
        audio_.setMonitorDevice(loopbackDeviceId);
        audio_.start(outputDeviceId);
        // Zero overhead in USB/BT: WASAPI Loopback is only started while Wi-Fi necklace mode is connected!
        hasUsbSerials_.store(false, std::memory_order_release);
        usbHardwareScanRequested_.store(true, std::memory_order_release);
        if (wifiDiscWakeEvent_) ResetEvent(wifiDiscWakeEvent_);
        if (wifiUplinkWakeEvent_) ResetEvent(wifiUplinkWakeEvent_);
        running_.store(true, std::memory_order_release);

        adbTrackerThread_ = std::thread(&NomiEngine::adbTrackerLoop, this);
        adbWatchdogThread_ = std::thread(&NomiEngine::adbWatchdogLoop, this);
        usbStreamThread_ = std::thread(&NomiEngine::usbStreamLoop, this);
        wifiDiscThread_ = std::thread(&NomiEngine::wifiDiscoveryLoop, this);
        wifiUplinkThread_ = std::thread(&NomiEngine::wifiUplinkLoop, this);
        btThread_ = std::thread(&NomiEngine::btStreamLoop, this);
    }

    void stop() {
        usbExpectedDisconnect_.store(true, std::memory_order_release);
        btExpectedDisconnect_.store(true, std::memory_order_release);
        running_.store(false, std::memory_order_release);
        closeSocketAtomic(adbTrackSock_);
        closeSocketAtomic(usbStreamSock_);
        closeSocketAtomic(wifiDiscSock_);
        closeSocketAtomic(wifiUplinkSock_);
        closeSocketAtomic(wifiDownlinkSock_);
        closeSocketAtomic(btSock_);

        notifyAdbTracker();
        notifyAdbWatchdog(false);
        notifyUsbWake();
        notifyWifiWake();
        notifyBtWake();

        if (adbTrackerThread_.joinable()) adbTrackerThread_.join();
        if (adbWatchdogThread_.joinable()) adbWatchdogThread_.join();
        if (usbStreamThread_.joinable()) usbStreamThread_.join();
        if (wifiDiscThread_.joinable()) wifiDiscThread_.join();
        if (wifiUplinkThread_.joinable()) wifiUplinkThread_.join();
        if (btThread_.joinable()) btThread_.join();

        localMonitorEnabled_.store(false, std::memory_order_release);
        audio_.stop();
        {
            std::lock_guard<std::mutex> lbLk(wifiLoopbackMtx_);
            wifiLoopbackRunning_ = false;
        }
    }

    void setMode(ModePref mode) {
        mode_.store(mode, std::memory_order_release);
        // Kick active sockets that shouldn't stay open in the new mode
        if (mode == ModePref::Wifi || mode == ModePref::WifiMic || mode == ModePref::Bluetooth) {
            usbExpectedDisconnect_.store(true, std::memory_order_release);
            closeSocketAtomic(usbStreamSock_);
        }
        if (mode != ModePref::Bluetooth) {
            btExpectedDisconnect_.store(true, std::memory_order_release);
            closeSocketAtomic(btSock_);
        }
        if (mode == ModePref::Usb || mode == ModePref::Bluetooth) {
            disconnectWifi(true);
        } else if (mode == ModePref::WifiMic && wifiConnected_.load()) {
            // Immediately stop PC speaker loopback when switching to Wi-Fi no-speaker mode
            if (wifiDuplexActive_.exchange(false)) {
                {
                    std::lock_guard<std::mutex> lbLk(wifiLoopbackMtx_);
                    syncWifiLoopbackLocked();
                }
                spkLevel_.store(0.0f);
                notifyStateChanged();
            }
        }
        if (isUsbAllowed(mode)) {
            usbKick_.fetch_add(1, std::memory_order_acq_rel);
            if (!adbReachable_.load() && !adbMissing_.load()) {
                closeSocketAtomic(adbTrackSock_);
                notifyAdbTracker();
            }
        }
        notifyUsbWake();
        notifyAdbWatchdog(isUsbAllowed(mode));
        notifyWifiWake();
        notifyBtWake();
    }

    void reconnectUsb() {
        lastAdbStartAttemptMs_.store(0);
        lastAdbRecoveryMs_.store(0);
        offlineSinceMs_.store(0);
        ghostUsbSinceMs_.store(0);
        adbRecoveryAttempts_.store(0);
        adbMissing_.store(false);
        adbRetryRequested_.store(true);
        if (!usbConnected_.load()) {
            forceAdbRestartRequested_.store(true);
        }
        usbKick_.fetch_add(1, std::memory_order_acq_rel);
        usbExpectedDisconnect_.store(true, std::memory_order_release);
        closeSocketAtomic(usbStreamSock_);
        closeSocketAtomic(adbTrackSock_);
        notifyAdbTracker();
        notifyUsbWake();
        notifyAdbWatchdog(true);
    }

    void refreshUsbIfDisconnected() {
        if (usbConnected_.load()) {
            return;
        }
        reconnectUsb();
    }

    void onSystemUsbOrPowerEvent() {
        // Called from WM_DEVICECHANGE / WM_POWERBROADCAST (non-blocking!).
        // SetupDiGetClassDevsW hardware scan is offloaded onto adbWatchdogLoop.
        usbKick_.fetch_add(1, std::memory_order_acq_rel);
        if (!usbConnected_.load(std::memory_order_acquire)) {
            lastAdbRecoveryMs_.store(0, std::memory_order_release);
            if (ghostUsbSinceMs_.load(std::memory_order_acquire) > 0) {
                ghostUsbSinceMs_.store(1, std::memory_order_release);
            }
        }
        notifyUsbWake();
        notifyAdbWatchdog(true);
    }

    void setOutputDevice(const std::wstring& devId) { audio_.setOutputDevice(devId); }

    void setLoopbackDevice(const std::wstring& devId) {
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            loopbackDeviceId_ = devId;
        }
        audio_.setLoopbackDevice(devId);
        audio_.setMonitorDevice(devId);
    }

    void setLocalMonitor(bool enabled) {
        std::wstring lbId;
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            lbId = loopbackDeviceId_;
        }
        setLocalMonitor(enabled, lbId);
    }

    void setLocalMonitor(bool enabled, const std::wstring& monitorDeviceId) {
        std::lock_guard<std::mutex> opLk(monitorOpMtx_);
        if (!enabled) {
            if (!localMonitorEnabled_.load(std::memory_order_acquire) && !audio_.isMonitorRunning()) {
                return;
            }
            // Stop local speaker playback first before resuming Wi-Fi duplex loopback
            audio_.stopMonitor();
            localMonitorEnabled_.store(false, std::memory_order_release);
            {
                std::lock_guard<std::mutex> lbLk(wifiLoopbackMtx_);
                syncWifiLoopbackLocked();
            }
            notifyStateChanged();
            return;
        }

        // Pause Wi-Fi duplex loopback first to prevent acoustic feedback loops
        localMonitorEnabled_.store(true, std::memory_order_release);
        bool sendKeepaliveNow = false;
        {
            std::lock_guard<std::mutex> lbLk(wifiLoopbackMtx_);
            syncWifiLoopbackLocked();
            sendKeepaliveNow = wifiConnected_.load(std::memory_order_acquire);
        }
        if (sendKeepaliveNow) {
            sendWifiHeartbeat();
            lastDownlinkSentMs_.store(GetTickCount64(), std::memory_order_relaxed);
        }
        audio_.startMonitor(monitorDeviceId);
        notifyStateChanged();
    }

    bool isLocalMonitorEnabled() const { return localMonitorEnabled_.load(std::memory_order_acquire); }

    void setBluetoothTarget(uint64_t btAddr, const std::wstring& macStr) {
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            btAddr_ = btAddr;
            btMacStr_ = macStr;
            btCachedChannel_ = 0;
            btAddrAtomic_.store(btAddr, std::memory_order_release);
            btTargetSeq_.fetch_add(1, std::memory_order_acq_rel);
        }
        btExpectedDisconnect_.store(true, std::memory_order_release);
        closeSocketAtomic(btSock_);
        notifyBtWake();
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
            disconnectWifi(true);
            closeSocketAtomic(wifiDiscSock_);
            closeSocketAtomic(wifiUplinkSock_);
            closeSocketAtomic(wifiDownlinkSock_);
            notifyWifiWake();
        } else if (manualChanged) {
            wifiProbeSeq_.fetch_add(1, std::memory_order_acq_rel);
            if (!manualIp.empty() && wifiConnected_.load()) {
                std::string curPeer;
                {
                    std::lock_guard<std::mutex> lk(statusMtx_);
                    curPeer = wifiPeerIp_;
                }
                if (!curPeer.empty() && curPeer != manualIp) {
                    disconnectWifi(true);
                }
            }
            notifyWifiWake();
        }
    }

    void setMicGain(float g) { micGain_.store(std::clamp(g, 0.2f, 4.0f)); }
    void setSpeakerGain(float g) { audio_.speakerGain.store(std::clamp(g, 0.1f, 2.5f)); }
    void setNoiseGate(bool en) { noiseGate_.store(en); }
    void setEchoInterlock(bool en) { echoInterlock_.store(en); }
    void setBufferPreset(BufferPreset preset) { audio_.setBufferPreset(preset); }

    bool sendStreamPacket(SOCKET s, uint8_t type, uint8_t flags, uint8_t byte4, uint8_t srKhz) {
        if (s == INVALID_SOCKET) return false;
        std::lock_guard<std::mutex> lk(ctrlWriteMtx_);
        uint8_t pkt[8] = {MAGIC_0, MAGIC_1, type, flags, byte4, srKhz, 0, 0};
        return sendAll(s, pkt, sizeof(pkt));
    }

    bool toggleWatchMute() {
        bool nextMuted = !muted_.load();
        uint8_t flags = nextMuted ? FLAG_MUTED : 0;
        bool sent = false;

        SOCKET sUsb = usbStreamSock_.load();
        if (usbConnected_.load() && sUsb != INVALID_SOCKET) {
            sent = sendStreamPacket(sUsb, TYPE_CTRL, flags, 0, 48);
        } else {
            SOCKET sBt = btSock_.load();
            if (btConnected_.load() && sBt != INVALID_SOCKET) {
                sent = sendStreamPacket(sBt, TYPE_CTRL, flags, 0, 16);
            } else if (wifiConnected_.load()) {
                sent = sendWifiControl(flags);
            }
        }

        if (!sent) {
            return false;
        }
        if (nextMuted) {
            audio_.setTelemetrySuppressed(true);
        }
        if (muted_.exchange(nextMuted) != nextMuted) {
            notifyStateChanged();
        }
        return true;
    }

    EngineStatus getStatus() {
        EngineStatus st;
        st.vbcableFound = vbCableFound_.load();
        st.adbReachable = adbReachable_.load();
        st.adbMissing = adbMissing_.load();
        st.usbHardwarePresent = usbHardwarePresent_.load();
        st.outputPaused = audio_.isOutputPaused();
        st.localMonitorActive = localMonitorEnabled_.load(std::memory_order_acquire);
        st.localMonitorSuppressed = audio_.isMonitorSuppressed();
        st.battery = battery_.load();
        st.muted = muted_.load();
        st.micLevel = micLevel_.load();
        st.spkLevel = spkLevel_.load();
        st.bufferMs = audio_.getBufferMs();
        st.bufferPreset = audio_.getBufferPreset();
        DropoutStats dropStats = audio_.sampleDropoutStats(GetTickCount64());
        st.overflowDrops = dropStats.overflowDrops;
        st.underruns = dropStats.underruns;
        st.dropouts = dropStats.total();
        st.wifiUplinkPort = activeWifiUplinkPort_.load(std::memory_order_acquire);
        st.lastDisconnectExpected = lastDisconnectExpected_.load(std::memory_order_acquire);

        StatusCopyInput in;
        in.usbConnected = usbConnected_.load();
        in.wifiConnected = wifiConnected_.load();
        in.wifiDuplexActive = wifiDuplexActive_.load();
        in.btConnected = btConnected_.load();
        in.mode = mode_.load();
        in.adbReachable = st.adbReachable;
        in.adbMissing = st.adbMissing;
        in.usbHardwarePresent = st.usbHardwarePresent;
        in.wifiPortFallbackActive = wifiPortFallbackActive_.load(std::memory_order_acquire);
        in.wifiUplinkPort = st.wifiUplinkPort;

        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            in.hasUsbDevice = !usbSerials_.empty();
            if (!usbSerials_.empty()) {
                in.firstUsbSerial = utf8ToWide(usbSerials_[0]);
            }
            if (!activeUsbSerial_.empty()) {
                in.activeUsbSerial = utf8ToWide(activeUsbSerial_);
            }
            in.usbDiagState = usbDiagState_;
            if (!wifiPeerIp_.empty()) {
                in.wifiPeerIp = utf8ToWide(wifiPeerIp_);
            }
            st.wifiError = wifiError_;
            in.wifiError = wifiError_;
        }
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            in.btMacStr = btMacStr_;
            if (!wifiManualIp_.empty()) {
                in.wifiManualIp = utf8ToWide(wifiManualIp_);
            }
        }

        populatePlainStatusCopy(in, st);
        diag_.getActiveError(st.errorCode, st.errorSummary);
        return st;
    }

    std::vector<DiagEvent> getDiagnosticEvents() const { return diag_.snapshot(); }

private:
    void notifyStateChanged() const {
        HWND hwnd = notifyHwnd_.load(std::memory_order_acquire);
        UINT msg = stateChangedMsg_.load(std::memory_order_acquire);
        if (hwnd && msg != 0) {
            PostMessageW(hwnd, msg, 0, 0);
        }
    }

    bool isAnyTransportConnected() const {
        return usbConnected_.load() || wifiConnected_.load() || btConnected_.load();
    }

    void resetTelemetryIfDisconnected() {
        if (!isAnyTransportConnected()) {
            muted_.store(false);
            battery_.store(-1);
        }
    }

    static void closeSocketAtomic(std::atomic<SOCKET>& s) {
        SOCKET cur = s.exchange(INVALID_SOCKET);
        if (cur != INVALID_SOCKET) {
            shutdown(cur, SD_BOTH);
            closesocket(cur);
        }
    }

    static SOCKET connectLoopbackPort(uint16_t port, int timeoutMs = 500) {
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) return INVALID_SOCKET;
        int flag = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&flag), sizeof(flag));

        u_long nonBlocking = 1;
        bool useNonBlocking = (ioctlsocket(s, FIONBIO, &nonBlocking) == 0);

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

        bool connected = false;
        int rc = connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        if (rc == 0) {
            connected = true;
        } else if (useNonBlocking) {
            int err = WSAGetLastError();
            if (err == WSAEWOULDBLOCK || err == WSAEINPROGRESS) {
                fd_set wfds;
                fd_set efds;
                FD_ZERO(&wfds);
                FD_ZERO(&efds);
                FD_SET(s, &wfds);
                FD_SET(s, &efds);

                timeval tv{};
                int boundedMs = (timeoutMs > 0) ? timeoutMs : 500;
                tv.tv_sec = boundedMs / 1000;
                tv.tv_usec = (boundedMs % 1000) * 1000;

                int sel = select(0, nullptr, &wfds, &efds, &tv);
                if (sel > 0 && FD_ISSET(s, &wfds) && !FD_ISSET(s, &efds)) {
                    int soErr = 0;
                    int soLen = sizeof(soErr);
                    if (getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soErr), &soLen) == 0 &&
                        soErr == 0) {
                        connected = true;
                    }
                }
            }
        }

        if (!connected) {
            closesocket(s);
            return INVALID_SOCKET;
        }

        if (useNonBlocking) {
            u_long blocking = 0;
            ioctlsocket(s, FIONBIO, &blocking);
        }

        DWORD to = static_cast<DWORD>(timeoutMs);
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&to), sizeof(to));
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&to), sizeof(to));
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
        adbRestarting_.store(false, std::memory_order_release);
        usbKick_.fetch_add(1, std::memory_order_acq_rel);
        notifyAdbTracker();
        notifyUsbWake();
    }

    static bool isPhysicalUsbSerial(const std::string& serial) {
        if (serial.empty()) return false;
        if (serial.find(':') != std::string::npos) return false;
        if (serial.find("._tcp") != std::string::npos) return false;
        return true;
    }

    void notifyBtWake() {
        { std::lock_guard<std::mutex> lk(btWakeMtx_); }
        btWakeCv_.notify_all();
    }

    void notifyUsbWake() {
        { std::lock_guard<std::mutex> lk(usbWakeMtx_); }
        usbWakeCv_.notify_all();
    }

    void notifyAdbTracker() {
        { std::lock_guard<std::mutex> lk(adbTrackerMtx_); }
        adbTrackerCv_.notify_all();
    }

    void notifyAdbWatchdog(bool requestHardwareScan) {
        if (requestHardwareScan) {
            usbHardwareScanRequested_.store(true, std::memory_order_release);
        }
        {
            std::lock_guard<std::mutex> lk(adbWatchdogMtx_);
            adbWatchdogSeq_.fetch_add(1, std::memory_order_acq_rel);
        }
        adbWatchdogCv_.notify_all();
    }

    void notifyWifiDiscWake() const {
        if (wifiDiscWakeEvent_) SetEvent(wifiDiscWakeEvent_);
    }

    void notifyWifiUplinkWake() const {
        if (wifiUplinkWakeEvent_) SetEvent(wifiUplinkWakeEvent_);
    }

    void notifyWifiWake() const {
        notifyWifiDiscWake();
        notifyWifiUplinkWake();
    }

    void sleepUsbBackoff(int totalMs, uint32_t observedKick) {
        if (totalMs <= 0) return;
        std::unique_lock<std::mutex> lk(usbWakeMtx_);
        usbWakeCv_.wait_for(lk, std::chrono::milliseconds(totalMs), [&]() {
            return !running_.load(std::memory_order_acquire) ||
                   usbKick_.load(std::memory_order_acquire) != observedKick;
        });
    }

    void waitUsbStreamReady() {
        std::unique_lock<std::mutex> lk(usbWakeMtx_);
        usbWakeCv_.wait(lk, [&]() {
            if (!running_.load(std::memory_order_acquire)) return true;
            return isUsbAllowed(mode_.load(std::memory_order_acquire)) &&
                   hasUsbSerials_.load(std::memory_order_acquire);
        });
    }

    bool waitAdbWatchdog(uint32_t observedSeq, uint32_t waitMs) {
        auto wakePred = [&]() {
            return !running_.load(std::memory_order_acquire) ||
                   adbWatchdogSeq_.load(std::memory_order_acquire) != observedSeq ||
                   forceAdbRestartRequested_.load(std::memory_order_acquire);
        };
        std::unique_lock<std::mutex> lk(adbWatchdogMtx_);
        if (waitMs == kInfiniteWaitMs) {
            adbWatchdogCv_.wait(lk, wakePred);
            return true;
        }
        return adbWatchdogCv_.wait_for(lk, std::chrono::milliseconds(waitMs), wakePred);
    }

    static std::wstring findAdbExecutable() {
        std::vector<std::wstring> candidates;
        wchar_t exePath[MAX_PATH]{};
        if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
            std::wstring dir(exePath);
            size_t slash = dir.find_last_of(L"\\/");
            if (slash != std::wstring::npos) {
                dir.resize(slash);
                candidates.push_back(dir + L"\\adb.exe");
                candidates.push_back(dir + L"\\..\\..\\tools\\android-sdk\\platform-tools\\adb.exe");
                candidates.push_back(dir + L"\\..\\tools\\android-sdk\\platform-tools\\adb.exe");
            }
        }
        std::wstring lad = getKnownFolderPath(FOLDERID_LocalAppData);
        if (!lad.empty()) {
            candidates.push_back(lad + L"\\Android\\Sdk\\platform-tools\\adb.exe");
            WIN32_FIND_DATAW fd{};
            std::wstring wingetGlob = lad + L"\\Microsoft\\WinGet\\Packages\\Google.PlatformTools*";
            HANDLE hFind = FindFirstFileW(wingetGlob.c_str(), &fd);
            if (hFind != INVALID_HANDLE_VALUE) {
                do {
                    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                        candidates.push_back(lad + L"\\Microsoft\\WinGet\\Packages\\" + fd.cFileName +
                                             L"\\platform-tools\\adb.exe");
                    }
                } while (FindNextFileW(hFind, &fd));
                FindClose(hFind);
            }
        }
        candidates.push_back(L"C:\\platform-tools\\adb.exe");

        for (const auto& path : candidates) {
            DWORD attrs = GetFileAttributesW(path.c_str());
            if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
                return path;
            }
        }

        wchar_t pathBuf[MAX_PATH]{};
        DWORD foundLen = SearchPathW(nullptr, L"adb.exe", nullptr, MAX_PATH, pathBuf, nullptr);
        if (foundLen > 0 && foundLen < MAX_PATH) {
            return std::wstring(pathBuf, foundLen);
        }
        return L"";
    }

    // Rate-limited ADB server launcher: ONLY called when 127.0.0.1:5037 is unreachable (0 polling when up!).
    bool ensureAdbServer() {
        std::wstring adbPath = findAdbExecutable();
        if (adbPath.empty()) {
            if (!adbMissing_.exchange(true)) {
                notifyStateChanged();
            }
            return false;
        }

        ULONGLONG now = GetTickCount64();
        ULONGLONG prev = lastAdbStartAttemptMs_.load();
        if (prev != 0 && (now - prev) < 8000) return true;
        if (!lastAdbStartAttemptMs_.compare_exchange_strong(prev, now)) return true;

        std::wstring cmd = L"\"" + adbPath + L"\" start-server";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si,
                           &pi)) {
            if (adbMissing_.exchange(false)) {
                notifyStateChanged();
            }
            WaitForSingleObject(pi.hProcess, 4500);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
            return true;
        }
        if (!adbMissing_.exchange(true)) {
            notifyStateChanged();
        }
        return false;
    }

    void adbTrackerLoop() {
        while (running_.load(std::memory_order_acquire)) {
            if (adbRestarting_.load(std::memory_order_acquire)) {
                std::unique_lock<std::mutex> lk(adbTrackerMtx_);
                adbTrackerCv_.wait(lk, [&]() {
                    return !running_.load(std::memory_order_acquire) || !adbRestarting_.load(std::memory_order_acquire);
                });
                continue;
            }
            if (adbMissing_.load(std::memory_order_acquire) && !adbRetryRequested_.load(std::memory_order_acquire)) {
                std::unique_lock<std::mutex> lk(adbTrackerMtx_);
                adbTrackerCv_.wait(lk, [&]() {
                    return !running_.load(std::memory_order_acquire) || !adbMissing_.load(std::memory_order_acquire) ||
                           adbRetryRequested_.load(std::memory_order_acquire);
                });
                continue;
            }
            adbRetryRequested_.store(false, std::memory_order_release);

            SOCKET s = connectLoopbackPort(ADB_SERVER_PORT, 500);
            if (s == INVALID_SOCKET) {
                adbReachable_.store(false, std::memory_order_release);
                if (!adbRestarting_.load(std::memory_order_acquire)) {
                    ensureAdbServer();
                    if (adbMissing_.load(std::memory_order_acquire)) {
                        continue;
                    }
                }
                {
                    std::unique_lock<std::mutex> lk(adbTrackerMtx_);
                    adbTrackerCv_.wait_for(lk, std::chrono::milliseconds(1500), [&]() {
                        return !running_.load(std::memory_order_acquire) ||
                               adbRetryRequested_.load(std::memory_order_acquire);
                    });
                }
                continue;
            }
            DWORD noTimeout = 0;
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&noTimeout), sizeof(noTimeout));
            adbTrackSock_.store(s, std::memory_order_release);
            if (adbMissing_.exchange(false)) {
                notifyStateChanged();
            }
            if (!adbReachable_.exchange(true)) {
                notifyStateChanged();
                notifyAdbWatchdog(false);
            }

            if (adbSendRequest(s, "host:track-devices")) {
                while (running_.load(std::memory_order_acquire)) {
                    char lenHex[5]{};
                    if (!recvExact(s, lenHex, 4)) break;
                    size_t len = strtoul(lenHex, nullptr, 16);
                    std::string payload(len, '\0');
                    if (len > 0 && !recvExact(s, payload.data(), len)) break;

                    std::vector<std::string> foundUsb;
                    std::wstring diag;
                    bool hasOfflineUsb = false;
                    bool hasUnauthorizedUsb = false;
                    size_t lineStart = 0;
                    while (lineStart < payload.size()) {
                        size_t nl = payload.find('\n', lineStart);
                        std::string line = (nl == std::string::npos) ? payload.substr(lineStart)
                                                                     : payload.substr(lineStart, nl - lineStart);
                        lineStart = (nl == std::string::npos) ? payload.size() : nl + 1;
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
                            if (diag.empty()) diag = L"USB 连接已断开，正在自动重连...";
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
                    bool prevOffline = hasOfflineUsb_.exchange(hasOfflineUsb, std::memory_order_acq_rel);
                    bool prevUnauth = hasUnauthorizedUsb_.exchange(hasUnauthorizedUsb, std::memory_order_acq_rel);

                    bool listChanged = false;
                    bool activeGone = false;
                    {
                        std::lock_guard<std::mutex> lk(statusMtx_);
                        if (usbSerials_ != foundUsb) {
                            usbSerials_ = foundUsb;
                            hasUsbSerials_.store(!foundUsb.empty(), std::memory_order_release);
                            listChanged = true;
                        }
                        if (!diag.empty() || !usbDiagState_.empty()) {
                            if (!(hasOfflineUsb && adbRecoveryAttempts_.load() >= 2)) {
                                usbDiagState_ = diag;
                            }
                        }
                        if (!activeUsbSerial_.empty() &&
                            std::find(foundUsb.begin(), foundUsb.end(), activeUsbSerial_) == foundUsb.end()) {
                            activeGone = true;
                        }
                    }
                    if (activeGone) {
                        closeSocketAtomic(usbStreamSock_);
                    }
                    if (listChanged) {
                        usbKick_.fetch_add(1, std::memory_order_acq_rel);
                        notifyUsbWake();
                    }
                    if (listChanged || prevOffline != hasOfflineUsb || prevUnauth != hasUnauthorizedUsb) {
                        notifyAdbWatchdog(false);
                    }
                }
            }

            closeSocketAtomic(adbTrackSock_);
            adbReachable_.store(false, std::memory_order_release);
            hasOfflineUsb_.store(false, std::memory_order_release);
            hasUnauthorizedUsb_.store(false, std::memory_order_release);
            {
                std::lock_guard<std::mutex> lk(statusMtx_);
                usbSerials_.clear();
                hasUsbSerials_.store(false, std::memory_order_release);
                if (adbRecoveryAttempts_.load() < 2) {
                    usbDiagState_.clear();
                }
            }
            closeSocketAtomic(usbStreamSock_);
            notifyUsbWake();
            notifyAdbWatchdog(false);
            {
                std::unique_lock<std::mutex> lk(adbTrackerMtx_);
                adbTrackerCv_.wait_for(lk, std::chrono::milliseconds(1000), [&]() {
                    return !running_.load(std::memory_order_acquire) ||
                           adbRetryRequested_.load(std::memory_order_acquire);
                });
            }
        }
    }

    void adbWatchdogLoop() {
        bool prevUsbPresent = false;
        bool lastUsbPresent = false;
        bool timedWake = false;

        while (running_.load(std::memory_order_acquire)) {
            uint32_t observedSeq = adbWatchdogSeq_.load(std::memory_order_acquire);
            bool scanRequested = usbHardwareScanRequested_.exchange(false, std::memory_order_acq_rel);

            ModePref m = mode_.load(std::memory_order_acquire);
            if (!isUsbAllowed(m)) {
                ghostUsbSinceMs_.store(0, std::memory_order_release);
                prevUsbPresent = false;
                lastUsbPresent = false;
                timedWake = false;
                waitAdbWatchdog(observedSeq, kInfiniteWaitMs);
                continue;
            }

            // Run SetupDiGetClassDevsW only on startup, USB/power events, mode switches,
            // manual reconnect, or active recovery timer expiry (never continuously at idle).
            bool usbConn = usbConnected_.load(std::memory_order_acquire);
            bool usbPresent = lastUsbPresent;
            if (usbConn) {
                usbPresent = true;
            } else if (scanRequested || timedWake) {
                usbPresent = hasPresentAdbUsbDevice();
            }
            lastUsbPresent = usbPresent;
            usbHardwarePresent_.store(usbPresent, std::memory_order_release);
            if (usbPresent && !prevUsbPresent && adbMissing_.load(std::memory_order_acquire)) {
                lastAdbStartAttemptMs_.store(0, std::memory_order_release);
                adbRetryRequested_.store(true, std::memory_order_release);
                notifyAdbTracker();
            }
            prevUsbPresent = usbPresent;

            if (forceAdbRestartRequested_.exchange(false, std::memory_order_acq_rel)) {
                if (!usbConnected_.load(std::memory_order_acquire)) {
                    if ((hasOfflineUsb_.load(std::memory_order_acquire) || usbPresent) &&
                        (adbReachable_.load(std::memory_order_acquire) || !findAdbExecutable().empty())) {
                        {
                            std::lock_guard<std::mutex> lk(statusMtx_);
                            usbDiagState_ = L"正在重置 USB 连接通道...";
                        }
                        restartAdbServerCleanly();
                    }
                }
                timedWake = false;
                continue;
            }

            if (usbConn || !adbReachable_.load(std::memory_order_acquire)) {
                ghostUsbSinceMs_.store(0, std::memory_order_release);
                timedWake = false;
                waitAdbWatchdog(observedSeq, kInfiniteWaitMs);
                continue;
            }

            bool hasOnlineUsb = hasUsbSerials_.load(std::memory_order_acquire);
            if (hasOnlineUsb || hasUnauthorizedUsb_.load(std::memory_order_acquire)) {
                ghostUsbSinceMs_.store(0, std::memory_order_release);
                timedWake = false;
                waitAdbWatchdog(observedSeq, kInfiniteWaitMs);
                continue;
            }

            ULONGLONG now = GetTickCount64();
            uint32_t nextWaitMs = kInfiniteWaitMs;

            if (hasOfflineUsb_.load(std::memory_order_acquire)) {
                ghostUsbSinceMs_.store(0, std::memory_order_release);
                ULONGLONG since = offlineSinceMs_.load(std::memory_order_acquire);
                ULONGLONG lastRec = lastAdbRecoveryMs_.load(std::memory_order_acquire);
                int attempts = adbRecoveryAttempts_.load(std::memory_order_acquire);

                UsbRecoveryDecision decision = evaluateOfflineUsbRecovery(now, since, lastRec, attempts);
                if (decision.triggerRestart) {
                    lastAdbRecoveryMs_.store(now, std::memory_order_release);
                    if (decision.incrementAttempts) {
                        adbRecoveryAttempts_.store(attempts + 1, std::memory_order_release);
                    }
                    {
                        std::lock_guard<std::mutex> lk(statusMtx_);
                        usbDiagState_ = decision.setErrorDiag
                                            ? L"手表 USB 连接异常，请重插底座或在手表重新开启 USB 调试"
                                            : L"USB 连接已断开，正在自动重连...";
                    }
                    restartAdbServerCleanly();
                    timedWake = false;
                    continue;
                }
                if (decision.setErrorDiag) {
                    std::lock_guard<std::mutex> lk(statusMtx_);
                    usbDiagState_ = L"手表 USB 连接异常，请重插底座或在手表重新开启 USB 调试";
                }
                nextWaitMs = decision.nextWaitMs;
            } else if (usbPresent) {
                ULONGLONG expected = 0;
                ghostUsbSinceMs_.compare_exchange_strong(expected, now);
                ULONGLONG since = ghostUsbSinceMs_.load(std::memory_order_acquire);
                ULONGLONG lastRec = lastAdbRecoveryMs_.load(std::memory_order_acquire);
                int attempts = adbRecoveryAttempts_.load(std::memory_order_acquire);

                UsbRecoveryDecision decision = evaluateGhostUsbRecovery(now, since, lastRec, attempts);
                if (decision.triggerRestart) {
                    lastAdbRecoveryMs_.store(now, std::memory_order_release);
                    ghostUsbSinceMs_.store(now, std::memory_order_release);
                    adbRecoveryAttempts_.store(attempts + 1, std::memory_order_release);
                    {
                        std::lock_guard<std::mutex> lk(statusMtx_);
                        usbDiagState_ = L"检测到 USB 底座但未就绪，正在自动重连...";
                    }
                    restartAdbServerCleanly();
                    timedWake = false;
                    continue;
                }
                if (decision.setErrorDiag) {
                    std::lock_guard<std::mutex> lk(statusMtx_);
                    usbDiagState_ = L"手表 USB 无响应，请重插底座或在手表重新开启 USB 调试";
                }
                nextWaitMs = decision.nextWaitMs;
            } else {
                ghostUsbSinceMs_.store(0, std::memory_order_release);
                adbRecoveryAttempts_.store(0, std::memory_order_release);
                {
                    std::lock_guard<std::mutex> lk(statusMtx_);
                    if (!usbDiagState_.empty() && !hasOfflineUsb_.load(std::memory_order_acquire) &&
                        !hasUnauthorizedUsb_.load(std::memory_order_acquire)) {
                        usbDiagState_.clear();
                    }
                }
                nextWaitMs = kInfiniteWaitMs;
            }

            timedWake = !waitAdbWatchdog(observedSeq, nextWaitMs);
        }
    }

    void usbStreamLoop() {
        FramedStreamParser parser;
        while (running_.load(std::memory_order_acquire)) {
            uint32_t kick = usbKick_.load(std::memory_order_acquire);
            ModePref m = mode_.load(std::memory_order_acquire);
            if (!isUsbAllowed(m) || !hasUsbSerials_.load(std::memory_order_acquire)) {
                waitUsbStreamReady();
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
                waitUsbStreamReady();
                continue;
            }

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
                bool ready = adbSendRequest(trySock, "host:transport:" + serial) &&
                             adbSendRequest(trySock, "tcp:" + std::to_string(TCP_USB_PORT));
                if (ready) {
                    s = trySock;
                    connectedSerial = serial;
                    break;
                }
                closesocket(trySock);
            }

            if (s == INVALID_SOCKET) {
                sleepUsbBackoff(800, kick);
                continue;
            }

            {
                std::lock_guard<std::mutex> lk(statusMtx_);
                activeUsbSerial_ = connectedSerial;
            }
            usbExpectedDisconnect_.store(false, std::memory_order_release);
            usbStreamSock_.store(s);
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
                    DWORD steadyTo = 5000;
                    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&steadyTo), sizeof(steadyTo));
                    BOOL ka = TRUE;
                    setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<const char*>(&ka), sizeof(ka));
                    {
                        std::lock_guard<std::mutex> lk(statusMtx_);
                        lastGoodWatchSerial_ = connectedSerial;
                    }
                    // USB verified -> preempt Wi-Fi if active (expected disconnect)
                    disconnectWifi(true);
                    lastDisconnectExpected_.store(false, std::memory_order_release);
                    battery_.store(static_cast<int>(pkt.battery), std::memory_order_release);
                    muted_.store((pkt.flags & FLAG_MUTED) != 0, std::memory_order_release);
                    bool prevUsb = usbConnected_.exchange(true, std::memory_order_acq_rel);
                    audio_.clearMicBuffer();
                    audio_.resetDropoutStats();
                    audio_.setTelemetrySuppressed(false);
                    diag_.clearActiveErrorForSubsystem(L"USB");
                    diag_.clearActiveErrorForSubsystem(L"WIFI");
                    diag_.record(DiagSeverity::Info, L"USB", L"USB_CONNECTED",
                                 L"serial=" + utf8ToWide(connectedSerial));
                    if (!prevUsb) {
                        notifyWifiWake();
                        notifyStateChanged();
                    }
                }

                ULONGLONG now = GetTickCount64();
                if (now - lastHbSentMs >= 1000) {
                    lastHbSentMs = now;
                    if (!sendStreamPacket(s, TYPE_HEARTBEAT, 0, 0, 48)) {
                        break;
                    }
                }

                bool telemetryChanged = false;
                int nextBatt = static_cast<int>(pkt.battery);
                if (battery_.exchange(nextBatt) != nextBatt) telemetryChanged = true;
                bool isMuted = (pkt.flags & FLAG_MUTED) != 0;
                if (muted_.exchange(isMuted) != isMuted) telemetryChanged = true;
                if (telemetryChanged) {
                    notifyStateChanged();
                }

                handleWatchMicPacket(pkt.type, pkt.payload, pkt.payloadLen, pkt.srKhz, 48000u, false, isMuted);
            }

            closeSocketAtomic(usbStreamSock_);
            {
                std::lock_guard<std::mutex> lk(statusMtx_);
                activeUsbSerial_.clear();
            }
            if (verified) {
                ModePref curMode = mode_.load(std::memory_order_acquire);
                bool expected = usbExpectedDisconnect_.exchange(false, std::memory_order_acq_rel) ||
                                !running_.load(std::memory_order_acquire) ||
                                (curMode != ModePref::Auto && curMode != ModePref::Usb);
                lastDisconnectExpected_.store(expected, std::memory_order_release);
                bool prevUsb = usbConnected_.exchange(false, std::memory_order_acq_rel);
                micLevel_.store(0.0f);
                audio_.setTelemetrySuppressed(true);
                audio_.clearMicBuffer();
                audio_.resetDropoutStats();
                resetTelemetryIfDisconnected();
                if (prevUsb) {
                    notifyWifiWake();
                    notifyAdbWatchdog(true);
                    notifyStateChanged();
                }
            }
            sleepUsbBackoff(350, usbKick_.load());
        }
    }

    static std::vector<uint32_t> getSubnetBroadcasts(const std::string& bindIp = "") {
        std::vector<uint32_t> targets;
        in_addr filterAddr{};
        bool hasFilter = !bindIp.empty() && (inet_pton(AF_INET, bindIp.c_str(), &filterAddr) == 1);
        if (!hasFilter) {
            targets.push_back(INADDR_BROADCAST);
        }

        ULONG bufLen = 16384;
        std::vector<uint8_t> buf(bufLen);
        DWORD ret =
            GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                 nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &bufLen);
        if (ret == ERROR_BUFFER_OVERFLOW && bufLen > 0) {
            buf.resize(bufLen);
            ret = GetAdaptersAddresses(AF_INET,
                                       GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                       nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &bufLen);
        }
        if (ret == NO_ERROR) {
            const auto* addrs = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(buf.data());
            for (const auto* aa = addrs; aa != nullptr; aa = aa->Next) {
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

    void waitWifiRetry(int totalMs, uint32_t expectedBindSeq, HANDLE wakeEvent) const {
        if (totalMs <= 0) return;
        const ULONGLONG deadline = GetTickCount64() + static_cast<ULONGLONG>(totalMs);
        while (running_.load(std::memory_order_acquire) &&
               wifiBindSeq_.load(std::memory_order_acquire) == expectedBindSeq) {
            const ULONGLONG now = GetTickCount64();
            if (now >= deadline) break;
            const DWORD remMs = static_cast<DWORD>(deadline - now);
            if (wakeEvent) {
                WaitForSingleObject(wakeEvent, remMs);
            } else {
                Sleep(remMs);
            }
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
            if (!isWifiAllowed(mode_.load(std::memory_order_acquire), usbConnected_.load(std::memory_order_acquire)) ||
                wifiConnected_.load(std::memory_order_acquire)) {
                if (wifiDiscWakeEvent_) {
                    WaitForSingleObject(wifiDiscWakeEvent_, INFINITE);
                } else {
                    Sleep(200);
                }
                continue;
            }

            uint32_t bindSeq = wifiBindSeq_.load(std::memory_order_acquire);
            std::string bindIp;
            {
                std::lock_guard<std::mutex> lk(cfgMtx_);
                bindIp = wifiBindIp_;
            }

            SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (s == INVALID_SOCKET) {
                int wsaErr = WSAGetLastError();
                diag_.record(DiagSeverity::Error, L"WIFI", L"UDP_SOCKET_FAIL",
                             L"discovery socket WSA=" + std::to_wstring(wsaErr),
                             DiagRingBuffer::kDefaultRetryCooldownMs);
                waitWifiRetry(1000, bindSeq, wifiDiscWakeEvent_);
                continue;
            }
            BOOL bcast = TRUE;
            setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&bcast), sizeof(bcast));

            sockaddr_in bindAddr{};
            bindAddr.sin_family = AF_INET;
            bindAddr.sin_port = htons(UDP_DISCOVERY_PORT);
            if (!fillBindIpv4Addr(bindIp, bindAddr)) {
                bindAddr.sin_addr.s_addr = INADDR_ANY;
            }
            if (bind(s, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) != 0) {
                int wsaErr = WSAGetLastError();
                diag_.record(DiagSeverity::Warn, L"WIFI", L"UDP_DISC_BIND_FAIL",
                             L"port " + std::to_wstring(UDP_DISCOVERY_PORT) + L" WSA=" + std::to_wstring(wsaErr) +
                                 L" (using ephemeral port)",
                             DiagRingBuffer::kDefaultRetryCooldownMs);
                if (!bindIp.empty()) {
                    bindAddr.sin_port = htons(0);
                    bind(s, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr));
                }
            }

            WSAEVENT sockEvt = WSACreateEvent();
            bool useEventSelect = (sockEvt != WSA_INVALID_EVENT) && (WSAEventSelect(s, sockEvt, FD_READ) == 0);
            if (!useEventSelect) {
                DWORD to = 400;
                setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&to), sizeof(to));
            }
            wifiDiscSock_.store(s, std::memory_order_release);

            ULONGLONG lastProbeMs = 0;
            uint32_t lastProbeSeq = wifiProbeSeq_.load(std::memory_order_acquire);

            while (running_.load(std::memory_order_acquire) &&
                   wifiBindSeq_.load(std::memory_order_acquire) == bindSeq) {
                ModePref m = mode_.load(std::memory_order_acquire);
                bool allowWifi = isWifiAllowed(m, usbConnected_.load(std::memory_order_acquire));
                bool needDiscovery = allowWifi && !wifiConnected_.load(std::memory_order_acquire);

                if (!needDiscovery) {
                    lastProbeMs = 0;
                    if (wifiDiscWakeEvent_) {
                        WaitForSingleObject(wifiDiscWakeEvent_, INFINITE);
                    } else {
                        Sleep(200);
                    }
                    continue;
                }

                std::string manualIp;
                uint16_t configuredPort;
                {
                    std::lock_guard<std::mutex> lk(cfgMtx_);
                    manualIp = wifiManualIp_;
                    configuredPort = wifiConfiguredUplinkPort_;
                }
                uint16_t activePort = activeWifiUplinkPort_.load(std::memory_order_acquire);
                uint16_t advertisedPort = (activePort >= 1024) ? activePort : configuredPort;
                std::string pcHello = std::string(DISCOVER_PC_PREFIX) + std::to_string(advertisedPort) + ":" +
                                      std::to_string(UDP_DOWNLINK_PORT);

                uint32_t curProbeSeq = wifiProbeSeq_.load(std::memory_order_acquire);
                bool forceProbe = (curProbeSeq != lastProbeSeq);
                if (forceProbe) {
                    lastProbeSeq = curProbeSeq;
                }

                ULONGLONG now = GetTickCount64();
                ULONGLONG probeIntervalMs = manualIp.empty() ? 1200ULL : 800ULL;
                if (forceProbe || computeDiscoveryWaitMs(now, lastProbeMs, probeIntervalMs) == 0) {
                    lastProbeMs = now;
                    if (!manualIp.empty()) {
                        sockaddr_in dst{};
                        dst.sin_family = AF_INET;
                        dst.sin_port = htons(UDP_DISCOVERY_PORT);
                        if (inet_pton(AF_INET, manualIp.c_str(), &dst.sin_addr) == 1) {
                            sendto(s, pcHello.data(), static_cast<int>(pcHello.size()), 0,
                                   reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
                        }
                    } else {
                        auto bcasts = getSubnetBroadcasts(bindIp);
                        for (uint32_t ipNet : bcasts) {
                            sockaddr_in dst{};
                            dst.sin_family = AF_INET;
                            dst.sin_port = htons(UDP_DISCOVERY_PORT);
                            dst.sin_addr.s_addr = ipNet;
                            sendto(s, pcHello.data(), static_cast<int>(pcHello.size()), 0,
                                   reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
                        }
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

                auto handleDiscoveryPacket = [&](const sockaddr_in& fromIn, int n) {
                    rxBuf[n] = '\0';
                    if (std::strncmp(rxBuf, DISCOVER_WATCH_PREFIX, std::strlen(DISCOVER_WATCH_PREFIX)) == 0) {
                        char ipBuf[64]{};
                        inet_ntop(AF_INET, &fromIn.sin_addr, ipBuf, sizeof(ipBuf));
                        if (manualIp.empty() || manualIp == ipBuf) {
                            sockaddr_in replyAddr = fromIn;
                            replyAddr.sin_port = htons(UDP_DISCOVERY_PORT);
                            sendto(s, pcHello.data(), static_cast<int>(pcHello.size()), 0,
                                   reinterpret_cast<sockaddr*>(&replyAddr), sizeof(replyAddr));
                            setWifiPeer(ipBuf);
                        }
                    }
                };

                if (useEventSelect) {
                    uint32_t waitMs = computeDiscoveryWaitMs(GetTickCount64(), lastProbeMs, probeIntervalMs);
                    WSAEVENT events[2] = {wifiDiscWakeEvent_, sockEvt};
                    DWORD evCount = wifiDiscWakeEvent_ ? 2u : 1u;
                    WSAEVENT* evPtr = wifiDiscWakeEvent_ ? events : &sockEvt;
                    DWORD waitRes = WSAWaitForMultipleEvents(evCount, evPtr, FALSE, static_cast<DWORD>(waitMs), FALSE);
                    if (!running_.load(std::memory_order_acquire) ||
                        wifiBindSeq_.load(std::memory_order_acquire) != bindSeq) {
                        break;
                    }
                    bool sockSignaled = (wifiDiscWakeEvent_ && waitRes == WSA_WAIT_EVENT_0 + 1) ||
                                        (!wifiDiscWakeEvent_ && waitRes == WSA_WAIT_EVENT_0);
                    if (sockSignaled) {
                        WSANETWORKEVENTS netEvents{};
                        WSAEnumNetworkEvents(s, sockEvt, &netEvents);
                        if (netEvents.lNetworkEvents & FD_READ) {
                            while (running_.load(std::memory_order_acquire) &&
                                   wifiBindSeq_.load(std::memory_order_acquire) == bindSeq) {
                                sockaddr_in from{};
                                int fromLen = sizeof(from);
                                int n = recvfrom(s, rxBuf, sizeof(rxBuf) - 1, 0, reinterpret_cast<sockaddr*>(&from),
                                                 &fromLen);
                                if (n <= 0) break;
                                handleDiscoveryPacket(from, n);
                            }
                        }
                    }
                } else {
                    sockaddr_in from{};
                    int fromLen = sizeof(from);
                    int n = recvfrom(s, rxBuf, sizeof(rxBuf) - 1, 0, reinterpret_cast<sockaddr*>(&from), &fromLen);
                    if (n > 0) {
                        handleDiscoveryPacket(from, n);
                    }
                }
            }
            closeSocketAtomic(wifiDiscSock_);
            if (sockEvt != WSA_INVALID_EVENT) {
                WSACloseEvent(sockEvt);
            }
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

    void syncWifiLoopbackLocked() {
        bool shouldRun = shouldRunWifiLoopback(wifiConnected_.load(std::memory_order_acquire),
                                               wifiDuplexActive_.load(std::memory_order_acquire),
                                               localMonitorEnabled_.load(std::memory_order_acquire));
        if (shouldRun && !wifiLoopbackRunning_) {
            std::wstring lbId;
            {
                std::lock_guard<std::mutex> lk(cfgMtx_);
                lbId = loopbackDeviceId_;
            }
            audio_.startLoopback(lbId,
                                 [this](const int16_t* pcm, size_t cnt, float rms) { onLoopbackFrame(pcm, cnt, rms); });
            wifiLoopbackRunning_ = true;
        } else if (!shouldRun && wifiLoopbackRunning_) {
            audio_.stopLoopback();
            wifiLoopbackRunning_ = false;
            spkLevel_.store(0.0f, std::memory_order_relaxed);
            lastDownlinkActiveMs_.store(0, std::memory_order_relaxed);
        }
    }

    void disconnectWifi(bool expected = false) {
        bool duplexWasActive = wifiDuplexActive_.exchange(false);
        if (wifiConnected_.exchange(false)) {
            lastDisconnectExpected_.store(expected, std::memory_order_release);
            {
                std::lock_guard<std::mutex> lbLk(wifiLoopbackMtx_);
                syncWifiLoopbackLocked();
            }
            audio_.setTelemetrySuppressed(true);
            audio_.clearMicBuffer();
            audio_.resetDropoutStats();
            micLevel_.store(0.0f);
            spkLevel_.store(0.0f);
            resetTelemetryIfDisconnected();
            notifyWifiDiscWake();
            notifyStateChanged();
        } else if (duplexWasActive) {
            notifyStateChanged();
        }
    }

    bool resolveWifiDownlinkTarget(SOCKET& sockOut, sockaddr_in& dstOut) {
        SOCKET s = wifiDownlinkSock_.load();
        if (s == INVALID_SOCKET) return false;
        std::string ip;
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            ip = wifiPeerIp_;
        }
        if (ip.empty()) return false;
        sockaddr_in dst{};
        dst.sin_family = AF_INET;
        dst.sin_port = htons(UDP_DOWNLINK_PORT);
        if (inet_pton(AF_INET, ip.c_str(), &dst.sin_addr) != 1) return false;
        sockOut = s;
        dstOut = dst;
        return true;
    }

    bool sendWifiDownlinkPacket(SOCKET s, const sockaddr_in& dst, uint8_t type, uint8_t flags,
                                const uint8_t* payload = nullptr, size_t payloadLen = 0) {
        uint16_t seq = wifiDownSeq_.fetch_add(1);
        uint8_t pkt[6 + 640];
        pkt[0] = type;
        pkt[1] = flags;
        pkt[2] = 0;
        pkt[3] = 16;
        pkt[4] = static_cast<uint8_t>((seq >> 8) & 0xFF);
        pkt[5] = static_cast<uint8_t>(seq & 0xFF);
        size_t copyLen = 0;
        if (payload && payloadLen > 0) {
            copyLen = std::min<size_t>(payloadLen, 640);
            std::memcpy(pkt + 6, payload, copyLen);
        }
        int totalLen = static_cast<int>(6 + copyLen);
        int sent = sendto(s, reinterpret_cast<const char*>(pkt), totalLen, 0, reinterpret_cast<const sockaddr*>(&dst),
                          sizeof(dst));
        return sent == totalLen;
    }

    void handleWatchMicPacket(uint8_t type, const uint8_t* payload, size_t payloadBytes, uint8_t srKhz,
                              uint32_t defaultSampleRate, bool wirelessBuffer, bool isMuted) {
        if (type == TYPE_MIC_AUDIO && payload && payloadBytes >= 2) {
            audio_.setTelemetrySuppressed(isMuted);
            uint32_t sr = (srKhz > 0) ? (static_cast<uint32_t>(srKhz) * 1000u) : defaultSampleRate;
            float lvl = 0.0f;
            audio_.pushWatchMicPcm(reinterpret_cast<const int16_t*>(payload), payloadBytes / 2, sr, wirelessBuffer,
                                   micGain_.load(std::memory_order_relaxed), noiseGate_.load(std::memory_order_relaxed),
                                   lvl);
            micLevel_.store(lvl, std::memory_order_relaxed);
        } else if (type == TYPE_HEARTBEAT) {
            audio_.setTelemetrySuppressed(true);
            micLevel_.store(0.0f, std::memory_order_relaxed);
        }
    }

    void sendWifiHeartbeat() {
        SOCKET s = INVALID_SOCKET;
        sockaddr_in dst{};
        if (!resolveWifiDownlinkTarget(s, dst)) return;
        sendWifiDownlinkPacket(s, dst, TYPE_HEARTBEAT, 0);
    }

    bool sendWifiControl(uint8_t flags) {
        SOCKET s = INVALID_SOCKET;
        sockaddr_in dst{};
        if (!resolveWifiDownlinkTarget(s, dst)) return false;
        return sendWifiDownlinkPacket(s, dst, TYPE_CTRL, flags);
    }

    void onLoopbackFrame(const int16_t* pcm16k, size_t samples, float rms) {
        if (!wifiConnected_.load() || !wifiDuplexActive_.load() || localMonitorEnabled_.load(std::memory_order_acquire))
            return;
        SOCKET s = INVALID_SOCKET;
        sockaddr_in dst{};
        if (!resolveWifiDownlinkTarget(s, dst)) return;

        ULONGLONG now = GetTickCount64();
        if (pcm16k && samples == 320 && rms > 0.0045f) {
            sendWifiDownlinkPacket(s, dst, TYPE_SPK_AUDIO, 0, reinterpret_cast<const uint8_t*>(pcm16k), 640);
            lastDownlinkActiveMs_.store(now, std::memory_order_relaxed);
            lastDownlinkSentMs_.store(now, std::memory_order_relaxed);
            spkLevel_.store(std::min(1.0f, rms * 4.2f), std::memory_order_relaxed);
        } else {
            if (now - lastDownlinkActiveMs_.load(std::memory_order_relaxed) > 220) {
                spkLevel_.store(0.0f, std::memory_order_relaxed);
            }
            if (now - lastDownlinkSentMs_.load(std::memory_order_relaxed) >= 350) {
                lastDownlinkSentMs_.store(now, std::memory_order_relaxed);
                sendWifiDownlinkPacket(s, dst, TYPE_HEARTBEAT, 0);
            }
        }
    }

    void setWifiError(const std::wstring& err) {
        std::lock_guard<std::mutex> lk(statusMtx_);
        wifiError_ = err;
    }

    void wifiUplinkLoop() {
        uint8_t rxBuf[2048];
        bool hadBindError = false;

        while (running_.load(std::memory_order_acquire)) {
            if (!isWifiAllowed(mode_.load(std::memory_order_acquire), usbConnected_.load(std::memory_order_acquire))) {
                disconnectWifi(true);
                if (wifiUplinkWakeEvent_) {
                    WaitForSingleObject(wifiUplinkWakeEvent_, INFINITE);
                } else {
                    Sleep(200);
                }
                continue;
            }

            uint32_t bindSeq = wifiBindSeq_.load(std::memory_order_acquire);
            uint16_t desiredPort;
            std::string bindIp;
            {
                std::lock_guard<std::mutex> lk(cfgMtx_);
                desiredPort = wifiConfiguredUplinkPort_;
                bindIp = wifiBindIp_;
            }

            SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (s == INVALID_SOCKET) {
                int err = WSAGetLastError();
                hadBindError = true;
                activeWifiUplinkPort_.store(0, std::memory_order_release);
                wifiPortFallbackActive_.store(false, std::memory_order_release);
                setWifiError(L"Wi-Fi 上行 Socket 创建失败 (WSA " + std::to_wstring(err) + L")");
                diag_.record(DiagSeverity::Error, L"WIFI", L"UDP_SOCKET_FAIL",
                             L"uplink socket WSA=" + std::to_wstring(err), DiagRingBuffer::kDefaultRetryCooldownMs);
                waitWifiRetry(1000, bindSeq, wifiUplinkWakeEvent_);
                continue;
            }

            sockaddr_in bindAddr{};
            bindAddr.sin_family = AF_INET;
            bindAddr.sin_port = htons(desiredPort);
            if (!fillBindIpv4Addr(bindIp, bindAddr)) {
                closesocket(s);
                hadBindError = true;
                activeWifiUplinkPort_.store(0, std::memory_order_release);
                wifiPortFallbackActive_.store(false, std::memory_order_release);
                setWifiError(L"Wi-Fi 绑定网卡 IP 无效: " + utf8ToWide(bindIp));
                diag_.record(DiagSeverity::Error, L"WIFI", L"UDP_BIND_IP_INVALID", L"bindIp=" + utf8ToWide(bindIp),
                             DiagRingBuffer::kDefaultRetryCooldownMs);
                waitWifiRetry(1000, bindSeq, wifiUplinkWakeEvent_);
                continue;
            }

            uint16_t actualPort = desiredPort;
            bool usedFallback = false;
            if (bind(s, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) != 0) {
                int firstErr = WSAGetLastError();
                diag_.record(DiagSeverity::Warn, L"WIFI", L"UDP_PORT_FALLBACK",
                             L"port " + std::to_wstring(desiredPort) + L" WSA=" + std::to_wstring(firstErr) +
                                 L" (trying ephemeral port)",
                             DiagRingBuffer::kDefaultRetryCooldownMs);
                bindAddr.sin_port = htons(0);
                if (bind(s, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) != 0) {
                    int err = WSAGetLastError();
                    closesocket(s);
                    hadBindError = true;
                    activeWifiUplinkPort_.store(0, std::memory_order_release);
                    wifiPortFallbackActive_.store(false, std::memory_order_release);
                    setWifiError(L"Wi-Fi 端口绑定失败 (WSA " + std::to_wstring(err) + L")，请检查网卡或防火墙");
                    diag_.record(DiagSeverity::Error, L"WIFI", L"UDP_BIND_FAIL",
                                 L"port " + std::to_wstring(desiredPort) + L" WSA=" + std::to_wstring(err),
                                 DiagRingBuffer::kDefaultRetryCooldownMs);
                    waitWifiRetry(1000, bindSeq, wifiUplinkWakeEvent_);
                    continue;
                }
                sockaddr_in boundAddr{};
                int boundLen = sizeof(boundAddr);
                if (getsockname(s, reinterpret_cast<sockaddr*>(&boundAddr), &boundLen) == 0) {
                    actualPort = ntohs(boundAddr.sin_port);
                }
                usedFallback = (actualPort != desiredPort);
            }

            WSAEVENT sockEvt = WSACreateEvent();
            bool useEventSelect = (sockEvt != WSA_INVALID_EVENT) && (WSAEventSelect(s, sockEvt, FD_READ) == 0);
            if (!useEventSelect) {
                DWORD to = 400;
                setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&to), sizeof(to));
            }

            if (hadBindError) {
                diag_.record(DiagSeverity::Info, L"WIFI", L"UDP_BIND_RECOVERED",
                             L"port " + std::to_wstring(actualPort) + L" bound");
                hadBindError = false;
            }
            diag_.clearActiveErrorForSubsystem(L"WIFI");
            activeWifiUplinkPort_.store(actualPort, std::memory_order_release);
            wifiPortFallbackActive_.store(usedFallback, std::memory_order_release);
            setWifiError(L"");
            wifiUplinkSock_.store(s, std::memory_order_release);
            wifiProbeSeq_.fetch_add(1, std::memory_order_acq_rel);
            notifyWifiDiscWake();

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

            auto processUplinkPacket = [&](const sockaddr_in& from, int n) {
                ULONGLONG now = GetTickCount64();
                ModePref m = mode_.load(std::memory_order_acquire);
                bool allowWifi = isWifiAllowed(m, usbConnected_.load(std::memory_order_acquire));

                if (n < 6 || !allowWifi) {
                    if (wifiConnected_.load() && (!allowWifi || (now - lastRxMs > 6500))) {
                        disconnectWifi(!allowWifi);
                    }
                    return;
                }

                char ipBuf[64]{};
                inet_ntop(AF_INET, &from.sin_addr, ipBuf, sizeof(ipBuf));

                // Enforce manual target IP filter on uplink packets so another LAN device cannot hijack the session
                std::string manualIp;
                {
                    std::lock_guard<std::mutex> lk(cfgMtx_);
                    manualIp = wifiManualIp_;
                }
                if (!manualIp.empty() && manualIp != ipBuf) {
                    if (wifiConnected_.load() && (now - lastRxMs > 6500)) {
                        disconnectWifi(false);
                    }
                    return;
                }

                setWifiPeer(ipBuf);
                lastRxMs = now;

                uint8_t type = rxBuf[0];
                uint8_t flags = rxBuf[1];
                uint8_t batt = rxBuf[2];
                uint8_t srKhz = rxBuf[3];
                bool wantDuplex = (m != ModePref::WifiMic) && ((flags & FLAG_DUPLEX) != 0);

                bool stateChanged = false;
                if (!wifiConnected_.exchange(true)) {
                    stateChanged = true;
                    lastDisconnectExpected_.store(false, std::memory_order_release);
                    battery_.store(static_cast<int>(batt), std::memory_order_release);
                    muted_.store((flags & FLAG_MUTED) != 0, std::memory_order_release);
                    diag_.clearActiveErrorForSubsystem(L"WIFI");
                    diag_.record(DiagSeverity::Info, L"WIFI", L"WIFI_CONNECTED", L"peer=" + utf8ToWide(ipBuf));
                    audio_.clearMicBuffer();
                    audio_.resetDropoutStats();
                    audio_.setTelemetrySuppressed(false);
                    wifiDuplexActive_.store(wantDuplex, std::memory_order_release);
                    bool loopbackActive = false;
                    {
                        std::lock_guard<std::mutex> lbLk(wifiLoopbackMtx_);
                        syncWifiLoopbackLocked();
                        loopbackActive = wifiLoopbackRunning_;
                    }
                    if (!loopbackActive) {
                        spkLevel_.store(0.0f);
                        sendWifiHeartbeat();
                        lastDownlinkSentMs_.store(now, std::memory_order_relaxed);
                    }
                    notifyWifiDiscWake();
                } else if (wantDuplex != wifiDuplexActive_.load()) {
                    stateChanged = true;
                    wifiDuplexActive_.store(wantDuplex, std::memory_order_release);
                    std::lock_guard<std::mutex> lbLk(wifiLoopbackMtx_);
                    syncWifiLoopbackLocked();
                }

                bool localMon = localMonitorEnabled_.load(std::memory_order_acquire);
                if (shouldSendWifiKeepalive(true, wantDuplex, localMon) &&
                    (now - lastDownlinkSentMs_.load(std::memory_order_relaxed)) >= 1200) {
                    lastDownlinkSentMs_.store(now, std::memory_order_relaxed);
                    sendWifiHeartbeat();
                }

                int nextBatt = static_cast<int>(batt);
                if (battery_.exchange(nextBatt) != nextBatt) stateChanged = true;
                bool isMuted = (flags & FLAG_MUTED) != 0;
                if (muted_.exchange(isMuted) != isMuted) stateChanged = true;
                if (stateChanged) {
                    notifyStateChanged();
                }

                bool recentDownlink = (now - lastDownlinkActiveMs_.load(std::memory_order_relaxed)) < 420;
                bool echoBlocked =
                    (type == TYPE_MIC_AUDIO && n > 6) &&
                    shouldBlockEchoInterlock(wantDuplex, localMon, echoInterlock_.load(std::memory_order_relaxed),
                                             recentDownlink);
                if (echoBlocked) {
                    audio_.setTelemetrySuppressed(true);
                    micLevel_.store(0.0f, std::memory_order_relaxed);
                } else {
                    handleWatchMicPacket(type, rxBuf + 6, static_cast<size_t>(n - 6), srKhz, 16000u, true, isMuted);
                }
            };

            while (running_.load(std::memory_order_acquire) &&
                   wifiBindSeq_.load(std::memory_order_acquire) == bindSeq) {
                ModePref m = mode_.load(std::memory_order_acquire);
                bool allowWifi = isWifiAllowed(m, usbConnected_.load(std::memory_order_acquire));
                if (!allowWifi) {
                    if (wifiConnected_.load(std::memory_order_acquire)) {
                        disconnectWifi(true);
                    }
                    if (wifiUplinkWakeEvent_) {
                        WaitForSingleObject(wifiUplinkWakeEvent_, INFINITE);
                    } else {
                        Sleep(200);
                    }
                    continue;
                }

                if (useEventSelect) {
                    bool connected = wifiConnected_.load(std::memory_order_acquire);
                    uint32_t waitMs = computeWifiUplinkWaitMs(connected, GetTickCount64(), lastRxMs, 6500ULL);
                    if (connected && waitMs == 0) {
                        disconnectWifi(false);
                        continue;
                    }

                    DWORD wsaTimeout = (waitMs == kInfiniteWaitMs) ? WSA_INFINITE : static_cast<DWORD>(waitMs);
                    WSAEVENT events[2] = {wifiUplinkWakeEvent_, sockEvt};
                    DWORD evCount = wifiUplinkWakeEvent_ ? 2u : 1u;
                    WSAEVENT* evPtr = wifiUplinkWakeEvent_ ? events : &sockEvt;
                    DWORD waitRes = WSAWaitForMultipleEvents(evCount, evPtr, FALSE, wsaTimeout, FALSE);

                    if (!running_.load(std::memory_order_acquire) ||
                        wifiBindSeq_.load(std::memory_order_acquire) != bindSeq) {
                        break;
                    }
                    if (waitRes == WSA_WAIT_TIMEOUT) {
                        if (wifiConnected_.load(std::memory_order_acquire) && (GetTickCount64() - lastRxMs > 6500ULL)) {
                            disconnectWifi(false);
                        }
                        continue;
                    }
                    bool sockSignaled = (wifiUplinkWakeEvent_ && waitRes == WSA_WAIT_EVENT_0 + 1) ||
                                        (!wifiUplinkWakeEvent_ && waitRes == WSA_WAIT_EVENT_0);
                    if (!sockSignaled) {
                        continue;
                    }

                    WSANETWORKEVENTS netEvents{};
                    WSAEnumNetworkEvents(s, sockEvt, &netEvents);
                    if (!(netEvents.lNetworkEvents & FD_READ)) {
                        continue;
                    }

                    while (running_.load(std::memory_order_acquire) &&
                           wifiBindSeq_.load(std::memory_order_acquire) == bindSeq) {
                        sockaddr_in from{};
                        int fromLen = sizeof(from);
                        int n = recvfrom(s, reinterpret_cast<char*>(rxBuf), sizeof(rxBuf), 0,
                                         reinterpret_cast<sockaddr*>(&from), &fromLen);
                        if (n < 0) break;
                        processUplinkPacket(from, n);
                        if (!isWifiAllowed(mode_.load(std::memory_order_acquire),
                                           usbConnected_.load(std::memory_order_acquire))) {
                            break;
                        }
                    }
                } else {
                    sockaddr_in from{};
                    int fromLen = sizeof(from);
                    int n = recvfrom(s, reinterpret_cast<char*>(rxBuf), sizeof(rxBuf), 0,
                                     reinterpret_cast<sockaddr*>(&from), &fromLen);
                    processUplinkPacket(from, n);
                }
            }

            disconnectWifi(true);
            closeSocketAtomic(wifiDownlinkSock_);
            closeSocketAtomic(wifiUplinkSock_);
            if (sockEvt != WSA_INVALID_EVENT) {
                WSACloseEvent(sockEvt);
            }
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

    void sleepBtCancellable(int totalMs, bool requireBtMode, uint64_t expectedAddr = 0, uint32_t expectedSeq = 0) {
        if (totalMs <= 0) return;
        std::unique_lock<std::mutex> lk(btWakeMtx_);
        btWakeCv_.wait_for(lk, std::chrono::milliseconds(totalMs), [&]() {
            if (!running_.load(std::memory_order_acquire)) return true;
            if (requireBtMode && mode_.load(std::memory_order_acquire) != ModePref::Bluetooth) return true;
            if (expectedAddr != 0) {
                if (btAddrAtomic_.load(std::memory_order_acquire) != expectedAddr ||
                    btTargetSeq_.load(std::memory_order_acquire) != expectedSeq) {
                    return true;
                }
            }
            return false;
        });
    }

    void waitBtActive() {
        std::unique_lock<std::mutex> lk(btWakeMtx_);
        btWakeCv_.wait(lk, [&]() {
            if (!running_.load(std::memory_order_acquire)) return true;
            return mode_.load(std::memory_order_acquire) == ModePref::Bluetooth &&
                   btAddrAtomic_.load(std::memory_order_acquire) != 0;
        });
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
                        soErr == 0 && FD_ISSET(s, &wfds) && !FD_ISSET(s, &efds)) {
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

    void btStreamLoop() {
        constexpr ULONGLONG kPerChannelTimeoutMs = 1500ULL;
        constexpr ULONGLONG kFallbackBudgetMs = 4000ULL;
        constexpr int kFallbackMaxChannel = 12;

        FramedStreamParser parser;
        uint64_t lastTargetAddr = 0;
        uint32_t lastTargetSeq = 0;
        int consecutiveSdpMisses = 0;

        while (running_.load(std::memory_order_acquire)) {
            if (mode_.load(std::memory_order_acquire) != ModePref::Bluetooth ||
                btAddrAtomic_.load(std::memory_order_acquire) == 0) {
                waitBtActive();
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
                waitBtActive();
                continue;
            }

            if (addr != lastTargetAddr || targetSeq != lastTargetSeq) {
                lastTargetAddr = addr;
                lastTargetSeq = targetSeq;
                consecutiveSdpMisses = 0;
            }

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
                    if (consecutiveSdpMisses <= 1)
                        backoffMs = 2000;
                    else if (consecutiveSdpMisses == 2)
                        backoffMs = 3500;
                    else
                        backoffMs = 5000;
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

            if (isBtConnectCancelled(addr, targetSeq, connectedSock)) {
                closeSocketAtomic(btSock_);
                continue;
            }

            parser.reset();
            btExpectedDisconnect_.store(false, std::memory_order_release);
            lastDisconnectExpected_.store(false, std::memory_order_release);
            bool prevBt = btConnected_.exchange(true, std::memory_order_acq_rel);
            audio_.clearMicBuffer();
            audio_.resetDropoutStats();
            audio_.setTelemetrySuppressed(false);
            diag_.clearActiveErrorForSubsystem(L"BT");
            diag_.record(DiagSeverity::Info, L"BT", L"BT_CONNECTED", L"mac=" + mac);
            if (!prevBt) {
                notifyStateChanged();
            }

            FramedStreamParser::Packet pkt;
            while (running_.load(std::memory_order_acquire) &&
                   mode_.load(std::memory_order_acquire) == ModePref::Bluetooth &&
                   btSock_.load(std::memory_order_acquire) == connectedSock) {
                if (!parser.nextPacket(connectedSock, pkt)) break;
                bool telemetryChanged = false;
                int nextBatt = static_cast<int>(pkt.battery);
                if (battery_.exchange(nextBatt) != nextBatt) telemetryChanged = true;
                bool isMuted = (pkt.flags & FLAG_MUTED) != 0;
                if (muted_.exchange(isMuted) != isMuted) telemetryChanged = true;
                if (telemetryChanged) {
                    notifyStateChanged();
                }

                handleWatchMicPacket(pkt.type, pkt.payload, pkt.payloadLen, pkt.srKhz, 16000u, true, isMuted);
            }

            closeSocketAtomic(btSock_);
            bool expected = btExpectedDisconnect_.exchange(false, std::memory_order_acq_rel) ||
                            !running_.load(std::memory_order_acquire) ||
                            (mode_.load(std::memory_order_acquire) != ModePref::Bluetooth) ||
                            (btTargetSeq_.load(std::memory_order_acquire) != targetSeq);
            lastDisconnectExpected_.store(expected, std::memory_order_release);
            bool wasBtConnected = btConnected_.exchange(false, std::memory_order_acq_rel);
            micLevel_.store(0.0f);
            audio_.setTelemetrySuppressed(true);
            audio_.clearMicBuffer();
            audio_.resetDropoutStats();
            if (wasBtConnected) {
                resetTelemetryIfDisconnected();
                notifyStateChanged();
            }
            sleepBtCancellable(500, true, addr, targetSeq);
        }
    }

    DiagRingBuffer diag_;
    WasapiAudioSystem audio_;

    std::atomic<HWND> notifyHwnd_{nullptr};
    std::atomic<UINT> stateChangedMsg_{0};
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
    std::atomic<bool> adbMissing_{false};
    std::atomic<bool> usbHardwarePresent_{false};
    std::atomic<bool> adbRetryRequested_{false};
    std::atomic<uint32_t> usbKick_{0};
    std::atomic<bool> hasUsbSerials_{false};
    std::atomic<uint32_t> adbWatchdogSeq_{0};
    std::atomic<bool> usbHardwareScanRequested_{true};

    std::mutex btWakeMtx_;
    std::condition_variable btWakeCv_;
    std::mutex usbWakeMtx_;
    std::condition_variable usbWakeCv_;
    std::mutex adbTrackerMtx_;
    std::condition_variable adbTrackerCv_;
    std::mutex adbWatchdogMtx_;
    std::condition_variable adbWatchdogCv_;
    HANDLE wifiDiscWakeEvent_ = nullptr;
    HANDLE wifiUplinkWakeEvent_ = nullptr;

    std::atomic<bool> usbConnected_{false};
    std::atomic<bool> wifiConnected_{false};
    std::atomic<bool> wifiDuplexActive_{false};
    std::atomic<bool> btConnected_{false};
    std::atomic<bool> vbCableFound_{false};
    std::atomic<bool> usbExpectedDisconnect_{false};
    std::atomic<bool> btExpectedDisconnect_{false};
    std::atomic<bool> lastDisconnectExpected_{false};

    std::atomic<int> battery_{-1};
    std::atomic<bool> muted_{false};
    std::atomic<float> micLevel_{0.0f};
    std::atomic<float> spkLevel_{0.0f};
    std::atomic<float> micGain_{1.0f};
    std::atomic<bool> noiseGate_{false};
    std::atomic<bool> echoInterlock_{true};
    std::atomic<bool> localMonitorEnabled_{false};

    std::mutex monitorOpMtx_;
    std::mutex wifiLoopbackMtx_;
    bool wifiLoopbackRunning_ = false;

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
