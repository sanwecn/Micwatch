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
#include <netioapi.h>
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
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "adb_path.hpp"
#include "config.hpp"
#include "control_worker.hpp"
#include "diagnostics.hpp"
#include "door_music.hpp"
#include "idle_wait_policy.hpp"
#include "monitor_logic.hpp"
#include "protocol.hpp"
#include "setup_logic.hpp"
#include "telemetry.hpp"
#include "transport_helpers.hpp"
#include "transport_ownership.hpp"
#include "ui_layout.hpp"
#include "wasapi_audio.hpp"
#include "wifi_crypto.hpp"
#include "wifi_downlink.hpp"
#include "wifi_key_ops.hpp"
#include "win32_text_file_utils.hpp"

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif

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

template <typename Fn> inline Fn getProcAddressTyped(HMODULE mod, const char* name) {
    if (!mod) return nullptr;
    FARPROC raw = GetProcAddress(mod, name);
    if (!raw) return nullptr;
    return reinterpret_cast<Fn>(reinterpret_cast<void*>(raw));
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

    auto pInit = getProcAddressTyped<FnInit>(hWinUsb, "WinUsb_Initialize");
    auto pFree = getProcAddressTyped<FnFree>(hWinUsb, "WinUsb_Free");
    auto pQueryIf = getProcAddressTyped<FnQueryIf>(hWinUsb, "WinUsb_QueryInterfaceSettings");
    auto pQueryPipe = getProcAddressTyped<FnQueryPipe>(hWinUsb, "WinUsb_QueryPipe");
    auto pSetPolicy = getProcAddressTyped<FnSetPolicy>(hWinUsb, "WinUsb_SetPipePolicy");
    auto pResetPipe = getProcAddressTyped<FnResetPipe>(hWinUsb, "WinUsb_ResetPipe");
    auto pAbortPipe = getProcAddressTyped<FnAbortPipe>(hWinUsb, "WinUsb_AbortPipe");
    auto pWritePipe = getProcAddressTyped<FnWritePipe>(hWinUsb, "WinUsb_WritePipe");
    auto pReadPipe = getProcAddressTyped<FnReadPipe>(hWinUsb, "WinUsb_ReadPipe");
    auto pGetOvl = getProcAddressTyped<FnGetOvl>(hWinUsb, "WinUsb_GetOverlappedResult");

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

inline void deleteLastWatchIp() {
    std::wstring path = getConfigDir() + L"\\last_ip.txt";
    DeleteFileW(path.c_str());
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

namespace detail {

template <typename Visitor> inline void forEachActiveIpv4UnicastAddress(Visitor&& visit) {
    ULONG bufLen = 16384;
    std::vector<uint8_t> buf(bufLen);
    constexpr ULONG kFlags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    DWORD ret =
        GetAdaptersAddresses(AF_INET, kFlags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &bufLen);
    if (ret == ERROR_BUFFER_OVERFLOW && bufLen > 0) {
        buf.resize(bufLen);
        ret = GetAdaptersAddresses(AF_INET, kFlags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()),
                                   &bufLen);
    }
    if (ret != NO_ERROR) {
        return;
    }

    const auto* addrs = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(buf.data());
    for (const auto* aa = addrs; aa != nullptr; aa = aa->Next) {
        if (aa->OperStatus != IfOperStatusUp) continue;
        if (aa->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (const auto* ua = aa->FirstUnicastAddress; ua != nullptr; ua = ua->Next) {
            if (!ua->Address.lpSockaddr || ua->Address.lpSockaddr->sa_family != AF_INET) continue;
            const auto* sin = reinterpret_cast<const sockaddr_in*>(ua->Address.lpSockaddr);
            visit(*aa, *ua, *sin);
        }
    }
}

} // namespace detail

/**
 * Enumerate active non-loopback local IPv4 network adapters for Bind IP selection.
 */
inline std::vector<NetAdapterInfo> listLocalIpv4Adapters() {
    std::vector<NetAdapterInfo> out;
    detail::forEachActiveIpv4UnicastAddress(
        [&](const IP_ADAPTER_ADDRESSES& aa, const IP_ADAPTER_UNICAST_ADDRESS& /*ua*/, const sockaddr_in& sin) {
            in_addr addr = sin.sin_addr;
            char ipBuf[INET_ADDRSTRLEN]{};
            if (!inet_ntop(AF_INET, &addr, ipBuf, sizeof(ipBuf))) return;
            if (std::strncmp(ipBuf, "127.", 4) == 0 || std::strcmp(ipBuf, "0.0.0.0") == 0) return;
            std::wstring ipW = utf8ToWide(ipBuf);
            bool dup =
                std::any_of(out.begin(), out.end(), [&](const NetAdapterInfo& existing) { return existing.ip == ipW; });
            if (!dup) {
                std::wstring name = (aa.FriendlyName && aa.FriendlyName[0] != L'\0') ? std::wstring(aa.FriendlyName)
                                                                                     : L"Network Adapter";
                out.push_back(NetAdapterInfo{name, ipW});
            }
        });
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

struct DeviceRefreshSnapshot {
    uint64_t generation = 0;
    bool startEngine = false;
    bool wasVbCableFound = false;
    bool nowVbCableFound = false;
    bool vbCableRepairAttempted = false;
    int vbCableEndpointsRepaired = 0;
    HRESULT vbCableRepairError = S_OK;
    std::vector<AudioDeviceInfo> outputs;
    std::vector<AudioDeviceInfo> loopbacks;
    std::vector<BtDeviceInfo> btDevices;
    std::vector<NetAdapterInfo> netAdapters;
};

/**
 * Main native 4-mode audio & transport engine.
 */
class NomiEngine {
public:
    NomiEngine()
        : wifiDiscWakeEvent_(CreateEventW(nullptr, FALSE, FALSE, nullptr)),
          wifiUplinkWakeEvent_(CreateEventW(nullptr, FALSE, FALSE, nullptr)),
          wifiDownlinkWakeEvent_(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
        lastWatchIp_ = loadLastWatchIp();
        {
            std::lock_guard<std::mutex> lk(wifiCryptoMtx_);
            bool pskLoaded = loadWifiPskDpapi(getConfigDir(), wifiPsk_);
            wifiPskReady_.store(pskLoaded, std::memory_order_release);
            wifiPskPendingConfirmation_.store(false, std::memory_order_release);
            wifiPskConfirmingGen_.store(0, std::memory_order_release);
            wifiPskPersistFailed_.store(false, std::memory_order_release);
            if (pskLoaded) {
                wifiPskGeneration_.fetch_add(1, std::memory_order_acq_rel);
                wifiPskFingerprint_ = wifiPskFingerprintWide(wifiPsk_);
            }
            crypto_detail::fillRandomBytes(wifiPcNonce_.data(), wifiPcNonce_.size());
        }
        audio_.setDiagnostics(&diag_);
    }

    ~NomiEngine() {
        setNotificationWindow(nullptr, 0, 0, 0);
        stop();
        {
            std::lock_guard<std::mutex> lk(wifiCryptoMtx_);
            if (activeWifiSession_) {
                activeWifiSession_->reset();
                activeWifiSession_.reset();
            }
            activeWifiPeerAddr_ = 0;
            activeWifiSessionPskGen_ = 0;
            pendingWifiHandshakes_.clear();
            crypto_detail::secureZero(wifiPsk_.data(), wifiPsk_.size());
            wifiPskReady_.store(false, std::memory_order_release);
            wifiPskPendingConfirmation_.store(false, std::memory_order_release);
            wifiPskConfirmingGen_.store(0, std::memory_order_release);
            wifiPskPersistFailed_.store(false, std::memory_order_release);
            wifiPskGeneration_.fetch_add(1, std::memory_order_acq_rel);
            wifiPskFingerprint_.clear();
        }
        if (wifiDiscWakeEvent_) {
            CloseHandle(wifiDiscWakeEvent_);
            wifiDiscWakeEvent_ = nullptr;
        }
        if (wifiUplinkWakeEvent_) {
            CloseHandle(wifiUplinkWakeEvent_);
            wifiUplinkWakeEvent_ = nullptr;
        }
        if (wifiDownlinkWakeEvent_) {
            CloseHandle(wifiDownlinkWakeEvent_);
            wifiDownlinkWakeEvent_ = nullptr;
        }
        WSACleanup();
    }

    void setNotificationWindow(HWND hwnd, UINT stateChangedMsg, UINT audioDevicesChangedMsg,
                               UINT devicesRefreshedMsg = 0) {
        stateChangedMsg_.store(stateChangedMsg, std::memory_order_release);
        devicesRefreshedMsg_.store(devicesRefreshedMsg, std::memory_order_release);
        notifyHwnd_.store(hwnd, std::memory_order_release);
        audio_.setNotificationWindow(hwnd, audioDevicesChangedMsg);
    }

    DiagRingBuffer* diagnosticsPtr() { return &diag_; }

    void setTelemetrySessionCallback(std::function<void(const TelemetrySessionSummary&)> cb) {
        std::lock_guard<std::mutex> lk(telemetryMtx_);
        telemetrySessionCb_ = std::move(cb);
    }

    void setPresenceWakeCallback(std::function<void(const PresenceWakeEvent&)> cb) {
        std::lock_guard<std::mutex> lk(presenceWakeMtx_);
        presenceWakeCb_ = std::move(cb);
    }

    void setDoorEventCallback(std::function<void(const DoorPressureEvent&)> cb) {
        std::lock_guard<std::mutex> lk(doorEventMtx_);
        doorEventCb_ = std::move(cb);
    }

    void setRoomCalibrationCallback(std::function<void(const RoomCalibrationResult&)> cb) {
        audio_.setRoomCalibrationCallback(std::move(cb));
    }

    void setRoomEqConfig(bool enabled, const std::array<float, RoomEqBank::kNumBands>& gainsDb) {
        audio_.setRoomEqConfig(enabled, gainsDb);
    }

    void setDoorSentinelConfig(bool enabled, DoorSentinelSensitivity sensitivity) {
        doorSentinelEnabled_.store(enabled, std::memory_order_release);
        doorSentinelSensitivity_.store(doorSentinelSensitivityToWireByte(sensitivity), std::memory_order_release);
        sendAcousticCmd(ACOUSTIC_CMD_SET_DOOR_SENTINEL, enabled ? 1u : 0u,
                        doorSentinelSensitivityToWireByte(sensitivity));
    }

    void setSensorLiveStreamEnabled(bool enabled) {
        bool prev = sensorLiveStreamEnabled_.exchange(enabled, std::memory_order_acq_rel);
        if (prev != enabled || enabled) {
            sendAcousticCmd(ACOUSTIC_CMD_SET_SENSOR_LIVE, enabled ? 1u : 0u, 0u);
        }
        if (!enabled) {
            {
                std::lock_guard<std::mutex> lk(sensorLiveMtx_);
                watchSensorLive_ = SensorLivePacket{};
            }
            sensorLiveSeq_.fetch_add(1, std::memory_order_release);
        }
    }

    uint64_t sensorLiveSequence() const noexcept { return sensorLiveSeq_.load(std::memory_order_acquire); }

    SensorLiveSnapshot getSensorLiveSnapshot() const {
        SensorLiveSnapshot snap{};
        const bool connected = usbConnected_.load(std::memory_order_relaxed) ||
                               wifiConnected_.load(std::memory_order_relaxed) ||
                               btConnected_.load(std::memory_order_relaxed);
        if (!connected) {
            return snap;
        }
        std::lock_guard<std::mutex> lk(sensorLiveMtx_);
        if (watchSensorLive_.capabilitiesKnown()) {
            snap.capabilitiesKnown = true;
            snap.lightSupported = watchSensorLive_.hwHasLight();
            snap.baroSupported = watchSensorLive_.hwHasPressure();
            snap.pausedOnWatch = watchSensorLive_.pausedOnWatch();
        }
        if (watchSensorLive_.hasLight()) {
            snap.lightValid = true;
            snap.currentLux = watchSensorLive_.currentLux;
            snap.baselineLux = watchSensorLive_.baselineLux;
        }
        if (watchSensorLive_.hasBaro()) {
            snap.baroValid = true;
            snap.baroDeltaPa = static_cast<float>(watchSensorLive_.baroDeltaDeciPa) / 10.0f;
            snap.baroThresholdPa = std::max(1.0f, static_cast<float>(watchSensorLive_.baroThresholdDeciPa) / 10.0f);
            snap.baroBaseHpa = static_cast<float>(watchSensorLive_.baroBaseHpa());
        }
        return snap;
    }

    RoomCalibrationFailure startRoomSweepCalibration() {
        const RoomCalibrationFailure preflight = evaluateRoomCalibrationPreflight(
            usbConnected_.load(std::memory_order_acquire), muted_.load(std::memory_order_acquire),
            audio_.isRoomSweepCalibrationActive());
        if (preflight != RoomCalibrationFailure::None) {
            return preflight;
        }
        audio_.startRoomSweepCalibration();
        if (!sendAcousticCmd(ACOUSTIC_CMD_START_RIR_SWEEP, 1u, 0u)) {
            audio_.cancelRoomSweepCalibration(RoomCalibrationFailure::SendFailed, false);
            return RoomCalibrationFailure::SendFailed;
        }
        return RoomCalibrationFailure::None;
    }

    bool cancelRoomSweepCalibration(RoomCalibrationFailure reason = RoomCalibrationFailure::Canceled,
                                    bool notifyWatch = true) {
        const bool wasActive = audio_.cancelRoomSweepCalibration(reason, true);
        if (notifyWatch && usbConnected_.load(std::memory_order_acquire)) {
            sendAcousticCmd(ACOUSTIC_CMD_CANCEL_RIR_SWEEP, ACOUSTIC_CANCEL_REASON_USER, 0u);
        }
        return wasActive;
    }

    bool pollRoomSweepTimeout() { return audio_.pollRoomSweepTimeout(); }

    bool isRoomSweepCalibrationActive() const noexcept { return audio_.isRoomSweepCalibrationActive(); }

    // All producers share one full-screen alert. Older CLI and pipe kind
    // prefixes are accepted at the input boundary only.
    WatchAlertEnqueueResult enqueueWatchAlert(const std::string& utf8Label) {
        if (!isAnyTransportConnected()) {
            return WatchAlertEnqueueResult::NotConnected;
        }
        ensureControlWorkerStarted();
        const bool queued = controlWorker_.enqueue([this, utf8Label]() {
            uint8_t payload[DESK_ALERT_HEADER_LEN + DESK_ALERT_MAX_LABEL_BYTES]{};
            size_t len = encodeDeskAlertPayload(DESK_ALERT_STRONG, utf8Label, payload, sizeof(payload));
            if (len == 0) return;
            if (!sendPayloadToActiveWatchOnWorker(TYPE_DESK_ALERT, payload, static_cast<uint16_t>(len))) {
                diag_.record(DiagSeverity::Warn, L"ALERT", L"WATCH_ALERT_DISPATCH_FAIL", L"socket_write=0");
            }
        });
        return queued ? WatchAlertEnqueueResult::Queued : WatchAlertEnqueueResult::QueueRejected;
    }

    bool sendWatchAlert(const std::string& utf8Label) {
        return enqueueWatchAlert(utf8Label) == WatchAlertEnqueueResult::Queued;
    }

    bool sendAcousticCmd(uint8_t cmd, uint8_t arg0, uint8_t arg1) {
        if (!isAnyTransportConnected()) {
            return false;
        }
        ensureControlWorkerStarted();
        return controlWorker_.enqueue([this, cmd, arg0, arg1]() {
            uint8_t payload[ACOUSTIC_CMD_PAYLOAD_LEN]{};
            size_t len = encodeAcousticCmdPayload(cmd, arg0, arg1, payload, sizeof(payload));
            if (len == 0) return;
            sendPayloadToActiveWatchOnWorker(TYPE_ACOUSTIC_CMD, payload, static_cast<uint16_t>(len));
        });
    }

    void setPresenceWakeEnabled(bool enabled) {
        presenceWakeEnabled_.store(enabled, std::memory_order_release);
        sendAcousticCmd(ACOUSTIC_CMD_SET_PRESENCE_WAKE, enabled ? 1u : 0u, 0u);
    }

    void recordPresenceWakeOutcome(bool wokeDisplay) {
        std::lock_guard<std::mutex> lk(telemetryMtx_);
        if (!sessionTelemetryActive_) return;
        ++sessionPresenceWakeSignals_;
        if (wokeDisplay) {
            ++sessionPresenceDisplayWakes_;
        }
    }

    TelemetrySessionSummary captureCurrentTelemetrySummary() {
        EngineStatus st = getStatus();
        TelemetrySessionSummary out;
        out.endedAtUtc = formatUtcTimestampNow();
        out.transport = st.activeTransport;
        out.modePref = mode_.load(std::memory_order_acquire);
        out.bufferPreset = st.bufferPreset;
        out.expectedDisconnect = true;
        out.liveSnapshot = true;
        out.batteryEnd = st.battery;
        const NoiseSuppressionMode ns = noiseSuppression_.load(std::memory_order_acquire);
        out.noiseSuppression = ns;
        out.noiseGate = (ns == NoiseSuppressionMode::LegacyGate);
        out.echoInterlock = echoInterlock_.load(std::memory_order_acquire);
        out.presenceWakeEnabled = presenceWakeEnabled_.load(std::memory_order_acquire);
        out.vbcableFound = st.vbcableFound;
        out.adbReachable = st.adbReachable;

        uint64_t diagSince = 0;
        {
            std::lock_guard<std::mutex> lk(telemetryMtx_);
            if (sessionTelemetryActive_) {
                ULONGLONG now = GetTickCount64();
                const auto totals = audio_.dropoutTotals();
                const auto drops = sessionDrops_.sample(totals.overflowDrops, totals.underruns);
                out.overflowDrops = drops.overflowDrops;
                out.underruns = drops.underruns;
                out.dropouts = drops.total();
                out.durationSec =
                    (now >= sessionStartMs_) ? static_cast<uint32_t>((now - sessionStartMs_) / 1000ULL) : 0u;
                out.batteryStart = sessionBatteryStart_;
                out.bufferMsAvg =
                    (sessionBufferSamples_ > 0)
                        ? static_cast<float>(sessionBufferSum_ / static_cast<double>(sessionBufferSamples_))
                        : st.bufferMs;
                out.bufferMsMax = std::max(sessionBufferMax_, st.bufferMs);
                out.presenceWakeSignals = sessionPresenceWakeSignals_;
                out.presenceDisplayWakes = sessionPresenceDisplayWakes_;
                out.watchTelemetryReceived = sessionWatchTelemetryReceived_;
                out.watch = sessionLatestWatchTelemetry_;
                diagSince = sessionDiagStartSeq_;
            } else {
                out.batteryStart = st.battery;
                out.bufferMsAvg = st.bufferMs;
                out.bufferMsMax = st.bufferMs;
            }
        }
        out.pcErrorCounts = aggregateDiagErrorCodes(diag_.snapshot(), diagSince);
        return out;
    }

    void refreshDevices(std::vector<AudioDeviceInfo>& outputs, std::vector<AudioDeviceInfo>& loopbacks,
                        std::vector<BtDeviceInfo>& btDevices) {
        bool vbCableFound = false;
        VbCableHealth health;
        audio_.enumerateDevices(outputs, loopbacks, vbCableFound, &health);
        btDevices = listPairedBluetoothDevices();
        const bool btPairedFound = !btDevices.empty();
        std::vector<std::wstring> vbCableOutputIds;
        for (const auto& out : outputs) {
            if (containsInsensitive(out.name, L"cable input")) {
                vbCableOutputIds.push_back(out.id);
            }
        }
        bool healthChanged = false;
        bool outputRouteChanged = false;
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            if (vbCableHealth_ != health) {
                vbCableHealth_ = health;
                healthChanged = true;
            }
            vbCableOutputIds_ = std::move(vbCableOutputIds);
            if (outputConfigured_) {
                const bool routed = isCurrentOutputVbCableLocked();
                outputRouteChanged = (outputIsVbCable_.exchange(routed, std::memory_order_acq_rel) != routed);
            }
        }
        bool foundChanged = (vbCableFound_.exchange(vbCableFound) != vbCableFound);
        bool btChanged = (btPairedDevicesFound_.exchange(btPairedFound, std::memory_order_acq_rel) != btPairedFound);
        if (foundChanged || healthChanged || outputRouteChanged || btChanged) {
            notifyStateChanged();
        }
    }

    uint64_t requestVbCableRepair() {
        const uint64_t gen = deviceRefreshGen_.fetch_add(1, std::memory_order_acq_rel) + 1;
        ensureControlWorkerStarted();
        controlWorker_.enqueueCoalesced(kCoalesceVbCableRepair, [this]() { runVbCableRepairOnWorker(); });
        return gen;
    }

    uint64_t requestDeviceRefresh(bool startEngine = false) {
        const uint64_t gen = deviceRefreshGen_.fetch_add(1, std::memory_order_acq_rel) + 1;
        if (startEngine) {
            pendingDeviceRefreshStartEngine_.store(true, std::memory_order_release);
        }
        ensureControlWorkerStarted();
        controlWorker_.enqueueCoalesced(kCoalesceDeviceRefresh, [this]() {
            const uint64_t latestGen = deviceRefreshGen_.load(std::memory_order_acquire);
            const bool shouldStart = pendingDeviceRefreshStartEngine_.exchange(false, std::memory_order_acq_rel);
            runDeviceRefreshOnWorker(latestGen, shouldStart);
        });
        return gen;
    }

    bool takeDeviceRefreshSnapshot(DeviceRefreshSnapshot& out) {
        std::lock_guard<std::mutex> lk(deviceSnapshotMtx_);
        if (!hasDeviceSnapshot_) {
            return false;
        }
        out = std::move(latestDeviceSnapshot_);
        hasDeviceSnapshot_ = false;
        return true;
    }

    bool isVbCableFound() const { return vbCableFound_.load(); }

    void start(const std::wstring& outputDeviceId, const std::wstring& loopbackDeviceId) {
        stopTransportsAndAudio();
        ensureControlWorkerStarted();
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            loopbackDeviceId_ = loopbackDeviceId;
        }
        localMonitorEnabled_.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lbLk(wifiLoopbackMtx_);
            wifiLoopbackRunning_ = false;
        }
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            currentOutputDeviceId_ = outputDeviceId;
            outputConfigured_ = true;
            outputIsVbCable_.store(isCurrentOutputVbCableLocked(), std::memory_order_release);
        }
        audio_.start(outputDeviceId);
        // Zero overhead in USB/BT: WASAPI Loopback is only started while Wi-Fi necklace mode is connected!
        wifiDownlinkQueue_.clear();
        subnetCache_.clear();
        subnetCacheGen_.fetch_add(1, std::memory_order_acq_rel);
        HANDLE notifyHandle = nullptr;
        if (NotifyIpInterfaceChange(AF_INET, &NomiEngine::onIpInterfaceChange, this, FALSE, &notifyHandle) ==
            NO_ERROR) {
            ipIfNotifyHandle_.store(notifyHandle, std::memory_order_release);
        }
        hasUsbSerials_.store(false, std::memory_order_release);
        usbHardwareScanRequested_.store(true, std::memory_order_release);
        if (wifiDiscWakeEvent_) ResetEvent(wifiDiscWakeEvent_);
        if (wifiUplinkWakeEvent_) ResetEvent(wifiUplinkWakeEvent_);
        if (wifiDownlinkWakeEvent_) ResetEvent(wifiDownlinkWakeEvent_);
        paused_.store(false, std::memory_order_release);
        running_.store(true, std::memory_order_release);

        adbTrackerThread_ = std::thread(&NomiEngine::adbTrackerLoop, this);
        adbWatchdogThread_ = std::thread(&NomiEngine::adbWatchdogLoop, this);
        usbStreamThread_ = std::thread(&NomiEngine::usbStreamLoop, this);
        wifiDiscThread_ = std::thread(&NomiEngine::wifiDiscoveryLoop, this);
        wifiUplinkThread_ = std::thread(&NomiEngine::wifiUplinkLoop, this);
        wifiDownlinkThread_ = std::thread(&NomiEngine::wifiDownlinkLoop, this);
        btThread_ = std::thread(&NomiEngine::btStreamLoop, this);
    }

    void stop() {
        signalTransportShutdown();

        // Stop and join the control and watch-app workers after signaling shutdown so any blocked
        // control write or in-flight ADB subprocess unblocks immediately and any in-flight DPAPI key
        // persistence completes cleanly without truncation.
        controlWorker_.stop();
        wifiKeyOps_.cancelIfInFlight();
        usbMetaWorker_.stop();
        watchAppWorker_.stop();

        stopTransportsAndAudio(false);

        {
            std::lock_guard<std::mutex> lk(deviceSnapshotMtx_);
            hasDeviceSnapshot_ = false;
            latestDeviceSnapshot_ = DeviceRefreshSnapshot{};
        }
    }

    bool isPaused() const { return paused_.load(std::memory_order_acquire); }

    void setPaused(bool paused) {
        if (paused_.exchange(paused, std::memory_order_acq_rel) == paused) {
            return;
        }
        if (paused) {
            clearEchoBlockedState();
            usbExpectedDisconnect_.store(true, std::memory_order_release);
            btExpectedDisconnect_.store(true, std::memory_order_release);
            lastDisconnectExpected_.store(true, std::memory_order_release);
            closeSocketAtomic(usbStreamSock_);
            closeSocketAtomic(btSock_);
            notifyUsbWake();
            notifyAdbWatchdog(false);
            notifyWifiWake();
            notifyBtWake();
            ensureControlWorkerStarted();
            controlWorker_.enqueueCoalesced(kCoalescePause, [this]() {
                if (paused_.load(std::memory_order_acquire)) {
                    disconnectWifi(true);
                }
            });
        } else {
            usbKick_.fetch_add(1, std::memory_order_acq_rel);
            wifiProbeSeq_.fetch_add(1, std::memory_order_acq_rel);
            notifyAdbTracker();
            notifyUsbWake();
            notifyAdbWatchdog(isUsbAllowed(mode_.load(std::memory_order_acquire)));
            notifyWifiWake();
            notifyBtWake();
        }
        notifyStateChanged();
    }

    void setMode(ModePref mode) {
        if (mode_.exchange(mode, std::memory_order_acq_rel) != mode) {
            audio_.resetNoiseSuppressor();
            if (mode != ModePref::Wifi && mode != ModePref::Auto) {
                clearEchoBlockedState();
            }
        }
        const bool isPausedNow = paused_.load(std::memory_order_acquire);
        // Kick active sockets immediately so transport loops abort without blocking the UI thread
        if (mode == ModePref::Wifi || mode == ModePref::WifiMic || mode == ModePref::Bluetooth) {
            usbExpectedDisconnect_.store(true, std::memory_order_release);
            closeSocketAtomic(usbStreamSock_);
        }
        if (mode != ModePref::Bluetooth) {
            btExpectedDisconnect_.store(true, std::memory_order_release);
            closeSocketAtomic(btSock_);
        }
        if (!isPausedNow && isUsbAllowed(mode)) {
            usbKick_.fetch_add(1, std::memory_order_acq_rel);
            if (!adbReachable_.load() && !adbMissing_.load()) {
                closeSocketAtomic(adbTrackSock_);
                notifyAdbTracker();
            }
        }
        notifyUsbWake();
        notifyAdbWatchdog(!isPausedNow && isUsbAllowed(mode));
        notifyWifiWake();
        notifyBtWake();
        ensureControlWorkerStarted();
        controlWorker_.enqueueCoalesced(kCoalesceMode, [this]() { applyModeOnWorker(); });
    }

    void reconnectUsb() {
        if (paused_.load(std::memory_order_acquire)) {
            return;
        }
        lastAdbStartAttemptMs_.store(0);
        lastAdbRecoveryMs_.store(0);
        offlineSinceMs_.store(0);
        ghostUsbSinceMs_.store(0);
        adbRecoveryAttempts_.store(0);
        adbMissing_.store(false);
        adbRetryRequested_.store(true);
        if (!watchAppInstalling_.load(std::memory_order_acquire)) {
            std::lock_guard<std::mutex> lk(statusMtx_);
            usbDeviceMetaCache_.clear();
            usbMetaProbeBackoff_.clear();
            doorMusicProbedBySerial_.clear();
            watchAppProbedSerial_.clear();
            watchAppState_ = WatchAppState::Unknown;
            watchAppInstallErrorId_ = StrId::Count;
        }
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
        if (paused_.load(std::memory_order_acquire) || usbConnected_.load(std::memory_order_acquire)) {
            return;
        }
        reconnectUsb();
    }

    void onSystemUsbOrPowerEvent() {
        // Called from WM_DEVICECHANGE / WM_POWERBROADCAST (strictly non-blocking!).
        // SetupDiGetClassDevsW hardware scan is offloaded onto adbWatchdogLoop.
        invalidateSubnetBroadcastCache();
        usbKick_.fetch_add(1, std::memory_order_acq_rel);
        if (!usbConnected_.load(std::memory_order_acquire)) {
            lastAdbRecoveryMs_.store(0, std::memory_order_release);
            if (ghostUsbSinceMs_.load(std::memory_order_acquire) > 0) {
                ghostUsbSinceMs_.store(1, std::memory_order_release);
            }
        }
        notifyAdbTracker();
        notifyUsbWake();
        notifyAdbWatchdog(true);
    }

    void setOutputDevice(const std::wstring& devId) {
        bool routeChanged = false;
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            currentOutputDeviceId_ = devId;
            outputConfigured_ = true;
            const bool routed = isCurrentOutputVbCableLocked();
            routeChanged = (outputIsVbCable_.exchange(routed, std::memory_order_acq_rel) != routed);
        }
        audio_.setOutputDevice(devId);
        if (routeChanged) {
            notifyStateChanged();
        }
    }

    void setLoopbackDevice(const std::wstring& devId) {
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            loopbackDeviceId_ = devId;
        }
        audio_.setLoopbackDevice(devId);
    }

    void setMonitorDevice(const std::wstring& devId) { audio_.setMonitorDevice(devId); }

    void setLocalMonitor(bool enabled) {
        if (enabled) {
            clearEchoBlockedState();
        }
        ensureControlWorkerStarted();
        controlWorker_.enqueueCoalesced(kCoalesceLocalMonitor,
                                        [this, enabled]() { applyLocalMonitorOnWorker(enabled); });
    }

    void setUsbTargetSerial(const std::string& serial) {
        bool disconnectActive = false;
        std::string serialToProbe;
        std::string doorMusicSerialToProbe;
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            usbTargetSerial_ = serial;
            const UsbTargetResolution target = resolveUsbTarget(usbDevices_, usbTargetSerial_);
            if (!activeUsbSerial_.empty() && ((!serial.empty() && activeUsbSerial_ != serial) ||
                                              (!target.serial.empty() && activeUsbSerial_ != target.serial))) {
                disconnectActive = true;
            }
            if (!watchAppInstalling_.load(std::memory_order_acquire)) {
                watchAppProbedSerial_.clear();
                watchAppState_ = WatchAppState::Unknown;
                watchAppInstallErrorId_ = StrId::Count;
                if (!target.serial.empty()) {
                    watchAppProbedSerial_ = target.serial;
                    serialToProbe = target.serial;
                }
            }
            const std::string apkTarget = resolveApkInstallTarget(usbDevices_, usbTargetSerial_);
            if (!apkTarget.empty() && doorMusicProbedBySerial_.find(apkTarget) == doorMusicProbedBySerial_.end()) {
                doorMusicSerialToProbe = apkTarget;
            }
        }
        if (disconnectActive) {
            usbExpectedDisconnect_.store(true, std::memory_order_release);
            closeSocketAtomic(usbStreamSock_);
        }
        if (!serialToProbe.empty()) {
            scheduleWatchAppProbe(serialToProbe);
        }
        if (!doorMusicSerialToProbe.empty()) {
            scheduleDoorMusicProbe(doorMusicSerialToProbe);
        }
        usbKick_.fetch_add(1, std::memory_order_acq_rel);
        notifyUsbWake();
        notifyStateChanged();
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
        btExpectedDisconnect_.store(true, std::memory_order_release);
        closeSocketAtomic(btSock_);
        notifyBtWake();
    }

    void setWifiConfig(const std::string& manualIp, uint16_t uplinkPort, const std::string& bindIp) {
        uint16_t normalizedPort = (uplinkPort >= 1024 && uplinkPort <= 65535) ? uplinkPort : UDP_UPLINK_PORT;
        uint32_t parsedManualAddr = parseManualIpv4Addr(manualIp);
        bool bindChanged = false;
        bool manualChanged = false;
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            bindChanged = (wifiConfiguredUplinkPort_ != normalizedPort) || (wifiBindIp_ != bindIp);
            manualChanged = (wifiManualIp_ != manualIp);
            wifiManualIp_ = manualIp;
            wifiManualAddr_.store(parsedManualAddr, std::memory_order_release);
            wifiConfiguredUplinkPort_ = normalizedPort;
            wifiBindIp_ = bindIp;
        }
        if (!bindChanged && !manualChanged) {
            return;
        }
        if (bindChanged) {
            pendingWifiBindChange_.store(true, std::memory_order_release);
        }
        if (manualChanged) {
            pendingWifiManualChange_.store(true, std::memory_order_release);
        }
        ensureControlWorkerStarted();
        controlWorker_.enqueueCoalesced(kCoalesceWifiConfig, [this]() { applyWifiConfigOnWorker(); });
    }

    void setMicGain(float g) { micGain_.store(std::clamp(g, 0.2f, 4.0f)); }
    void setSpeakerGain(float g) { audio_.speakerGain.store(std::clamp(g, 0.1f, 2.5f)); }
    void setMonitorGain(float g) { audio_.monitorGain.store(clampMonitorGain(g), std::memory_order_relaxed); }
    void setNoiseSuppression(NoiseSuppressionMode mode) {
        if (noiseSuppression_.exchange(mode, std::memory_order_acq_rel) != mode) {
            audio_.resetNoiseSuppressor();
        }
    }
    void setRnnoiseStrength(float strength) {
        rnnoiseStrength_.store(std::isfinite(strength) ? std::clamp(strength, 0.0f, 1.0f) : 1.0f,
                               std::memory_order_relaxed);
    }
    void setLegacyGateThreshold(float threshold) {
        legacyGateThreshold_.store(std::isfinite(threshold) ? std::clamp(threshold, 0.005f, 0.080f) : 0.015f,
                                   std::memory_order_relaxed);
    }
    void setEchoInterlock(bool en) {
        echoInterlock_.store(en, std::memory_order_release);
        if (!en) {
            clearEchoBlockedState();
            notifyStateChanged();
        }
    }
    void setBufferPreset(BufferPreset preset) { audio_.setBufferPreset(preset); }

    bool isWifiPaired() const { return wifiPskReady_.load(std::memory_order_acquire); }

    /**
     * Derives a 256-bit Wi-Fi PSK from a validated 6-digit pairing code and activates it
     * transiently on controlWorker_. When expectedGen == 0 (first activation), requires
     * the engine to still be unpaired; when expectedGen > 0 (refresh), requires that the
     * exact pending generation is still active, unconfirmed, not saving, and not save-failed.
     * Returns a monotonic request ID (> 0) on acceptance, or 0 if another Wi-Fi key operation
     * is already in-flight or the worker cannot accept work.
     */
    uint64_t setWifiPairingCode(const std::string& pairingCode, uint64_t expectedGen = 0) {
        auto secretCode = std::make_shared<SensitiveString>(pairingCode);
        return dispatchWifiKeyOpOnWorker(
            controlWorker_, wifiKeyOps_, WifiKeyOpKind::SetPairingCode, [this]() { ensureControlWorkerStarted(); },
            [this]() { notifyStateChanged(); },
            [this, secretCode, expectedGen](bool& /*outUsbSynced*/) {
                return runSetWifiPairingCodeOnWorker(*secretCode, expectedGen);
            });
    }

    /**
     * Generates a fresh 256-bit Wi-Fi PSK, persists it via Windows DPAPI, disconnects any
     * existing Wi-Fi session, and syncs immediately over USB if connected — asynchronously
     * on controlWorker_. Returns a monotonic request ID (> 0) on acceptance, or 0 if busy.
     */
    uint64_t rotateWifiKey() {
        return dispatchWifiKeyOpOnWorker(
            controlWorker_, wifiKeyOps_, WifiKeyOpKind::RotateKey, [this]() { ensureControlWorkerStarted(); },
            [this]() { notifyStateChanged(); },
            [this](bool& outUsbSynced) { return runRotateWifiKeyOnWorker(outUsbSynced); });
    }

    /**
     * Unpairs Wi-Fi by erasing DPAPI PSK storage, clearing in-memory key material and peer cache,
     * and disconnecting any active Wi-Fi session — asynchronously on controlWorker_.
     * Returns a monotonic request ID (> 0) on acceptance, or 0 if busy.
     */
    uint64_t unpairWifi() {
        return dispatchWifiKeyOpOnWorker(
            controlWorker_, wifiKeyOps_, WifiKeyOpKind::Unpair, [this]() { ensureControlWorkerStarted(); },
            [this]() { notifyStateChanged(); },
            [this](bool& /*outUsbSynced*/) {
                runUnpairWifiOnWorker();
                return true;
            });
    }

    /**
     * Cancels a single-click pending Wi-Fi pairing ONLY if the exact expectedGen is still
     * unconfirmed and not currently being persisted. If the pairing was already confirmed,
     * is being saved, or has moved to another generation, preserves the current key and
     * notifies the UI to refresh.
     */
    uint64_t cancelPendingWifiPairing(uint64_t expectedGen) {
        return dispatchWifiKeyOpOnWorker(
            controlWorker_, wifiKeyOps_, WifiKeyOpKind::CancelPendingPairing,
            [this]() { ensureControlWorkerStarted(); }, [this]() { notifyStateChanged(); },
            [this, expectedGen](bool& /*outUsbSynced*/) { return runCancelPendingWifiPairingOnWorker(expectedGen); });
    }

    /**
     * Retries persisting the active confirmed-in-memory Wi-Fi PSK to Windows DPAPI
     * asynchronously on controlWorker_. Returns a monotonic request ID (> 0) on acceptance,
     * or 0 if busy.
     */
    uint64_t retryPersistWifiKey() {
        return dispatchWifiKeyOpOnWorker(
            controlWorker_, wifiKeyOps_, WifiKeyOpKind::PersistKey, [this]() { ensureControlWorkerStarted(); },
            [this]() { notifyStateChanged(); },
            [this](bool& /*outUsbSynced*/) { return runRetryPersistWifiKeyOnWorker(); });
    }

    /** Clears the non-blocking Wi-Fi discovery key mismatch hint immediately. */
    void clearWifiKeyMismatch() {
        bool cleared = false;
        {
            std::lock_guard<std::mutex> lk(wifiCryptoMtx_);
            wifiMismatchTracker_.reset();
            cleared = wifiKeyMismatch_.exchange(false, std::memory_order_acq_rel);
        }
        if (cleared) {
            notifyStateChanged();
        }
    }

    bool sendStreamPacket(SOCKET s, uint8_t type, uint8_t flags, uint8_t byte4, uint8_t srKhz) {
        return sendStreamPacketWithPayload(s, type, flags, byte4, srKhz, nullptr, 0);
    }

    bool sendStreamPacketWithPayload(SOCKET s, uint8_t type, uint8_t flags, uint8_t byte4, uint8_t srKhz,
                                     const uint8_t* payload, uint16_t payloadLen) {
        if (s == INVALID_SOCKET || payloadLen > 4096u) return false;
        std::lock_guard<std::mutex> lk(ctrlWriteMtx_);
        uint8_t hdr[8] = {MAGIC_0,
                          MAGIC_1,
                          type,
                          flags,
                          byte4,
                          srKhz,
                          static_cast<uint8_t>((payloadLen >> 8) & 0xFFu),
                          static_cast<uint8_t>(payloadLen & 0xFFu)};
        if (!sendAll(s, hdr, sizeof(hdr))) return false;
        if (payload && payloadLen > 0) {
            return sendAll(s, payload, payloadLen);
        }
        return true;
    }

    bool toggleWatchMute() {
        if (!isAnyTransportConnected()) {
            return false;
        }
        ensureControlWorkerStarted();
        return controlWorker_.enqueue([this]() { applyToggleWatchMuteOnWorker(); });
    }

    bool setDoorMusic(const std::wstring& path, const std::string& serial, std::function<void(StrId)> done) {
        ensureWatchAppWorkerStarted();
        return watchAppWorker_.enqueue(
            [this, path, serial, done = std::move(done)]() { done(setDoorMusicOnWorker(path, serial)); });
    }

    DoorMusicProbeSnapshot getDoorMusicProbeSnapshot(const std::string& serial) {
        if (serial.empty()) return {};
        std::lock_guard<std::mutex> lk(statusMtx_);
        DoorMusicProbeSnapshot snap;
        const auto epIt = usbConnectionEpochBySerial_.find(serial);
        if (epIt != usbConnectionEpochBySerial_.end()) {
            snap.connectionEpoch = epIt->second;
        }
        const auto it = doorMusicProbedBySerial_.find(serial);
        if (it != doorMusicProbedBySerial_.end()) {
            snap.presence = it->second;
        }
        return snap;
    }

    DoorMusicPresence getDoorMusicProbedPresence(const std::string& serial) {
        return getDoorMusicProbeSnapshot(serial).presence;
    }

    void requestDoorMusicProbe(const std::string& serial) { scheduleDoorMusicProbe(serial); }

    bool installWatchApk(const std::wstring& apkPath, const std::string& targetSerial) {
        if (apkPath.empty()) {
            return false;
        }
        bool expected = false;
        if (!watchAppInstalling_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
            return false;
        }
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            watchAppInstallErrorId_ = StrId::Count;
        }
        notifyStateChanged();
        ensureWatchAppWorkerStarted();
        if (!watchAppWorker_.enqueueCoalesced(kCoalesceWatchAppInstall, [this, apkPath, targetSerial]() {
                runInstallWatchApkOnWorker(apkPath, targetSerial);
            })) {
            watchAppInstalling_.store(false, std::memory_order_release);
            notifyStateChanged();
            return false;
        }
        return true;
    }

    LiveMeters getLiveMeters() const noexcept {
        LiveMeters m;
        m.echoBlocked = isEchoBlockedNow(GetTickCount64());
        m.micLevel = micLevel_.load(std::memory_order_relaxed);
        m.micPeakDbfs = micPeakDbfs_.load(std::memory_order_relaxed);
        m.micClipCount = micClipCount_.load(std::memory_order_relaxed);
        m.spkLevel = spkLevel_.load(std::memory_order_relaxed);
        m.connected = !paused_.load(std::memory_order_relaxed) &&
                      (transportOwnership_.activeTransport() != ActiveTransport::None);
        m.muted = muted_.load(std::memory_order_relaxed);
        m.bufferMs = audio_.getBufferMs();
        m.battery = battery_.load(std::memory_order_relaxed);
        return m;
    }

    EngineStatus getStatus() {
        EngineStatus st;
        st.vbcableFound = vbCableFound_.load();
        st.outputIsVbCable = outputIsVbCable_.load(std::memory_order_acquire);
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            st.vbCableHealth = vbCableHealth_;
        }
        st.adbReachable = adbReachable_.load();
        st.adbMissing = adbMissing_.load();
        st.usbHardwarePresent = usbHardwarePresent_.load();
        st.watchAppInstalling = watchAppInstalling_.load(std::memory_order_acquire);
        st.outputPaused = audio_.isOutputPaused();
        st.localMonitorActive = localMonitorEnabled_.load(std::memory_order_acquire);
        st.localMonitorSuppressed = audio_.isMonitorSuppressed();
        st.localMonitorPlaying = st.localMonitorActive && !st.localMonitorSuppressed && audio_.isMonitorPlaying();
        st.battery = battery_.load();
        st.muted = muted_.load();
        st.echoBlocked = isEchoBlockedNow(GetTickCount64());
        st.micLevel = micLevel_.load();
        st.spkLevel = spkLevel_.load();
        st.bufferMs = audio_.getBufferMs();
        st.bufferPreset = audio_.getBufferPreset();
        DropoutStats dropStats = audio_.sampleDropoutStats(GetTickCount64());
        st.overflowDrops = dropStats.overflowDrops;
        st.underruns = dropStats.underruns;
        st.dropouts = dropStats.total();
        st.wifiUplinkPort = activeWifiUplinkPort_.load(std::memory_order_acquire);
        st.paused = paused_.load(std::memory_order_acquire);
        st.lastDisconnectExpected = lastDisconnectExpected_.load(std::memory_order_acquire);
        {
            std::lock_guard<std::mutex> lk(wifiCryptoMtx_);
            const uint64_t nowMs = GetTickCount64();
            bool paired = wifiPskReady_.load(std::memory_order_acquire);
            if (wifiMismatchTracker_.expireIfNeeded(nowMs)) {
                wifiKeyMismatch_.store(false, std::memory_order_release);
            }
            const bool mismatchActive = paired && wifiMismatchTracker_.isActive(nowMs);
            wifiKeyMismatch_.store(mismatchActive, std::memory_order_release);
            const uint64_t curGen = wifiPskGeneration_.load(std::memory_order_acquire);
            st.wifiPaired = paired;
            st.wifiPairingPending = paired && wifiPskPendingConfirmation_.load(std::memory_order_acquire);
            st.wifiKeyPersistInFlight =
                paired && curGen != 0 && wifiPskConfirmingGen_.load(std::memory_order_acquire) == curGen;
            st.wifiKeyPersistFailed = paired && wifiPskPersistFailed_.load(std::memory_order_acquire);
            st.wifiPskGeneration = paired ? curGen : 0;
            st.wifiKeyIdHex = paired ? wifiPskFingerprint_ : L"";
            st.wifiKeySyncPending = paired && wifiKeySyncPending_.load(std::memory_order_acquire);
            st.wifiKeyMismatch = mismatchActive;
        }
        st.wifiKeyOp = wifiKeyOps_.getStatus();

        const ActiveTransport ownedTransport = transportOwnership_.activeTransport();
        StatusCopyInput in;
        in.paused = st.paused;
        in.usbConnected = (ownedTransport == ActiveTransport::Usb);
        in.wifiConnected = isWifiTransport(ownedTransport);
        in.wifiDuplexActive = (ownedTransport == ActiveTransport::WifiDuplex);
        in.localMonitorActive = st.localMonitorActive;
        in.localMonitorSuppressed = st.localMonitorSuppressed;
        in.localMonitorPlaying = st.localMonitorPlaying;
        in.btConnected = (ownedTransport == ActiveTransport::Bluetooth);
        in.hasPairedBtDevice = btPairedDevicesFound_.load(std::memory_order_acquire);
        in.wifiPaired = st.wifiPaired;
        in.mode = mode_.load();
        in.adbReachable = st.adbReachable;
        in.adbMissing = st.adbMissing;
        in.usbHardwarePresent = st.usbHardwarePresent;
        in.wifiPortFallbackActive = wifiPortFallbackActive_.load(std::memory_order_acquire);
        in.wifiUplinkPort = st.wifiUplinkPort;

        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            st.usbDevices = usbDevices_;
            const UsbTargetResolution usbTarget = resolveUsbTarget(usbDevices_, usbTargetSerial_);
            in.hasUsbDevice = !usbTarget.serial.empty();
            st.hasOnlineUsbDevice = in.hasUsbDevice;
            if (!usbTarget.serial.empty()) {
                in.firstUsbSerial = utf8ToWide(usbTarget.serial);
            }
            if (!activeUsbSerial_.empty()) {
                in.activeUsbSerial = utf8ToWide(activeUsbSerial_);
            }
            in.usbDiagState = (usbDiagStateId_ != StrId::Count) ? std::wstring(tr(usbDiagStateId_)) : L"";
            if (!wifiPeerIp_.empty()) {
                in.wifiPeerIp = utf8ToWide(wifiPeerIp_);
            }
            std::wstring wifiErr;
            if (wifiErrorId_ != StrId::Count) {
                wifiErr = std::wstring(tr(wifiErrorId_)) + wifiErrorDetail_;
            }
            st.wifiError = wifiErr;
            in.wifiError = std::move(wifiErr);
            const bool usbReadyForAppCheck = st.adbReachable && in.hasUsbDevice && !in.usbConnected;
            st.watchAppMissing = usbReadyForAppCheck && (watchAppState_ == WatchAppState::Missing) &&
                                 !resolveApkInstallTarget(usbDevices_, usbTargetSerial_).empty();
            st.watchAppInstallError = (usbReadyForAppCheck && watchAppInstallErrorId_ != StrId::Count)
                                          ? std::wstring(tr(watchAppInstallErrorId_))
                                          : L"";
        }
        in.watchAppMissing = st.watchAppMissing;
        in.watchAppInstalling = st.watchAppInstalling;
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            in.btMacStr = btMacStr_;
            if (!wifiManualIp_.empty()) {
                in.wifiManualIp = utf8ToWide(wifiManualIp_);
            }
        }

        diag_.getActiveError(st.errorCode, st.errorSummary);
        in.errorCode = st.errorCode;
        populatePlainStatusCopy(in, st);
        return st;
    }

    std::vector<DiagEvent> getDiagnosticEvents() const { return diag_.snapshot(); }

