#pragma once

#include "protocol.hpp"
#include "setup_logic.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cwctype>
#include <map>
#include <string>
#include <vector>

namespace nomi {

constexpr int kClientWidth = 488;
constexpr int kHeaderHeightCompact = 134;
constexpr int kHeaderHeightDuplex = 148;
constexpr int kComboVisualHeight = 24;

struct UiRect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

struct ClampedWindowBounds {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

struct WindowLayout {
    bool showBanner = false;
    bool bannerCollapsed = false;
    bool showBannerVbCable = false;
    bool showBannerVbRepair = false;
    bool showBannerSoundSettings = false;
    bool showBannerAdb = false;
    bool showBt = false;
    bool showWifi = false;
    bool showWifiPairedControls = false;
    bool showWifiUnpairedControls = false;
    bool showWifiMismatch = false;
    bool showSpeaker = false;
    bool showSpeakerMeter = false;
    bool showLoopDevice = false;
    bool showMonitorAccent = false;

    int headerHeight = kHeaderHeightCompact;
    int bannerTop = 0;
    int bannerHeight = 0;
    int clientWidth = kClientWidth;
    int clientHeight = 460;

    // Setup checklist banner buttons
    UiRect btnSetupToggle;
    UiRect btnSetupRecheck;
    UiRect btnSetupVbCable;
    UiRect btnSetupVbRepair;
    UiRect btnSetupSoundSettings;
    UiRect btnSetupAdb;
    UiRect btnSetupWifi;

    // Mode section
    UiRect lblModeTitle;
    UiRect rbAuto;
    UiRect rbUsb;
    UiRect rbWifi;
    UiRect rbWifiMic;
    UiRect rbBt;

    // Bluetooth section (Bluetooth mode only)
    UiRect lblBt;
    UiRect cbBt;

    // Wi-Fi settings section (Wifi, WifiMic, Auto)
    UiRect lblWifiIp;
    UiRect edWifiIp;
    UiRect lblWifiPort;
    UiRect edWifiPort;
    UiRect btnWifiApply;
    UiRect lblWifiBind;
    UiRect cbWifiBind;
    UiRect lblWifiPair;
    UiRect lblWifiPairStatus;
    UiRect btnWifiRotateKey;
    UiRect btnWifiUnpair;
    UiRect edWifiPairCode;
    UiRect btnWifiPairRefresh;
    UiRect btnWifiPairConfirm;
    UiRect wifiMismatchStrip;
    UiRect btnWifiMismatchUsb;

    // Audio settings section
    UiRect lblAudioTitle;
    UiRect lblOut;
    UiRect cbOut;

    UiRect lblLoop;
    UiRect cbLoop;

    UiRect lblBufferPreset;
    UiRect cbBufferPreset;

    UiRect lblMic;
    UiRect slMic;
    UiRect lblMicVal;

    UiRect lblSpk;
    UiRect slSpk;
    UiRect lblSpkVal;

    UiRect chkGate;
    UiRect chkEcho;
    UiRect chkAutostart;
    UiRect chkMonitor;

