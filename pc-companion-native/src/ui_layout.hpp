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
constexpr int kTabBarHeight = 26;
constexpr int kTabBarTopGap = 2;
constexpr int kTabBarBottomGap = 2;
constexpr int kBottomBarHeight = 46;
constexpr int kWatchLabCardGap = 8;
constexpr int kWatchLabCardLightH = 64;
constexpr int kWatchLabCardBaroH = 92;
constexpr int kWatchLabCardRoomEqH = 94;
constexpr int kWatchLabCardDeskAlertH = 52;
constexpr int kSensorPanelRowHeight = 22;
constexpr int kSensorPanelRowGap = 4;
constexpr int kSensorPanelPadV = 8;

enum class MainTab : uint8_t {
    Audio = 0,
    WatchLab = 1,
};

struct SensorPanelConfig {
    bool showLight = false;
    bool showBaro = false;
    bool showRoomEq = false;

    int activeCount() const noexcept { return (showLight ? 1 : 0) + (showBaro ? 1 : 0) + (showRoomEq ? 1 : 0); }

    bool operator==(const SensorPanelConfig& other) const = default;
};

inline bool shouldStreamLiveSensors(bool windowVisible, MainTab activeTab, bool presenceWakeEnabled,
                                    bool doorSentinelEnabled) noexcept {
    if (!windowVisible) return false;
    return (activeTab == MainTab::WatchLab) || presenceWakeEnabled || doorSentinelEnabled;
}

inline int clampTabScrollOffset(int scrollY, int scrollMax) noexcept {
    if (scrollMax <= 0 || scrollY <= 0) return 0;
    return std::min(scrollY, scrollMax);
}

inline std::wstring formatLightSensorReadout(uint16_t currentLux, uint16_t baselineLux,
                                             ResolvedLanguage lang = getActiveLanguage()) {
    wchar_t buf[96]{};
    std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), tr(StrId::LabLightReadoutFmt, lang),
                  static_cast<unsigned>(currentLux), static_cast<unsigned>(baselineLux));
    return buf;
}

inline std::wstring formatBaroSensorReadout(float deltaPa, float baseHpa, ResolvedLanguage lang = getActiveLanguage()) {
    wchar_t buf[96]{};
    std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), tr(StrId::LabBaroReadoutFmt, lang), static_cast<double>(deltaPa),
                  static_cast<double>(baseHpa));
    return buf;
}

inline const wchar_t* roomEqBandFreqLabel(size_t bandIndex) noexcept {
    static constexpr const wchar_t* kLabels[4] = {L"350 Hz", L"1 kHz", L"2.8 kHz", L"6.5 kHz"};
    return (bandIndex < 4) ? kLabels[bandIndex] : L"";
}