private:
    static constexpr uint32_t kCoalesceMode = 1;
    static constexpr uint32_t kCoalesceLocalMonitor = 2;
    static constexpr uint32_t kCoalesceWifiConfig = 3;
    static constexpr uint32_t kCoalescePause = 9;
    static constexpr uint32_t kCoalesceDeviceRefresh = 5;
    static constexpr uint32_t kCoalesceVbCableRepair = 6;
    static constexpr uint32_t kCoalesceWatchAppProbe = 7;
    static constexpr uint32_t kCoalesceWatchAppInstall = 8;
    static constexpr uint32_t kCoalesceUsbMetaProbe = 10;
    static constexpr uint32_t kCoalesceDoorMusicProbe = 11;

    enum class WatchAppState : uint8_t { Unknown = 0, Installed = 1, Missing = 2 };

    static void disableUdpConnReset(SOCKET s) {
        if (s == INVALID_SOCKET) return;
        DWORD bytesRet = 0;
        BOOL newBehavior = FALSE;
        WSAIoctl(s, SIO_UDP_CONNRESET, &newBehavior, sizeof(newBehavior), nullptr, 0, &bytesRet, nullptr, nullptr);
    }

    void ensureControlWorkerStarted() {
        controlWorker_.start(
            [this]() {
                HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                controlWorkerComInit_ = SUCCEEDED(hr);
            },
            [this]() {
                if (controlWorkerComInit_) {
                    CoUninitialize();
                    controlWorkerComInit_ = false;
                }
            });
    }

    void ensureWatchAppWorkerStarted() { watchAppWorker_.start(); }
    void ensureUsbMetaWorkerStarted() { usbMetaWorker_.start(); }

    void signalTransportShutdown() {
        usbExpectedDisconnect_.store(true, std::memory_order_release);
        btExpectedDisconnect_.store(true, std::memory_order_release);
        running_.store(false, std::memory_order_release);
        HANDLE notifyHandle = ipIfNotifyHandle_.exchange(nullptr, std::memory_order_acq_rel);
        if (notifyHandle != nullptr) {
            CancelMibChangeNotify2(notifyHandle);
        }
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
        notifyWifiDownlinkWake();
        notifyBtWake();
    }

    void resetWifiCryptoSessionLocked() {
        if (activeWifiSession_) {
            activeWifiSession_->reset();
            activeWifiSession_.reset();
        }
        activeWifiPeerAddr_ = 0;
        activeWifiSessionPskGen_ = 0;
        pendingWifiHandshakes_.clear();
        wifiMismatchTracker_.reset();
        wifiKeyMismatch_.store(false, std::memory_order_release);
    }

    bool updateWatchTelemetry(uint8_t battery, uint8_t flags) {
        bool telemetryChanged = false;
        int nextBatt = static_cast<int>(battery);
        if (battery_.exchange(nextBatt) != nextBatt) telemetryChanged = true;
        bool isMuted = (flags & FLAG_MUTED) != 0;
        if (muted_.exchange(isMuted) != isMuted) {
            audio_.resetNoiseSuppressor();
            if (isMuted && audio_.isRoomSweepCalibrationActive()) {
                audio_.cancelRoomSweepCalibration(RoomCalibrationFailure::WatchMuted, true);
                if (usbConnected_.load(std::memory_order_acquire)) {
                    sendAcousticCmd(ACOUSTIC_CMD_CANCEL_RIR_SWEEP, ACOUSTIC_CANCEL_REASON_MIC_MUTED, 0u);
                }
            }
            telemetryChanged = true;
        }
        if (telemetryChanged) {
            notifyStateChanged();
        }
        return isMuted;
    }

    template <typename PacketHandler>
    bool drainNonBlockingUdpPackets(SOCKET s, uint32_t bindSeq, char* rxBuf, int rxBufLen, PacketHandler&& onPacket) {
        while (running_.load(std::memory_order_acquire) && wifiBindSeq_.load(std::memory_order_acquire) == bindSeq) {
            sockaddr_in from{};
            int fromLen = sizeof(from);
            int n = recvfrom(s, rxBuf, rxBufLen, 0, reinterpret_cast<sockaddr*>(&from), &fromLen);
            if (n < 0) {
                int wsaErr = WSAGetLastError();
                if (wsaErr == WSAEWOULDBLOCK) {
                    return false;
                }
                if (wsaErr == WSAECONNRESET) {
                    continue;
                }
                if (wsaErr == WSAENOTSOCK || wsaErr == WSAEINTR || wsaErr == WSAESHUTDOWN) {
                    return true;
                }
                return false;
            }
            if (n == 0) {
                continue;
            }
            if (!onPacket(from, n)) {
                return false;
            }
        }
        return false;
    }

    void stopTransportsAndAudio(bool signalShutdown = true) {
        if (signalShutdown) {
            signalTransportShutdown();
        }

        if (adbTrackerThread_.joinable()) adbTrackerThread_.join();
        if (adbWatchdogThread_.joinable()) adbWatchdogThread_.join();
        if (usbStreamThread_.joinable()) usbStreamThread_.join();
        if (wifiDiscThread_.joinable()) wifiDiscThread_.join();
        if (wifiUplinkThread_.joinable()) wifiUplinkThread_.join();
        if (wifiDownlinkThread_.joinable()) wifiDownlinkThread_.join();
        if (btThread_.joinable()) btThread_.join();

        flushPendingSaveWatchIp();

        localMonitorEnabled_.store(false, std::memory_order_release);
        audio_.stop();
        wifiDownlinkQueue_.clear();
        {
            std::lock_guard<std::mutex> lbLk(wifiLoopbackMtx_);
            wifiLoopbackRunning_ = false;
        }
    }

    void notifyStateChanged() const {
        HWND hwnd = notifyHwnd_.load(std::memory_order_acquire);
        UINT msg = stateChangedMsg_.load(std::memory_order_acquire);
        if (hwnd && msg != 0) {
            PostMessageW(hwnd, msg, 0, 0);
        }
    }

    void notifyDevicesRefreshed(uint64_t generation) const {
        HWND hwnd = notifyHwnd_.load(std::memory_order_acquire);
        UINT msg = devicesRefreshedMsg_.load(std::memory_order_acquire);
        if (hwnd && msg != 0) {
            PostMessageW(hwnd, msg, static_cast<WPARAM>(generation), 0);
        }
    }

    void runVbCableRepairOnWorker() {
        auto res = audio_.repairVbCableEndpoints();
        if (res.endpointsRepaired > 0) {
            diag_.record(DiagSeverity::Info, L"WASAPI_VBCABLE", L"VBCABLE_REPAIRED",
                         L"Repaired " + std::to_wstring(res.endpointsRepaired) + L" endpoint(s)");
        } else if (FAILED(res.lastError)) {
            diag_.record(DiagSeverity::Warn, L"WASAPI_VBCABLE", L"VBCABLE_REPAIR_FAIL",
                         L"hr=" + formatHresultHex(static_cast<uint32_t>(res.lastError)));
        }
        // An earlier queued refresh may already have published the request generation.
        // Give repair completion its own generation so the UI cannot drop it as a duplicate.
        const uint64_t latestGen = deviceRefreshGen_.fetch_add(1, std::memory_order_acq_rel) + 1;
        const bool shouldStart = pendingDeviceRefreshStartEngine_.exchange(false, std::memory_order_acq_rel);
        runDeviceRefreshOnWorker(latestGen, shouldStart, /*vbCableRepairAttempted=*/true, res.endpointsRepaired,
                                 res.lastError);
    }

    void runDeviceRefreshOnWorker(uint64_t generation, bool startEngine, bool vbCableRepairAttempted = false,
                                  int vbCableEndpointsRepaired = 0, HRESULT vbCableRepairError = S_OK) {
        DeviceRefreshSnapshot snap;
        snap.generation = generation;
        snap.startEngine = startEngine;
        snap.wasVbCableFound = vbCableFound_.load(std::memory_order_acquire);
        snap.vbCableRepairAttempted = vbCableRepairAttempted;
        snap.vbCableEndpointsRepaired = vbCableEndpointsRepaired;
        snap.vbCableRepairError = vbCableRepairError;
        refreshDevices(snap.outputs, snap.loopbacks, snap.btDevices);
        snap.nowVbCableFound = vbCableFound_.load(std::memory_order_acquire);
        snap.netAdapters = listLocalIpv4Adapters();
        {
            std::lock_guard<std::mutex> lk(deviceSnapshotMtx_);
            if (generation >= latestDeviceSnapshot_.generation) {
                if (hasDeviceSnapshot_ && latestDeviceSnapshot_.vbCableRepairAttempted &&
                    !snap.vbCableRepairAttempted) {
                    snap.vbCableRepairAttempted = true;
                    snap.vbCableEndpointsRepaired = latestDeviceSnapshot_.vbCableEndpointsRepaired;
                    snap.vbCableRepairError = latestDeviceSnapshot_.vbCableRepairError;
                }
                latestDeviceSnapshot_ = std::move(snap);
                hasDeviceSnapshot_ = true;
            }
        }
        notifyDevicesRefreshed(generation);
    }

    void applyModeOnWorker() {
        if (paused_.load(std::memory_order_acquire)) {
            disconnectWifi(true);
            return;
        }
        const ModePref mode = mode_.load(std::memory_order_acquire);
        if (mode == ModePref::Usb || mode == ModePref::Bluetooth) {
            disconnectWifi(true);
        } else if (wifiConnected_.load(std::memory_order_acquire)) {
            const bool isMuted = muted_.load(std::memory_order_acquire);
            if (mode == ModePref::WifiMic) {
                // Immediately stop PC speaker loopback and instruct watch to exit duplex mode
                bool stoppedDuplex = false;
                {
                    std::lock_guard<std::mutex> transitionLk(audioStateTransitionMtx_);
                    auto owner = transportOwnership_.current();
                    if (mode_.load() == ModePref::WifiMic && isWifiTransport(owner.transport) &&
                        transportOwnership_.updateTransportPreservingGen(owner, ActiveTransport::WifiMic)) {
                        stoppedDuplex = wifiDuplexActive_.exchange(false);
                    }
                }
                if (stoppedDuplex) {
                    clearEchoBlockedState();
                    {
                        std::lock_guard<std::mutex> lbLk(wifiLoopbackMtx_);
                        syncWifiLoopbackLocked();
                    }
                    spkLevel_.store(0.0f);
                    notifyStateChanged();
                }
                const ULONGLONG now = GetTickCount64();
                if (sendWifiControl(buildWifiControlFlags(isMuted, false))) {
                    lastWifiDuplexCtrlMs_.store(now, std::memory_order_relaxed);
                    lastDownlinkSentMs_.store(now, std::memory_order_relaxed);
                }
            } else if (mode == ModePref::Wifi || mode == ModePref::Auto) {
                // Allow watch in Mode.WIFI to re-enter duplex (Mode.WIFI_MIC ignores FLAG_DUPLEX)
                lastWifiDuplexCtrlMs_.store(0, std::memory_order_relaxed);
                if (sendWifiControl(buildWifiControlFlags(isMuted, true))) {
                    lastDownlinkSentMs_.store(GetTickCount64(), std::memory_order_relaxed);
                }
            }
        }
    }

    void applyLocalMonitorOnWorker(bool enabled) {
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
        audio_.startMonitor();
        notifyStateChanged();
    }

    void applyWifiConfigOnWorker() {
        const bool bindChanged = pendingWifiBindChange_.exchange(false, std::memory_order_acq_rel);
        const bool manualChanged = pendingWifiManualChange_.exchange(false, std::memory_order_acq_rel);
        if (bindChanged) {
            wifiBindSeq_.fetch_add(1, std::memory_order_acq_rel);
            invalidateSubnetBroadcastCache();
            disconnectWifi(true);
            closeSocketAtomic(wifiDiscSock_);
            closeSocketAtomic(wifiUplinkSock_);
            closeSocketAtomic(wifiDownlinkSock_);
            notifyWifiWake();
        } else if (manualChanged) {
            wifiProbeSeq_.fetch_add(1, std::memory_order_acq_rel);
            const uint32_t manualAddr = wifiManualAddr_.load(std::memory_order_acquire);
            if (manualAddr != 0u && wifiConnected_.load(std::memory_order_acquire)) {
                const uint32_t curPeerAddr = wifiPeerAddr_.load(std::memory_order_acquire);
                if (curPeerAddr != 0u && !matchesManualIpv4Addr(manualAddr, curPeerAddr)) {
                    disconnectWifi(true);
                }
            }
            notifyWifiWake();
        }
    }

    void applyToggleWatchMuteOnWorker() {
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
                const bool keepDuplex = shouldKeepWifiDuplexOnMuteToggle(
                    mode_.load(std::memory_order_acquire), wifiDuplexActive_.load(std::memory_order_acquire));
                sent = sendWifiControl(buildWifiControlFlags(nextMuted, keepDuplex));
            }
        }

        if (!sent) {
            notifyStateChanged();
            return;
        }
        if (nextMuted) {
            audio_.setTelemetrySuppressed(true);
            if (audio_.isRoomSweepCalibrationActive()) {
                audio_.cancelRoomSweepCalibration(RoomCalibrationFailure::WatchMuted, true);
                if (usbConnected_.load(std::memory_order_acquire)) {
                    sendAcousticCmd(ACOUSTIC_CMD_CANCEL_RIR_SWEEP, ACOUSTIC_CANCEL_REASON_MIC_MUTED, 0u);
                }
            }
        }
        if (muted_.exchange(nextMuted) != nextMuted) {
            audio_.resetNoiseSuppressor();
            notifyStateChanged();
        }
    }

    bool isUsbOwned() const noexcept { return transportOwnership_.activeTransport() == ActiveTransport::Usb; }

    // Serialize handoff with the final ownership check and the actual PCM write.
    // Finish the outgoing session before resetting counters or changing battery state.
    TransportOwnershipToken claimTransportLocked(ActiveTransport desired) {
        const auto previous = transportOwnership_.current();
        const auto next = transportOwnership_.claim(desired, running_, paused_, mode_);
        if (previous.valid() && !transportOwnership_.isOwnedBy(previous)) {
            finishTelemetrySession(previous.transport, true, previous.sessionGen);
        }
        return next;
    }

    bool isTransportStillActive(TransportOwnershipToken token) const noexcept {
        return transportOwnership_.isActive(token, running_, paused_, mode_);
    }

    bool hasActiveWifiSession(uint64_t expectedPskGen) const {
        std::lock_guard<std::mutex> lk(wifiCryptoMtx_);
        return expectedPskGen != 0 && wifiPskReady_.load(std::memory_order_acquire) &&
               wifiPskGeneration_.load(std::memory_order_acquire) == expectedPskGen && activeWifiSession_ &&
               activeWifiSession_->isActive() && activeWifiSessionPskGen_ == expectedPskGen;
    }

    bool isAnyTransportConnected() const { return transportOwnership_.activeTransport() != ActiveTransport::None; }

    void resetTelemetryIfDisconnected() {
        if (!isAnyTransportConnected()) {
            muted_.store(false);
            battery_.store(-1);
            std::lock_guard<std::mutex> lk(sensorLiveMtx_);
            watchSensorLive_ = SensorLivePacket{};
            sensorLiveSeq_.fetch_add(1, std::memory_order_release);
        }
    }

    // Caller must hold audioStateTransitionMtx_.
    void activateTransportSessionLocked(ActiveTransport transport, uint64_t sessionGen,
                                        bool applyInitialPacketState = false, int initialBattery = -1,
                                        bool initialMuted = false) {
        lastDisconnectExpected_.store(false, std::memory_order_release);
        if (applyInitialPacketState) {
            battery_.store(initialBattery, std::memory_order_release);
            muted_.store(initialMuted, std::memory_order_release);
        }
        audio_.clearMicBuffer();
        audio_.resetDropoutStats();
        audio_.setTelemetrySuppressed(false);
        const int startBattery = applyInitialPacketState ? initialBattery : battery_.load(std::memory_order_relaxed);
        beginTelemetrySession(transport, startBattery, sessionGen);
    }

    void clearEchoBlockedState() noexcept {
        std::lock_guard<std::mutex> lk(echoNotifyMtx_);
        echoBlocked_.store(false, std::memory_order_release);
        lastEchoBlockedMs_.store(0, std::memory_order_release);
        lastPassedMicMs_.store(0, std::memory_order_release);
        notifiedEchoBlocked_ = false;
    }

    bool isEchoBlockedNow(uint64_t nowMs) const noexcept {
        const bool duplexConnected = (transportOwnership_.activeTransport() == ActiveTransport::WifiDuplex);
        return resolveEchoBlockedWithHold(
            duplexConnected, paused_.load(std::memory_order_acquire), echoInterlock_.load(std::memory_order_acquire),
            localMonitorEnabled_.load(std::memory_order_acquire), echoBlocked_.load(std::memory_order_acquire),
            lastDownlinkActiveMs_.load(std::memory_order_relaxed), lastEchoBlockedMs_.load(std::memory_order_acquire),
            lastPassedMicMs_.load(std::memory_order_acquire), nowMs);
    }

    bool syncEffectiveEchoBlockedLocked(uint64_t nowMs) noexcept {
        const bool duplexConnected = (transportOwnership_.activeTransport() == ActiveTransport::WifiDuplex);
        return syncEffectiveEchoBlockedState(
            notifiedEchoBlocked_, duplexConnected, paused_.load(std::memory_order_acquire),
            echoInterlock_.load(std::memory_order_acquire), localMonitorEnabled_.load(std::memory_order_acquire),
            echoBlocked_.load(std::memory_order_acquire), lastDownlinkActiveMs_.load(std::memory_order_relaxed),
            lastEchoBlockedMs_.load(std::memory_order_acquire), lastPassedMicMs_.load(std::memory_order_acquire),
            nowMs);
    }

    bool syncEffectiveEchoBlockedAndNotify(uint64_t nowMs) {
        bool changed = false;
        {
            std::lock_guard<std::mutex> lk(echoNotifyMtx_);
            changed = syncEffectiveEchoBlockedLocked(nowMs);
        }
        if (changed) {
            notifyStateChanged();
        }
        return changed;
    }

    uint32_t echoBlockedExpiryWaitMs(uint64_t nowMs) const noexcept {
        std::lock_guard<std::mutex> lk(echoNotifyMtx_);
        const bool duplexConnected = (transportOwnership_.activeTransport() == ActiveTransport::WifiDuplex);
        return computeEchoBlockedExpiryWaitMs(
            notifiedEchoBlocked_, duplexConnected, paused_.load(std::memory_order_acquire),
            echoInterlock_.load(std::memory_order_acquire), localMonitorEnabled_.load(std::memory_order_acquire),
            echoBlocked_.load(std::memory_order_acquire), lastDownlinkActiveMs_.load(std::memory_order_relaxed),
            lastEchoBlockedMs_.load(std::memory_order_acquire), lastPassedMicMs_.load(std::memory_order_acquire),
            nowMs);
    }

    // Caller must hold audioStateTransitionMtx_ after transportOwnership_.release(...) returns true.
    void finalizeReleasedSessionLocked(ActiveTransport transport, bool expected, uint64_t sessionGen) {
        finishTelemetrySession(transport, expected, sessionGen);
        lastDisconnectExpected_.store(expected, std::memory_order_release);
        clearEchoBlockedState();
        micLevel_.store(0.0f);
        micPeakDbfs_.store(kMicMeterFloorDbfs, std::memory_order_relaxed);
        audio_.setTelemetrySuppressed(true);
        audio_.clearMicBuffer();
        audio_.resetDropoutStats();
        resetTelemetryIfDisconnected();
    }

    void syncWatchSensorStateOnConnect() {
        const bool presenceWake = presenceWakeEnabled_.load(std::memory_order_acquire);
        sendAcousticCmd(ACOUSTIC_CMD_SET_PRESENCE_WAKE, presenceWake ? 1u : 0u, 0u);
        const auto sensitivity = doorSentinelSensitivity_.load(std::memory_order_acquire);
        sendAcousticCmd(ACOUSTIC_CMD_SET_DOOR_SENTINEL, doorSentinelEnabled_.load() ? 1u : 0u, sensitivity);
        sendAcousticCmd(ACOUSTIC_CMD_SET_SENSOR_LIVE, sensorLiveStreamEnabled_.load() ? 1u : 0u, 0u);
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

        const bool useNonBlocking = nomi::transportSetNonBlocking(s, true);

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

        bool connected = false;
        int rc = connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        if (rc == 0) {
            connected = true;
        } else if (useNonBlocking && nomi::transportIsInProgressOrWouldBlock()) {
            const uint64_t boundedMs = static_cast<uint64_t>((timeoutMs > 0) ? timeoutMs : 500);
            connected = (nomi::transportWaitSocketConnectSlice(s, boundedMs) == nomi::ConnectWaitStatus::Connected);
        }

        if (!connected) {
            closesocket(s);
            return INVALID_SOCKET;
        }

        if (useNonBlocking) {
            nomi::transportSetNonBlocking(s, false);
        }

        nomi::transportSetSocketTimeouts(s, timeoutMs);
        return s;
    }

    static bool adbSendRequest(SOCKET s, const std::string& req) {
        std::string full = formatAdbRequest(req);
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

    static bool isSafeAdbSerial(const std::string& serial) {
        if (serial.empty() || serial.size() > 128) return false;
        return std::all_of(serial.begin(), serial.end(), [](unsigned char ch) {
            return ch > 0x20 && ch < 0x7F && ch != '"' && ch != '\'' && ch != '\\' && ch != ';';
        });
    }

    void rebuildUsbDevicesLocked() {
        usbDevices_.clear();
        usbDevices_.reserve(usbSerials_.size());
        for (const auto& serial : usbSerials_) {
            auto it = usbDeviceMetaCache_.find(serial);
            if (it != usbDeviceMetaCache_.end()) {
                usbDevices_.push_back(it->second);
            } else {
                usbDevices_.push_back(UsbDeviceInfo{serial, "", false});
            }
        }
    }

    void scheduleUsbMetadataProbe() {
        if (!running_.load(std::memory_order_acquire)) {
            return;
        }
        ensureUsbMetaWorkerStarted();
        usbMetaWorker_.enqueueCoalesced(kCoalesceUsbMetaProbe, [this]() {
            if (!running_.load(std::memory_order_acquire) || !adbReachable_.load(std::memory_order_acquire)) {
                return;
            }
            std::vector<std::string> pending;
            {
                std::lock_guard<std::mutex> lk(statusMtx_);
                const uint64_t nowMs = transportSteadyNowMs();
                std::copy_if(usbSerials_.begin(), usbSerials_.end(), std::back_inserter(pending),
                             [this, nowMs](const std::string& serial) {
                                 return usbDeviceMetaCache_.find(serial) == usbDeviceMetaCache_.end() &&
                                        !usbMetaProbeBackoff_.shouldSkip(serial, nowMs);
                             });
            }
            if (pending.empty()) {
                return;
            }

            probeUsbMetadataBatchParallel(
                pending, ADB_SERVER_PORT,
                [this]() {
                    return !running_.load(std::memory_order_acquire) || !adbReachable_.load(std::memory_order_acquire);
                },
                [this](const std::string& serial, bool ok, const UsbDeviceInfo& info) {
                    if (!running_.load(std::memory_order_acquire)) {
                        return;
                    }
                    std::string serialToProbe;
                    std::string doorMusicSerialToProbe;
                    bool resolved = false;
                    {
                        std::lock_guard<std::mutex> lk(statusMtx_);
                        if (std::find(usbSerials_.begin(), usbSerials_.end(), serial) == usbSerials_.end()) {
                            usbMetaProbeBackoff_.clearSerial(serial);
                            return;
                        }
                        if (!ok) {
                            usbMetaProbeBackoff_.recordFailure(serial);
                            return;
                        }
                        usbMetaProbeBackoff_.clearSerial(serial);
                        usbDeviceMetaCache_[serial] = info;
                        rebuildUsbDevicesLocked();
                        resolved = true;

                        const UsbTargetResolution target = resolveUsbTarget(usbDevices_, usbTargetSerial_);
                        if (!target.serial.empty() && target.serial != watchAppProbedSerial_ &&
                            !watchAppInstalling_.load(std::memory_order_acquire)) {
                            watchAppProbedSerial_ = target.serial;
                            watchAppState_ = WatchAppState::Unknown;
                            watchAppInstallErrorId_ = StrId::Count;
                            serialToProbe = target.serial;
                        }
                        const std::string apkTarget = resolveApkInstallTarget(usbDevices_, usbTargetSerial_);
                        if (!apkTarget.empty() &&
                            doorMusicProbedBySerial_.find(apkTarget) == doorMusicProbedBySerial_.end()) {
                            doorMusicSerialToProbe = apkTarget;
                        }
                    }
                    if (!serialToProbe.empty()) {
                        scheduleWatchAppProbe(serialToProbe);
                    }
                    if (!doorMusicSerialToProbe.empty()) {
                        scheduleDoorMusicProbe(doorMusicSerialToProbe);
                    }
                    if (resolved) {
                        usbKick_.fetch_add(1, std::memory_order_acq_rel);
                        notifyUsbWake();
                        notifyStateChanged();
                    }
                },
                1500ULL, 4u);
        });
    }

    static WatchAppState probeWatchAppOnAdb(const std::string& serial, int timeoutMs = 2000) {
        if (serial.empty()) return WatchAppState::Unknown;
        SOCKET s = connectLoopbackPort(ADB_SERVER_PORT, timeoutMs);
        if (s == INVALID_SOCKET) return WatchAppState::Unknown;

        WatchAppState result = WatchAppState::Unknown;
        if (adbSendRequest(s, "host:transport:" + serial) && adbSendRequest(s, "shell:pm path com.nomi.watchmic")) {
            std::string output;
            char buf[256];
            bool cleanEof = false;
            while (output.size() < 2048) {
                int n = recv(s, buf, static_cast<int>(sizeof(buf)), 0);
                if (n > 0) {
                    output.append(buf, static_cast<size_t>(n));
                } else if (n == 0) {
                    cleanEof = true;
                    break;
                } else {
                    break;
                }
            }
            if (output.find("package:") != std::string::npos) {
                result = WatchAppState::Installed;
            } else if (cleanEof) {
                const bool allWhitespace = std::all_of(output.begin(), output.end(), [](unsigned char ch) {
                    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
                });
                if (allWhitespace) {
                    result = WatchAppState::Missing;
                }
            }
        }
        shutdown(s, SD_BOTH);
        closesocket(s);
        return result;
    }

    bool isUsbSerialOnline(const std::string& serial) {
        if (!running_.load(std::memory_order_acquire) || !adbReachable_.load(std::memory_order_acquire)) {
            return false;
        }
        std::lock_guard<std::mutex> lk(statusMtx_);
        return std::find(usbSerials_.begin(), usbSerials_.end(), serial) != usbSerials_.end();
    }

    bool runAdbProcess(const std::wstring& adbPath, const std::wstring& args, DWORD timeoutMs,
                       DWORD& outExitCode) const {
        outExitCode = static_cast<DWORD>(-1);
        std::wstring cmd = L"\"" + adbPath + L"\" " + args;
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(adbPath.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                            &si, &pi)) {
            return false;
        }

        const ULONGLONG startMs = GetTickCount64();
        bool exited = false;
        while (true) {
            DWORD waitRc = WaitForSingleObject(pi.hProcess, 200);
            if (waitRc == WAIT_OBJECT_0) {
                exited = true;
                break;
            }
            if (!running_.load(std::memory_order_acquire) || (GetTickCount64() - startMs) >= timeoutMs) {
                TerminateProcess(pi.hProcess, 1);
                WaitForSingleObject(pi.hProcess, 1000);
                break;
            }
        }

        if (exited) {
            GetExitCodeProcess(pi.hProcess, &outExitCode);
        }
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        return exited && outExitCode == 0;
    }

    void scheduleWatchAppProbe(const std::string& serial) {
        if (serial.empty() || !running_.load(std::memory_order_acquire)) {
            return;
        }
        ensureWatchAppWorkerStarted();
        watchAppWorker_.enqueueCoalesced(kCoalesceWatchAppProbe, [this, serial]() {
            if (!running_.load(std::memory_order_acquire) || watchAppInstalling_.load(std::memory_order_acquire)) {
                return;
            }
            if (usbConnected_.load(std::memory_order_acquire)) {
                return;
            }
            if (!isUsbSerialOnline(serial)) {
                return;
            }
            const WatchAppState result = probeWatchAppOnAdb(serial);
            bool changed = false;
            {
                std::lock_guard<std::mutex> lk(statusMtx_);
                const UsbTargetResolution target = resolveUsbTarget(usbDevices_, usbTargetSerial_);
                if (!target.serial.empty() && target.serial == serial &&
                    !usbConnected_.load(std::memory_order_acquire)) {
                    if (watchAppState_ != result) {
                        watchAppState_ = result;
                        changed = true;
                    }
                    watchAppProbedSerial_ = serial;
                }
            }
            if (changed) {
                notifyStateChanged();
            }
        });
    }

    static DoorMusicPresence probeDoorMusicOnAdb(const std::string& serial, int timeoutMs = 2000) {
        if (!isSafeAdbSerial(serial)) return DoorMusicPresence::Unknown;
        SOCKET s = connectLoopbackPort(ADB_SERVER_PORT, timeoutMs);
        if (s == INVALID_SOCKET) return DoorMusicPresence::Unknown;

        DoorMusicPresence result = DoorMusicPresence::Unknown;
        if (adbSendRequest(s, "host:transport:" + serial) && adbSendRequest(s, kDoorMusicProbeAdbShellCmd)) {
            std::string output;
            char buf[128];
            while (output.size() < 256) {
                int n = recv(s, buf, static_cast<int>(sizeof(buf)), 0);
                if (n > 0) {
                    output.append(buf, static_cast<size_t>(n));
                } else {
                    break;
                }
            }
            result = parseDoorMusicProbeOutput(output);
        }
        shutdown(s, SD_BOTH);
        closesocket(s);
        return result;
    }

    void scheduleDoorMusicProbe(const std::string& serial) {
        if (!isSafeAdbSerial(serial) || !running_.load(std::memory_order_acquire)) {
            return;
        }
        uint64_t expectedEpoch = 0;
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            const auto epIt = usbConnectionEpochBySerial_.find(serial);
            if (epIt == usbConnectionEpochBySerial_.end()) {
                return;
            }
            expectedEpoch = epIt->second;
        }
        ensureWatchAppWorkerStarted();
        auto task = [this, serial, expectedEpoch]() {
            if (!running_.load(std::memory_order_acquire) || watchAppInstalling_.load(std::memory_order_acquire)) {
                return;
            }
            if (!isUsbSerialOnline(serial)) {
                return;
            }
            const DoorMusicPresence result = probeDoorMusicOnAdb(serial);
            if (result == DoorMusicPresence::Unknown) {
                return;
            }
            bool changed = false;
            {
                std::lock_guard<std::mutex> lk(statusMtx_);
                const auto epIt = usbConnectionEpochBySerial_.find(serial);
                if (epIt == usbConnectionEpochBySerial_.end() || epIt->second != expectedEpoch) {
                    return;
                }
                const auto it = doorMusicProbedBySerial_.find(serial);
                if (it == doorMusicProbedBySerial_.end() || it->second != result) {
                    doorMusicProbedBySerial_[serial] = result;
                    changed = true;
                }
            }
            if (changed) {
                notifyStateChanged();
            }
        };
        watchAppWorker_.enqueueCoalesced(kCoalesceDoorMusicProbe, std::move(task));
    }

    StrId setDoorMusicOnWorker(const std::wstring& path, const std::string& serial) {
        const auto adb = findAdbExecutable();
        if (adb.empty()) return StrId::ErrWatchApkNoAdb;
        if (!isSafeAdbSerial(serial) || !isUsbSerialOnline(serial)) return StrId::DoorMusicDevice;
        uint64_t uploadEpoch = 0;
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            if (serial != resolveApkInstallTarget(usbDevices_, usbTargetSerial_)) return StrId::DoorMusicDevice;
            const auto epIt = usbConnectionEpochBySerial_.find(serial);
            if (epIt == usbConnectionEpochBySerial_.end()) return StrId::DoorMusicDevice;
            uploadEpoch = epIt->second;
        }
        if (probeWatchAppOnAdb(serial) != WatchAppState::Installed) return StrId::DoorMusicFailed;
        uint64_t bytes = 0;
        if (!path.empty()) {
            WIN32_FILE_ATTRIBUTE_DATA attrs{};
            if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attrs) ||
                (attrs.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                return StrId::DoorMusicInvalid;
            bytes = (static_cast<uint64_t>(attrs.nFileSizeHigh) << 32) | attrs.nFileSizeLow;
            if (!validDoorMusicFile(path, bytes)) return StrId::DoorMusicInvalid;
        }
        const auto prefix = L"-s " + utf8ToWide(serial) + L" ";
        const bool ok = updateDoorMusic(path, bytes, [&](const std::wstring& args) {
            DWORD code = 0;
            return isUsbSerialOnline(serial) && runAdbProcess(adb, prefix + args, 30000u, code);
        });
        if (!ok) return StrId::DoorMusicFailed;
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            const auto epIt = usbConnectionEpochBySerial_.find(serial);
            if (epIt != usbConnectionEpochBySerial_.end() && epIt->second == uploadEpoch) {
                doorMusicProbedBySerial_[serial] =
                    path.empty() ? DoorMusicPresence::Default : DoorMusicPresence::Custom;
            }
        }
        notifyStateChanged();
        return path.empty() ? StrId::DoorMusicReset : StrId::DoorMusicUploaded;
    }

    void runInstallWatchApkOnWorker(const std::wstring& apkPath, const std::string& targetSerial) {
        struct InstallScopeGuard {
            NomiEngine* self;
            ~InstallScopeGuard() {
                self->watchAppInstalling_.store(false, std::memory_order_release);
                self->notifyStateChanged();
            }
        } guard{this};

        auto setInstallError = [this](StrId msgId, const std::wstring& code, const std::wstring& detail) {
            {
                std::lock_guard<std::mutex> lk(statusMtx_);
                watchAppInstallErrorId_ = msgId;
            }
            diag_.record(DiagSeverity::Warn, L"USB", code, detail);
        };

        const std::wstring canonicalApk = resolveCanonicalExistingFileWin32(apkPath);
        if (canonicalApk.empty() || canonicalApk.find(L'"') != std::wstring::npos) {
            setInstallError(StrId::ErrWatchApkMissing, L"WATCH_APK_MISSING", apkPath);
            return;
        }

        const std::wstring adbPath = findAdbExecutable();
        if (adbPath.empty()) {
            setInstallError(StrId::ErrWatchApkNoAdb, L"WATCH_APK_NO_ADB", L"adb not found");
            return;
        }

        bool sameWatch;
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            sameWatch = targetSerial == resolveApkInstallTarget(usbDevices_, usbTargetSerial_);
        }
        if (!sameWatch || !isSafeAdbSerial(targetSerial) || !isUsbSerialOnline(targetSerial)) {
            setInstallError(StrId::ErrWatchApkNoDevice, L"WATCH_APK_NO_DEVICE", L"no online serial");
            return;
        }
        const std::wstring wSerial = utf8ToWide(targetSerial);

        DWORD exitCode = 0;
        const std::wstring installArgs = L"-s " + wSerial + L" install -r \"" + canonicalApk + L"\"";
        if (!runAdbProcess(adbPath, installArgs, 90000u, exitCode)) {
            if (!isUsbSerialOnline(targetSerial)) {
                setInstallError(StrId::ErrWatchApkDisconnected, L"WATCH_APK_DISCONNECTED",
                                L"serial=" + wSerial + L" step=install");
            } else {
                setInstallError(StrId::ErrWatchApkInstallFail, L"WATCH_APK_INSTALL_FAIL",
                                L"serial=" + wSerial + L" exit=" + std::to_wstring(exitCode));
            }
            return;
        }

        if (!isUsbSerialOnline(targetSerial)) {
            setInstallError(StrId::ErrWatchApkDisconnected, L"WATCH_APK_DISCONNECTED",
                            L"serial=" + wSerial + L" step=grant");
            return;
        }
        const std::wstring grantArgs =
            L"-s " + wSerial + L" shell pm grant com.nomi.watchmic android.permission.RECORD_AUDIO";
        if (!runAdbProcess(adbPath, grantArgs, 15000u, exitCode)) {
            setInstallError(StrId::ErrWatchApkGrantFail, L"WATCH_APK_GRANT_FAIL",
                            L"serial=" + wSerial + L" exit=" + std::to_wstring(exitCode));
            return;
        }

        if (!isUsbSerialOnline(targetSerial)) {
            setInstallError(StrId::ErrWatchApkDisconnected, L"WATCH_APK_DISCONNECTED",
                            L"serial=" + wSerial + L" step=start");
            return;
        }
        const std::wstring startArgs = L"-s " + wSerial + L" shell am start -n com.nomi.watchmic/.MainActivity";
        if (!runAdbProcess(adbPath, startArgs, 15000u, exitCode)) {
            setInstallError(StrId::ErrWatchApkStartFail, L"WATCH_APK_START_FAIL",
                            L"serial=" + wSerial + L" exit=" + std::to_wstring(exitCode));
            return;
        }

        const WatchAppState probed = probeWatchAppOnAdb(targetSerial);
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            watchAppProbedSerial_ = targetSerial;
            if (probed == WatchAppState::Installed) {
                watchAppState_ = WatchAppState::Installed;
                watchAppInstallErrorId_ = StrId::Count;
            } else {
                watchAppState_ = WatchAppState::Missing;
                watchAppInstallErrorId_ = StrId::ErrWatchApkVerifyFail;
            }
        }
        if (probed == WatchAppState::Installed) {
            diag_.record(DiagSeverity::Info, L"USB", L"WATCH_APP_INSTALLED", L"serial=" + wSerial);
            usbKick_.fetch_add(1, std::memory_order_acq_rel);
            notifyUsbWake();
        } else {
            diag_.record(DiagSeverity::Warn, L"USB", L"WATCH_APK_VERIFY_FAIL", L"serial=" + wSerial);
        }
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

    void notifyWifiDownlinkWake() const {
        if (wifiDownlinkWakeEvent_) SetEvent(wifiDownlinkWakeEvent_);
    }

    void notifyWifiWake() const {
        notifyWifiDiscWake();
        notifyWifiUplinkWake();
    }

    void sleepUsbBackoff(int totalMs, uint32_t observedKick) {
        if (totalMs <= 0) return;
        std::unique_lock<std::mutex> lk(usbWakeMtx_);
        usbWakeCv_.wait_for(lk, std::chrono::milliseconds(totalMs), [&]() {
            return !running_.load(std::memory_order_acquire) || paused_.load(std::memory_order_acquire) ||
                   usbKick_.load(std::memory_order_acquire) != observedKick;
        });
    }

    void waitUsbStreamReady() {
        std::unique_lock<std::mutex> lk(usbWakeMtx_);
        usbWakeCv_.wait(lk, [&]() {
            if (!running_.load(std::memory_order_acquire)) return true;
            return !paused_.load(std::memory_order_acquire) && isUsbAllowed(mode_.load(std::memory_order_acquire)) &&
                   hasUsbSerials_.load(std::memory_order_acquire);
        });
    }

    bool waitAdbWatchdog(uint32_t observedSeq, uint32_t waitMs) {
        auto wakePred = [&]() {
            return !running_.load(std::memory_order_acquire) ||
                   adbWatchdogSeq_.load(std::memory_order_acquire) != observedSeq ||
                   (!paused_.load(std::memory_order_acquire) &&
                    forceAdbRestartRequested_.load(std::memory_order_acquire));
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

        for (const auto& path : candidates) {
            std::wstring resolved = resolveCanonicalExistingFileWin32(path);
            if (!resolved.empty()) {
                return resolved;
            }
        }

        DWORD envLen = GetEnvironmentVariableW(L"PATH", nullptr, 0);
        if (envLen > 1) {
            std::wstring pathEnv(envLen, L'\0');
            DWORD written = GetEnvironmentVariableW(L"PATH", pathEnv.data(), envLen);
            if (written > 0 && written < envLen) {
                pathEnv.resize(written);
                for (const auto& dir : extractTrustedPathDirectories(pathEnv)) {
                    std::wstring resolved = resolveCanonicalExistingFileWin32(dir + L"\\adb.exe");
                    if (!resolved.empty()) {
                        return resolved;
                    }
                }
            }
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
        if (CreateProcessW(adbPath.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                           &si, &pi)) {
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
                    StrId diagId = StrId::Count;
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
                            if (diagId == StrId::Count) diagId = StrId::DiagUsbUnauthorized;
                        } else if (state == "offline") {
                            hasOfflineUsb = true;
                            if (diagId == StrId::Count) diagId = StrId::DiagUsbDisconnectedReconnecting;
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
                    bool watchAppStatusChanged = false;
                    bool needMetaProbe = false;
                    std::string serialToProbe;
                    {
                        std::lock_guard<std::mutex> lk(statusMtx_);
                        if (usbSerials_ != foundUsb) {
                            usbSerials_ = foundUsb;
                            hasUsbSerials_.store(!foundUsb.empty(), std::memory_order_release);
                            listChanged = true;
                        }
                        for (auto it = usbDeviceMetaCache_.begin(); it != usbDeviceMetaCache_.end();) {
                            if (std::find(foundUsb.begin(), foundUsb.end(), it->first) == foundUsb.end()) {
                                it = usbDeviceMetaCache_.erase(it);
                            } else {
                                ++it;
                            }
                        }
                        for (auto it = doorMusicProbedBySerial_.begin(); it != doorMusicProbedBySerial_.end();) {
                            if (std::find(foundUsb.begin(), foundUsb.end(), it->first) == foundUsb.end()) {
                                it = doorMusicProbedBySerial_.erase(it);
                            } else {
                                ++it;
                            }
                        }
                        for (auto it = usbConnectionEpochBySerial_.begin(); it != usbConnectionEpochBySerial_.end();) {
                            if (std::find(foundUsb.begin(), foundUsb.end(), it->first) == foundUsb.end()) {
                                it = usbConnectionEpochBySerial_.erase(it);
                            } else {
                                ++it;
                            }
                        }
                        for (const auto& serial : foundUsb) {
                            auto [it, inserted] = usbConnectionEpochBySerial_.try_emplace(serial, 0);
                            if (inserted) {
                                it->second = ++nextUsbConnectionEpoch_;
                            }
                        }
                        usbMetaProbeBackoff_.retainOnly(foundUsb);
                        rebuildUsbDevicesLocked();
                        const uint64_t nowMetaMs = transportSteadyNowMs();
                        needMetaProbe =
                            std::any_of(foundUsb.begin(), foundUsb.end(), [this, nowMetaMs](const std::string& serial) {
                                return usbDeviceMetaCache_.find(serial) == usbDeviceMetaCache_.end() &&
                                       !usbMetaProbeBackoff_.shouldSkip(serial, nowMetaMs);
                            });
                        const UsbTargetResolution target = resolveUsbTarget(usbDevices_, usbTargetSerial_);
                        if (target.serial.empty()) {
                            if (watchAppState_ != WatchAppState::Unknown || !watchAppProbedSerial_.empty()) {
                                watchAppStatusChanged = true;
                            }
                            watchAppProbedSerial_.clear();
                            watchAppState_ = WatchAppState::Unknown;
                            if (!watchAppInstalling_.load(std::memory_order_acquire)) {
                                watchAppInstallErrorId_ = StrId::Count;
                            }
                        } else {
                            if (target.serial != watchAppProbedSerial_ &&
                                !watchAppInstalling_.load(std::memory_order_acquire)) {
                                if (watchAppState_ != WatchAppState::Unknown) {
                                    watchAppStatusChanged = true;
                                }
                                watchAppProbedSerial_ = target.serial;
                                watchAppState_ = WatchAppState::Unknown;
                                watchAppInstallErrorId_ = StrId::Count;
                                serialToProbe = target.serial;
                            }
                        }
                        if (diagId != StrId::Count || usbDiagStateId_ != StrId::Count) {
                            if (!(hasOfflineUsb && adbRecoveryAttempts_.load() >= 2)) {
                                usbDiagStateId_ = diagId;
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
                    if (needMetaProbe) {
                        scheduleUsbMetadataProbe();
                    }
                    if (!serialToProbe.empty()) {
                        scheduleWatchAppProbe(serialToProbe);
                    }
                    if (watchAppStatusChanged || listChanged) {
                        notifyStateChanged();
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
            bool hadUsbDevices = false;
            {
                std::lock_guard<std::mutex> lk(statusMtx_);
                hadUsbDevices = !usbDevices_.empty();
                usbSerials_.clear();
                usbDevices_.clear();
                usbDeviceMetaCache_.clear();
                usbMetaProbeBackoff_.clear();
                doorMusicProbedBySerial_.clear();
                usbConnectionEpochBySerial_.clear();
                hasUsbSerials_.store(false, std::memory_order_release);
                watchAppProbedSerial_.clear();
                watchAppState_ = WatchAppState::Unknown;
                if (!watchAppInstalling_.load(std::memory_order_acquire)) {
                    watchAppInstallErrorId_ = StrId::Count;
                }
                if (adbRecoveryAttempts_.load() < 2) {
                    usbDiagStateId_ = StrId::Count;
                }
            }
            if (hadUsbDevices) {
                notifyStateChanged();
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
            if (paused_.load(std::memory_order_acquire) || !isUsbAllowed(m)) {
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
            bool prevStoredPresent = usbHardwarePresent_.exchange(usbPresent, std::memory_order_acq_rel);
            if (prevStoredPresent != usbPresent) {
                notifyStateChanged();
            }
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
                            usbDiagStateId_ = StrId::DiagUsbResettingChannel;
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
                        usbDiagStateId_ =
                            decision.setErrorDiag ? StrId::DiagUsbErrorReplug : StrId::DiagUsbDisconnectedReconnecting;
                    }
                    restartAdbServerCleanly();
                    timedWake = false;
                    continue;
                }
                if (decision.setErrorDiag) {
                    std::lock_guard<std::mutex> lk(statusMtx_);
                    usbDiagStateId_ = StrId::DiagUsbErrorReplug;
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
                        usbDiagStateId_ = StrId::DiagUsbDockNotReady;
                    }
                    restartAdbServerCleanly();
                    timedWake = false;
                    continue;
                }
                if (decision.setErrorDiag) {
                    std::lock_guard<std::mutex> lk(statusMtx_);
                    usbDiagStateId_ = StrId::DiagUsbUnresponsive;
                }
                nextWaitMs = decision.nextWaitMs;
            } else {
                ghostUsbSinceMs_.store(0, std::memory_order_release);
                adbRecoveryAttempts_.store(0, std::memory_order_release);
                {
                    std::lock_guard<std::mutex> lk(statusMtx_);
                    if (usbDiagStateId_ != StrId::Count && !hasOfflineUsb_.load(std::memory_order_acquire) &&
                        !hasUnauthorizedUsb_.load(std::memory_order_acquire)) {
                        usbDiagStateId_ = StrId::Count;
                    }
                }
                nextWaitMs = kInfiniteWaitMs;
            }

            timedWake = !waitAdbWatchdog(observedSeq, nextWaitMs);
        }
    }

    void usbStreamLoop() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        FramedStreamParser parser;
        while (running_.load(std::memory_order_acquire)) {
            uint32_t kick = usbKick_.load(std::memory_order_acquire);
            ModePref m = mode_.load(std::memory_order_acquire);
            if (paused_.load(std::memory_order_acquire) || !isUsbAllowed(m) ||
                !hasUsbSerials_.load(std::memory_order_acquire)) {
                waitUsbStreamReady();
                continue;
            }

            std::vector<std::string> candidates;
            {
                std::lock_guard<std::mutex> lk(statusMtx_);
                candidates = buildUsbStreamCandidates(usbDevices_, usbTargetSerial_, lastGoodWatchSerial_);
            }
            if (candidates.empty()) {
                waitUsbStreamReady();
                continue;
            }

            constexpr uint64_t kAdbProbeTimeoutMs = 500ULL;
            constexpr size_t kMaxParallelAdbProbes = 4u;
            auto isUsbProbeCancelled = [&]() {
                if (!running_.load(std::memory_order_acquire)) return true;
                if (paused_.load(std::memory_order_acquire)) return true;
                ModePref curM = mode_.load(std::memory_order_acquire);
                return !isUsbAllowed(curM);
            };
            auto [s, connectedSerial] =
                probeAdbCandidatesParallel(candidates, ADB_SERVER_PORT, std::string("localabstract:") + USB_SOCKET_NAME,
                                           isUsbProbeCancelled, kAdbProbeTimeoutMs, kMaxParallelAdbProbes);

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
            TransportOwnershipToken usbToken{};
            ULONGLONG lastHbSentMs = GetTickCount64();

            FramedStreamParser::Packet pkt;
            while (running_.load(std::memory_order_acquire) && !paused_.load(std::memory_order_acquire) &&
                   isUsbAllowed(mode_.load(std::memory_order_acquire)) &&
                   (!verified || transportOwnership_.isOwnedBy(usbToken))) {
                if (!parser.nextPacket(s, pkt)) break;

                if (!verified) {
                    if (!running_.load(std::memory_order_acquire) || paused_.load(std::memory_order_acquire) ||
                        !isUsbAllowed(mode_.load(std::memory_order_acquire))) {
                        break;
                    }
                    DWORD steadyTo = 5000;
                    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&steadyTo), sizeof(steadyTo));
                    BOOL ka = TRUE;
                    setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<const char*>(&ka), sizeof(ka));
                    {
                        std::lock_guard<std::mutex> lk(statusMtx_);
                        lastGoodWatchSerial_ = connectedSerial;
                        watchAppProbedSerial_ = connectedSerial;
                        watchAppState_ = WatchAppState::Installed;
                        watchAppInstallErrorId_ = StrId::Count;
                    }
                    // USB verified -> auto-provision 256-bit Wi-Fi PSK over localabstract ADB tunnel
                    // Confirm pending pairing persistence ONLY after TYPE_KEY_SYNC succeeds and bound to
                    // the exact PSK generation transmitted on the wire.
                    syncUsbWifiKeyWithDeferredConfirm(
                        wifiCryptoMtx_, wifiPskGeneration_, wifiPskReady_, wifiPskPendingConfirmation_,
                        [this](std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& outPsk, uint64_t& outGen,
                               bool& outWasPending) { return ensureOrGetWifiPsk(outPsk, &outGen, &outWasPending); },
                        [this, s](const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& psk) {
                            return sendStreamPacketWithPayload(s, TYPE_KEY_SYNC, 0, 0, 48, psk.data(),
                                                               static_cast<uint16_t>(psk.size()));
                        },
                        [this]() {
                            wifiMismatchTracker_.reset();
                            wifiKeyMismatch_.store(false, std::memory_order_release);
                            wifiKeySyncPending_.store(false, std::memory_order_release);
                        },
                        [this](uint64_t syncedGen, const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& syncedPsk) {
                            confirmPendingWifiPskPersistence(syncedGen, &syncedPsk);
                        });
                    // Claim atomic USB ownership BEFORE disconnecting Wi-Fi so isWifiAllowed()
                    // and Wi-Fi uplink checks immediately reject new Wi-Fi packets.
                    {
                        std::lock_guard<std::mutex> transitionLk(audioStateTransitionMtx_);
                        usbToken = claimTransportLocked(ActiveTransport::Usb);
                    }
                    if (!usbToken.valid()) {
                        break;
                    }
                    verified = true;
                    bool prevUsb = usbConnected_.exchange(true, std::memory_order_acq_rel);
                    disconnectWifi(true);
                    bool usbConnectAborted = false;
                    {
                        std::lock_guard<std::mutex> transitionLk(audioStateTransitionMtx_);
                        if (!isTransportStillActive(usbToken)) {
                            usbConnectAborted = true;
                        } else {
                            activateTransportSessionLocked(ActiveTransport::Usb, usbToken.sessionGen,
                                                           /*applyInitialPacketState=*/true,
                                                           static_cast<int>(pkt.battery),
                                                           (pkt.flags & FLAG_MUTED) != 0);
                        }
                    }
                    if (usbConnectAborted) {
                        break;
                    }
                    diag_.clearActiveErrorForSubsystem(L"USB");
                    diag_.clearActiveErrorForSubsystem(L"WIFI");
                    diag_.record(DiagSeverity::Info, L"USB", L"USB_CONNECTED",
                                 L"serial=" + utf8ToWide(connectedSerial));
                    if (!prevUsb) {
                        notifyWifiWake();
                        notifyStateChanged();
                    }
                    // Auto-sync Watch Lab hardware modes (Presence Wake, Door Sentinel & live sensor telemetry)
                    syncWatchSensorStateOnConnect();
                }

                ULONGLONG now = GetTickCount64();
                if (now - lastHbSentMs >= 1000) {
                    lastHbSentMs = now;
                    if (!sendStreamPacket(s, TYPE_HEARTBEAT, 0, 0, 48)) {
                        break;
                    }
                }

                std::lock_guard<std::mutex> transitionLk(audioStateTransitionMtx_);
                if (!isTransportStillActive(usbToken)) break;
                bool isMuted = updateWatchTelemetry(pkt.battery, pkt.flags);
                audio_.pollRoomSweepTimeout();

                if (!isTransportStillActive(usbToken)) {
                    break;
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
                                !running_.load(std::memory_order_acquire) || paused_.load(std::memory_order_acquire) ||
                                !isUsbAllowed(curMode);
                bool prevUsb = usbConnected_.exchange(false, std::memory_order_acq_rel);
                bool releasedOwnership = false;
                {
                    std::lock_guard<std::mutex> transitionLk(audioStateTransitionMtx_);
                    releasedOwnership = transportOwnership_.release(usbToken);
                    if (releasedOwnership) {
                        finalizeReleasedSessionLocked(ActiveTransport::Usb, expected, usbToken.sessionGen);
                    }
                }
                if (releasedOwnership) {
                    audio_.cancelRoomSweepCalibration(RoomCalibrationFailure::Canceled, true);
                } else {
                    audio_.cancelRoomSweepCalibration(RoomCalibrationFailure::NotUsb, true);
                }
                if (prevUsb || releasedOwnership) {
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

        detail::forEachActiveIpv4UnicastAddress(
            [&](const IP_ADAPTER_ADDRESSES& /*aa*/, const IP_ADAPTER_UNICAST_ADDRESS& ua, const sockaddr_in& sin) {
                if (hasFilter && sin.sin_addr.s_addr != filterAddr.s_addr) return;
                uint32_t ip = ntohl(sin.sin_addr.s_addr);
                uint8_t prefix = ua.OnLinkPrefixLength;
                if (prefix > 0 && prefix < 32) {
                    uint32_t mask = 0xFFFFFFFFu << (32 - prefix);
                    uint32_t bcast = htonl(ip | (~mask));
                    if (std::find(targets.begin(), targets.end(), bcast) == targets.end()) {
                        targets.push_back(bcast);
                    }
                }
            });
        if (targets.empty()) {
            targets.push_back(INADDR_BROADCAST);
        }
        return targets;
    }

    static VOID WINAPI onIpInterfaceChange(PVOID callerContext, PMIB_IPINTERFACE_ROW /*row*/,
                                           MIB_NOTIFICATION_TYPE /*notificationType*/) {
        // Must remain lock-free and non-blocking: bump atomic invalidation counters and signal wake event.
        if (callerContext != nullptr) {
            static_cast<NomiEngine*>(callerContext)->invalidateSubnetBroadcastCache();
        }
    }

    void invalidateSubnetBroadcastCache() {
        subnetCacheGen_.fetch_add(1, std::memory_order_acq_rel);
        wifiProbeSeq_.fetch_add(1, std::memory_order_acq_rel);
        notifyWifiDiscWake();
    }

    std::vector<uint32_t> getCachedSubnetBroadcasts(const std::string& bindIp) {
        const uint32_t gen = subnetCacheGen_.load(std::memory_order_acquire);
        const uint64_t now = GetTickCount64();
        return subnetCache_.getOrFetch(bindIp, now, gen, &NomiEngine::getSubnetBroadcasts);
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

    struct PendingWifiHandshake {
        uint32_t peerAddr = 0;
        uint64_t pskGeneration = 0;
        std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN> watchNonce{};
        std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN> pcNonce{};
        ULONGLONG createdMs = 0;
        std::shared_ptr<WifiCryptoSession> session;
    };

    std::wstring persistAndApplyWifiPsk(const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& psk, bool clearKeySyncPending) {
        std::wstring fp = wifiPskFingerprintWide(psk);
        std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN> nextPcNonce{};
        crypto_detail::fillRandomBytes(nextPcNonce.data(), nextPcNonce.size());
        persistAndSwapWifiKey(
            wifiKeyPersistMtx_, wifiCryptoMtx_, [&]() { saveWifiPskDpapi(getConfigDir(), psk); },
            [&]() {
                wifiPsk_ = psk;
                wifiPskReady_.store(true, std::memory_order_release);
                wifiPskPendingConfirmation_.store(false, std::memory_order_release);
                wifiPskConfirmingGen_.store(0, std::memory_order_release);
                wifiPskPersistFailed_.store(false, std::memory_order_release);
                wifiPskGeneration_.fetch_add(1, std::memory_order_acq_rel);
                wifiPskFingerprint_ = fp;
                resetWifiCryptoSessionLocked();
                if (clearKeySyncPending) {
                    wifiKeySyncPending_.store(false, std::memory_order_release);
                }
                wifiPcNonce_ = nextPcNonce;
            });
        crypto_detail::secureZero(nextPcNonce.data(), nextPcNonce.size());
        disconnectWifi(true);
        wifiProbeSeq_.fetch_add(1, std::memory_order_acq_rel);
        notifyWifiDiscWake();
        return fp;
    }

    bool runSetWifiPairingCodeOnWorker(SensitiveString& secretCode, uint64_t expectedGen) {
        SensitiveKey derived;
        const bool derivedOk = derivePskFromPairingCode(secretCode.value, derived.bytes);
        secretCode.zeroNow();
        if (!derivedOk) {
            return false;
        }
        std::wstring fp = wifiPskFingerprintWide(derived.bytes);
        std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN> nextPcNonce{};
        crypto_detail::fillRandomBytes(nextPcNonce.data(), nextPcNonce.size());
        const bool applied = applyPendingWifiKeyIfEligible(
            wifiKeyPersistMtx_, wifiCryptoMtx_, wifiPskReady_, wifiPskPendingConfirmation_, wifiPskPersistFailed_,
            wifiPskGeneration_, wifiPskConfirmingGen_, expectedGen, [&]() {
                wifiPsk_ = derived.bytes;
                wifiPskReady_.store(true, std::memory_order_release);
                wifiPskPendingConfirmation_.store(true, std::memory_order_release);
                wifiPskConfirmingGen_.store(0, std::memory_order_release);
                wifiPskPersistFailed_.store(false, std::memory_order_release);
                wifiPskGeneration_.fetch_add(1, std::memory_order_acq_rel);
                wifiPskFingerprint_ = fp;
                resetWifiCryptoSessionLocked();
                wifiKeySyncPending_.store(false, std::memory_order_release);
                wifiPcNonce_ = nextPcNonce;
            });
        crypto_detail::secureZero(nextPcNonce.data(), nextPcNonce.size());
        derived.zeroNow();
        if (!applied) {
            return false;
        }
        disconnectWifi(true);
        wifiProbeSeq_.fetch_add(1, std::memory_order_acq_rel);
        notifyWifiDiscWake();
        return true;
    }

    void confirmPendingWifiPskPersistence(uint64_t expectedGen,
                                          const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>* expectedKey = nullptr) {
        if (expectedGen == 0 || !wifiPskPendingConfirmation_.load(std::memory_order_acquire)) {
            return;
        }
        auto keyCopy = std::make_shared<SensitiveKey>();
        if (!preparePendingWifiKeyConfirmSnapshot(wifiCryptoMtx_, wifiPskReady_, wifiPskPendingConfirmation_,
                                                  wifiPskGeneration_, wifiPskConfirmingGen_, wifiPsk_, expectedGen,
                                                  expectedKey, keyCopy->bytes)) {
            return;
        }
        ensureControlWorkerStarted();
        const bool queued = controlWorker_.enqueue([this, keyCopy, targetGen = expectedGen]() {
            bool writeFailed = false;
            const bool persisted = persistConfirmedWifiKeyIfGenerationMatches(
                wifiKeyPersistMtx_, wifiCryptoMtx_, wifiPskReady_, wifiPskPendingConfirmation_, wifiPskGeneration_,
                targetGen, keyCopy->bytes,
                [](const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& psk) {
                    return saveWifiPskDpapi(getConfigDir(), psk);
                },
                &writeFailed);
            keyCopy->zeroNow();
            bool stillSameGen = false;
            {
                std::lock_guard<std::mutex> cryptoLk(wifiCryptoMtx_);
                if (wifiPskConfirmingGen_.load(std::memory_order_acquire) == targetGen) {
                    wifiPskConfirmingGen_.store(0, std::memory_order_release);
                }
                if (writeFailed) {
                    stillSameGen = wifiPskReady_.load(std::memory_order_acquire) &&
                                   wifiPskGeneration_.load(std::memory_order_acquire) == targetGen;
                    if (stillSameGen) {
                        wifiPskPersistFailed_.store(true, std::memory_order_release);
                    }
                }
            }
            if (persisted) {
                wifiPskPersistFailed_.store(false, std::memory_order_release);
                diag_.clearActiveErrorForSubsystem(L"WIFI");
                diag_.record(DiagSeverity::Info, L"WIFI", L"WIFI_PAIRING_CONFIRMED", L"Pending Wi-Fi PSK persisted");
                notifyStateChanged();
            } else if (writeFailed && stillSameGen) {
                diag_.record(DiagSeverity::Error, L"WIFI", L"WIFI_PSK_SAVE_FAIL",
                             L"Active Wi-Fi pairing is connected in memory, but saving PSK to DPAPI failed");
                notifyStateChanged();
            }
        });
        if (!queued) {
            {
                std::lock_guard<std::mutex> cryptoLk(wifiCryptoMtx_);
                if (wifiPskConfirmingGen_.load(std::memory_order_acquire) == expectedGen) {
                    wifiPskConfirmingGen_.store(0, std::memory_order_release);
                }
            }
            keyCopy->zeroNow();
        }
    }

    bool runRetryPersistWifiKeyOnWorker() {
        SensitiveKey keyCopy;
        uint64_t targetGen = 0;
        {
            std::lock_guard<std::mutex> cryptoLk(wifiCryptoMtx_);
            if (!wifiPskReady_.load(std::memory_order_acquire)) {
                return false;
            }
            if (!wifiPskPendingConfirmation_.load(std::memory_order_acquire) &&
                !wifiPskPersistFailed_.load(std::memory_order_acquire)) {
                return true;
            }
            keyCopy.bytes = wifiPsk_;
            targetGen = wifiPskGeneration_.load(std::memory_order_acquire);
        }
        bool writeFailed = false;
        const bool persisted = persistConfirmedWifiKeyIfGenerationMatches(
            wifiKeyPersistMtx_, wifiCryptoMtx_, wifiPskReady_, wifiPskPendingConfirmation_, wifiPskGeneration_,
            targetGen, keyCopy.bytes,
            [](const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& psk) { return saveWifiPskDpapi(getConfigDir(), psk); },
            &writeFailed);
        keyCopy.zeroNow();
        if (persisted) {
            wifiPskPersistFailed_.store(false, std::memory_order_release);
            diag_.clearActiveErrorForSubsystem(L"WIFI");
            diag_.record(DiagSeverity::Info, L"WIFI", L"WIFI_PAIRING_CONFIRMED",
                         L"Pending Wi-Fi PSK persisted on retry");
            return true;
        }
        if (writeFailed) {
            bool stillSameGen = false;
            {
                std::lock_guard<std::mutex> cryptoLk(wifiCryptoMtx_);
                stillSameGen = wifiPskReady_.load(std::memory_order_acquire) &&
                               wifiPskGeneration_.load(std::memory_order_acquire) == targetGen;
                if (stillSameGen) {
                    wifiPskPersistFailed_.store(true, std::memory_order_release);
                }
            }
            if (stillSameGen) {
                diag_.record(DiagSeverity::Error, L"WIFI", L"WIFI_PSK_SAVE_FAIL",
                             L"Retry saving Wi-Fi PSK to DPAPI failed");
            }
        }
        return false;
    }

    bool runRotateWifiKeyOnWorker(bool& outUsbSynced) {
        outUsbSynced = false;
        SensitiveKey nextPsk;
        if (!crypto_detail::fillRandomBytes(nextPsk.bytes.data(), nextPsk.bytes.size())) {
            return false;
        }
        const std::wstring fp = persistAndApplyWifiPsk(nextPsk.bytes, /*clearKeySyncPending=*/false);

        bool usbSynced = false;
        SOCKET sUsb = usbStreamSock_.load(std::memory_order_acquire);
        if (usbConnected_.load(std::memory_order_acquire) && sUsb != INVALID_SOCKET) {
            usbSynced = sendStreamPacketWithPayload(sUsb, TYPE_KEY_SYNC, 0, 0, 48, nextPsk.bytes.data(),
                                                    static_cast<uint16_t>(nextPsk.bytes.size()));
        }
        wifiKeySyncPending_.store(!usbSynced, std::memory_order_release);
        nextPsk.zeroNow();
        diag_.record(DiagSeverity::Info, L"WIFI", L"WIFI_KEY_ROTATED",
                     L"fp=" + fp + (usbSynced ? L" usbSynced=1" : L" usbSynced=0"));
        outUsbSynced = usbSynced;
        return true;
    }

    void runUnpairWifiOnWorker() {
        persistAndSwapWifiKey(
            wifiKeyPersistMtx_, wifiCryptoMtx_,
            [&]() {
                deleteWifiPskDpapi(getConfigDir());
                deleteLastWatchIp();
            },
            [&]() {
                resetWifiCryptoSessionLocked();
                wifiKeySyncPending_.store(false, std::memory_order_release);
                crypto_detail::secureZero(wifiPsk_.data(), wifiPsk_.size());
                wifiPskReady_.store(false, std::memory_order_release);
                wifiPskPendingConfirmation_.store(false, std::memory_order_release);
                wifiPskConfirmingGen_.store(0, std::memory_order_release);
                wifiPskPersistFailed_.store(false, std::memory_order_release);
                wifiPskGeneration_.fetch_add(1, std::memory_order_acq_rel);
                wifiPskFingerprint_.clear();
            });
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            wifiPeerAddr_.store(0u, std::memory_order_release);
            pendingSavePeerAddr_.store(0u, std::memory_order_release);
            wifiPeerIp_.clear();
            lastWatchIp_.clear();
        }
        disconnectWifi(true);
        diag_.record(DiagSeverity::Info, L"WIFI", L"WIFI_UNPAIRED", L"Wi-Fi PSK cleared");
    }

    bool runCancelPendingWifiPairingOnWorker(uint64_t expectedGen) {
        const bool cancelled = cancelPendingWifiKeyIfUnconfirmed(
            wifiKeyPersistMtx_, wifiCryptoMtx_, wifiPskReady_, wifiPskPendingConfirmation_, wifiPskPersistFailed_,
            wifiPskGeneration_, wifiPskConfirmingGen_, expectedGen, [&]() {
                resetWifiCryptoSessionLocked();
                wifiKeySyncPending_.store(false, std::memory_order_release);
                crypto_detail::secureZero(wifiPsk_.data(), wifiPsk_.size());
                wifiPskReady_.store(false, std::memory_order_release);
                wifiPskPendingConfirmation_.store(false, std::memory_order_release);
                wifiPskConfirmingGen_.store(0, std::memory_order_release);
                wifiPskPersistFailed_.store(false, std::memory_order_release);
                wifiPskGeneration_.fetch_add(1, std::memory_order_acq_rel);
                wifiPskFingerprint_.clear();
            });
        if (!cancelled) {
            return false;
        }
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            wifiPeerAddr_.store(0u, std::memory_order_release);
            pendingSavePeerAddr_.store(0u, std::memory_order_release);
            wifiPeerIp_.clear();
        }
        disconnectWifi(true);
        diag_.record(DiagSeverity::Info, L"WIFI", L"WIFI_PAIRING_CANCELLED", L"Pending Wi-Fi pairing cancelled");
        return true;
    }

    bool ensureOrGetWifiPsk(std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& outPsk, uint64_t* outGeneration = nullptr,
                            bool* outWasPending = nullptr) {
        std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN> nextPcNonce{};
        bool newlyGenerated = false;
        std::wstring fp;
        const bool ok = ensureOrGetWifiKeySplitLocked(
            wifiKeyPersistMtx_, wifiCryptoMtx_, wifiPskReady_, wifiPsk_, outPsk, newlyGenerated, fp,
            [&](std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& candidate) {
                if (!crypto_detail::fillRandomBytes(candidate.data(), candidate.size())) {
                    return false;
                }
                crypto_detail::fillRandomBytes(nextPcNonce.data(), nextPcNonce.size());
                return true;
            },
            [](const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& candidate) { return wifiPskFingerprintWide(candidate); },
            [&](const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& candidate) {
                saveWifiPskDpapi(getConfigDir(), candidate);
            },
            [&](const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& candidate, const std::wstring& candidateFp) {
                wifiPsk_ = candidate;
                wifiPskReady_.store(true, std::memory_order_release);
                wifiPskPendingConfirmation_.store(false, std::memory_order_release);
                wifiPskConfirmingGen_.store(0, std::memory_order_release);
                wifiPskPersistFailed_.store(false, std::memory_order_release);
                wifiPskGeneration_.fetch_add(1, std::memory_order_acq_rel);
                wifiPskFingerprint_ = candidateFp;
                wifiPcNonce_ = nextPcNonce;
            },
            &wifiPskGeneration_, &wifiPskPendingConfirmation_, outGeneration, outWasPending);
        crypto_detail::secureZero(nextPcNonce.data(), nextPcNonce.size());
        if (!ok) {
            return false;
        }
        if (newlyGenerated) {
            diag_.record(DiagSeverity::Info, L"WIFI", L"WIFI_KEY_PROVISIONED", L"fp=" + fp);
            wifiProbeSeq_.fetch_add(1, std::memory_order_acq_rel);
            notifyWifiDiscWake();
            notifyStateChanged();
        }
        return true;
    }

    bool preparePendingWifiHandshake(uint32_t peerAddr, const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& psk,
                                     uint64_t pskGeneration,
                                     const std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN>& watchNonce, ULONGLONG nowMs,
                                     std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN>& outPcNonce) {
        if (pskGeneration == 0) {
            return false;
        }
        constexpr ULONGLONG kHandshakeTtlMs = 15000ULL;
        constexpr size_t kMaxPendingHandshakes = 8u;
        {
            std::lock_guard<std::mutex> lk(wifiCryptoMtx_);
            if (!wifiPskReady_.load(std::memory_order_acquire) ||
                wifiPskGeneration_.load(std::memory_order_acquire) != pskGeneration) {
                return false;
            }
            std::erase_if(pendingWifiHandshakes_, [&](const PendingWifiHandshake& h) {
                return (nowMs - h.createdMs) > kHandshakeTtlMs || h.pskGeneration != pskGeneration;
            });
            for (auto& h : pendingWifiHandshakes_) {
                if (h.peerAddr == peerAddr && h.pskGeneration == pskGeneration &&
                    crypto_detail::constantTimeEqual(h.watchNonce.data(), watchNonce.data(),
                                                     WIFI_CRYPTO_HS_NONCE_LEN)) {
                    h.createdMs = nowMs;
                    outPcNonce = h.pcNonce;
                    return true;
                }
            }
        }

        std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN> freshPcNonce{};
        if (!crypto_detail::fillRandomBytes(freshPcNonce.data(), freshPcNonce.size())) {
            return false;
        }
        auto candidate = std::make_shared<WifiCryptoSession>();
        if (!candidate->init(psk, watchNonce, freshPcNonce)) {
            return false;
        }

        {
            std::lock_guard<std::mutex> lk(wifiCryptoMtx_);
            if (!wifiPskReady_.load(std::memory_order_acquire) ||
                wifiPskGeneration_.load(std::memory_order_acquire) != pskGeneration) {
                return false;
            }
            if (pendingWifiHandshakes_.size() >= kMaxPendingHandshakes) {
                pendingWifiHandshakes_.erase(pendingWifiHandshakes_.begin());
            }
            PendingWifiHandshake entry;
            entry.peerAddr = peerAddr;
            entry.pskGeneration = pskGeneration;
            entry.watchNonce = watchNonce;
            entry.pcNonce = freshPcNonce;
            entry.createdMs = nowMs;
            entry.session = std::move(candidate);
            pendingWifiHandshakes_.push_back(std::move(entry));
        }
        outPcNonce = freshPcNonce;
        return true;
    }

    bool verifyAndDecryptWifiUplink(uint32_t peerAddr, const uint8_t* rxBuf, size_t n, DecryptedWifiPacket& outDec,
                                    uint64_t& outPskGeneration) {
        outPskGeneration = 0;
        std::shared_ptr<WifiCryptoSession> activeSess;
        uint64_t activeSessGen = 0;
        std::vector<std::pair<std::shared_ptr<WifiCryptoSession>, uint64_t>> candidates;
        {
            std::lock_guard<std::mutex> lk(wifiCryptoMtx_);
            const uint64_t curGen = wifiPskGeneration_.load(std::memory_order_acquire);
            if (curGen == 0 || !wifiPskReady_.load(std::memory_order_acquire)) return false;
            if (activeWifiSession_) {
                if (activeWifiPeerAddr_ != peerAddr || activeWifiSessionPskGen_ != curGen) {
                    return false;
                }
                activeSess = activeWifiSession_;
                activeSessGen = activeWifiSessionPskGen_;
            } else {
                for (auto it = pendingWifiHandshakes_.rbegin(); it != pendingWifiHandshakes_.rend(); ++it) {
                    if (it->peerAddr == peerAddr && it->session && it->pskGeneration == curGen) {
                        candidates.emplace_back(it->session, it->pskGeneration);
                    }
                }
            }
        }

        if (activeSess) {
            if (!activeSess->decryptUplink(rxBuf, n, outDec)) {
                return false;
            }
            outPskGeneration = activeSessGen;
            return true;
        }

        for (const auto& [cand, candGen] : candidates) {
            if (cand->decryptUplink(rxBuf, n, outDec)) {
                std::lock_guard<std::mutex> lk(wifiCryptoMtx_);
                if (!wifiPskReady_.load(std::memory_order_acquire) ||
                    wifiPskGeneration_.load(std::memory_order_acquire) != candGen) {
                    return false;
                }
                if (!activeWifiSession_) {
                    activeWifiSession_ = cand;
                    activeWifiPeerAddr_ = peerAddr;
                    activeWifiSessionPskGen_ = candGen;
                    pendingWifiHandshakes_.clear();
                    outPskGeneration = candGen;
                    return true;
                }
                if (activeWifiSession_ == cand && activeWifiPeerAddr_ == peerAddr &&
                    activeWifiSessionPskGen_ == candGen) {
                    outPskGeneration = candGen;
                    return true;
                }
                return false;
            }
        }
        return false;
    }

    void wifiDiscoveryLoop() {
        char rxBuf[512];

        while (running_.load(std::memory_order_acquire)) {
            flushPendingSaveWatchIp();
            bool hasPskOuter = isWifiPaired();
            if (paused_.load(std::memory_order_acquire) ||
                !isWifiAllowed(mode_.load(std::memory_order_acquire), isUsbOwned()) ||
                wifiConnected_.load(std::memory_order_acquire) || !hasPskOuter) {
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
            disableUdpConnReset(s);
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
            WifiDiscoveryBackoff probeBackoff;
            bool wasDiscovering = false;

            while (running_.load(std::memory_order_acquire) &&
                   wifiBindSeq_.load(std::memory_order_acquire) == bindSeq) {
                flushPendingSaveWatchIp();

                std::array<uint8_t, WIFI_CRYPTO_KEY_LEN> psk{};
                std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN> pcNonce{};
                uint64_t pskGen = 0;
                bool havePsk = false;
                {
                    std::lock_guard<std::mutex> lk(wifiCryptoMtx_);
                    havePsk = wifiPskReady_.load(std::memory_order_acquire);
                    if (havePsk) {
                        psk = wifiPsk_;
                        pcNonce = wifiPcNonce_;
                        pskGen = wifiPskGeneration_.load(std::memory_order_acquire);
                    }
                }

                ModePref m = mode_.load(std::memory_order_acquire);
                bool allowWifi = !paused_.load(std::memory_order_acquire) && isWifiAllowed(m, isUsbOwned());
                bool needDiscovery = allowWifi && !wifiConnected_.load(std::memory_order_acquire) && havePsk;

                if (!needDiscovery) {
                    crypto_detail::secureZero(psk.data(), psk.size());
                    wasDiscovering = false;
                    lastProbeMs = 0;
                    if (wifiDiscWakeEvent_) {
                        WaitForSingleObject(wifiDiscWakeEvent_, INFINITE);
                    } else {
                        Sleep(200);
                    }
                    continue;
                }
                if (!wasDiscovering) {
                    wasDiscovering = true;
                    probeBackoff.reset();
                    lastProbeMs = 0;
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
                std::string pcHello = buildWifiPcHello(psk, advertisedPort, UDP_DOWNLINK_PORT, pcNonce);

                uint32_t curProbeSeq = wifiProbeSeq_.load(std::memory_order_acquire);
                bool forceProbe = (curProbeSeq != lastProbeSeq);
                if (forceProbe) {
                    lastProbeSeq = curProbeSeq;
                    probeBackoff.reset();
                }

                ULONGLONG now = GetTickCount64();
                ULONGLONG probeIntervalMs = probeBackoff.currentIntervalMs(!manualIp.empty());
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
                        auto bcasts = getCachedSubnetBroadcasts(bindIp);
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
                    probeBackoff.onProbeSent();
                }

                auto handleDiscoveryPacket = [&](const sockaddr_in& fromIn, int n) {
                    rxBuf[n] = '\0';
                    if (wifiConnected_.load(std::memory_order_acquire) || paused_.load(std::memory_order_acquire) ||
                        !isWifiAllowed(mode_.load(std::memory_order_acquire), isUsbOwned())) {
                        return;
                    }
                    uint32_t peerAddr = static_cast<uint32_t>(fromIn.sin_addr.s_addr);
                    uint32_t manualAddr = wifiManualAddr_.load(std::memory_order_acquire);
                    if (!matchesManualIpv4Addr(manualAddr, peerAddr)) {
                        return;
                    }
                    std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN> watchNonce{};
                    WifiHelloVerifyStatus verifyStatus =
                        verifyWifiWatchHello(std::string(rxBuf, static_cast<size_t>(n)), psk, watchNonce);
                    if (verifyStatus == WifiHelloVerifyStatus::Ok) {
                        bool clearedMismatch = false;
                        {
                            std::lock_guard<std::mutex> lk(wifiCryptoMtx_);
                            wifiMismatchTracker_.reset();
                            clearedMismatch = wifiKeyMismatch_.exchange(false, std::memory_order_acq_rel);
                        }
                        if (clearedMismatch) {
                            notifyStateChanged();
                        }
                        std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN> sessionPcNonce{};
                        if (preparePendingWifiHandshake(peerAddr, psk, pskGen, watchNonce, GetTickCount64(),
                                                        sessionPcNonce)) {
                            probeBackoff.reset();
                            std::string pairedReply =
                                buildWifiPcHello(psk, advertisedPort, UDP_DOWNLINK_PORT, sessionPcNonce, &watchNonce);
                            sockaddr_in replyAddr = fromIn;
                            replyAddr.sin_port = htons(UDP_DISCOVERY_PORT);
                            sendto(s, pairedReply.data(), static_cast<int>(pairedReply.size()), 0,
                                   reinterpret_cast<sockaddr*>(&replyAddr), sizeof(replyAddr));
                        }
                    } else if (verifyStatus == WifiHelloVerifyStatus::HmacMismatch) {
                        bool mismatchActive = false;
                        bool newlyTriggered = false;
                        {
                            std::lock_guard<std::mutex> lk(wifiCryptoMtx_);
                            mismatchActive = wifiMismatchTracker_.recordMismatch(peerAddr, GetTickCount64());
                            if (mismatchActive) {
                                newlyTriggered = !wifiKeyMismatch_.exchange(true, std::memory_order_acq_rel);
                            }
                        }
                        if (mismatchActive) {
                            diag_.record(DiagSeverity::Warn, L"WIFI", L"WIFI_KEY_MISMATCH",
                                         L"Watch discovery HMAC mismatch; resync Wi-Fi key via pairing code or USB",
                                         DiagRingBuffer::kDefaultRetryCooldownMs);
                            if (newlyTriggered) {
                                notifyStateChanged();
                            }
                        }
                    }
                };

                if (useEventSelect) {
                    uint64_t nextProbeIntervalMs = probeBackoff.currentIntervalMs(!manualIp.empty());
                    uint32_t waitMs = computeDiscoveryWaitMs(GetTickCount64(), lastProbeMs, nextProbeIntervalMs);
                    WSAEVENT events[2] = {wifiDiscWakeEvent_, sockEvt};
                    DWORD evCount = wifiDiscWakeEvent_ ? 2u : 1u;
                    WSAEVENT* evPtr = wifiDiscWakeEvent_ ? events : &sockEvt;
                    DWORD waitRes = WSAWaitForMultipleEvents(evCount, evPtr, FALSE, static_cast<DWORD>(waitMs), FALSE);
                    if (!running_.load(std::memory_order_acquire) ||
                        wifiBindSeq_.load(std::memory_order_acquire) != bindSeq) {
                        crypto_detail::secureZero(psk.data(), psk.size());
                        break;
                    }
                    if (waitRes == WSA_WAIT_FAILED) {
                        crypto_detail::secureZero(psk.data(), psk.size());
                        break;
                    }
                    bool sockSignaled = (wifiDiscWakeEvent_ && waitRes == WSA_WAIT_EVENT_0 + 1) ||
                                        (!wifiDiscWakeEvent_ && waitRes == WSA_WAIT_EVENT_0);
                    if (sockSignaled) {
                        WSANETWORKEVENTS netEvents{};
                        if (WSAEnumNetworkEvents(s, sockEvt, &netEvents) == SOCKET_ERROR) {
                            crypto_detail::secureZero(psk.data(), psk.size());
                            break;
                        }
                        if (netEvents.lNetworkEvents & FD_READ) {
                            bool fatalSockErr =
                                drainNonBlockingUdpPackets(s, bindSeq, rxBuf, static_cast<int>(sizeof(rxBuf) - 1),
                                                           [&](const sockaddr_in& from, int n) {
                                                               handleDiscoveryPacket(from, n);
                                                               return true;
                                                           });
                            if (fatalSockErr) {
                                crypto_detail::secureZero(psk.data(), psk.size());
                                break;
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
                crypto_detail::secureZero(psk.data(), psk.size());
            }
            closeSocketAtomic(wifiDiscSock_);
            if (sockEvt != WSA_INVALID_EVENT) {
                WSACloseEvent(sockEvt);
            }
        }
    }

    void setWifiPeer(uint32_t peerAddr) {
        if (peerAddr == 0u || peerAddr == static_cast<uint32_t>(INADDR_NONE)) return;
        if (wifiPeerAddr_.load(std::memory_order_acquire) == peerAddr) return;

        char ipBuf[INET_ADDRSTRLEN]{};
        if (!formatIpv4Addr(peerAddr, ipBuf, sizeof(ipBuf))) return;

        bool isNew = false;
        {
            std::lock_guard<std::mutex> lk(statusMtx_);
            if (wifiPeerAddr_.load(std::memory_order_relaxed) != peerAddr) {
                wifiPeerAddr_.store(peerAddr, std::memory_order_release);
                wifiPeerIp_ = ipBuf;
                lastWatchIp_ = ipBuf;
                isNew = true;
            }
        }
        if (isNew) {
            pendingSavePeerAddr_.store(peerAddr, std::memory_order_release);
            notifyWifiDiscWake();
        }
    }

    void flushPendingSaveWatchIp() {
        uint32_t addrToSave = pendingSavePeerAddr_.exchange(0u, std::memory_order_acq_rel);
        if (addrToSave == 0u || addrToSave == static_cast<uint32_t>(INADDR_NONE)) return;
        char ipBuf[INET_ADDRSTRLEN]{};
        if (formatIpv4Addr(addrToSave, ipBuf, sizeof(ipBuf))) {
            saveLastWatchIp(ipBuf);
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
            wifiDownlinkQueue_.clear();
            audio_.startLoopback(lbId,
                                 [this](const int16_t* pcm, size_t cnt, float rms) { onLoopbackFrame(pcm, cnt, rms); });
            wifiLoopbackRunning_ = true;
            notifyWifiDownlinkWake();
        } else if (!shouldRun && wifiLoopbackRunning_) {
            audio_.stopLoopback();
            wifiLoopbackRunning_ = false;
            wifiDownlinkQueue_.clear();
            spkLevel_.store(0.0f, std::memory_order_relaxed);
            lastDownlinkActiveMs_.store(0, std::memory_order_relaxed);
            clearEchoBlockedState();
            notifyWifiDownlinkWake();
        }
    }

    void disconnectWifi(bool expected = false) {
        clearEchoBlockedState();
        bool duplexWasActive;
        bool wasWifiConnected;
        bool releasedOwnership;
        {
            std::lock_guard<std::mutex> transitionLk(audioStateTransitionMtx_);
            {
                std::lock_guard<std::mutex> lk(wifiCryptoMtx_);
                if (activeWifiSession_) {
                    activeWifiSession_->reset();
                    activeWifiSession_.reset();
                }
                activeWifiPeerAddr_ = 0;
                activeWifiSessionPskGen_ = 0;
                pendingWifiHandshakes_.clear();
                crypto_detail::fillRandomBytes(wifiPcNonce_.data(), wifiPcNonce_.size());
            }
            wifiDownSeq_.store(0, std::memory_order_release);
            lastWifiDuplexCtrlMs_.store(0, std::memory_order_relaxed);
            lastDownlinkSentMs_.store(0, std::memory_order_relaxed);
            duplexWasActive = wifiDuplexActive_.exchange(false, std::memory_order_acq_rel);
            wasWifiConnected = wifiConnected_.exchange(false, std::memory_order_acq_rel);
            const auto wifiToken = transportOwnership_.current();
            releasedOwnership = isWifiTransport(wifiToken.transport) && transportOwnership_.release(wifiToken);
            if (releasedOwnership) {
                finalizeReleasedSessionLocked(wifiToken.transport, expected, wifiToken.sessionGen);
            }
        }
        if (wasWifiConnected || releasedOwnership) {
            {
                std::lock_guard<std::mutex> lbLk(wifiLoopbackMtx_);
                syncWifiLoopbackLocked();
            }
            wifiDownlinkQueue_.clear();
            spkLevel_.store(0.0f);
            notifyWifiDiscWake();
            notifyStateChanged();
        } else if (duplexWasActive) {
            wifiDownlinkQueue_.clear();
            notifyStateChanged();
        }
    }

    bool resolveWifiDownlinkTarget(SOCKET& sockOut, sockaddr_in& dstOut) const {
        SOCKET s = wifiDownlinkSock_.load(std::memory_order_acquire);
        if (s == INVALID_SOCKET) return false;
        const uint32_t peerAddr = wifiPeerAddr_.load(std::memory_order_acquire);
        sockaddr_in dst{};
        if (!fillIpv4Sockaddr(peerAddr, UDP_DOWNLINK_PORT, dst)) return false;
        sockOut = s;
        dstOut = dst;
        return true;
    }

    bool sendWifiDownlinkPacket(SOCKET s, const sockaddr_in& dst, uint8_t type, uint8_t flags,
                                const uint8_t* payload = nullptr, size_t payloadLen = 0) {
        std::shared_ptr<WifiCryptoSession> sess;
        {
            std::lock_guard<std::mutex> lk(wifiCryptoMtx_);
            sess = activeWifiSession_;
        }
        if (!sess || !sess->isActive()) {
            return false;
        }
        uint16_t seq = wifiDownSeq_.fetch_add(1);
        size_t copyLen = (payload && payloadLen > 0) ? std::min<size_t>(payloadLen, 640) : 0;
        uint8_t wirePkt[WIFI_CRYPTO_HEADER_LEN + WIFI_CRYPTO_INNER_HEADER_LEN + 640 + WIFI_CRYPTO_TAG_LEN];
        size_t wireLen = sess->encryptDownlink(type, flags, 0, 16, seq, payload, copyLen, wirePkt, sizeof(wirePkt));
        if (wireLen == 0) {
            // Counter exhausted or session closed: never fall back to cleartext; trigger fresh handshake
            disconnectWifi(false);
            wifiProbeSeq_.fetch_add(1, std::memory_order_acq_rel);
            notifyWifiDiscWake();
            return false;
        }
        int totalLen = static_cast<int>(wireLen);
        int sent = sendto(s, reinterpret_cast<const char*>(wirePkt), totalLen, 0,
                          reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
        return sent == totalLen;
    }

    void handleWatchMicPacket(uint8_t type, const uint8_t* payload, size_t payloadBytes, uint8_t srKhz,
                              uint32_t defaultSampleRate, bool wirelessBuffer, bool isMuted, bool wifiMicOnly = false) {
        if (type == TYPE_MIC_AUDIO && payload && payloadBytes >= 2) {
            audio_.setTelemetrySuppressed(isMuted);
            uint32_t sr = (srKhz > 0) ? (static_cast<uint32_t>(srKhz) * 1000u) : defaultSampleRate;
            float lvl = 0.0f;
            MicMeterSample meter{};
            audio_.pushWatchMicPcm(reinterpret_cast<const int16_t*>(payload), payloadBytes / 2, sr, wirelessBuffer,
                                   micGain_.load(std::memory_order_relaxed),
                                   noiseSuppression_.load(std::memory_order_relaxed), lvl, &meter,
                                   rnnoiseStrength_.load(std::memory_order_relaxed),
                                   legacyGateThreshold_.load(std::memory_order_relaxed), wifiMicOnly);
            micLevel_.store(lvl, std::memory_order_relaxed);
            micPeakDbfs_.store(meter.peakDbfs, std::memory_order_relaxed);
            if (meter.clipped) {
                micClipCount_.fetch_add(1u, std::memory_order_relaxed);
            }
            if ((telemetryFrameCounter_.fetch_add(1, std::memory_order_relaxed) % 25u) == 0u) {
                sampleTelemetryBufferMs(audio_.getBufferMs());
            }
        } else if (type == TYPE_HEARTBEAT) {
            audio_.setTelemetrySuppressed(true);
            micLevel_.store(0.0f, std::memory_order_relaxed);
            micPeakDbfs_.store(kMicMeterFloorDbfs, std::memory_order_relaxed);
        } else if (type == TYPE_TELEMETRY && payload && payloadBytes >= TELEMETRY_PAYLOAD_LEN) {
            WatchTelemetrySnapshot snap{};
            if (parseWatchTelemetryPayload(payload, payloadBytes, snap)) {
                recordWatchTelemetrySnapshot(snap);
            }
        } else if (type == TYPE_PRESENCE_WAKE && payload && payloadBytes >= PRESENCE_WAKE_PAYLOAD_LEN) {
            PresenceWakeEvent ev{};
            if (parsePresenceWakePayload(payload, payloadBytes, ev)) {
                std::function<void(const PresenceWakeEvent&)> cb;
                {
                    std::lock_guard<std::mutex> lk(presenceWakeMtx_);
                    cb = presenceWakeCb_;
                }
                if (cb) {
                    cb(ev);
                }
            }
        } else if (type == TYPE_DOOR_EVENT && payload && payloadBytes >= DOOR_EVENT_PAYLOAD_LEN) {
            DoorPressureEvent ev{};
            if (parseDoorEventPayload(payload, payloadBytes, ev)) {
                std::function<void(const DoorPressureEvent&)> cb;
                {
                    std::lock_guard<std::mutex> lk(doorEventMtx_);
                    cb = doorEventCb_;
                }
                if (cb) {
                    cb(ev);
                }
            }
        } else if (type == TYPE_SENSOR_LIVE && payload && payloadBytes >= SENSOR_LIVE_PAYLOAD_LEN) {
            SensorLivePacket pkt{};
            if (parseSensorLivePayload(payload, payloadBytes, pkt)) {
                {
                    std::lock_guard<std::mutex> lk(sensorLiveMtx_);
                    watchSensorLive_ = pkt;
                }
                sensorLiveSeq_.fetch_add(1, std::memory_order_release);
            }
        } else if (type == TYPE_ACOUSTIC_CMD && payload && payloadBytes >= ACOUSTIC_CMD_PAYLOAD_LEN) {
            AcousticCmdPacket cmd{};
            if (parseAcousticCmdPayload(payload, payloadBytes, cmd) && cmd.cmd == ACOUSTIC_CMD_CANCEL_RIR_SWEEP) {
                RoomCalibrationFailure reason = RoomCalibrationFailure::Canceled;
                if (cmd.arg0 == ACOUSTIC_CANCEL_REASON_MIC_MUTED) {
                    reason = RoomCalibrationFailure::WatchMuted;
                } else if (cmd.arg0 == ACOUSTIC_CANCEL_REASON_SPEAKER_MUTED) {
                    reason = RoomCalibrationFailure::WatchSpeakerMuted;
                } else if (cmd.arg0 == ACOUSTIC_CANCEL_REASON_NOT_USB) {
                    reason = RoomCalibrationFailure::NotUsb;
                }
                audio_.cancelRoomSweepCalibration(reason, true);
            }
        }
    }

    bool sendPayloadToActiveWatchOnWorker(uint8_t type, const uint8_t* payload, uint16_t payloadLen) {
        if (!payload || payloadLen == 0) return false;
        if (usbConnected_.load(std::memory_order_acquire)) {
            SOCKET s = usbStreamSock_.load(std::memory_order_acquire);
            if (s != INVALID_SOCKET) {
                return sendStreamPacketWithPayload(s, type, 0, 0, 48, payload, payloadLen);
            }
        }
        if (wifiConnected_.load(std::memory_order_acquire)) {
            SOCKET s = INVALID_SOCKET;
            sockaddr_in dst{};
            if (resolveWifiDownlinkTarget(s, dst)) {
                return sendWifiDownlinkPacket(s, dst, type, 0, payload, payloadLen);
            }
        }
        if (btConnected_.load(std::memory_order_acquire)) {
            SOCKET s = btSock_.load(std::memory_order_acquire);
            if (s != INVALID_SOCKET) {
                return sendStreamPacketWithPayload(s, type, 0, 0, 16, payload, payloadLen);
            }
        }
        return false;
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
        if (!wifiConnected_.load(std::memory_order_acquire) || !wifiDuplexActive_.load(std::memory_order_acquire) ||
            localMonitorEnabled_.load(std::memory_order_acquire)) {
            return;
        }
        enqueueWifiDownlinkAudioIfAboveThreshold(
            wifiDownlinkQueue_, pcm16k, samples, rms, []() { return GetTickCount64(); },
            [this]() { notifyWifiDownlinkWake(); });
    }

    void wifiDownlinkLoop() {
        WifiDownlinkFrame frame{};
        while (running_.load(std::memory_order_acquire)) {
            bool poppedAny = false;
            while (running_.load(std::memory_order_acquire) && wifiDownlinkQueue_.pop(frame)) {
                poppedAny = true;
                if (!wifiConnected_.load(std::memory_order_acquire) ||
                    !wifiDuplexActive_.load(std::memory_order_acquire) ||
                    localMonitorEnabled_.load(std::memory_order_acquire)) {
                    continue;
                }
                SOCKET s = INVALID_SOCKET;
                sockaddr_in dst{};
                if (!resolveWifiDownlinkTarget(s, dst)) {
                    continue;
                }
                processWifiDownlinkFrame(
                    frame, lastDownlinkActiveMs_, lastDownlinkSentMs_, spkLevel_,
                    [this, s, &dst](uint8_t type, uint8_t flags, const uint8_t* payload, size_t payloadLen) {
                        sendWifiDownlinkPacket(s, dst, type, flags, payload, payloadLen);
                    });
                if (frame.kind == WifiDownlinkFrameKind::Audio &&
                    lastDownlinkActiveMs_.load(std::memory_order_relaxed) == frame.timestampMs &&
                    shouldBlockEchoInterlock(true, false, echoInterlock_.load(std::memory_order_relaxed), true)) {
                    bool notifyEchoTransition = false;
                    {
                        std::lock_guard<std::mutex> lk(echoNotifyMtx_);
                        echoBlocked_.store(true, std::memory_order_release);
                        lastEchoBlockedMs_.store(frame.timestampMs, std::memory_order_release);
                        notifyEchoTransition = syncEffectiveEchoBlockedLocked(frame.timestampMs);
                    }
                    if (notifyEchoTransition) {
                        notifyStateChanged();
                    }
                }
            }
            if (!running_.load(std::memory_order_acquire)) break;
            if (!poppedAny) {
                const bool downlinkActive = shouldRunWifiLoopback(wifiConnected_.load(std::memory_order_acquire),
                                                                  wifiDuplexActive_.load(std::memory_order_acquire),
                                                                  localMonitorEnabled_.load(std::memory_order_acquire));
                uint32_t waitMs = kInfiniteWaitMs;
                if (downlinkActive) {
                    const uint64_t nowMs = GetTickCount64();
                    syncEffectiveEchoBlockedAndNotify(nowMs);
                    waitMs = computeWifiDownlinkWaitMs(
                        true, nowMs, lastDownlinkActiveMs_.load(std::memory_order_relaxed),
                        lastDownlinkSentMs_.load(std::memory_order_relaxed), spkLevel_.load(std::memory_order_relaxed),
                        kWifiDownlinkMeterDecayMs, kWifiDownlinkHeartbeatIntervalMs);
                    if (waitMs == 0) {
                        SOCKET s = INVALID_SOCKET;
                        sockaddr_in dst{};
                        if (resolveWifiDownlinkTarget(s, dst)) {
                            frame.kind = WifiDownlinkFrameKind::HeartbeatCheck;
                            frame.rms = 0.0f;
                            frame.timestampMs = nowMs;
                            processWifiDownlinkFrame(frame, lastDownlinkActiveMs_, lastDownlinkSentMs_, spkLevel_,
                                                     [this, s, &dst](uint8_t type, uint8_t flags,
                                                                     const uint8_t* payload, size_t payloadLen) {
                                                         sendWifiDownlinkPacket(s, dst, type, flags, payload,
                                                                                payloadLen);
                                                     });
                            continue;
                        }
                        waitMs = static_cast<uint32_t>(kWifiDownlinkHeartbeatIntervalMs);
                    }
                    waitMs = std::min(waitMs, echoBlockedExpiryWaitMs(nowMs));
                }
                if (wifiDownlinkWakeEvent_) {
                    const DWORD timeout = (waitMs == kInfiniteWaitMs) ? INFINITE : static_cast<DWORD>(waitMs);
                    WaitForSingleObject(wifiDownlinkWakeEvent_, timeout);
                } else {
                    Sleep((waitMs == kInfiniteWaitMs) ? 5u : std::min<DWORD>(waitMs, 5u));
                }
            }
        }
    }

    void setWifiError(StrId errId, std::wstring detail = {}) {
        std::lock_guard<std::mutex> lk(statusMtx_);
        wifiErrorId_ = errId;
        wifiErrorDetail_ = (errId == StrId::Count) ? std::wstring{} : std::move(detail);
    }

    void wifiUplinkLoop() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        uint8_t rxBuf[2048];
        bool hadBindError = false;

        while (running_.load(std::memory_order_acquire)) {
            if (paused_.load(std::memory_order_acquire) ||
                !isWifiAllowed(mode_.load(std::memory_order_acquire), isUsbOwned())) {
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
                setWifiError(StrId::DiagWifiSocketFailed);
                diag_.record(DiagSeverity::Error, L"WIFI", L"UDP_SOCKET_FAIL",
                             L"uplink socket WSA=" + std::to_wstring(err), DiagRingBuffer::kDefaultRetryCooldownMs);
                waitWifiRetry(1000, bindSeq, wifiUplinkWakeEvent_);
                continue;
            }
            disableUdpConnReset(s);

            sockaddr_in bindAddr{};
            bindAddr.sin_family = AF_INET;
            bindAddr.sin_port = htons(desiredPort);
            if (!fillBindIpv4Addr(bindIp, bindAddr)) {
                closesocket(s);
                hadBindError = true;
                activeWifiUplinkPort_.store(0, std::memory_order_release);
                wifiPortFallbackActive_.store(false, std::memory_order_release);
                setWifiError(StrId::DiagWifiBindIpInvalidPrefix, utf8ToWide(bindIp));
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
                    setWifiError(StrId::DiagWifiPortBindFailed);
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
            setWifiError(StrId::Count);
            wifiUplinkSock_.store(s, std::memory_order_release);
            wifiProbeSeq_.fetch_add(1, std::memory_order_acq_rel);
            notifyWifiDiscWake();

            SOCKET dlSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (dlSock != INVALID_SOCKET) {
                disableUdpConnReset(dlSock);
                if (!bindIp.empty()) {
                    sockaddr_in dlBind{};
                    dlBind.sin_family = AF_INET;
                    dlBind.sin_port = htons(0);
                    if (fillBindIpv4Addr(bindIp, dlBind)) {
                        bind(dlSock, reinterpret_cast<sockaddr*>(&dlBind), sizeof(dlBind));
                    }
                }
            }
            wifiDownlinkSock_.store(dlSock, std::memory_order_release);

            ULONGLONG lastRxMs = 0;

            auto processUplinkPacket = [&](const sockaddr_in& from, int n) {
                ULONGLONG now = GetTickCount64();
                ModePref m = mode_.load(std::memory_order_acquire);
                bool allowWifi = !paused_.load(std::memory_order_acquire) && isWifiAllowed(m, isUsbOwned());

                if (n < static_cast<int>(WIFI_CRYPTO_MIN_PACKET_LEN) || !allowWifi) {
                    if (wifiConnected_.load(std::memory_order_acquire) && (!allowWifi || (now - lastRxMs > 6500))) {
                        disconnectWifi(!allowWifi);
                    }
                    return;
                }

                uint32_t peerAddr = static_cast<uint32_t>(from.sin_addr.s_addr);

                // Enforce manual target IP filter on uplink packets so another LAN device cannot hijack the session
                uint32_t manualAddr = wifiManualAddr_.load(std::memory_order_acquire);
                if (!matchesManualIpv4Addr(manualAddr, peerAddr)) {
                    if (wifiConnected_.load(std::memory_order_acquire) && (now - lastRxMs > 6500)) {
                        disconnectWifi(false);
                    }
                    return;
                }

                // Decrypt, authenticate, anti-replay, and enforce locked peer IP BEFORE mutating state or audio
                DecryptedWifiPacket dec;
                uint64_t decryptedPskGen = 0;
                if (!verifyAndDecryptWifiUplink(peerAddr, rxBuf, static_cast<size_t>(n), dec, decryptedPskGen)) {
                    if (wifiConnected_.load(std::memory_order_acquire) && (now - lastRxMs > 6500)) {
                        disconnectWifi(false);
                    }
                    return;
                }

                // Recheck mode, pause, and atomic ownership AFTER decryption and BEFORE mutating
                // wifiConnected_, shared audio buffers, or calling handleWatchMicPacket().
                m = mode_.load(std::memory_order_acquire);
                const uint8_t type = dec.type;
                const uint8_t flags = dec.flags;
                const uint8_t batt = dec.battery;
                const uint8_t srKhz = dec.srKhz;
                const bool wantDuplex = shouldWantWifiDuplex(m, flags);
                const ActiveTransport desiredWifi = wantDuplex ? ActiveTransport::WifiDuplex : ActiveTransport::WifiMic;

                TransportOwnershipToken wifiToken;
                bool newlyClaimed = false;
                bool duplexChanged = false;
                {
                    std::lock_guard<std::mutex> transitionLk(audioStateTransitionMtx_);
                    if (mode_.load(std::memory_order_acquire) != m || !hasActiveWifiSession(decryptedPskGen)) return;
                    wifiToken = transportOwnership_.current();
                    if (isWifiTransport(wifiToken.transport)) {
                        if (!isTransportStillActive(wifiToken)) return;
                        if (!transportOwnership_.updateTransportPreservingGen(wifiToken, desiredWifi)) return;
                    } else {
                        wifiToken = claimTransportLocked(desiredWifi);
                        if (!wifiToken.valid()) return;
                        newlyClaimed = true;
                        wifiConnected_.store(true, std::memory_order_release);
                        activateTransportSessionLocked(desiredWifi, wifiToken.sessionGen,
                                                       /*applyInitialPacketState=*/true, static_cast<int>(batt),
                                                       (flags & FLAG_MUTED) != 0);
                    }
                    duplexChanged = wifiDuplexActive_.exchange(wantDuplex, std::memory_order_acq_rel) != wantDuplex;
                }

                if (wifiPeerAddr_.load(std::memory_order_acquire) != peerAddr) {
                    setWifiPeer(peerAddr);
                }
                lastRxMs = now;

                if (shouldResendWifiDuplexCtrl(m, flags, now, lastWifiDuplexCtrlMs_.load(std::memory_order_relaxed))) {
                    if (sendWifiControl(buildWifiControlFlags((flags & FLAG_MUTED) != 0, false))) {
                        lastWifiDuplexCtrlMs_.store(now, std::memory_order_relaxed);
                        lastDownlinkSentMs_.store(now, std::memory_order_relaxed);
                    }
                }

                bool stateChanged = false;
                if (newlyClaimed) {
                    stateChanged = true;
                    confirmPendingWifiPskPersistence(decryptedPskGen);
                    diag_.clearActiveErrorForSubsystem(L"WIFI");
                    char ipBuf[INET_ADDRSTRLEN]{};
                    formatIpv4Addr(peerAddr, ipBuf, sizeof(ipBuf));
                    diag_.record(DiagSeverity::Info, L"WIFI", L"WIFI_CONNECTED", L"peer=" + utf8ToWide(ipBuf));
                    bool loopbackReady = false;
                    {
                        std::lock_guard<std::mutex> lbLk(wifiLoopbackMtx_);
                        syncWifiLoopbackLocked();
                        loopbackReady = wifiLoopbackRunning_ && audio_.isLoopbackReady();
                    }
                    bool localMonOnConnect = localMonitorEnabled_.load(std::memory_order_acquire);
                    if (shouldSendWifiKeepalive(true, wantDuplex, localMonOnConnect, loopbackReady)) {
                        if (!loopbackReady) {
                            spkLevel_.store(0.0f);
                        }
                        sendWifiHeartbeat();
                        lastDownlinkSentMs_.store(now, std::memory_order_relaxed);
                    }
                    notifyWifiDiscWake();
                    syncWatchSensorStateOnConnect();
                } else if (duplexChanged) {
                    stateChanged = true;
                    std::lock_guard<std::mutex> lbLk(wifiLoopbackMtx_);
                    syncWifiLoopbackLocked();
                }

                if (!isTransportStillActive(wifiToken)) {
                    return;
                }

                bool localMon = localMonitorEnabled_.load(std::memory_order_acquire);
                if (shouldSendWifiFallbackKeepalive(true, now, lastDownlinkSentMs_.load(std::memory_order_relaxed),
                                                    1200u)) {
                    lastDownlinkSentMs_.store(now, std::memory_order_relaxed);
                    sendWifiHeartbeat();
                }

                std::lock_guard<std::mutex> transitionLk(audioStateTransitionMtx_);
                if (!isTransportStillActive(wifiToken)) return;
                int nextBatt = static_cast<int>(batt);
                if (battery_.exchange(nextBatt) != nextBatt) stateChanged = true;
                bool isMuted = (flags & FLAG_MUTED) != 0;
                if (muted_.exchange(isMuted) != isMuted) {
                    audio_.resetNoiseSuppressor();
                    stateChanged = true;
                }
                if (stateChanged) {
                    notifyStateChanged();
                }

                if (!isTransportStillActive(wifiToken)) {
                    return;
                }

                const uint64_t lastDlMs = lastDownlinkActiveMs_.load(std::memory_order_relaxed);
                const WifiUplinkEchoGateResult echoGate =
                    evaluateWifiUplinkEchoGate(type, dec.payloadLen, isMuted, wantDuplex, localMon,
                                               echoInterlock_.load(std::memory_order_relaxed), lastDlMs, now);
                if (echoGate.dropMicPacket) {
                    audio_.setTelemetrySuppressed(true);
                    micLevel_.store(0.0f, std::memory_order_relaxed);
                    micPeakDbfs_.store(kMicMeterFloorDbfs, std::memory_order_relaxed);
                } else {
                    handleWatchMicPacket(type, dec.payload, dec.payloadLen, srKhz, 16000u, true, isMuted, !wantDuplex);
                }
                bool notifyEchoTransition = false;
                {
                    std::lock_guard<std::mutex> lk(echoNotifyMtx_);
                    if (echoGate.echoInterlockActive) {
                        echoBlocked_.store(true, std::memory_order_release);
                        lastEchoBlockedMs_.store(now, std::memory_order_release);
                    } else {
                        echoBlocked_.store(false, std::memory_order_release);
                        if (echoGate.passedNonMutedMicAudio) {
                            lastPassedMicMs_.store(now, std::memory_order_release);
                        }
                    }
                    notifyEchoTransition = syncEffectiveEchoBlockedLocked(now);
                }
                if (notifyEchoTransition) {
                    notifyStateChanged();
                }
            };

            while (running_.load(std::memory_order_acquire) &&
                   wifiBindSeq_.load(std::memory_order_acquire) == bindSeq) {
                ModePref m = mode_.load(std::memory_order_acquire);
                bool allowWifi = !paused_.load(std::memory_order_acquire) && isWifiAllowed(m, isUsbOwned());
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
                    if (waitRes == WSA_WAIT_FAILED) {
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
                    if (WSAEnumNetworkEvents(s, sockEvt, &netEvents) == SOCKET_ERROR) {
                        break;
                    }
                    if (!(netEvents.lNetworkEvents & FD_READ)) {
                        continue;
                    }

                    bool fatalSockErr = drainNonBlockingUdpPackets(
                        s, bindSeq, reinterpret_cast<char*>(rxBuf), static_cast<int>(sizeof(rxBuf)),
                        [&](const sockaddr_in& from, int n) {
                            processUplinkPacket(from, n);
                            return !paused_.load(std::memory_order_acquire) &&
                                   isWifiAllowed(mode_.load(std::memory_order_acquire), isUsbOwned());
                        });
                    if (fatalSockErr) {
                        break;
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
        if (paused_.load(std::memory_order_acquire)) return true;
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
            if (paused_.load(std::memory_order_acquire)) return true;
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
            return !paused_.load(std::memory_order_acquire) &&
                   mode_.load(std::memory_order_acquire) == ModePref::Bluetooth &&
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

        if (!nomi::transportSetNonBlocking(s, true)) {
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
        } else if (nomi::transportIsInProgressOrWouldBlock()) {
            const ULONGLONG deadline = GetTickCount64() + timeoutMs;
            while (!isBtConnectCancelled(addr, targetSeq, s)) {
                const ULONGLONG now = GetTickCount64();
                if (now >= deadline) break;
                const ULONGLONG remMs = deadline - now;
                const ULONGLONG sliceMs = (remMs < kSelectSliceMs) ? remMs : kSelectSliceMs;

                const nomi::ConnectWaitStatus waitStatus =
                    nomi::transportWaitSocketConnectSlice(s, static_cast<uint64_t>(sliceMs));
                if (isBtConnectCancelled(addr, targetSeq, s)) break;
                if (waitStatus == nomi::ConnectWaitStatus::TimedOut) continue;
                connected = (waitStatus == nomi::ConnectWaitStatus::Connected);
                break;
            }
        }

        if (!connected || isBtConnectCancelled(addr, targetSeq, s)) {
            closeSocketAtomic(btSock_);
            return INVALID_SOCKET;
        }

        if (!nomi::transportSetNonBlocking(s, false)) {
            closeSocketAtomic(btSock_);
            return INVALID_SOCKET;
        }

        nomi::transportSetSocketTimeouts(s, 2500);

        if (isBtConnectCancelled(addr, targetSeq, s)) {
            closeSocketAtomic(btSock_);
            return INVALID_SOCKET;
        }

        return s;
    }

    std::pair<SOCKET, int> probeBtRfcommParallelCancellable(uint64_t addr, uint32_t targetSeq,
                                                            const std::vector<int>& channels,
                                                            ULONGLONG fallbackBudgetMs, ULONGLONG perChannelTimeoutMs) {
        constexpr size_t kMaxParallelBtProbes = 4u;
        closeSocketAtomic(btSock_);

        auto openNonBlockingBt = [&](int port, bool& immediateConnect) -> SOCKET {
            immediateConnect = false;
            SOCKET s = socket(AF_BTH, SOCK_STREAM, BTHPROTO_RFCOMM);
            if (s == INVALID_SOCKET) return INVALID_SOCKET;

            u_long nonBlocking = 1;
            if (ioctlsocket(s, FIONBIO, &nonBlocking) != 0) {
                closesocket(s);
                return INVALID_SOCKET;
            }

            SOCKADDR_BTH sa{};
            sa.addressFamily = AF_BTH;
            sa.btAddr = addr;
            sa.port = static_cast<ULONG>(port);

            int rc = connect(s, reinterpret_cast<sockaddr*>(&sa), sizeof(sa));
            if (rc == 0) {
                immediateConnect = true;
                return s;
            }
            int err = WSAGetLastError();
            if (err == WSAEWOULDBLOCK || err == WSAEINPROGRESS) {
                return s;
            }
            closesocket(s);
            return INVALID_SOCKET;
        };

        auto isCancelled = [&]() { return isBtConnectCancelled(addr, targetSeq, INVALID_SOCKET); };
        auto closeProbeSock = [](SOCKET s) { transportCloseSocket(s); };

        auto [winner, winPort] =
            probeChannelsParallel(channels, fallbackBudgetMs, perChannelTimeoutMs, kMaxParallelBtProbes,
                                  openNonBlockingBt, isCancelled, closeProbeSock);
        if (winner == INVALID_SOCKET) {
            return {INVALID_SOCKET, 0};
        }

        u_long blocking = 0;
        if (ioctlsocket(winner, FIONBIO, &blocking) != 0) {
            transportCloseSocket(winner);
            return {INVALID_SOCKET, 0};
        }
        DWORD to = 2500;
        setsockopt(winner, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&to), sizeof(to));
        setsockopt(winner, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&to), sizeof(to));

        btSock_.store(winner, std::memory_order_release);
        if (isBtConnectCancelled(addr, targetSeq, winner)) {
            closeSocketAtomic(btSock_);
            return {INVALID_SOCKET, 0};
        }
        return {winner, winPort};
    }

    void btStreamLoop() {
        constexpr ULONGLONG kPerChannelTimeoutMs = 1500ULL;
        constexpr ULONGLONG kFallbackBudgetMs = 4000ULL;
        constexpr int kFallbackMaxChannel = 12;

        FramedStreamParser parser;
        uint64_t lastTargetAddr = 0;
        uint32_t lastTargetSeq = 0;
        int consecutiveSdpMisses = 0;
        int consecutiveCachedFailures = 0;

        while (running_.load(std::memory_order_acquire)) {
            if (paused_.load(std::memory_order_acquire) ||
                mode_.load(std::memory_order_acquire) != ModePref::Bluetooth ||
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
                consecutiveCachedFailures = 0;
            }

            auto connectSingle = [&](int port, uint64_t timeoutMs) {
                return connectBtRfcommCancellable(addr, targetSeq, port, timeoutMs);
            };
            auto resolveSdp = [&]() { return resolveBluetoothSppChannel(mac); };
            auto probeParallel = [&](const std::vector<int>& channels, uint64_t budgetMs, uint64_t perChMs) {
                return probeBtRfcommParallelCancellable(addr, targetSeq, channels, budgetMs, perChMs);
            };
            auto isCancelled = [&]() { return isBtConnectCancelled(addr, targetSeq, INVALID_SOCKET); };

            BtConnectPlanResult planRes =
                runBtConnectPlan(cachedCh, consecutiveSdpMisses, kFallbackMaxChannel, kPerChannelTimeoutMs,
                                 kFallbackBudgetMs, connectSingle, resolveSdp, probeParallel, isCancelled);
            if (isBtConnectCancelled(addr, targetSeq, planRes.sock)) {
                if (planRes.sock != INVALID_SOCKET) {
                    closeSocketAtomic(btSock_);
                }
                continue;
            }

            SOCKET connectedSock = planRes.sock;
            int connectedPort = planRes.connectedPort;
            int ch = planRes.sdpChannel;

            if (connectedSock == INVALID_SOCKET) {
                if (cachedCh > 0 && planRes.attemptedSdp) {
                    ++consecutiveCachedFailures;
                    if (consecutiveCachedFailures >= 2) {
                        consecutiveCachedFailures = 0;
                        std::lock_guard<std::mutex> lk(cfgMtx_);
                        if (btAddr_ == addr && btCachedChannel_ == cachedCh) {
                            btCachedChannel_ = 0;
                        }
                    }
                }
                int backoffMs = 1500;
                if (planRes.attemptedSdp && ch == 0) {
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
            consecutiveCachedFailures = 0;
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

            if (!sendStreamPacket(connectedSock, TYPE_HEARTBEAT, 0, 0, 16)) {
                closeSocketAtomic(btSock_);
                sleepBtCancellable(500, true, addr, targetSeq);
                continue;
            }

            TransportOwnershipToken btToken;
            parser.reset();
            btExpectedDisconnect_.store(false, std::memory_order_release);
            bool prevBt = false;
            bool btConnectAborted = false;
            {
                std::lock_guard<std::mutex> transitionLk(audioStateTransitionMtx_);
                btToken = claimTransportLocked(ActiveTransport::Bluetooth);
                if (!isTransportStillActive(btToken) || isBtConnectCancelled(addr, targetSeq, connectedSock)) {
                    btConnectAborted = true;
                    (void)transportOwnership_.release(btToken);
                } else {
                    prevBt = btConnected_.exchange(true, std::memory_order_acq_rel);
                    activateTransportSessionLocked(ActiveTransport::Bluetooth, btToken.sessionGen);
                }
            }
            if (btConnectAborted) {
                closeSocketAtomic(btSock_);
                continue;
            }
            diag_.clearActiveErrorForSubsystem(L"BT");
            diag_.record(DiagSeverity::Info, L"BT", L"BT_CONNECTED", L"mac=" + mac);
            if (!prevBt) {
                notifyStateChanged();
            }
            syncWatchSensorStateOnConnect();

            ULONGLONG lastHbSentMs = GetTickCount64();
            FramedStreamParser::Packet pkt;
            while (isTransportStillActive(btToken) && btSock_.load(std::memory_order_acquire) == connectedSock) {
                if (!parser.nextPacket(connectedSock, pkt)) break;
                if (!isTransportStillActive(btToken) || btSock_.load(std::memory_order_acquire) != connectedSock) {
                    break;
                }

                ULONGLONG now = GetTickCount64();
                if (now - lastHbSentMs >= 1000) {
                    lastHbSentMs = now;
                    if (!sendStreamPacket(connectedSock, TYPE_HEARTBEAT, 0, 0, 16)) {
                        break;
                    }
                }

                std::lock_guard<std::mutex> transitionLk(audioStateTransitionMtx_);
                if (!isTransportStillActive(btToken)) break;
                bool isMuted = updateWatchTelemetry(pkt.battery, pkt.flags);

                if (!isTransportStillActive(btToken)) {
                    break;
                }
                handleWatchMicPacket(pkt.type, pkt.payload, pkt.payloadLen, pkt.srKhz, 16000u, true, isMuted);
            }

            closeSocketAtomic(btSock_);
            bool expected = btExpectedDisconnect_.exchange(false, std::memory_order_acq_rel) ||
                            !running_.load(std::memory_order_acquire) || paused_.load(std::memory_order_acquire) ||
                            (mode_.load(std::memory_order_acquire) != ModePref::Bluetooth) ||
                            (btTargetSeq_.load(std::memory_order_acquire) != targetSeq);
            bool wasBtConnected = btConnected_.exchange(false, std::memory_order_acq_rel);
            bool releasedOwnership = false;
            {
                std::lock_guard<std::mutex> transitionLk(audioStateTransitionMtx_);
                releasedOwnership = transportOwnership_.release(btToken);
                if (releasedOwnership) {
                    finalizeReleasedSessionLocked(ActiveTransport::Bluetooth, expected, btToken.sessionGen);
                }
            }
            if (wasBtConnected || releasedOwnership) {
                notifyStateChanged();
            }
            sleepBtCancellable(500, true, addr, targetSeq);
        }
    }

    void beginTelemetrySession(ActiveTransport transport, int startBattery, uint64_t sessionGen) {
        if (sessionGen == 0ULL) return;
        const TransportOwnershipToken cur = transportOwnership_.current();
        if (cur.transport == ActiveTransport::None || cur.sessionGen != sessionGen) {
            return;
        }
        auto events = diag_.snapshot();
        uint64_t lastSeq = events.empty() ? 0ULL : events.back().seq;
        std::lock_guard<std::mutex> lk(telemetryMtx_);
        if (sessionGen <= sessionTelemetryHighWaterGen_) {
            return;
        }
        const auto totals = audio_.dropoutTotals();
        sessionDrops_.reset(totals.overflowDrops, totals.underruns);
        sessionTelemetryActive_ = true;
        sessionTelemetryGen_ = sessionGen;
        sessionTelemetryHighWaterGen_ = sessionGen;
        sessionTransport_ = transport;
        sessionStartMs_ = GetTickCount64();
        sessionBatteryStart_ = startBattery;
        sessionBufferSum_ = 0.0;
        sessionBufferSamples_ = 0;
        sessionBufferMax_ = 0.0f;
        sessionPresenceWakeSignals_ = 0;
        sessionPresenceDisplayWakes_ = 0;
        sessionWatchTelemetryReceived_ = false;
        sessionLatestWatchTelemetry_ = WatchTelemetrySnapshot{};
        sessionDiagStartSeq_ = lastSeq;
    }

    void sampleTelemetryBufferMs(float bufMs) {
        if (!std::isfinite(bufMs) || bufMs < 0.0f) return;
        std::lock_guard<std::mutex> lk(telemetryMtx_);
        if (!sessionTelemetryActive_) return;
        sessionBufferSum_ += static_cast<double>(bufMs);
        ++sessionBufferSamples_;
        if (bufMs > sessionBufferMax_) {
            sessionBufferMax_ = bufMs;
        }
    }

    void recordWatchTelemetrySnapshot(const WatchTelemetrySnapshot& snap) {
        std::lock_guard<std::mutex> lk(telemetryMtx_);
        sessionLatestWatchTelemetry_ = snap;
        sessionWatchTelemetryReceived_ = true;
    }

    void finishTelemetrySession(ActiveTransport transport, bool expectedDisconnect, uint64_t sessionGen) {
        if (sessionGen == 0ULL) return;
        TelemetrySessionSummary summary;
        std::function<void(const TelemetrySessionSummary&)> cb;
        uint64_t diagSince = 0;
        {
            std::lock_guard<std::mutex> lk(telemetryMtx_);
            if (!sessionTelemetryActive_ || sessionTelemetryGen_ != sessionGen) return;
            sessionTelemetryActive_ = false;
            sessionTelemetryGen_ = 0ULL;
            ULONGLONG now = GetTickCount64();
            summary.endedAtUtc = formatUtcTimestampNow();
            summary.transport = (transport != ActiveTransport::None) ? transport : sessionTransport_;
            summary.modePref = mode_.load(std::memory_order_acquire);
            summary.bufferPreset = audio_.getBufferPreset();
            summary.durationSec =
                (now >= sessionStartMs_) ? static_cast<uint32_t>((now - sessionStartMs_) / 1000ULL) : 0u;
            summary.expectedDisconnect = expectedDisconnect;
            summary.liveSnapshot = false;
            summary.bufferMsAvg =
                (sessionBufferSamples_ > 0)
                    ? static_cast<float>(sessionBufferSum_ / static_cast<double>(sessionBufferSamples_))
                    : audio_.getBufferMs();
            summary.bufferMsMax = sessionBufferMax_;
            summary.batteryStart = sessionBatteryStart_;
            summary.batteryEnd = battery_.load(std::memory_order_relaxed);
            const NoiseSuppressionMode ns = noiseSuppression_.load(std::memory_order_acquire);
            summary.noiseSuppression = ns;
            summary.noiseGate = (ns == NoiseSuppressionMode::LegacyGate);
            summary.echoInterlock = echoInterlock_.load(std::memory_order_acquire);
            summary.presenceWakeEnabled = presenceWakeEnabled_.load(std::memory_order_acquire);
            summary.presenceWakeSignals = sessionPresenceWakeSignals_;
            summary.presenceDisplayWakes = sessionPresenceDisplayWakes_;
            summary.vbcableFound = vbCableFound_.load(std::memory_order_acquire);
            summary.adbReachable = adbReachable_.load(std::memory_order_acquire);
            summary.watchTelemetryReceived = sessionWatchTelemetryReceived_;
            summary.watch = sessionLatestWatchTelemetry_;
            diagSince = sessionDiagStartSeq_;
            const auto totals = audio_.dropoutTotals();
            const auto drops = sessionDrops_.sample(totals.overflowDrops, totals.underruns);
            summary.overflowDrops = drops.overflowDrops;
            summary.underruns = drops.underruns;
            summary.dropouts = drops.total();
            cb = telemetrySessionCb_;
        }
        summary.pcErrorCounts = aggregateDiagErrorCodes(diag_.snapshot(), diagSince);

        if (cb && (summary.durationSec >= 5u || !expectedDisconnect || !summary.pcErrorCounts.empty())) {
            cb(summary);
        }
    }

    DiagRingBuffer diag_;
    WasapiAudioSystem audio_;

    std::mutex telemetryMtx_;
    std::function<void(const TelemetrySessionSummary&)> telemetrySessionCb_;
    SessionDropoutTracker sessionDrops_;
    bool sessionTelemetryActive_ = false;
    uint64_t sessionTelemetryGen_ = 0ULL;
    uint64_t sessionTelemetryHighWaterGen_ = 0ULL;
    ActiveTransport sessionTransport_ = ActiveTransport::None;
    ULONGLONG sessionStartMs_ = 0;
    int sessionBatteryStart_ = -1;
    double sessionBufferSum_ = 0.0;
    uint64_t sessionBufferSamples_ = 0;
    float sessionBufferMax_ = 0.0f;
    uint32_t sessionPresenceWakeSignals_ = 0;
    uint32_t sessionPresenceDisplayWakes_ = 0;
    bool sessionWatchTelemetryReceived_ = false;
    WatchTelemetrySnapshot sessionLatestWatchTelemetry_{};
    uint64_t sessionDiagStartSeq_ = 0;
    std::atomic<uint32_t> telemetryFrameCounter_{0};
    std::atomic<bool> presenceWakeEnabled_{true};

    std::atomic<HWND> notifyHwnd_{nullptr};
    std::atomic<UINT> stateChangedMsg_{0};
    std::atomic<UINT> devicesRefreshedMsg_{0};
    std::atomic<uint64_t> deviceRefreshGen_{0};
    std::atomic<bool> pendingDeviceRefreshStartEngine_{false};
    std::atomic<bool> pendingWifiBindChange_{false};
    std::atomic<bool> pendingWifiManualChange_{false};
    std::atomic<bool> running_{false};
    std::atomic<bool> paused_{false};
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
    HANDLE wifiDownlinkWakeEvent_ = nullptr;

    TransportOwnership transportOwnership_;
    std::mutex audioStateTransitionMtx_;
    std::atomic<bool> usbConnected_{false};
    std::atomic<bool> wifiConnected_{false};
    std::atomic<bool> wifiDuplexActive_{false};
    std::atomic<bool> btConnected_{false};
    std::atomic<bool> btPairedDevicesFound_{false};
    bool isCurrentOutputVbCableLocked() const {
        if (currentOutputDeviceId_.empty()) {
            return false;
        }
        return std::any_of(vbCableOutputIds_.begin(), vbCableOutputIds_.end(),
                           [&](const std::wstring& id) { return id == currentOutputDeviceId_; });
    }

    std::atomic<bool> vbCableFound_{false};
    std::atomic<bool> outputIsVbCable_{true};
    std::vector<std::wstring> vbCableOutputIds_;
    std::wstring currentOutputDeviceId_;
    bool outputConfigured_ = false;
    std::atomic<bool> usbExpectedDisconnect_{false};
    std::atomic<bool> btExpectedDisconnect_{false};
    std::atomic<bool> lastDisconnectExpected_{false};

    std::atomic<int> battery_{-1};
    std::atomic<bool> muted_{false};
    std::atomic<float> micLevel_{0.0f};
    std::atomic<float> micPeakDbfs_{kMicMeterFloorDbfs};
    std::atomic<uint32_t> micClipCount_{0};
    std::atomic<float> spkLevel_{0.0f};
    std::atomic<float> micGain_{1.0f};
    std::atomic<NoiseSuppressionMode> noiseSuppression_{NoiseSuppressionMode::Off};
    std::atomic<float> rnnoiseStrength_{1.0f};
    std::atomic<float> legacyGateThreshold_{0.015f};
    std::atomic<bool> echoInterlock_{true};
    std::atomic<bool> echoBlocked_{false};
    std::atomic<uint64_t> lastEchoBlockedMs_{0};
    std::atomic<uint64_t> lastPassedMicMs_{0};
    mutable std::mutex echoNotifyMtx_;
    bool notifiedEchoBlocked_ = false;
    std::atomic<bool> localMonitorEnabled_{false};

    std::mutex monitorOpMtx_;
    std::mutex wifiLoopbackMtx_;
    bool wifiLoopbackRunning_ = false;

    // Lock order: wifiKeyPersistMtx_ MUST always be acquired strictly outside wifiCryptoMtx_.
    // Audio/status paths (verifyAndDecryptWifiUplink, sendWifiDownlinkPacket, getStatus)
    // acquire ONLY wifiCryptoMtx_ and never acquire wifiKeyPersistMtx_.
    std::mutex wifiKeyPersistMtx_;
    WifiKeyOpTracker wifiKeyOps_;
    mutable std::mutex wifiCryptoMtx_;
    std::array<uint8_t, WIFI_CRYPTO_KEY_LEN> wifiPsk_{};
    std::atomic<bool> wifiPskReady_{false};
    std::atomic<bool> wifiPskPendingConfirmation_{false};
    std::atomic<uint64_t> wifiPskConfirmingGen_{0};
    std::atomic<bool> wifiPskPersistFailed_{false};
    std::atomic<uint64_t> wifiPskGeneration_{0};
    std::atomic<bool> wifiKeySyncPending_{false};
    std::atomic<bool> wifiKeyMismatch_{false};
    WifiKeyMismatchTracker wifiMismatchTracker_;
    std::wstring wifiPskFingerprint_;
    std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN> wifiPcNonce_{};
    std::shared_ptr<WifiCryptoSession> activeWifiSession_;
    uint32_t activeWifiPeerAddr_ = 0;
    uint64_t activeWifiSessionPskGen_ = 0;
    std::vector<PendingWifiHandshake> pendingWifiHandshakes_;

    std::atomic<uint16_t> wifiDownSeq_{0};
    std::atomic<uint16_t> activeWifiUplinkPort_{UDP_UPLINK_PORT};
    std::atomic<bool> wifiPortFallbackActive_{false};
    std::atomic<uint32_t> wifiBindSeq_{0};
    std::atomic<uint32_t> wifiProbeSeq_{0};
    std::atomic<HANDLE> ipIfNotifyHandle_{nullptr};
    std::atomic<uint32_t> subnetCacheGen_{0};
    SubnetBroadcastCache subnetCache_;
    std::atomic<uint64_t> lastDownlinkActiveMs_{0};
    std::atomic<uint64_t> lastDownlinkSentMs_{0};
    std::atomic<uint64_t> lastWifiDuplexCtrlMs_{0};
    WifiDownlinkQueue<16> wifiDownlinkQueue_;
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
    std::atomic<uint32_t> wifiManualAddr_{0};
    uint16_t wifiConfiguredUplinkPort_ = UDP_UPLINK_PORT;
    std::string wifiBindIp_;

    std::mutex statusMtx_;
    VbCableHealth vbCableHealth_;
    std::vector<std::string> usbSerials_;
    std::vector<UsbDeviceInfo> usbDevices_;
    std::map<std::string, UsbDeviceInfo> usbDeviceMetaCache_;
    UsbMetaProbeBackoff usbMetaProbeBackoff_;
    std::string usbTargetSerial_;
    std::string activeUsbSerial_;
    std::string lastGoodWatchSerial_;
    std::string watchAppProbedSerial_;
    WatchAppState watchAppState_ = WatchAppState::Unknown;
    uint64_t nextUsbConnectionEpoch_ = 0;
    std::unordered_map<std::string, uint64_t> usbConnectionEpochBySerial_;
    std::unordered_map<std::string, DoorMusicPresence> doorMusicProbedBySerial_;
    std::atomic<bool> watchAppInstalling_{false};
    StrId watchAppInstallErrorId_ = StrId::Count;
    StrId usbDiagStateId_ = StrId::Count;
    StrId wifiErrorId_ = StrId::Count;
    std::wstring wifiErrorDetail_;
    std::string wifiPeerIp_;
    std::atomic<uint32_t> wifiPeerAddr_{0};
    std::atomic<uint32_t> pendingSavePeerAddr_{0};
    std::string lastWatchIp_;

    std::mutex deviceSnapshotMtx_;
    DeviceRefreshSnapshot latestDeviceSnapshot_;
    bool hasDeviceSnapshot_ = false;
    bool controlWorkerComInit_ = false;
    ControlWorker controlWorker_;
    ControlWorker watchAppWorker_;
    ControlWorker usbMetaWorker_;

    std::mutex presenceWakeMtx_;
    std::function<void(const PresenceWakeEvent&)> presenceWakeCb_;
    std::mutex doorEventMtx_;
    std::function<void(const DoorPressureEvent&)> doorEventCb_;
    std::atomic<bool> doorSentinelEnabled_{false};
    std::atomic<uint8_t> doorSentinelSensitivity_{DOOR_SENSITIVITY_MEDIUM};
    std::atomic<bool> sensorLiveStreamEnabled_{false};
    mutable std::mutex sensorLiveMtx_;
    SensorLivePacket watchSensorLive_{};
    std::atomic<uint64_t> sensorLiveSeq_{0};

    std::thread adbTrackerThread_;
    std::thread adbWatchdogThread_;
    std::thread usbStreamThread_;
    std::thread wifiDiscThread_;
    std::thread wifiUplinkThread_;
    std::thread wifiDownlinkThread_;
    std::thread btThread_;
};

} // namespace nomi