    UiRect btnMute;
    UiRect btnRefresh;
    UiRect btnExportDiag;
    UiRect btnTray;
};

inline bool shouldShowBluetoothRow(ModePref mode) {
    return mode == ModePref::Bluetooth;
}

inline bool shouldShowWifiControls(ModePref mode) {
    return mode == ModePref::Wifi || mode == ModePref::WifiMic || mode == ModePref::Auto;
}

inline bool shouldShowSpeakerControls(ModePref mode, bool duplexActive) {
    return mode == ModePref::Wifi || (mode == ModePref::Auto && duplexActive);
}

inline bool shouldShowLoopDeviceRow(ModePref mode, bool duplexActive, bool localMonitorEnabled) {
    return shouldShowSpeakerControls(mode, duplexActive) || localMonitorEnabled;
}

inline const wchar_t* loopDeviceLabel(bool showSpeaker) {
    return showSpeaker ? L"电脑内录源:" : L"监听播放设备:";
}

inline int computeMaxClientHeightLogical(int workAreaHeightPx, int nonClientHeightPx, unsigned int dpi) {
    if (workAreaHeightPx <= 0 || dpi == 0) return 0;
    const int maxClientPx = std::max(0, workAreaHeightPx - std::max(0, nonClientHeightPx));
    return (maxClientPx * 96) / static_cast<int>(dpi);
}

inline ClampedWindowBounds clampWindowRectToWorkArea(int desiredX, int desiredY, int desiredW, int desiredH,
                                                     int workLeft, int workTop, int workRight, int workBottom,
                                                     bool centerInWorkArea = false) {
    const int workW = std::max(1, workRight - workLeft);
    const int workH = std::max(1, workBottom - workTop);

    ClampedWindowBounds out;
    out.width = desiredW;
    out.height = std::min(desiredH, workH);

    if (centerInWorkArea) {
        out.x = workLeft + (workW - out.width) / 2;
        out.y = workTop + (workH - out.height) / 2;
    } else {
        out.x = desiredX;
        out.y = desiredY;
    }

    if (out.y + out.height > workBottom) {
        out.y = workBottom - out.height;
    }
    if (out.y < workTop) {
        out.y = workTop;
    }
    if (centerInWorkArea) {
        if (out.x + out.width > workRight) {
            out.x = workRight - out.width;
        }
        if (out.x < workLeft) {
            out.x = workLeft;
        }
    }
    return out;
}

inline WindowLayout computeWindowLayout(ModePref mode, bool duplexActive,
                                        const SetupBannerState& banner = SetupBannerState{},
                                        bool localMonitorEnabled = false, bool wifiPaired = true,
                                        bool showWifiMismatch = false) {
    WindowLayout lo;
    lo.showBanner = banner.visible;
    lo.bannerCollapsed = banner.visible && banner.collapsed;
    lo.showBannerVbCable = banner.visible && !banner.collapsed && banner.needVbCable;
    lo.showBannerVbRepair = banner.visible && !banner.collapsed && banner.needVbRepair;
    lo.showBannerSoundSettings = banner.visible && !banner.collapsed && banner.needSoundSettings;
    lo.showBannerAdb = banner.visible && !banner.collapsed && banner.needAdb;
    lo.showBt = shouldShowBluetoothRow(mode);
    lo.showWifi = shouldShowWifiControls(mode);
    lo.showWifiPairedControls = lo.showWifi && wifiPaired;
    lo.showWifiUnpairedControls = lo.showWifi && !wifiPaired;
    lo.showWifiMismatch = lo.showWifiPairedControls && showWifiMismatch;
    lo.showSpeaker = shouldShowSpeakerControls(mode, duplexActive);
    lo.showSpeakerMeter = lo.showSpeaker;
    lo.showLoopDevice = shouldShowLoopDeviceRow(mode, duplexActive, localMonitorEnabled);
    lo.showMonitorAccent = !lo.showSpeaker && localMonitorEnabled;
    lo.headerHeight = lo.showSpeakerMeter ? kHeaderHeightDuplex : kHeaderHeightCompact;
    lo.clientWidth = kClientWidth;

    int y = lo.headerHeight + 12;

    // Inline setup banner directly under status header
    if (lo.showBanner) {
        lo.bannerTop = lo.headerHeight + 6;
        lo.bannerHeight = banner.bannerHeight;
        lo.btnSetupToggle = {332, lo.bannerTop + 5, 52, 24};
        lo.btnSetupRecheck = {390, lo.bannerTop + 5, 74, 24};

        int rowY = lo.bannerTop + kSetupBannerHeaderHeight;
        if (lo.showBannerVbCable) {
            lo.btnSetupVbCable = {364, rowY + 10, 100, 26};
            rowY += kSetupBannerRowHeight;
        } else if (lo.showBannerVbRepair || lo.showBannerSoundSettings) {
            if (lo.showBannerVbRepair && lo.showBannerSoundSettings) {
                lo.btnSetupVbRepair = {310, rowY + 10, 74, 26};
                lo.btnSetupSoundSettings = {390, rowY + 10, 74, 26};
            } else if (lo.showBannerVbRepair) {
                lo.btnSetupVbRepair = {364, rowY + 10, 100, 26};
            } else {
                lo.btnSetupSoundSettings = {364, rowY + 10, 100, 26};
            }
            rowY += kSetupBannerRowHeight;
        }
        if (lo.showBannerAdb) {
            lo.btnSetupAdb = {310, rowY + 10, 74, 26};
            lo.btnSetupWifi = {390, rowY + 10, 74, 26};
        }

        y = lo.bannerTop + lo.bannerHeight + kSetupBannerGapBelow;
    }

    // Connection mode section
    lo.lblModeTitle = {18, y, 440, 20};
    y += 24;
    lo.rbAuto = {16, y, 54, 22};
    lo.rbUsb = {74, y, 82, 22};
    lo.rbWifi = {160, y, 92, 22};
    lo.rbWifiMic = {256, y, 106, 22};
    lo.rbBt = {366, y, 86, 22};
    y += 30;

    // Bluetooth device row (Bluetooth mode only)
    if (lo.showBt) {
        lo.lblBt = {18, y + 4, 96, 20};
        lo.cbBt = {118, y, 348, 200};
        y += 38;
    }

    // Wi-Fi settings rows (Wi-Fi / Wi-Fi Mic / Auto)
    if (lo.showWifi) {
        lo.lblWifiIp = {18, y + 4, 96, 20};
        lo.edWifiIp = {118, y, 142, 24};
        lo.lblWifiPort = {268, y + 4, 36, 20};
        lo.edWifiPort = {306, y, 68, 24};
        lo.btnWifiApply = {382, y, 84, 24};
        y += 34;

        lo.lblWifiBind = {18, y + 4, 96, 20};
        lo.cbWifiBind = {118, y, 348, 200};
        y += 34;

        if (lo.showWifiPairedControls) {
            lo.lblWifiPair = {18, y + 4, 72, 20};
            lo.lblWifiPairStatus = {94, y + 4, 162, 20};
            lo.btnWifiRotateKey = {260, y, 100, 24};
            lo.btnWifiUnpair = {366, y, 100, 24};
        } else {
            lo.lblWifiPair = {18, y + 4, 96, 20};
            lo.edWifiPairCode = {118, y, 148, 24};
            lo.btnWifiPairRefresh = {274, y, 92, 24};
            lo.btnWifiPairConfirm = {374, y, 92, 24};
        }
        y += 34;

        if (lo.showWifiMismatch) {
            lo.wifiMismatchStrip = {18, y, 448, 30};
            lo.btnWifiMismatchUsb = {372, y + 3, 88, 24};
            y += 38;
        }
    }

    // Audio settings section
    lo.lblAudioTitle = {18, y, 440, 20};
    y += 26;

    lo.lblOut = {18, y + 4, 96, 20};
    lo.cbOut = {118, y, 348, 240};
    y += 34;

    if (lo.showLoopDevice) {
        lo.lblLoop = {18, y + 4, 96, 20};
        lo.cbLoop = {118, y, 348, 240};
        y += 34;
    }

    lo.lblBufferPreset = {18, y + 4, 96, 20};
    lo.cbBufferPreset = {118, y, 348, 160};
    y += 38;

    lo.lblMic = {18, y + 4, 96, 20};
    lo.slMic = {118, y, 285, 26};
    lo.lblMicVal = {410, y + 4, 56, 20};
    y += 32;

    if (lo.showSpeaker) {
        lo.lblSpk = {18, y + 4, 96, 20};
        lo.slSpk = {118, y, 285, 26};
        lo.lblSpkVal = {410, y + 4, 56, 20};
        y += 32;
    }

    y += 8;

    lo.chkGate = {18, y, 110, 22};
    if (lo.showSpeaker) {
        lo.chkEcho = {142, y, 165, 22};
        lo.chkAutostart = {318, y, 152, 22};
    } else {
        lo.chkAutostart = {142, y, 152, 22};
    }
    y += 28;

    lo.chkMonitor = {18, y, 210, 22};
    y += 36;

    lo.btnMute = {18, y, 104, 32};
    lo.btnRefresh = {132, y, 104, 32};
    lo.btnExportDiag = {246, y, 104, 32};
    lo.btnTray = {360, y, 104, 32};
    y += 32 + 20;

    lo.clientHeight = y;
    return lo;
}

inline bool shouldDefaultBannerCollapsed(ModePref mode, bool duplexActive, const SetupBannerState& banner,
                                         int maxClientHeight, bool localMonitorEnabled = false, bool wifiPaired = true,
                                         bool showWifiMismatch = false) {
    if (!banner.visible || maxClientHeight <= 0) {
        return false;
    }
    const SetupBannerState expanded =
        computeSetupBannerState(mode, !banner.needVbCable, banner.needAdb, /*collapsed=*/false, banner.vbCableHealth);
    const WindowLayout expandedLayout =
        computeWindowLayout(mode, duplexActive, expanded, localMonitorEnabled, wifiPaired, showWifiMismatch);
    return expandedLayout.clientHeight > maxClientHeight;
}

namespace detail {

inline std::wstring trimCopy(const std::wstring& s) {
    size_t start = 0;
    while (start < s.size() && std::iswspace(s[start])) ++start;
    size_t end = s.size();
    while (end > start && std::iswspace(s[end - 1])) --end;
    return s.substr(start, end - start);
}

inline std::wstring toLowerCopy(const std::wstring& s) {
    std::wstring out = s;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return out;
}

inline std::wstring shortMacSuffix4(const std::wstring& macStr) {
    std::wstring hex;
    hex.reserve(12);
    for (wchar_t ch : macStr) {
        if (std::iswxdigit(ch)) {
            hex.push_back(static_cast<wchar_t>(std::towupper(ch)));
        }
    }
    if (hex.size() > 4) {
        return hex.substr(hex.size() - 4);
    }
    return hex;
}

} // namespace detail

inline std::vector<std::wstring> formatBluetoothDeviceLabels(const std::vector<BtDeviceInfo>& devices) {
    std::vector<std::wstring> baseNames;
    baseNames.reserve(devices.size());
    std::map<std::wstring, int> counts;

    for (const auto& dev : devices) {
        std::wstring clean = detail::trimCopy(dev.name);
        if (clean.empty()) {
            clean = L"蓝牙设备";
        }
        baseNames.push_back(clean);
        counts[detail::toLowerCopy(clean)] += 1;
    }

    std::vector<std::wstring> labels;
    labels.reserve(devices.size());
    for (size_t i = 0; i < devices.size(); ++i) {
        const std::wstring& name = baseNames[i];
        if (counts[detail::toLowerCopy(name)] > 1) {
            std::wstring suffix = detail::shortMacSuffix4(devices[i].macStr);
            if (!suffix.empty()) {
                labels.push_back(name + L" (" + suffix + L")");
            } else {
                labels.push_back(name + L" (" + std::to_wstring(i + 1) + L")");
            }
        } else {
            labels.push_back(name);
        }
    }
    return labels;
}

constexpr size_t kWifiPairingCodeLength = 6;
constexpr size_t kMinWifiPairingCodeLength = kWifiPairingCodeLength;

namespace detail {

inline void wipeVolatile(void* ptr, size_t len) {
    if (!ptr || len == 0) return;
    volatile uint8_t* p = static_cast<volatile uint8_t*>(ptr);
    for (size_t i = 0; i < len; ++i) {
        p[i] = 0;
    }
}

} // namespace detail

inline std::wstring formatWifiPairingCodeDisplay(const std::string& sixDigits) {
    std::wstring out;
    out.reserve(sixDigits.size() + 1);
    for (size_t i = 0; i < sixDigits.size(); ++i) {
        if (i == 3 && sixDigits.size() == kWifiPairingCodeLength) {
            out.push_back(L' ');
        }
        out.push_back(static_cast<wchar_t>(static_cast<unsigned char>(sixDigits[i])));
    }
    return out;
}

inline bool normalizeWifiPairingCodeInput(const std::wstring& raw, std::string& outNormalized) {
    outNormalized.clear();
    outNormalized.reserve(kWifiPairingCodeLength);
    for (wchar_t wch : raw) {
        if (std::iswspace(wch) || wch == L'-') {
            continue;
        }
        if (wch < L'0' || wch > L'9') {
            detail::wipeVolatile(outNormalized.data(), outNormalized.size());
            outNormalized.clear();
            return false;
        }
        outNormalized.push_back(static_cast<char>(wch));
    }
    if (outNormalized.size() != kWifiPairingCodeLength) {
        detail::wipeVolatile(outNormalized.data(), outNormalized.size());
        outNormalized.clear();
        return false;
    }
    return true;
}

template <typename RngFn>
inline bool generateRandomWifiPairingCodeDisplayWithRng(RngFn&& fillRandom, std::wstring& outDisplay) {
    outDisplay.clear();
    constexpr uint32_t kBound = 1000000u;
    constexpr uint32_t kLimit = (0xFFFFFFFFu / kBound) * kBound;
    constexpr int kMaxAttempts = 32;

    uint32_t val = 0;
    bool generated = false;
    for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
        uint8_t bytes[4]{};
        if (!fillRandom(bytes, sizeof(bytes))) {
            detail::wipeVolatile(bytes, sizeof(bytes));
            return false;
        }
        uint32_t candidate = (static_cast<uint32_t>(bytes[0]) << 24) | (static_cast<uint32_t>(bytes[1]) << 16) |
                             (static_cast<uint32_t>(bytes[2]) << 8) | static_cast<uint32_t>(bytes[3]);
        detail::wipeVolatile(bytes, sizeof(bytes));
        if (candidate < kLimit) {
            val = candidate % kBound;
            generated = true;
            break;
        }
    }
    if (!generated) {
        return false;
    }