inline std::wstring formatRoomEqBandReadout(size_t bandIndex, float gainDb) {
    wchar_t buf[48]{};
    std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%ls %+.1f dB", roomEqBandFreqLabel(bandIndex),
                  static_cast<double>(gainDb));
    return buf;
}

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
    MainTab activeTab = MainTab::Audio;
    bool showAudioTab = true;
    bool showWatchLabTab = false;
    bool scrollEnabled = false;
    int paneContentHeight = 0;
    int scrollMax = 0;

    bool showBanner = false;
    bool bannerCollapsed = false;
    bool showBannerVbCable = false;
    bool showBannerVbRepair = false;
    bool showBannerSoundSettings = false;
    bool showBannerAdb = false;
    bool showBannerWatchApp = false;
    bool showBt = false;
    bool showWifi = false;
    bool showWifiPairedControls = false;
    bool showWifiUnpairedControls = false;
    bool showWifiMismatch = false;
    bool showSpeaker = false;
    bool showSpeakerMeter = false;
    bool showLoopDevice = false;
    bool showMonitorAccent = false;
    bool showSensorPanel = false;
    SensorPanelConfig sensorPanel{};

    int headerHeight = kHeaderHeightCompact;
    int tabBarTop = 0;
    int tabBarHeight = kTabBarHeight;
    int sensorPanelTop = 0;
    int sensorPanelHeight = 0;
    int bannerTop = 0;
    int bannerHeight = 0;
    int clientWidth = kClientWidth;
    int clientHeight = 460;

    // Two-tab bar directly under status header
    UiRect tabBarRect;
    UiRect btnTabAudio;
    UiRect btnTabWatchLab;

    // Active tab viewport & pinned bottom action bar
    UiRect paneRect;
    UiRect bottomBarRect;

    // Watch Lab interactive cards (active when activeTab == MainTab::WatchLab)
    UiRect labCardLight;
    UiRect labLightMeterRect;
    UiRect labLightReadoutRect;
    UiRect labCardBaro;
    UiRect chkDoorSentinel;
    UiRect labBaroMeterRect;
    UiRect labBaroReadoutRect;
    UiRect lblDoorAction;
    UiRect cbDoorAction;
    UiRect labCardRoomEq;
    UiRect chkRoomEq;
    UiRect btnRoomEqCalibrate;
    UiRect labRoomEqBandRect[4];
    UiRect labCardDeskAlert;
    UiRect labDeskAlertTitleRect;
    UiRect labDeskAlertStatusRect;
    UiRect btnDeskAlertTest;

    // Setup checklist banner buttons
    UiRect btnSetupToggle;
    UiRect btnSetupRecheck;
    UiRect btnSetupVbCable;
    UiRect btnSetupVbRepair;
    UiRect btnSetupSoundSettings;
    UiRect btnSetupAdb;
    UiRect btnSetupWifi;
    UiRect btnSetupInstallApk;

    // Mode section
    UiRect lblModeTitle;
    UiRect lblLanguage;
    UiRect cbLanguage;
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

    UiRect lblNoiseSupp;
    UiRect cbNoiseSupp;

    UiRect lblMic;
    UiRect slMic;
    UiRect lblMicVal;

    UiRect lblSpk;
    UiRect slSpk;
    UiRect lblSpkVal;

    UiRect chkEcho;
    UiRect chkAutostart;
    UiRect chkMonitor;
    UiRect chkTelemetry;
    UiRect chkPresenceWake;

    UiRect lblMuteHotkey;
    UiRect hkMute;
    UiRect btnMuteHotkeyApply;
    UiRect btnMuteHotkeyClear;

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

