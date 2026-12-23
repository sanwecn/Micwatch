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
#include <shlobj.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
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

inline std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

inline std::string wideToUtf8(const std::wstring& s) {
    if (s.empty()) return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return "";
    std::string out(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len, nullptr, nullptr);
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
                        std::vector<BtDeviceInfo>& btDevices,
                        bool& vbCableFound) {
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
        // Monitor PC system audio playback in ALL modes (drives Wi-Fi speaker + USB/BT NOMI speaking lock)
        audio_.startLoopback(loopbackDeviceId, [this](const int16_t* pcm, size_t cnt, float rms) {
            onLoopbackFrame(pcm, cnt, rms);
        });
        running_.store(true);

        adbTrackerThread_ = std::thread(&NomiEngine::adbTrackerLoop, this);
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
        if (usbStreamThread_.joinable()) usbStreamThread_.join();
        if (wifiDiscThread_.joinable()) wifiDiscThread_.join();
        if (wifiUplinkThread_.joinable()) wifiUplinkThread_.join();
        if (btThread_.joinable()) btThread_.join();

        audio_.stop();
    }

    void setMode(ModePref mode) {
        mode_.store(mode);
        // Kick active sockets that shouldn't stay open in the new mode
        if (mode == ModePref::Wifi || mode == ModePref::Bluetooth) {
            closeSocketAtomic(usbStreamSock_);
        }
        if (mode != ModePref::Bluetooth) {
            closeSocketAtomic(btSock_);
        }
        if (mode == ModePref::Usb || mode == ModePref::Bluetooth) {
            disconnectWifi();
        }
    }

    ModePref getMode() const { return mode_.load(); }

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
        }
        closeSocketAtomic(btSock_);
    }

    void setMicGain(float g) { micGain_.store(std::clamp(g, 0.2f, 4.0f)); }
    void setSpeakerGain(float g) { audio_.speakerGain.store(std::clamp(g, 0.1f, 2.5f)); }
    void setNoiseGate(bool en) { noiseGate_.store(en); }
    void setEchoInterlock(bool en) { echoInterlock_.store(en); }

    void sendStreamPacket(SOCKET s, uint8_t type, uint8_t flags, uint8_t byte4, uint8_t srKhz) {
        if (s == INVALID_SOCKET) return;
        std::lock_guard<std::mutex> lk(ctrlWriteMtx_);
        uint8_t pkt[8] = {MAGIC_0, MAGIC_1, type, flags, byte4, srKhz, 0, 0};
        sendAll(s, pkt, sizeof(pkt));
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

        if (usbConnected_.load()) {
            st.connected = true;
            st.transport = L"USB 有线 (48kHz · 10ms)";
            st.sampleRate = 48000;
            std::lock_guard<std::mutex> lk(statusMtx_);
            st.detail = L"直连 5037 · " + utf8ToWide(usbSerial_);
        } else if (wifiConnected_.load()) {
            st.connected = true;
            st.transport = L"Wi-Fi 项链全双工 (16kHz)";
            st.sampleRate = 16000;
            std::lock_guard<std::mutex> lk(statusMtx_);
            st.detail = L"双向音频 · " + utf8ToWide(wifiPeerIp_);
        } else if (btConnected_.load()) {
            st.connected = true;
            st.transport = L"蓝牙 SPP 纯麦 (16kHz)";
            st.sampleRate = 16000;
            std::lock_guard<std::mutex> lk(statusMtx_);
            st.detail = L"已连接 · " + btMacStr_;
        } else {
            st.connected = false;
            st.transport = L"未连接";
            st.sampleRate = 0;
            ModePref m = mode_.load();
            if (m == ModePref::Usb) st.detail = L"等待 USB 底座连接...";
            else if (m == ModePref::Wifi) st.detail = L"局域网搜索手表 Wi-Fi...";
            else if (m == ModePref::Bluetooth) st.detail = L"等待蓝牙 SPP 连接...";
            else st.detail = L"自动监听 USB 底座 / Wi-Fi...";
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
        snprintf(hdr, sizeof(hdr), "%04X", static_cast<unsigned>(req.size()));
        std::string full = std::string(hdr, 4) + req;
        if (!sendAll(s, full.data(), full.size())) return false;
        char resp[4]{};
        if (!recvExact(s, resp, 4)) return false;
        return std::memcmp(resp, "OKAY", 4) == 0;
    }

    // Only called ONCE if 127.0.0.1:5037 is not yet running. Zero polling!
    void ensureAdbServerOnce() {
        if (adbStartAttempted_.exchange(true)) return;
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
                WaitForSingleObject(pi.hProcess, 4000);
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
            SOCKET s = connectLoopbackPort(ADB_SERVER_PORT, 0); // blocking wait for push events
            if (s == INVALID_SOCKET) {
                ensureAdbServerOnce();
                for (int i = 0; i < 20 && running_.load(); ++i) Sleep(100);
                continue;
            }
            // Disable recv timeout on track-devices so we sleep with 0% CPU until USB plug/unplug
            DWORD noTimeout = 0;
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&noTimeout), sizeof(noTimeout));
            adbTrackSock_.store(s);

            if (adbSendRequest(s, "host:track-devices")) {
                while (running_.load()) {
                    char lenHex[5]{};
                    if (!recvExact(s, lenHex, 4)) break;
                    size_t len = strtoul(lenHex, nullptr, 16);
                    std::string payload(len, '\0');
                    if (len > 0 && !recvExact(s, payload.data(), len)) break;

                    // Find first USB serial (ignore wireless ADB serials containing ':')
                    std::string foundUsb;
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
                        if (state == "device" && serial.find(':') == std::string::npos) {
                            foundUsb = serial;
                            break;
                        }
                    }

                    bool changed = false;
                    {
                        std::lock_guard<std::mutex> lk(statusMtx_);
                        if (usbSerial_ != foundUsb) {
                            usbSerial_ = foundUsb;
                            changed = true;
                        }
                    }
                    if (changed && foundUsb.empty()) {
                        // Watch removed from USB dock -> break USB audio socket immediately
                        closeSocketAtomic(usbStreamSock_);
                    }
                }
            }

            closeSocketAtomic(adbTrackSock_);
            {
                std::lock_guard<std::mutex> lk(statusMtx_);
                usbSerial_.clear();
            }
            closeSocketAtomic(usbStreamSock_);
            for (int i = 0; i < 15 && running_.load(); ++i) Sleep(100);
        }
    }

    /**
     * Direct ADB 5037 USB audio transport: host:transport:<serial> + tcp:19681.
     * Zero `adb forward`, zero subprocesses, single buffered recv() loop!
     */
    void usbStreamLoop() {
        FramedStreamParser parser;
        while (running_.load()) {
            ModePref m = mode_.load();
            if (m != ModePref::Auto && m != ModePref::Usb) {
                Sleep(150);
                continue;
            }

            std::string serial;
            {
                std::lock_guard<std::mutex> lk(statusMtx_);
                serial = usbSerial_;
            }
            if (serial.empty()) {
                Sleep(150);
                continue;
            }

            SOCKET s = connectLoopbackPort(ADB_SERVER_PORT, 2500);
            if (s == INVALID_SOCKET) {
                Sleep(500);
                continue;
            }

            bool ready = adbSendRequest(s, "host:transport:" + serial)
                      && adbSendRequest(s, "tcp:" + std::to_string(TCP_USB_PORT));
            if (!ready) {
                closesocket(s);
                // Watch is on USB dock (e.g. charging in Wi-Fi mode), back off gently
                for (int i = 0; i < 12 && running_.load(); ++i) Sleep(100);
                continue;
            }

            usbStreamSock_.store(s);
            parser.reset();
            bool verified = false;

            FramedStreamParser::Packet pkt;
            while (running_.load() && (mode_.load() == ModePref::Auto || mode_.load() == ModePref::Usb)) {
                if (!parser.nextPacket(s, pkt)) break;

                if (!verified) {
                    verified = true;
                    // USB verified -> preempt Wi-Fi if active
                    disconnectWifi();
                    usbConnected_.store(true);
                    audio_.clearMicBuffer();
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
            if (verified) {
                usbConnected_.store(false);
                micLevel_.store(0.0f);
                audio_.clearMicBuffer();
            }
            for (int i = 0; i < 6 && running_.load(); ++i) Sleep(100);
        }
    }

    /**
     * Collect IPv4 subnet broadcast targets via Windows IP Helper API (no 8.8.8.8 hack!).
     */
    static std::vector<uint32_t> getSubnetBroadcasts() {
        std::vector<uint32_t> targets;
        targets.push_back(INADDR_BROADCAST);

        ULONG bufLen = 16384;
        std::vector<uint8_t> buf(bufLen);
        auto* addrs = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
        if (GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                 nullptr, addrs, &bufLen) == NO_ERROR) {
            for (auto* aa = addrs; aa != nullptr; aa = aa->Next) {
                if (aa->OperStatus != IfOperStatusUp) continue;
                if (aa->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
                for (auto* ua = aa->FirstUnicastAddress; ua != nullptr; ua = ua->Next) {
                    if (!ua->Address.lpSockaddr || ua->Address.lpSockaddr->sa_family != AF_INET) continue;
                    auto* sin = reinterpret_cast<sockaddr_in*>(ua->Address.lpSockaddr);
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
        return targets;
    }

    void wifiDiscoveryLoop() {
        SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s == INVALID_SOCKET) return;
        BOOL bcast = TRUE;
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&bcast), sizeof(bcast));
        DWORD to = 400;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&to), sizeof(to));

        sockaddr_in bindAddr{};
        bindAddr.sin_family = AF_INET;
        bindAddr.sin_port = htons(UDP_DISCOVERY_PORT);
        bindAddr.sin_addr.s_addr = INADDR_ANY;
        if (bind(s, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) != 0) {
            // Even if port 19678 is busy, still allow sending probes from ephemeral port
        }
        wifiDiscSock_.store(s);

        std::string pcHello = std::string(DISCOVER_PC_PREFIX)
                            + std::to_string(UDP_UPLINK_PORT) + ":"
                            + std::to_string(UDP_DOWNLINK_PORT);

        ULONGLONG lastBcastMs = 0;
        char rxBuf[256];

        while (running_.load()) {
            ModePref m = mode_.load();
            bool allowWifi = (m == ModePref::Wifi) || (m == ModePref::Auto && !usbConnected_.load());
            bool needDiscovery = allowWifi && !wifiConnected_.load();

            if (!needDiscovery) {
                // Zero broadcasts & zero CPU when connected or in USB/BT mode!
                Sleep(250);
                continue;
            }

            ULONGLONG now = GetTickCount64();
            if (now - lastBcastMs >= 1200) {
                lastBcastMs = now;
                auto bcasts = getSubnetBroadcasts();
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

            sockaddr_in from{};
            int fromLen = sizeof(from);
            int n = recvfrom(s, rxBuf, sizeof(rxBuf) - 1, 0, reinterpret_cast<sockaddr*>(&from), &fromLen);
            if (n > 0) {
                rxBuf[n] = '\0';
                if (std::strncmp(rxBuf, DISCOVER_WATCH_PREFIX, std::strlen(DISCOVER_WATCH_PREFIX)) == 0) {
                    // Reply immediately via unicast so watch pairs in <10ms
                    from.sin_port = htons(UDP_DISCOVERY_PORT);
                    sendto(s, pcHello.data(), static_cast<int>(pcHello.size()), 0,
                           reinterpret_cast<sockaddr*>(&from), sizeof(from));

                    char ipBuf[64]{};
                    inet_ntop(AF_INET, &from.sin_addr, ipBuf, sizeof(ipBuf));
                    setWifiPeer(ipBuf);
                }
            }
        }
        closeSocketAtomic(wifiDiscSock_);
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
        if (wifiConnected_.exchange(false)) {
            micLevel_.store(0.0f);
            spkLevel_.store(0.0f);
        }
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
        ULONGLONG now = GetTickCount64();
        bool spkNow = (pcm16k && samples == 320 && rms > 0.0045f);
        if (spkNow) {
            lastDownlinkActiveMs_.store(now, std::memory_order_relaxed);
            spkLevel_.store(std::min(1.0f, rms * 4.2f), std::memory_order_relaxed);
        } else if (now - lastDownlinkActiveMs_.load(std::memory_order_relaxed) > 220) {
            spkLevel_.store(0.0f, std::memory_order_relaxed);
        }

        // Case 1: Wi-Fi full-duplex mode -> stream 16kHz PCM audio to watch loudspeaker
        if (wifiConnected_.load()) {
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

            if (spkNow) {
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
                lastDownlinkSentMs_.store(now, std::memory_order_relaxed);
            } else if (now - lastDownlinkSentMs_.load(std::memory_order_relaxed) >= 350) {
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
            return;
        }

        // Case 2: USB or Bluetooth mode -> send lightweight 8-byte playback telemetry so NOMI locks into SPEAKING!
        SOCKET streamSock = INVALID_SOCKET;
        uint8_t srKhz = 48;
        if (usbConnected_.load()) {
            streamSock = usbStreamSock_.load();
            srKhz = 48;
        } else if (btConnected_.load()) {
            streamSock = btSock_.load();
            srKhz = 16;
        }
        if (streamSock == INVALID_SOCKET) return;

        bool wasActive = lastStreamSpkActive_.load(std::memory_order_relaxed);
        bool sendActive = spkNow || ((now - lastDownlinkActiveMs_.load(std::memory_order_relaxed)) < 200);
        uint8_t lvlByte = sendActive
            ? static_cast<uint8_t>(std::clamp(spkLevel_.load(std::memory_order_relaxed) * 255.0f, 24.0f, 255.0f))
            : 0;

        ULONGLONG lastTelemetry = lastStreamTelemetryMs_.load(std::memory_order_relaxed);
        bool stateChanged = (sendActive != wasActive);
        if (stateChanged || (sendActive && (now - lastTelemetry >= 50))) {
            lastStreamSpkActive_.store(sendActive, std::memory_order_relaxed);
            lastStreamSpkByte_.store(lvlByte, std::memory_order_relaxed);
            lastStreamTelemetryMs_.store(now, std::memory_order_relaxed);
            uint8_t flags = sendActive ? FLAG_SPK_ACTIVE : 0;
            sendStreamPacket(streamSock, TYPE_SPK_AUDIO, flags, lvlByte, srKhz);
        }
    }

    void wifiUplinkLoop() {
        SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s == INVALID_SOCKET) return;
        DWORD to = 400;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&to), sizeof(to));

        sockaddr_in bindAddr{};
        bindAddr.sin_family = AF_INET;
        bindAddr.sin_port = htons(UDP_UPLINK_PORT);
        bindAddr.sin_addr.s_addr = INADDR_ANY;
        if (bind(s, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) != 0) {
            closesocket(s);
            return;
        }
        wifiUplinkSock_.store(s);

        SOCKET dlSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        wifiDownlinkSock_.store(dlSock);

        uint8_t rxBuf[2048];
        ULONGLONG lastRxMs = 0;

        while (running_.load()) {
            sockaddr_in from{};
            int fromLen = sizeof(from);
            int n = recvfrom(s, reinterpret_cast<char*>(rxBuf), sizeof(rxBuf), 0,
                             reinterpret_cast<sockaddr*>(&from), &fromLen);

            ULONGLONG now = GetTickCount64();
            ModePref m = mode_.load();
            bool allowWifi = (m == ModePref::Wifi) || (m == ModePref::Auto && !usbConnected_.load());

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

            if (!wifiConnected_.exchange(true)) {
                audio_.clearMicBuffer();
            }

            uint8_t type = rxBuf[0];
            uint8_t flags = rxBuf[1];
            uint8_t batt = rxBuf[2];
            uint8_t srKhz = rxBuf[3];
            battery_.store(batt);
            muted_.store((flags & FLAG_MUTED) != 0);

            if (type == TYPE_MIC_AUDIO && n > 6) {
                bool echoBlocked = echoInterlock_.load(std::memory_order_relaxed)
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

    /**
     * Native Bluetooth SPP RFCOMM stream using SDP lookup (~0.3s connect).
     */
    void btStreamLoop() {
        FramedStreamParser parser;
        while (running_.load()) {
            if (mode_.load() != ModePref::Bluetooth) {
                Sleep(200);
                continue;
            }

            uint64_t addr = 0;
            std::wstring mac;
            {
                std::lock_guard<std::mutex> lk(cfgMtx_);
                addr = btAddr_;
                mac = btMacStr_;
            }
            if (addr == 0) {
                Sleep(300);
                continue;
            }

            // Step 1: Fast native Windows SDP query (~0.3s)
            int ch = resolveBluetoothSppChannel(mac);
            std::vector<int> channels;
            if (ch > 0) {
                channels.push_back(ch);
            } else {
                for (int c = 1; c <= 12; ++c) channels.push_back(c);
            }

            SOCKET connectedSock = INVALID_SOCKET;
            for (int port : channels) {
                if (!running_.load() || mode_.load() != ModePref::Bluetooth) break;
                SOCKET s = socket(AF_BTH, SOCK_STREAM, BTHPROTO_RFCOMM);
                if (s == INVALID_SOCKET) break;

                SOCKADDR_BTH sa{};
                sa.addressFamily = AF_BTH;
                sa.btAddr = addr;
                sa.port = static_cast<ULONG>(port);

                DWORD to = 2500;
                setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&to), sizeof(to));
                if (connect(s, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) == 0) {
                    connectedSock = s;
                    break;
                }
                closesocket(s);
            }

            if (connectedSock == INVALID_SOCKET) {
                for (int i = 0; i < 15 && running_.load() && mode_.load() == ModePref::Bluetooth; ++i) {
                    Sleep(100);
                }
                continue;
            }

            btSock_.store(connectedSock);
            parser.reset();
            btConnected_.store(true);
            audio_.clearMicBuffer();

            FramedStreamParser::Packet pkt;
            while (running_.load() && mode_.load() == ModePref::Bluetooth) {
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
            Sleep(500);
        }
    }

    WasapiAudioSystem audio_;

    std::atomic<bool> running_{false};
    std::atomic<ModePref> mode_{ModePref::Auto};
    std::atomic<bool> adbStartAttempted_{false};

    std::atomic<bool> usbConnected_{false};
    std::atomic<bool> wifiConnected_{false};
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
    std::atomic<ULONGLONG> lastDownlinkActiveMs_{0};
    std::atomic<ULONGLONG> lastDownlinkSentMs_{0};
    std::atomic<bool> lastStreamSpkActive_{false};
    std::atomic<uint8_t> lastStreamSpkByte_{0};
    std::atomic<ULONGLONG> lastStreamTelemetryMs_{0};
    std::mutex ctrlWriteMtx_;

    std::atomic<SOCKET> adbTrackSock_{INVALID_SOCKET};
    std::atomic<SOCKET> usbStreamSock_{INVALID_SOCKET};
    std::atomic<SOCKET> wifiDiscSock_{INVALID_SOCKET};
    std::atomic<SOCKET> wifiUplinkSock_{INVALID_SOCKET};
    std::atomic<SOCKET> wifiDownlinkSock_{INVALID_SOCKET};
    std::atomic<SOCKET> btSock_{INVALID_SOCKET};

    std::mutex cfgMtx_;
    std::wstring loopbackDeviceId_;
    uint64_t btAddr_ = 0;
    std::wstring btMacStr_;

    std::mutex statusMtx_;
    std::string usbSerial_;
    std::string wifiPeerIp_;
    std::string lastWatchIp_;

    std::thread adbTrackerThread_;
    std::thread usbStreamThread_;
    std::thread wifiDiscThread_;
    std::thread wifiUplinkThread_;
    std::thread btThread_;
};

} // namespace nomi