    char digits[7]{};
    std::snprintf(digits, sizeof(digits), "%06u", val);
    std::string raw(digits, kWifiPairingCodeLength);
    outDisplay = formatWifiPairingCodeDisplay(raw);
    detail::wipeVolatile(digits, sizeof(digits));
    detail::wipeVolatile(raw.data(), raw.size());
    return outDisplay.size() == kWifiPairingCodeLength + 1;
}

inline std::wstring formatWifiPairStatusLabel(bool wifiPaired, const std::wstring& wifiKeyIdHex,
                                              const std::wstring& pendingPairingCodeDisplay = L"",
                                              bool wifiKeySyncPending = false) {
    if (!wifiPaired) {
        return L"未配对";
    }
    if (!pendingPairingCodeDisplay.empty()) {
        return L"配对码: " + pendingPairingCodeDisplay;
    }
    std::wstring shortId = (wifiKeyIdHex.size() > 8) ? wifiKeyIdHex.substr(0, 8) : wifiKeyIdHex;
    if (wifiKeySyncPending) {
        return shortId.empty() ? L"已配对 · 待同步" : (L"已配对 (" + shortId + L") · 待同步");
    }
    return shortId.empty() ? L"已配对 (加密)" : (L"已配对 (" + shortId + L")");
}

inline bool shouldClearPendingWifiPairingCode(const EngineStatus& st) {
    if (!st.wifiPaired) {
        return true;
    }
    return st.connected &&
           (st.activeTransport == ActiveTransport::WifiDuplex || st.activeTransport == ActiveTransport::WifiMic);
}

inline void applyPendingWifiPairingOverlay(EngineStatus& st, ModePref mode,
                                           const std::wstring& pendingPairingCodeDisplay) {
    if (st.connected || !st.wifiPaired || pendingPairingCodeDisplay.empty()) {
        return;
    }
    if ((mode == ModePref::Wifi || mode == ModePref::WifiMic || mode == ModePref::Auto) && st.wifiError.empty()) {
        st.transport = L"等待手表配对";
        st.detail = L"正在等待手表输入配对码: " + pendingPairingCodeDisplay;
    }
}

struct StatusCopyInput {
    bool usbConnected = false;
    bool wifiConnected = false;
    bool wifiDuplexActive = false;
    bool btConnected = false;
    bool wifiPaired = false;
    ModePref mode = ModePref::Auto;
    bool adbReachable = false;
    bool adbMissing = false;
    bool usbHardwarePresent = false;
    bool hasUsbDevice = false;
    std::wstring activeUsbSerial;
    std::wstring firstUsbSerial;
    std::wstring usbDiagState;
    std::wstring wifiPeerIp;
    std::wstring wifiManualIp;
    std::wstring wifiError;
    bool wifiPortFallbackActive = false;
    uint16_t wifiUplinkPort = UDP_UPLINK_PORT;
    std::wstring btMacStr;
};

inline void populatePlainStatusCopy(const StatusCopyInput& in, EngineStatus& st) {
    if (in.usbConnected) {
        st.connected = true;
        st.activeTransport = ActiveTransport::Usb;
        st.duplexActive = false;
        st.transport = L"USB 有线";
        st.detail = L"已连接手表";
        st.diagnosticDetail = in.activeUsbSerial.empty() ? L"usb" : (L"usb:" + in.activeUsbSerial);
        return;
    }

    if (in.wifiConnected) {
        st.connected = true;
        st.activeTransport = in.wifiDuplexActive ? ActiveTransport::WifiDuplex : ActiveTransport::WifiMic;
        st.duplexActive = in.wifiDuplexActive;
        st.transport = in.wifiDuplexActive ? L"Wi-Fi 项链" : L"Wi-Fi 纯麦";
        st.detail = in.wifiDuplexActive ? L"双向音频已连接" : L"仅麦克风已连接";
        st.diagnosticDetail = in.wifiPeerIp;
        if (in.wifiUplinkPort != 0 && in.wifiUplinkPort != UDP_UPLINK_PORT) {
            if (!st.diagnosticDetail.empty()) {
                st.diagnosticDetail += L":" + std::to_wstring(in.wifiUplinkPort);
            } else {
                st.diagnosticDetail = L"port:" + std::to_wstring(in.wifiUplinkPort);
            }
        }
        return;
    }

    if (in.btConnected) {
        st.connected = true;
        st.activeTransport = ActiveTransport::Bluetooth;
        st.duplexActive = false;
        st.transport = L"蓝牙纯麦";
        st.detail = L"已连接手表";
        st.diagnosticDetail = in.btMacStr;
        return;
    }

    st.connected = false;
    st.activeTransport = ActiveTransport::None;
    st.duplexActive = false;
    st.transport = L"未连接";
    st.diagnosticDetail.clear();

    if (in.mode == ModePref::Usb) {
        if (!in.adbReachable) {
            if (in.adbMissing) {
                st.detail = in.usbHardwarePresent ? L"检测到 USB 底座，但未找到 adb.exe"
                                                  : L"未找到 adb.exe，USB 模式需要 Android Platform-Tools";
                st.diagnosticDetail = L"adb-missing";
            } else {
                st.detail = L"正在准备 USB 连接服务...";
                st.diagnosticDetail = L"usb-bridge-starting";
            }
        } else if (in.hasUsbDevice) {
            st.detail = L"已检测到 USB 手表，等待进入 USB 模式...";
            st.diagnosticDetail = in.firstUsbSerial;
        } else if (!in.usbDiagState.empty()) {
            st.detail = in.usbDiagState;
        } else {
            st.detail = L"等待 USB 底座连接...";
        }
    } else if (in.mode == ModePref::Wifi || in.mode == ModePref::WifiMic) {
        if (!in.wifiError.empty()) {
            st.detail = in.wifiError;
        } else if (!in.wifiPaired) {
            st.transport = L"Wi-Fi 未配对";
            st.detail = L"请输入 6 位配对码（或插 USB 自动配对）";
            st.diagnosticDetail = L"wifi-unpaired";
        } else {
            if (!in.wifiManualIp.empty()) {
                st.detail =
                    (in.mode == ModePref::Wifi ? L"直连手表 " : L"直连手表(无外放) ") + in.wifiManualIp + L"...";
            } else {
                st.detail =
                    (in.mode == ModePref::Wifi) ? L"局域网搜索手表 Wi-Fi..." : L"局域网搜索手表 Wi-Fi (无外放)...";
            }
            if (in.wifiPortFallbackActive && in.wifiUplinkPort >= 1024) {
                st.detail += L" (动态端口 " + std::to_wstring(in.wifiUplinkPort) + L")";
            }
        }
    } else if (in.mode == ModePref::Bluetooth) {
        st.detail = L"等待蓝牙手表连接...";
    } else {
        if (in.hasUsbDevice) {
            st.detail = L"已检测到 USB 手表 · 监听 USB / Wi-Fi...";
            st.diagnosticDetail = in.firstUsbSerial;
        } else if (!in.adbReachable && in.adbMissing && in.usbHardwarePresent) {
            st.detail = L"检测到 USB 底座，但未找到 adb.exe (可改用 Wi-Fi)";
            st.diagnosticDetail = L"adb-missing";
        } else if (!in.usbDiagState.empty()) {
            st.detail = in.usbDiagState;
        } else if (!in.wifiError.empty()) {
            st.detail = in.wifiError;
        } else {
            st.detail = L"自动监听 USB 底座 / Wi-Fi...";
        }
    }
}

enum class WifiKeyConfirmAction : uint8_t {
    None = 0,
    RotateKey = 1,
    Unpair = 2,
};

/**
 * Portable 5-second inline two-step confirmation state for PC Wi-Fi key rotation and unpairing.
 * First click arms the target button with a USB-aware confirmation label; a second click within
 * 5 seconds confirms execution; timeout or unpairing disarms safely without modifying DPAPI state.
 */
class WifiKeyConfirmState {
public:
    static constexpr uint64_t kConfirmWindowMs = 5000ULL;