inline const wchar_t* loopDeviceLabel(bool showSpeaker, ResolvedLanguage lang = getActiveLanguage()) {
    return showSpeaker ? tr(StrId::LblLoopbackSource, lang) : tr(StrId::LblMonitorOutput, lang);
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
                                        bool showWifiMismatch = false,
                                        const SensorPanelConfig& sensorPanel = SensorPanelConfig{},
                                        MainTab activeTab = MainTab::Audio, int maxClientHeight = 0) {
    WindowLayout lo;
    lo.activeTab = activeTab;
    lo.showAudioTab = (activeTab == MainTab::Audio);
    lo.showWatchLabTab = (activeTab == MainTab::WatchLab);
    lo.showBanner = lo.showAudioTab && banner.visible;
    lo.bannerCollapsed = lo.showBanner && banner.collapsed;
    lo.showBannerVbCable = lo.showBanner && !banner.collapsed && banner.needVbCable;
    lo.showBannerVbRepair = lo.showBanner && !banner.collapsed && banner.needVbRepair;
    lo.showBannerSoundSettings = lo.showBanner && !banner.collapsed && banner.needSoundSettings;
    lo.showBannerAdb = lo.showBanner && !banner.collapsed && banner.needAdb;
    lo.showBannerWatchApp = lo.showBanner && !banner.collapsed && banner.needWatchApp;
    lo.showBt = lo.showAudioTab && shouldShowBluetoothRow(mode);
    lo.showWifi = lo.showAudioTab && shouldShowWifiControls(mode);
    lo.showWifiPairedControls = lo.showWifi && wifiPaired;
    lo.showWifiUnpairedControls = lo.showWifi && !wifiPaired;
    lo.showWifiMismatch = lo.showWifiPairedControls && showWifiMismatch;
    lo.showSpeaker = shouldShowSpeakerControls(mode, duplexActive);
    lo.showSpeakerMeter = lo.showSpeaker;
    lo.showLoopDevice = shouldShowLoopDeviceRow(mode, duplexActive, localMonitorEnabled);
    lo.showMonitorAccent = lo.showAudioTab && !lo.showSpeaker && localMonitorEnabled;
    lo.headerHeight = lo.showSpeakerMeter ? kHeaderHeightDuplex : kHeaderHeightCompact;
    lo.clientWidth = kClientWidth;
    lo.sensorPanel = sensorPanel;
    lo.showSensorPanel = lo.showWatchLabTab;

    // Two-tab bar directly under status header
    lo.tabBarTop = lo.headerHeight + kTabBarTopGap;
    lo.tabBarHeight = kTabBarHeight;
    lo.tabBarRect = {14, lo.tabBarTop, kClientWidth - 28, kTabBarHeight};
    lo.btnTabAudio = {16, lo.tabBarTop, 92, kTabBarHeight};
    lo.btnTabWatchLab = {114, lo.tabBarTop, 142, kTabBarHeight};

    const int paneTop = lo.tabBarTop + lo.tabBarHeight + kTabBarBottomGap;
    int y = paneTop + 6;

    if (lo.showAudioTab) {
        // Inline setup banner inside Audio tab
        if (lo.showBanner) {
            lo.bannerTop = paneTop + 4;
            lo.bannerHeight = banner.bannerHeight;
            lo.btnSetupToggle = {318, lo.bannerTop + 5, 66, 24};
            lo.btnSetupRecheck = {390, lo.bannerTop + 5, 74, 24};

            int rowY = lo.bannerTop + kSetupBannerHeaderHeight;
            if (lo.showBannerVbCable) {
                lo.btnSetupVbCable = {354, rowY + 10, 110, 26};
                rowY += kSetupBannerRowHeight;
            } else if (lo.showBannerVbRepair || lo.showBannerSoundSettings) {
                if (lo.showBannerVbRepair && lo.showBannerSoundSettings) {
                    lo.btnSetupVbRepair = {296, rowY + 10, 74, 26};
                    lo.btnSetupSoundSettings = {376, rowY + 10, 88, 26};
                } else if (lo.showBannerVbRepair) {
                    lo.btnSetupVbRepair = {354, rowY + 10, 110, 26};
                } else {
                    lo.btnSetupSoundSettings = {354, rowY + 10, 110, 26};
                }
                rowY += kSetupBannerRowHeight;
            }
            if (lo.showBannerAdb) {
                lo.btnSetupAdb = {302, rowY + 10, 78, 26};
                lo.btnSetupWifi = {386, rowY + 10, 78, 26};
                rowY += kSetupBannerRowHeight;
            }
            if (lo.showBannerWatchApp) {
                lo.btnSetupInstallApk = {354, rowY + 10, 110, 26};
            }

            y = lo.bannerTop + lo.bannerHeight + kSetupBannerGapBelow;
        }

        // Connection mode section + compact language selector
        lo.lblModeTitle = {18, y + 3, 226, 20};
        lo.lblLanguage = {250, y + 3, 72, 20};
        lo.cbLanguage = {326, y, 140, 120};
        y += 26;
        lo.rbAuto = {16, y, 56, 22};
        lo.rbUsb = {74, y, 86, 22};
        lo.rbWifi = {162, y, 114, 22};
        lo.rbWifiMic = {278, y, 96, 22};
        lo.rbBt = {376, y, 94, 22};
        y += 24;

        // Bluetooth device row (Bluetooth mode only)
        if (lo.showBt) {
            lo.lblBt = {18, y + 4, 96, 20};
            lo.cbBt = {118, y, 348, 200};
            y += 34;
        }

        // Wi-Fi settings rows (Wi-Fi / Wi-Fi Mic / Auto)
        if (lo.showWifi) {
            lo.lblWifiIp = {18, y + 4, 96, 20};
            lo.edWifiIp = {118, y, 142, 24};
            lo.lblWifiPort = {268, y + 4, 36, 20};
            lo.edWifiPort = {306, y, 68, 24};
            lo.btnWifiApply = {382, y, 84, 24};
            y += 28;

            lo.lblWifiBind = {18, y + 4, 96, 20};
            lo.cbWifiBind = {118, y, 348, 200};
            y += 28;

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
            y += 28;

            if (lo.showWifiMismatch) {
                lo.wifiMismatchStrip = {18, y, 448, 30};
                lo.btnWifiMismatchUsb = {360, y + 3, 100, 24};
                y += 34;
            }
        }

        // Audio settings section
        lo.lblAudioTitle = {18, y, 440, 18};
        y += 20;

        lo.lblOut = {18, y + 4, 96, 20};
        lo.cbOut = {118, y, 348, 240};
        y += 28;

        if (lo.showLoopDevice) {
            lo.lblLoop = {18, y + 4, 96, 20};
            lo.cbLoop = {118, y, 348, 240};
            y += 34;
        }

        lo.lblBufferPreset = {18, y + 4, 96, 20};
        lo.cbBufferPreset = {118, y, 348, 160};
        y += 28;

        lo.lblNoiseSupp = {18, y + 4, 96, 20};
        lo.cbNoiseSupp = {118, y, 348, 160};
        y += 28;

        lo.lblMic = {18, y + 4, 96, 20};
        lo.slMic = {118, y, 285, 24};
        lo.lblMicVal = {410, y + 4, 56, 20};
        y += 26;

        if (lo.showSpeaker) {
            lo.lblSpk = {18, y + 4, 96, 20};
            lo.slSpk = {118, y, 285, 24};
            lo.lblSpkVal = {410, y + 4, 56, 20};
            y += 26;
        }

        if (lo.showSpeaker) {
            lo.chkEcho = {18, y, 150, 22};
            lo.chkAutostart = {172, y, 146, 22};
            lo.chkMonitor = {322, y, 152, 22};
        } else {
            lo.chkAutostart = {18, y, 152, 22};
            lo.chkMonitor = {188, y, 210, 22};
        }
        y += 24;

        lo.chkTelemetry = {18, y, 222, 22};
        y += 24;

        lo.lblMuteHotkey = {18, y + 2, 96, 20};
        lo.hkMute = {118, y, 186, 24};
        lo.btnMuteHotkeyApply = {312, y, 74, 24};
        lo.btnMuteHotkeyClear = {392, y, 74, 24};
        y += 28;
    } else {
        // Watch Lab tab: four interactive cards
        const int cardX = 14;
        const int cardW = kClientWidth - 28;

        // 1. Ambient Light Presence Wake card
        lo.labCardLight = {cardX, y, cardW, kWatchLabCardLightH};
        lo.chkPresenceWake = {cardX + 10, y + 8, 184, 22};
        lo.labLightReadoutRect = {cardX + 198, y + 8, cardW - 208, 22};
        lo.labLightMeterRect = {cardX + 10, y + 38, cardW - 20, 14};
        y += kWatchLabCardLightH + kWatchLabCardGap;

        // 2. Barometer Door Sentinel card
        lo.labCardBaro = {cardX, y, cardW, kWatchLabCardBaroH};
        lo.chkDoorSentinel = {cardX + 10, y + 8, 212, 22};
        lo.labBaroReadoutRect = {cardX + 226, y + 8, cardW - 236, 22};
        lo.labBaroMeterRect = {cardX + 10, y + 36, cardW - 20, 14};
        lo.lblDoorAction = {cardX + 10, y + 62, 80, 20};
        lo.cbDoorAction = {cardX + 94, y + 58, cardW - 104, 140};
        y += kWatchLabCardBaroH + kWatchLabCardGap;

        // 3. Room Auto-EQ card
        lo.labCardRoomEq = {cardX, y, cardW, kWatchLabCardRoomEqH};
        lo.chkRoomEq = {cardX + 10, y + 8, 210, 22};
        lo.btnRoomEqCalibrate = {cardX + cardW - 178, y + 7, 168, 24};
        const int bandGap = 8;
        const int bandW = (cardW - 20 - bandGap * 3) / 4;
        for (int b = 0; b < 4; ++b) {
            lo.labRoomEqBandRect[b] = {cardX + 10 + b * (bandW + bandGap), y + 40, bandW, 44};
        }
        y += kWatchLabCardRoomEqH + kWatchLabCardGap;

        // 4. Desk Alerts card
        lo.labCardDeskAlert = {cardX, y, cardW, kWatchLabCardDeskAlertH};
        lo.labDeskAlertTitleRect = {cardX + 10, y + 14, 92, 24};
        lo.labDeskAlertStatusRect = {cardX + 106, y + 14, cardW - 252, 24};
        lo.btnDeskAlertTest = {cardX + cardW - 140, y + 13, 130, 26};
        y += kWatchLabCardDeskAlertH + kWatchLabCardGap;

        lo.sensorPanelTop = paneTop;
        lo.sensorPanelHeight = y - paneTop;
    }

    lo.paneContentHeight = y - paneTop;

    // Automatic vertical scroll fallback only when content exceeds available work area height
    int paneViewportH = lo.paneContentHeight;
    if (maxClientHeight > 0 && (paneTop + lo.paneContentHeight + kBottomBarHeight) > maxClientHeight) {
        paneViewportH = std::max(120, maxClientHeight - paneTop - kBottomBarHeight);
        lo.scrollEnabled = (lo.paneContentHeight > paneViewportH);
        lo.scrollMax = std::max(0, lo.paneContentHeight - paneViewportH);
    } else {
        lo.scrollEnabled = false;
        lo.scrollMax = 0;
    }

    lo.paneRect = {0, paneTop, kClientWidth, paneViewportH};

    // Pinned bottom action bar
    const int bottomTop = paneTop + paneViewportH;
    lo.bottomBarRect = {0, bottomTop, kClientWidth, kBottomBarHeight};
    const int btnY = bottomTop + 6;
    lo.btnMute = {18, btnY, 104, 32};
    lo.btnRefresh = {132, btnY, 104, 32};
    lo.btnExportDiag = {246, btnY, 104, 32};
    lo.btnTray = {360, btnY, 104, 32};

    lo.clientHeight = bottomTop + kBottomBarHeight;
    return lo;
}

