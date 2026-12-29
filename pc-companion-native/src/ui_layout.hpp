#pragma once

#include "protocol.hpp"

#include <algorithm>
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

struct WindowLayout {
    bool showBt = false;
    bool showSpeaker = false;
    bool showSpeakerMeter = false;

    int headerHeight = kHeaderHeightCompact;
    int clientWidth = kClientWidth;
    int clientHeight = 396;

    UiRect lblModeTitle;
    UiRect rbAuto;
    UiRect rbUsb;
    UiRect rbWifi;
    UiRect rbWifiMic;
    UiRect rbBt;

    UiRect lblBt;
    UiRect cbBt;

    UiRect lblAudioTitle;
    UiRect lblOut;
    UiRect cbOut;

    UiRect lblLoop;
    UiRect cbLoop;

    UiRect lblMic;
    UiRect slMic;
    UiRect lblMicVal;

    UiRect lblSpk;
    UiRect slSpk;
    UiRect lblSpkVal;

    UiRect chkGate;
    UiRect chkEcho;
    UiRect chkAutostart;

    UiRect btnMute;
    UiRect btnRefresh;
    UiRect btnTray;
};

inline bool shouldShowBluetoothRow(ModePref mode) {
    return mode == ModePref::Bluetooth;
}

inline bool shouldShowSpeakerControls(ModePref mode, bool duplexActive) {
    return mode == ModePref::Wifi || (mode == ModePref::Auto && duplexActive);
}

inline WindowLayout computeWindowLayout(ModePref mode, bool duplexActive) {
    WindowLayout lo;
    lo.showBt = shouldShowBluetoothRow(mode);
    lo.showSpeaker = shouldShowSpeakerControls(mode, duplexActive);
    lo.showSpeakerMeter = lo.showSpeaker;
    lo.headerHeight = lo.showSpeakerMeter ? kHeaderHeightDuplex : kHeaderHeightCompact;
    lo.clientWidth = kClientWidth;

    int y = lo.headerHeight + 12;

    // Connection mode section
    lo.lblModeTitle = {18, y, 440, 20};
    y += 24;
    lo.rbAuto    = {16,  y, 54,  22};
    lo.rbUsb     = {74,  y, 82,  22};
    lo.rbWifi    = {160, y, 92,  22};
    lo.rbWifiMic = {256, y, 106, 22};
    lo.rbBt      = {366, y, 86,  22};
    y += 30;

    // Bluetooth device row (Bluetooth mode only)
    if (lo.showBt) {
        lo.lblBt = {18,  y + 4, 96,  20};
        lo.cbBt  = {118, y,     348, 200};
        y += 38;
    }

    // Audio settings section
    lo.lblAudioTitle = {18, y, 440, 20};
    y += 26;

    lo.lblOut = {18,  y + 4, 96,  20};
    lo.cbOut  = {118, y,     348, 240};
    y += 34;

    if (lo.showSpeaker) {
        lo.lblLoop = {18,  y + 4, 96,  20};
        lo.cbLoop  = {118, y,     348, 240};
        y += 34;
    }

    y += 6;

    lo.lblMic    = {18,  y + 4, 96,  20};
    lo.slMic     = {118, y,     285, 26};
    lo.lblMicVal = {410, y + 4, 56,  20};
    y += 32;

    if (lo.showSpeaker) {
        lo.lblSpk    = {18,  y + 4, 96,  20};
        lo.slSpk     = {118, y,     285, 26};
        lo.lblSpkVal = {410, y + 4, 56,  20};
        y += 32;
    }

    y += 8;

    lo.chkGate = {18, y, 110, 22};
    if (lo.showSpeaker) {
        lo.chkEcho      = {142, y, 165, 22};
        lo.chkAutostart = {318, y, 152, 22};
    } else {
        lo.chkAutostart = {142, y, 152, 22};
    }
    y += 38;

    lo.btnMute    = {18,  y, 140, 32};
    lo.btnRefresh = {172, y, 140, 32};
    lo.btnTray    = {326, y, 140, 32};
    y += 32 + 20;

    lo.clientHeight = y;
    return lo;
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
    for (auto& ch : out) {
        ch = static_cast<wchar_t>(std::towlower(ch));
    }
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

struct StatusCopyInput {
    bool usbConnected = false;
    bool wifiConnected = false;
    bool wifiDuplexActive = false;
    bool btConnected = false;
    ModePref mode = ModePref::Auto;
    bool adbReachable = false;
    bool hasUsbDevice = false;
    std::wstring activeUsbSerial;
    std::wstring firstUsbSerial;
    std::wstring usbDiagState;
    std::wstring wifiPeerIp;
    std::wstring btMacStr;
};

inline void populatePlainStatusCopy(const StatusCopyInput& in, EngineStatus& st) {
    if (in.usbConnected) {
        st.connected = true;
        st.activeTransport = ActiveTransport::Usb;
        st.duplexActive = false;
        st.transport = L"USB 有线";
        st.detail = L"已连接手表";
        st.diagnosticDetail = in.activeUsbSerial.empty()
            ? L"usb"
            : (L"usb:" + in.activeUsbSerial);
        return;
    }

    if (in.wifiConnected) {
        st.connected = true;
        st.activeTransport = in.wifiDuplexActive ? ActiveTransport::WifiDuplex : ActiveTransport::WifiMic;
        st.duplexActive = in.wifiDuplexActive;
        st.transport = in.wifiDuplexActive ? L"Wi-Fi 项链" : L"Wi-Fi 无外放";
        st.detail = in.wifiDuplexActive ? L"双向音频已连接" : L"仅麦克风已连接";
        st.diagnosticDetail = in.wifiPeerIp;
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
            st.detail = L"正在准备 USB 连接服务...";
            st.diagnosticDetail = L"usb-bridge-starting";
        } else if (in.hasUsbDevice) {
            st.detail = L"已检测到 USB 手表，等待进入 USB 模式...";
            st.diagnosticDetail = in.firstUsbSerial;
        } else if (!in.usbDiagState.empty()) {
            st.detail = in.usbDiagState;
        } else {
            st.detail = L"等待 USB 底座连接...";
        }
    } else if (in.mode == ModePref::Wifi) {
        st.detail = L"局域网搜索手表 Wi-Fi...";
    } else if (in.mode == ModePref::WifiMic) {
        st.detail = L"局域网搜索手表 Wi-Fi (无外放)...";
    } else if (in.mode == ModePref::Bluetooth) {
        st.detail = L"等待蓝牙手表连接...";
    } else {
        if (in.hasUsbDevice) {
            st.detail = L"已检测到 USB 手表 · 监听 USB / Wi-Fi...";
            st.diagnosticDetail = in.firstUsbSerial;
        } else if (!in.usbDiagState.empty()) {
            st.detail = in.usbDiagState;
        } else {
            st.detail = L"自动监听 USB 底座 / Wi-Fi...";
        }
    }
}

} // namespace nomi