    bool isArmed(WifiKeyConfirmAction action, uint64_t nowMs) const {
        return action != WifiKeyConfirmAction::None && armedAction_ == action && nowMs < expireMs_;
    }

    bool isAnyArmed(uint64_t nowMs) const { return armedAction_ != WifiKeyConfirmAction::None && nowMs < expireMs_; }

    /**
     * Handles a button click for the given action.
     * Returns true ONLY when the click confirms an already-armed action (and disarms it).
     * Returns false when the click transitions into the armed state (caller must NOT execute yet).
     */
    bool onActionClicked(WifiKeyConfirmAction action, uint64_t nowMs) {
        if (action == WifiKeyConfirmAction::None) {
            disarm();
            return false;
        }
        if (isArmed(action, nowMs)) {
            disarm();
            return true;
        }
        armedAction_ = action;
        expireMs_ = nowMs + kConfirmWindowMs;
        return false;
    }

    /** Returns true if an armed state expired and was cleared. */
    bool expireIfNeeded(uint64_t nowMs) {
        if (armedAction_ != WifiKeyConfirmAction::None && nowMs >= expireMs_) {
            disarm();
            return true;
        }
        return false;
    }

    void disarm() {
        armedAction_ = WifiKeyConfirmAction::None;
        expireMs_ = 0;
    }