inline bool shouldDefaultBannerCollapsed(ModePref mode, bool duplexActive, const SetupBannerState& banner,
                                         int maxClientHeight, bool localMonitorEnabled = false, bool wifiPaired = true,
                                         bool showWifiMismatch = false,
                                         const SensorPanelConfig& sensorPanel = SensorPanelConfig{}) {
    if (!banner.visible || maxClientHeight <= 0) {
        return false;
    }
    const SetupBannerState expanded = computeSetupBannerState(
        mode, !banner.needVbCable && banner.vbCableHealth != VbCableHealthStatus::InputDisabled, banner.needAdb,
        /*collapsed=*/false, banner.vbCableHealth, banner.needWatchApp);
    const WindowLayout expandedLayout =
        computeWindowLayout(mode, duplexActive, expanded, localMonitorEnabled, wifiPaired, showWifiMismatch,
                            sensorPanel, MainTab::Audio, /*maxClientHeight=*/0);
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

inline std::vector<std::wstring> formatBluetoothDeviceLabels(const std::vector<BtDeviceInfo>& devices,
                                                             ResolvedLanguage lang = getActiveLanguage()) {
    std::vector<std::wstring> baseNames;
    baseNames.reserve(devices.size());
    std::map<std::wstring, int> counts;

    for (const auto& dev : devices) {
        std::wstring clean = detail::trimCopy(dev.name);
        if (clean.empty()) {
            clean = tr(StrId::BtDeviceFallbackName, lang);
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
                                              bool wifiKeySyncPending = false,
                                              ResolvedLanguage lang = getActiveLanguage()) {
    if (!wifiPaired) {
        return tr(StrId::WifiPairUnpaired, lang);
    }
    if (!pendingPairingCodeDisplay.empty()) {
        return std::wstring(tr(StrId::WifiPairCodePrefix, lang)) + pendingPairingCodeDisplay;
    }
    std::wstring shortId = (wifiKeyIdHex.size() > 8) ? wifiKeyIdHex.substr(0, 8) : wifiKeyIdHex;
    if (wifiKeySyncPending) {
        return shortId.empty() ? std::wstring(tr(StrId::WifiPairPairedPending, lang))
                               : (std::wstring(tr(StrId::WifiPairPairedIdPrefix, lang)) + shortId +
                                  tr(StrId::WifiPairPairedPendingSuffix, lang));
    }
    return shortId.empty() ? std::wstring(tr(StrId::WifiPairPairedEncrypted, lang))
                           : (std::wstring(tr(StrId::WifiPairPairedIdPrefix, lang)) + shortId + L")");
}

inline bool shouldClearPendingWifiPairingCode(const EngineStatus& st) {
    if (!st.wifiPaired) {
        return true;
    }
    return st.connected &&
           (st.activeTransport == ActiveTransport::WifiDuplex || st.activeTransport == ActiveTransport::WifiMic);
}

inline void applyPendingWifiPairingOverlay(EngineStatus& st, ModePref mode,
                                           const std::wstring& pendingPairingCodeDisplay,
                                           ResolvedLanguage lang = getActiveLanguage()) {
    if (st.connected || !st.wifiPaired || pendingPairingCodeDisplay.empty()) {
        return;
    }
    if ((mode == ModePref::Wifi || mode == ModePref::WifiMic || mode == ModePref::Auto) && st.wifiError.empty()) {
        st.transport = tr(StrId::StatusWaitingPairing, lang);
        st.detail = std::wstring(tr(StrId::DetailWaitingPairingCodePrefix, lang)) + pendingPairingCodeDisplay;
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
    bool watchAppMissing = false;
    bool watchAppInstalling = false;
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

inline void populatePlainStatusCopy(const StatusCopyInput& in, EngineStatus& st,
                                    ResolvedLanguage lang = getActiveLanguage()) {
    if (in.usbConnected) {
        st.connected = true;
        st.activeTransport = ActiveTransport::Usb;
        st.duplexActive = false;
        st.transport = tr(StrId::StatusUsbWired, lang);
        st.detail = tr(StrId::StatusWatchConnected, lang);
        st.diagnosticDetail = in.activeUsbSerial.empty() ? L"usb" : (L"usb:" + in.activeUsbSerial);
        return;
    }

    if (in.wifiConnected) {
        st.connected = true;
        st.activeTransport = in.wifiDuplexActive ? ActiveTransport::WifiDuplex : ActiveTransport::WifiMic;
        st.duplexActive = in.wifiDuplexActive;
        st.transport = tr(in.wifiDuplexActive ? StrId::StatusWifiDuplex : StrId::StatusWifiMicOnly, lang);
        st.detail = tr(in.wifiDuplexActive ? StrId::StatusWifiDuplexConnected : StrId::StatusWifiMicConnected, lang);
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
        st.transport = tr(StrId::StatusBluetoothMic, lang);
        st.detail = tr(StrId::StatusWatchConnected, lang);
        st.diagnosticDetail = in.btMacStr;
        return;
    }

    st.connected = false;
    st.activeTransport = ActiveTransport::None;
    st.duplexActive = false;
    st.transport = tr(StrId::StatusDisconnected, lang);
    st.diagnosticDetail.clear();

    if (in.mode == ModePref::Usb) {
        if (!in.adbReachable) {
            if (in.adbMissing) {
                st.detail =
                    tr(in.usbHardwarePresent ? StrId::DetailUsbDockNoAdb : StrId::DetailNoAdbPlatformTools, lang);
                st.diagnosticDetail = L"adb-missing";
            } else {
                st.detail = tr(StrId::DetailPreparingUsbBridge, lang);
                st.diagnosticDetail = L"usb-bridge-starting";
            }
        } else if (in.hasUsbDevice) {
            if (in.watchAppInstalling) {
                st.detail = tr(StrId::DetailUsbWatchInstalling, lang);
            } else if (in.watchAppMissing) {
                st.detail = tr(StrId::DetailUsbWatchDetectedMissing, lang);
            } else {
                st.detail = tr(StrId::DetailUsbWatchDetectedWaiting, lang);
            }
            st.diagnosticDetail = in.firstUsbSerial;
        } else if (!in.usbDiagState.empty()) {
            st.detail = in.usbDiagState;
        } else {
            st.detail = tr(StrId::DetailWaitingUsbDock, lang);
        }
    } else if (in.mode == ModePref::Wifi || in.mode == ModePref::WifiMic) {
        if (!in.wifiError.empty()) {
            st.detail = in.wifiError;
        } else if (!in.wifiPaired) {
            st.transport = tr(StrId::StatusWifiUnpaired, lang);
            st.detail = tr(StrId::DetailWifiUnpairedHint, lang);
            st.diagnosticDetail = L"wifi-unpaired";
        } else {
            if (!in.wifiManualIp.empty()) {
                st.detail = std::wstring(tr(in.mode == ModePref::Wifi ? StrId::DetailDirectWatchPrefix
                                                                      : StrId::DetailDirectWatchMicOnlyPrefix,
                                            lang)) +
                            in.wifiManualIp + L"...";
            } else {
                st.detail = tr(
                    in.mode == ModePref::Wifi ? StrId::DetailSearchingWifi : StrId::DetailSearchingWifiMicOnly, lang);
            }
            if (in.wifiPortFallbackActive && in.wifiUplinkPort >= 1024) {
                st.detail +=
                    std::wstring(tr(StrId::DetailDynamicPortPrefix, lang)) + std::to_wstring(in.wifiUplinkPort) + L")";
            }
        }
    } else if (in.mode == ModePref::Bluetooth) {
        st.detail = tr(StrId::DetailWaitingBtWatch, lang);
    } else {
        if (in.hasUsbDevice) {
            if (in.watchAppInstalling) {
                st.detail = tr(StrId::DetailUsbWatchInstalling, lang);
            } else if (in.watchAppMissing) {
                st.detail = tr(StrId::DetailUsbWatchDetectedMissingAuto, lang);
            } else {
                st.detail = tr(StrId::DetailUsbWatchDetectedAuto, lang);
            }
            st.diagnosticDetail = in.firstUsbSerial;
        } else if (!in.adbReachable && in.adbMissing && in.usbHardwarePresent) {
            st.detail = tr(StrId::DetailUsbDockNoAdbWifiHint, lang);
            st.diagnosticDetail = L"adb-missing";
        } else if (!in.usbDiagState.empty()) {
            st.detail = in.usbDiagState;
        } else if (!in.wifiError.empty()) {
            st.detail = in.wifiError;
        } else {
            st.detail = tr(StrId::DetailAutoListening, lang);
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

    std::wstring buttonLabel(WifiKeyConfirmAction action, uint64_t nowMs,
                             ResolvedLanguage lang = getActiveLanguage()) const {
        if (!isArmed(action, nowMs)) {
            return (action == WifiKeyConfirmAction::RotateKey) ? tr(StrId::BtnWifiRotateKey, lang)
                                                               : tr(StrId::BtnWifiUnpair, lang);
        }
        int sec = remainingSeconds(nowMs);
        std::wstring secStr = L" (" + std::to_wstring(sec) + L"s)";
        if (action == WifiKeyConfirmAction::RotateKey) {
            return std::wstring(tr(StrId::BtnWifiConfirmRotate, lang)) + secStr;
        }
        return std::wstring(tr(StrId::BtnWifiConfirmUnpair, lang)) + secStr;
    }

private:
    WifiKeyConfirmAction armedAction_ = WifiKeyConfirmAction::None;
    uint64_t expireMs_ = 0;
};

inline std::wstring formatWifiAppliedHint(const std::wstring& manualIp, uint16_t port,
                                          ResolvedLanguage lang = getActiveLanguage()) {
    if (!manualIp.empty()) {
        return std::wstring(tr(StrId::HintWifiAppliedPrefix, lang)) + manualIp + L":" + std::to_wstring(port) + L")";
    }
    if (port != UDP_UPLINK_PORT) {
        return std::wstring(tr(StrId::HintWifiAppliedPortPrefix, lang)) + std::to_wstring(port) + L")";
    }
    return tr(StrId::HintWifiAppliedSimple, lang);
}

inline std::wstring formatTrayMuteMenuLabel(bool muted, const std::wstring& activeHotkey,
                                            ResolvedLanguage lang = getActiveLanguage()) {
    std::wstring label = tr(muted ? StrId::TrayMenuUnmute : StrId::TrayMenuMute, lang);
    if (!activeHotkey.empty()) {
        label += L"\t" + activeHotkey;
    }
    return label;
}

inline std::wstring formatPlainDiagnosticError(const std::wstring& errorCode,
                                               ResolvedLanguage lang = getActiveLanguage()) {
    if (errorCode == L"WASAPI_OPEN_FAIL") {
        return tr(StrId::ErrWasapiOpenFail, lang);
    }
    if (errorCode == L"WASAPI_RENDER_ERR") {
        return tr(StrId::ErrWasapiRenderErr, lang);
    }
    if (errorCode == L"WASAPI_LOOPBACK_OPEN_FAIL") {
        return tr(StrId::ErrWasapiLoopbackOpenFail, lang);
    }
    if (errorCode == L"WASAPI_LOOPBACK_ERR") {
        return tr(StrId::ErrWasapiLoopbackErr, lang);
    }
    if (errorCode == L"UDP_BIND_FAIL") {
        return tr(StrId::ErrUdpBindFail, lang);
    }
    if (errorCode == L"UDP_SOCKET_FAIL") {
        return tr(StrId::ErrUdpSocketFail, lang);
    }
    if (errorCode == L"UDP_BIND_IP_INVALID") {
        return tr(StrId::ErrUdpBindIpInvalid, lang);
    }
    if (!errorCode.empty()) {
        return tr(StrId::ErrGenericAudioOrNet, lang);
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
                                               bool validationHintActive, ResolvedLanguage lang = getActiveLanguage()) {
    if (validationHintActive && !validationHint.empty()) {
        return {StatusFooterTone::Warning, validationHint};
    }
    if (!st.errorCode.empty()) {
        return {StatusFooterTone::Error, formatPlainDiagnosticError(st.errorCode, lang)};
    }
    if (!st.wifiError.empty()) {
        const bool hasRawCode = (st.wifiError.find(L"WSA") != std::wstring::npos) ||
                                (st.wifiError.find(L"UDP_") != std::wstring::npos) ||
                                (st.wifiError.find(L"WASAPI_") != std::wstring::npos) ||
                                (st.wifiError.find(L"HRESULT") != std::wstring::npos);
        if (hasRawCode) {
            return {StatusFooterTone::Warning, tr(StrId::FooterWifiInitFailed, lang)};
        }
        return {StatusFooterTone::Warning, st.wifiError};
    }
    if (st.localMonitorActive && st.localMonitorSuppressed) {
        return {StatusFooterTone::Warning, tr(StrId::FooterMonitorSuppressed, lang)};
    }
    if (st.outputPaused) {
        return {StatusFooterTone::Warning, tr(StrId::FooterOutputPaused, lang)};
    }
    if (!st.vbcableFound) {
        if (st.vbCableHealth.status == VbCableHealthStatus::InputDisabled) {
            return {StatusFooterTone::Warning, tr(StrId::FooterVbInputDisabled, lang)};
        }
        return {StatusFooterTone::Warning, tr(StrId::FooterNoVbCablePhysical, lang)};
    }
    switch (st.vbCableHealth.status) {
    case VbCableHealthStatus::MissingDriver:
        return {StatusFooterTone::Warning, tr(StrId::FooterVbMissingDriver, lang)};
    case VbCableHealthStatus::InputDisabled:
        return {StatusFooterTone::Warning, tr(StrId::FooterVbInputDisabled, lang)};
    case VbCableHealthStatus::InputMutedOrLowVolume:
        return {StatusFooterTone::Warning, tr(StrId::FooterVbInputMutedOrLow, lang)};
    case VbCableHealthStatus::OutputDisabledOrMissing:
        return {StatusFooterTone::Warning, tr(StrId::FooterVbOutputDisabledOrMissing, lang)};
    case VbCableHealthStatus::OutputMutedOrLowVolume:
        return {StatusFooterTone::Warning, tr(StrId::FooterVbOutputMutedOrLow, lang)};
    case VbCableHealthStatus::Healthy:
        break;
    }
    return {StatusFooterTone::Subtle, tr(StrId::FooterVirtualMicReady, lang)};
}
} // namespace nomi