    int remainingSeconds(uint64_t nowMs) const {
        if (!isAnyArmed(nowMs)) return 0;
        uint64_t remMs = expireMs_ - nowMs;
        return static_cast<int>((remMs + 999ULL) / 1000ULL);
    }

    std::wstring buttonLabel(WifiKeyConfirmAction action, uint64_t nowMs) const {
        if (!isArmed(action, nowMs)) {
            return (action == WifiKeyConfirmAction::RotateKey) ? L"轮换密钥" : L"取消配对";
        }
        int sec = remainingSeconds(nowMs);
        std::wstring secStr = L" (" + std::to_wstring(sec) + L"s)";
        if (action == WifiKeyConfirmAction::RotateKey) {
            return L"确认轮换" + secStr;
        }
        return L"确认取消" + secStr;
    }

private:
    WifiKeyConfirmAction armedAction_ = WifiKeyConfirmAction::None;
    uint64_t expireMs_ = 0;
};

inline std::wstring formatWifiAppliedHint(const std::wstring& manualIp, uint16_t port) {
    if (!manualIp.empty()) {
        return L"已应用 Wi-Fi 配置 (" + manualIp + L":" + std::to_wstring(port) + L")";
    }
    if (port != UDP_UPLINK_PORT) {
        return L"已应用 Wi-Fi 配置 (端口 " + std::to_wstring(port) + L")";
    }
    return L"已应用 Wi-Fi 配置";
}

inline std::wstring formatPlainDiagnosticError(const std::wstring& errorCode) {
    if (errorCode == L"WASAPI_OPEN_FAIL") {
        return L"音频输出设备打开失败，请检查虚拟麦输出设备或点击「刷新设备」";
    }
    if (errorCode == L"WASAPI_RENDER_ERR") {
        return L"音频输出中断，正在尝试重新连接输出设备";
    }
    if (errorCode == L"WASAPI_LOOPBACK_OPEN_FAIL") {
        return L"电脑内录设备打开失败，请重新选择播放设备或点击「刷新设备」";
    }
    if (errorCode == L"WASAPI_LOOPBACK_ERR") {
        return L"电脑内录中断，正在尝试重新连接播放设备";
    }
    if (errorCode == L"UDP_BIND_FAIL") {
        return L"Wi-Fi 端口占用或绑定失败，请更换端口、切换绑定网卡或检查防火墙";
    }
    if (errorCode == L"UDP_SOCKET_FAIL") {
        return L"Wi-Fi 网络通道创建失败，请检查网络或防火墙设置";
    }
    if (errorCode == L"UDP_BIND_IP_INVALID") {
        return L"所选 Wi-Fi 绑定网卡无效，请重新选择网卡或设为自动选择";
    }
    if (!errorCode.empty()) {
        return L"音频或网络发生异常，请点击「导出诊断」查看详情";
    }
    return L"";
}

enum class StatusFooterTone {
    Subtle,
    Warning,
    Error,
};

struct StatusFooterDisplay {
    StatusFooterTone tone = StatusFooterTone::Subtle;
    std::wstring text;
};

inline StatusFooterDisplay resolveStatusFooter(const EngineStatus& st, const std::wstring& validationHint,
                                               bool validationHintActive) {
    if (validationHintActive && !validationHint.empty()) {
        return {StatusFooterTone::Warning, validationHint};
    }
    if (!st.errorCode.empty()) {
        return {StatusFooterTone::Error, formatPlainDiagnosticError(st.errorCode)};
    }
    if (!st.wifiError.empty()) {
        const bool hasRawCode = (st.wifiError.find(L"WSA") != std::wstring::npos) ||
                                (st.wifiError.find(L"UDP_") != std::wstring::npos) ||
                                (st.wifiError.find(L"WASAPI_") != std::wstring::npos) ||
                                (st.wifiError.find(L"HRESULT") != std::wstring::npos);
        if (hasRawCode) {
            return {StatusFooterTone::Warning, L"Wi-Fi 连接初始化失败，请检查网卡、端口或防火墙设置"};
        }
        return {StatusFooterTone::Warning, st.wifiError};
    }
    if (st.localMonitorActive && st.localMonitorSuppressed) {
        return {StatusFooterTone::Warning, L"提示: 监听设备与虚拟麦输出相同，已暂停本机监听"};
    }
    if (st.outputPaused) {
        return {StatusFooterTone::Warning, L"已暂停扬声器输出以防止啸叫，请先完成下方环境准备"};
    }
    if (!st.vbcableFound) {
        return {StatusFooterTone::Warning, L"提示: 未安装 VB-Cable，当前已手动输出到物理设备"};
    }
    switch (st.vbCableHealth.status) {
    case VbCableHealthStatus::MissingDriver:
        return {StatusFooterTone::Warning, L"提示: 未检测到可用的 VB-Cable 虚拟声卡"};
    case VbCableHealthStatus::InputMutedOrLowVolume:
        return {StatusFooterTone::Warning, L"警告: CABLE Input 已静音或音量过低，请点击下方「一键修复」"};
    case VbCableHealthStatus::OutputDisabledOrMissing:
        return {StatusFooterTone::Warning, L"警告: CABLE Output 录音设备已禁用或缺失，请在声音设置中启用"};
    case VbCableHealthStatus::OutputMutedOrLowVolume:
        return {StatusFooterTone::Warning, L"警告: CABLE Output 录音设备已静音或音量过低，请点击下方「一键修复」"};
    case VbCableHealthStatus::OutputNotDefault:
        return {StatusFooterTone::Warning, L"提示: CABLE Output 非系统默认麦克风，可在语音软件单独选择或设为默认"};
    case VbCableHealthStatus::Healthy:
        break;
    }
    return {StatusFooterTone::Subtle, L"虚拟麦克风已就绪"};
}
} // namespace nomi
