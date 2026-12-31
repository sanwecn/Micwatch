#pragma once

#include "protocol.hpp"
#include "setup_logic.hpp"
#include "win32_text_file_utils.hpp"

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
constexpr int kTabBarPadTop = 2;
constexpr int kTabBarHeight = 24;
constexpr int kTabBarPadBottom = 2;
constexpr int kFeedbackBarHeight = 28;
constexpr int kFeedbackBarGap = 6;
constexpr int kFooterButtonsTopPad = 6;
constexpr int kFooterButtonsHeight = 32;
constexpr int kFooterButtonsBottomPad = 8;
constexpr int kFooterActionBarHeight = kFooterButtonsTopPad + kFooterButtonsHeight + kFooterButtonsBottomPad;
constexpr int kMinViewportHeight = 120;
constexpr int kScrollLineStep = 28;
constexpr int kComboVisualHeight = 24;
constexpr int kSensorPanelRowHeight = 22;
constexpr int kSensorPanelRoomEqHeight = 94;
constexpr int kSensorPanelRowGap = 4;
constexpr int kSensorPanelPadV = 8;

enum class MainTab : int {
    General = 0,
    WatchLab = 1,
};

enum class LabFeedbackTone : int {
    None = 0,
    Info = 1,
    Success = 2,
    Warning = 3,
    Error = 4,
};

struct WatchLabAvailabilityInput {
    bool doorSentinelEnabled = false;
    bool hasOnlineUsbTarget = false;
    bool doorMusicBusy = false;
    bool connected = false;
    ActiveTransport activeTransport = ActiveTransport::None;
    bool muted = false;
    bool roomCalBusy = false;
    bool roomEqEnabled = false;
    bool hasNonFlatRoomEq = false;
};

struct WatchLabAvailability {
    bool doorActionEnabled = false;
    bool doorSensitivityEnabled = false;
    bool doorDryRunEnabled = false;
    bool doorMusicUploadEnabled = false;
    bool doorMusicResetEnabled = false;
    bool roomEqCalibrateEnabled = false;
    bool roomEqResetEnabled = false;
    bool testDeskAlertEnabled = false;
    StrId doorMusicDisabledReason = StrId::Count;
    StrId roomEqDisabledReason = StrId::Count;

    bool operator==(const WatchLabAvailability& other) const = default;
};

inline WatchLabAvailability computeWatchLabAvailability(const WatchLabAvailabilityInput& in) noexcept {
    WatchLabAvailability out{};
    out.doorActionEnabled = in.doorSentinelEnabled;
    out.doorSensitivityEnabled = in.doorSentinelEnabled;
    out.doorDryRunEnabled = in.doorSentinelEnabled;

    const bool canEditDoorMusic = in.hasOnlineUsbTarget && !in.doorMusicBusy;
    out.doorMusicUploadEnabled = canEditDoorMusic;
    out.doorMusicResetEnabled = canEditDoorMusic;
    if (in.doorMusicBusy) {
        out.doorMusicDisabledReason = StrId::LabHintDoorMusicBusy;
    } else if (!in.hasOnlineUsbTarget) {
        out.doorMusicDisabledReason = StrId::LabHintUsbRequired;
    }

    out.roomEqCalibrateEnabled = (in.activeTransport == ActiveTransport::Usb) && !in.muted && !in.roomCalBusy;
    if (in.roomCalBusy) {
        out.roomEqDisabledReason = StrId::RoomEqStatusCalibrating;
    } else if (in.activeTransport != ActiveTransport::Usb) {
        out.roomEqDisabledReason = StrId::RoomEqHintUsbRequired;
    } else if (in.muted) {
        out.roomEqDisabledReason = StrId::RoomEqErrWatchMuted;
    }

    out.roomEqResetEnabled = !in.roomCalBusy && (in.hasNonFlatRoomEq || in.roomEqEnabled);
    out.testDeskAlertEnabled = in.connected;
    return out;
}

inline int clampScrollOffset(int scrollY, int maxScrollY) noexcept {
    return std::clamp(scrollY, 0, std::max(0, maxScrollY));
}

inline int computeWheelScrollDelta(int wheelDelta, int lineStepPx = kScrollLineStep) noexcept {
    if (wheelDelta == 0 || lineStepPx <= 0) {
        return 0;
    }
    const int notchesTimes3 = (wheelDelta * 3) / 120;
    if (notchesTimes3 == 0) {
        return (wheelDelta > 0) ? -lineStepPx : lineStepPx;
    }
    return -notchesTimes3 * lineStepPx;
}

struct SensorPanelConfig {
    bool showLight = false;
    bool showBaro = false;
    bool showRoomEq = false;

    int activeCount() const noexcept { return (showLight ? 1 : 0) + (showBaro ? 1 : 0) + (showRoomEq ? 1 : 0); }

    bool operator==(const SensorPanelConfig& other) const = default;
};

struct UiRect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

struct LayoutWidthHints {
    int rbAutoW = 0;
    int rbUsbW = 0;
    int rbWifiW = 0;
    int rbWifiMicW = 0;
    int rbBtW = 0;
    int btnSetupSoundSettingsW = 0;
    int btnSetupVbRepairW = 0;
    int btnSetupBtSettingsW = 0;
    int chkEchoW = 0;
    int chkAutostartW = 0;
    int chkMonitorW = 0;

    bool operator==(const LayoutWidthHints& other) const = default;
};

struct ClampedWindowBounds {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

struct WindowLayout {
    MainTab activeTab = MainTab::General;
    bool showFeedbackBar = false;
    bool needsVScroll = false;
    bool showBanner = false;
    bool bannerCollapsed = false;
    bool showBannerVbCable = false;
    bool showBannerVbRepair = false;
    bool showBannerSoundSettings = false;
    bool showBannerAdb = false;
    bool showBannerWatchApp = false;
    bool showBannerBtPairing = false;
    bool showUsb = false;
    bool showBt = false;
    bool showWifi = false;
    bool showWifiPairedControls = false;
    bool showWifiUnpairedControls = false;
    bool showWifiMismatch = false;
    bool showSpeaker = false;
    bool showSpeakerMeter = false;
    bool showLoopDevice = false;
    bool showMonitorControls = false;
    bool showMonitorAccent = false;
    bool showSensorPanel = false;
    bool showTelemetry = false;
    bool showNoiseLevel = false;
    SensorPanelConfig sensorPanel{};

    int headerHeight = kHeaderHeightCompact;
    int tabBarTop = 0;
    int tabBarHeight = 0;
    int viewportTop = 0;
    int viewportHeight = 0;
    int viewportBottom = 0;
    int contentHeight = 0;
    int maxScrollY = 0;
    int footerTop = 0;
    int footerHeight = 0;
    int desiredClientHeight = 0;
    int sensorPanelTop = 0;
    int sensorPanelHeight = 0;
    int bannerTop = 0;
    int bannerHeight = 0;
    int clientWidth = kClientWidth;
    int clientHeight = 460;

    // Fixed top tab bar
    UiRect tabBarRect;
    UiRect btnTabGeneral;
    UiRect btnTabWatchLab;

    // Watch Lab tab cards & controls
    UiRect labDoorCardRect;
    UiRect chkLabDoorSentinel;
    UiRect lblLabDoorAction;
    UiRect cbLabDoorAction;
    UiRect lblLabDoorSens;
    UiRect btnLabDoorSensLow;
    UiRect btnLabDoorSensMed;
    UiRect btnLabDoorSensHigh;
    UiRect btnLabDoorUpload;
    UiRect btnLabDoorReset;
    UiRect btnLabDoorDryRun;
    UiRect lblLabDoorHint;

    UiRect labEqCardRect;
    UiRect chkLabRoomEq;
    UiRect btnLabTestAlert;

    // Hardware-driven Watch Sensor Telemetry card (hosted inside Watch Lab tab)
    UiRect sensorPanelRect;
    UiRect sensorRowLight;
    UiRect sensorRowBaro;
    UiRect sensorRowRoomEq;
    UiRect btnRoomEqCal;
    UiRect btnRoomEqCancel;
    UiRect btnRoomEqReset;

    // Setup checklist banner buttons
    UiRect btnSetupToggle;
    UiRect btnSetupRecheck;
    UiRect btnSetupVbCable;
    UiRect btnSetupVbRepair;
    UiRect btnSetupSoundSettings;
    UiRect btnSetupAdb;
    UiRect btnSetupWifi;
    UiRect btnSetupInstallApk;
    UiRect btnSetupBtSettings;

    // Mode section
    UiRect lblModeTitle;
    UiRect lblLanguage;
    UiRect cbLanguage;
    UiRect rbAuto;
    UiRect rbUsb;
    UiRect rbWifi;
    UiRect rbWifiMic;
    UiRect rbBt;

    // USB device section (USB and Auto modes)
    UiRect lblUsb;
    UiRect cbUsb;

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

    UiRect lblNoiseLevel;
    UiRect slNoiseLevel;
    UiRect lblNoiseLevelVal;

    UiRect lblMic;
    UiRect slMic;
    UiRect lblMicVal;

    UiRect lblSpk;
    UiRect slSpk;
    UiRect lblSpkVal;

    UiRect lblMonitorDev;
    UiRect cbMonitorDev;

    UiRect lblMonitorVol;
    UiRect slMonitorVol;
    UiRect lblMonitorVolVal;

    UiRect chkEcho;
    UiRect chkAutostart;
    UiRect chkMonitor;
    UiRect chkTelemetry;
    UiRect chkPresenceWake;

    UiRect lblMuteHotkey;
    UiRect hkMute;
    UiRect btnMuteHotkeyApply;
    UiRect btnMuteHotkeyClear;

    // Fixed bottom persistent feedback bar & core action buttons
    UiRect feedbackBarRect;
    UiRect btnFeedbackClose;
    UiRect btnConnect;
    UiRect btnMute;
    UiRect btnRefresh;
    UiRect btnExportDiag;
    UiRect btnTray;
};

inline bool shouldShowUsbRow(ModePref mode) {
    return mode == ModePref::Usb || mode == ModePref::Auto;
}

inline bool shouldShowBluetoothRow(ModePref mode) {
    return mode == ModePref::Bluetooth;
}

inline bool shouldShowWifiControls(ModePref mode) {
    return mode == ModePref::Wifi || mode == ModePref::WifiMic || mode == ModePref::Auto;
}

inline bool shouldShowSpeakerControls(ModePref mode, bool duplexActive) {
    return mode == ModePref::Wifi || (mode == ModePref::Auto && duplexActive);
}

inline bool shouldShowLoopDeviceRow(ModePref mode, bool duplexActive) {
    return shouldShowSpeakerControls(mode, duplexActive);
}

inline const wchar_t* loopDeviceLabel(bool showSpeaker, ResolvedLanguage lang = getActiveLanguage()) {
    return showSpeaker ? tr(StrId::LblLoopbackSource, lang) : tr(StrId::LblMonitorOutput, lang);
}

inline bool shouldShowNoiseLevelSlider(NoiseSuppressionMode mode) {
    return mode != NoiseSuppressionMode::Off;
}

inline const wchar_t* noiseLevelLabel(NoiseSuppressionMode mode, ResolvedLanguage lang = getActiveLanguage()) {
    return (mode == NoiseSuppressionMode::LegacyGate) ? tr(StrId::LblGateThreshold, lang)
                                                      : tr(StrId::LblNoiseStrength, lang);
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

inline WindowLayout
computeWindowLayout(ModePref mode, bool duplexActive, const SetupBannerState& banner = SetupBannerState{},
                    bool localMonitorEnabled = false, bool wifiPaired = true, bool showWifiMismatch = false,
                    const SensorPanelConfig& sensorPanel = SensorPanelConfig{}, bool showTelemetry = false,
                    const LayoutWidthHints& widthHints = LayoutWidthHints{},
                    NoiseSuppressionMode noiseSuppression = NoiseSuppressionMode::Off,
                    MainTab activeTab = MainTab::General, int maxClientHeight = 0, bool showFeedbackBar = false) {
    WindowLayout lo;
    lo.activeTab = activeTab;
    lo.showFeedbackBar = showFeedbackBar;
    lo.showSpeaker = shouldShowSpeakerControls(mode, duplexActive);
    lo.showSpeakerMeter = lo.showSpeaker;
    lo.headerHeight = lo.showSpeakerMeter ? kHeaderHeightDuplex : kHeaderHeightCompact;
    lo.clientWidth = kClientWidth;

    // Fixed top tab bar directly below status header
    lo.tabBarTop = lo.headerHeight + kTabBarPadTop;
    lo.tabBarHeight = kTabBarHeight;
    lo.tabBarRect = {14, lo.tabBarTop, kClientWidth - 28, kTabBarHeight};
    const int tabInnerW = (lo.tabBarRect.w - 6) / 2;
    lo.btnTabGeneral = {lo.tabBarRect.x + 2, lo.tabBarRect.y + 2, tabInnerW, kTabBarHeight - 4};
    lo.btnTabWatchLab = {lo.btnTabGeneral.x + tabInnerW + 2, lo.tabBarRect.y + 2, lo.tabBarRect.w - 4 - tabInnerW - 2,
                         kTabBarHeight - 4};
    lo.viewportTop = lo.tabBarTop + lo.tabBarHeight + kTabBarPadBottom;

    if (activeTab == MainTab::General) {
        lo.showTelemetry = showTelemetry;
        lo.showNoiseLevel = shouldShowNoiseLevelSlider(noiseSuppression);
        lo.showBanner = banner.visible;
        lo.bannerCollapsed = banner.visible && banner.collapsed;
        lo.showBannerVbCable = banner.visible && !banner.collapsed && banner.needVbCable;
        lo.showBannerVbRepair = banner.visible && !banner.collapsed && banner.needVbRepair;
        lo.showBannerSoundSettings = banner.visible && !banner.collapsed && banner.needSoundSettings;
        lo.showBannerAdb = banner.visible && !banner.collapsed && banner.needAdb;
        lo.showBannerWatchApp = banner.visible && !banner.collapsed && banner.needWatchApp;
        lo.showBannerBtPairing = banner.visible && !banner.collapsed && banner.needBtPairing;
        lo.showUsb = shouldShowUsbRow(mode);
        lo.showBt = shouldShowBluetoothRow(mode);
        lo.showWifi = shouldShowWifiControls(mode);
        lo.showWifiPairedControls = lo.showWifi && wifiPaired;
        lo.showWifiUnpairedControls = lo.showWifi && !wifiPaired;
        lo.showWifiMismatch = lo.showWifiPairedControls && showWifiMismatch;
        lo.showLoopDevice = shouldShowLoopDeviceRow(mode, duplexActive);
        lo.showMonitorControls = localMonitorEnabled;
        lo.showMonitorAccent = lo.showMonitorControls;
        lo.showSensorPanel = false;
        lo.sensorPanel = SensorPanelConfig{};

        int y = lo.viewportTop + 6;

        // Inline setup banner at top of General tab viewport
        if (lo.showBanner) {
            lo.bannerTop = lo.viewportTop + 2;
            lo.bannerHeight = banner.bannerHeight;
            lo.btnSetupToggle = {318, lo.bannerTop + 5, 66, 24};
            lo.btnSetupRecheck = {390, lo.bannerTop + 5, 74, 24};

            int rowY = lo.bannerTop + kSetupBannerHeaderHeight;
            if (lo.showBannerVbCable) {
                lo.btnSetupVbCable = {354, rowY + 10, 110, 26};
                rowY += kSetupBannerRowHeight;
            } else if (lo.showBannerVbRepair || lo.showBannerSoundSettings) {
                constexpr int kBannerBtnRight = 464;
                constexpr int kBannerBtnGap = 6;
                if (lo.showBannerVbRepair && lo.showBannerSoundSettings) {
                    const int soundW = std::clamp(std::max(88, widthHints.btnSetupSoundSettingsW), 88, 148);
                    const int repairW = std::clamp(std::max(74, widthHints.btnSetupVbRepairW), 74, 120);
                    lo.btnSetupSoundSettings = {kBannerBtnRight - soundW, rowY + 10, soundW, 26};
                    lo.btnSetupVbRepair = {lo.btnSetupSoundSettings.x - kBannerBtnGap - repairW, rowY + 10, repairW,
                                           26};
                } else if (lo.showBannerVbRepair) {
                    const int repairW = std::clamp(std::max(110, widthHints.btnSetupVbRepairW), 110, 160);
                    lo.btnSetupVbRepair = {kBannerBtnRight - repairW, rowY + 10, repairW, 26};
                } else {
                    const int soundW = std::clamp(std::max(110, widthHints.btnSetupSoundSettingsW), 110, 160);
                    lo.btnSetupSoundSettings = {kBannerBtnRight - soundW, rowY + 10, soundW, 26};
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
                rowY += kSetupBannerRowHeight;
            }
            if (lo.showBannerBtPairing) {
                constexpr int kBannerBtnRight = 464;
                const int btW = std::clamp(std::max(110, widthHints.btnSetupBtSettingsW), 110, 160);
                lo.btnSetupBtSettings = {kBannerBtnRight - btW, rowY + 10, btW, 26};
                rowY += kSetupBannerRowHeight;
            }

            y = lo.bannerTop + lo.bannerHeight + 6;
        }

        // Connection mode section + compact language selector
        lo.lblModeTitle = {18, y + 3, 226, 20};
        lo.lblLanguage = {250, y + 3, 72, 20};
        lo.cbLanguage = {326, y, 140, 120};
        y += 28;
        {
            constexpr int kRadioLeft = 16;
            constexpr int kRadioRight = kClientWidth - 16;
            constexpr int kRadioGap = 2;
            constexpr int kRadioH = 22;
            constexpr int kRadioRowStep = 26;
            constexpr int kMaxRadioW = kRadioRight - kRadioLeft;

            const int wAuto = (widthHints.rbAutoW > 0) ? std::clamp(widthHints.rbAutoW, 48, kMaxRadioW) : 56;
            const int wUsb = (widthHints.rbUsbW > 0) ? std::clamp(widthHints.rbUsbW, 48, kMaxRadioW) : 86;
            const int wWifi = (widthHints.rbWifiW > 0) ? std::clamp(widthHints.rbWifiW, 48, kMaxRadioW) : 114;
            const int wWifiMic = (widthHints.rbWifiMicW > 0) ? std::clamp(widthHints.rbWifiMicW, 48, kMaxRadioW) : 96;
            const int wBt = (widthHints.rbBtW > 0) ? std::clamp(widthHints.rbBtW, 48, kMaxRadioW) : 94;

            UiRect* const radios[5] = {&lo.rbAuto, &lo.rbUsb, &lo.rbWifi, &lo.rbWifiMic, &lo.rbBt};
            const int widths[5] = {wAuto, wUsb, wWifi, wWifiMic, wBt};
            int curX = kRadioLeft;
            for (int i = 0; i < 5; ++i) {
                if (curX > kRadioLeft && (curX + widths[i]) > kRadioRight) {
                    curX = kRadioLeft;
                    y += kRadioRowStep;
                }
                *radios[i] = {curX, y, widths[i], kRadioH};
                curX += widths[i] + kRadioGap;
            }
        }
        y += 28;

        // USB device row (USB / Auto)
        if (lo.showUsb) {
            lo.lblUsb = {18, y + 4, 96, 20};
            lo.cbUsb = {118, y, 348, 200};
            y += 30;
        }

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
            y += 30;

            lo.lblWifiBind = {18, y + 4, 96, 20};
            lo.cbWifiBind = {118, y, 348, 200};
            y += 30;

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
            y += 30;

            if (lo.showWifiMismatch) {
                lo.wifiMismatchStrip = {18, y, 448, 30};
                lo.btnWifiMismatchUsb = {360, y + 3, 100, 24};
                y += 38;
            }
        }

        // Audio settings section
        lo.lblAudioTitle = {18, y, 440, 20};
        y += 24;

        lo.lblOut = {18, y + 4, 96, 20};
        lo.cbOut = {118, y, 348, 240};
        y += 30;

        if (lo.showLoopDevice) {
            lo.lblLoop = {18, y + 4, 96, 20};
            lo.cbLoop = {118, y, 348, 240};
            y += 34;
        }

        lo.lblBufferPreset = {18, y + 4, 96, 20};
        lo.cbBufferPreset = {118, y, 348, 160};
        y += 30;

        lo.lblNoiseSupp = {18, y + 4, 96, 20};
        lo.cbNoiseSupp = {118, y, 348, 160};
        y += 30;

        if (lo.showNoiseLevel) {
            lo.lblNoiseLevel = {18, y + 4, 96, 20};
            lo.slNoiseLevel = {118, y, 285, 26};
            lo.lblNoiseLevelVal = {410, y + 4, 56, 20};
            y += 30;
        }

        lo.lblMic = {18, y + 4, 96, 20};
        lo.slMic = {118, y, 285, 26};
        lo.lblMicVal = {410, y + 4, 56, 20};
        y += 30;

        if (lo.showSpeaker) {
            lo.lblSpk = {18, y + 4, 96, 20};
            lo.slSpk = {118, y, 285, 26};
            lo.lblSpkVal = {410, y + 4, 56, 20};
            y += 30;
        }

        if (lo.showMonitorControls) {
            lo.lblMonitorDev = {18, y + 4, 96, 20};
            lo.cbMonitorDev = {118, y, 348, 240};
            y += 30;

            lo.lblMonitorVol = {18, y + 4, 96, 20};
            lo.slMonitorVol = {118, y, 285, 26};
            lo.lblMonitorVolVal = {410, y + 4, 56, 20};
            y += 30;
        }

        y += 2;

        {
            constexpr int kChkLeft = 18;
            constexpr int kChkRight = kClientWidth - 14;
            constexpr int kChkAvailW = kChkRight - kChkLeft;
            constexpr int kChkGap3 = 4;
            constexpr int kChkGap2 = 8;
            constexpr int kChkH = 22;
            constexpr int kChkRowStep = 26;

            if (lo.showSpeaker) {
                const int wEcho = (widthHints.chkEchoW > 0) ? std::clamp(widthHints.chkEchoW, 80, kChkAvailW) : 150;
                const int wAuto =
                    (widthHints.chkAutostartW > 0) ? std::clamp(widthHints.chkAutostartW, 80, kChkAvailW) : 146;
                const int wMon =
                    (widthHints.chkMonitorW > 0) ? std::clamp(widthHints.chkMonitorW, 80, kChkAvailW) : 152;

                if ((kChkLeft + wEcho + kChkGap3 + wAuto + kChkGap3 + wMon) <= kChkRight) {
                    lo.chkEcho = {kChkLeft, y, wEcho, kChkH};
                    lo.chkAutostart = {lo.chkEcho.x + lo.chkEcho.w + kChkGap3, y, wAuto, kChkH};
                    lo.chkMonitor = {lo.chkAutostart.x + lo.chkAutostart.w + kChkGap3, y, wMon, kChkH};
                    y += kChkRowStep;
                } else {
                    const int col2DefaultX = 244;
                    if ((kChkLeft + wEcho + kChkGap2) <= col2DefaultX && (col2DefaultX + wAuto) <= kChkRight) {
                        lo.chkEcho = {kChkLeft, y, col2DefaultX - kChkLeft - kChkGap2, kChkH};
                        lo.chkAutostart = {col2DefaultX, y, kChkRight - col2DefaultX, kChkH};
                    } else {
                        const int clampedEchoW =
                            std::min(wEcho, kChkAvailW - kChkGap2 - std::min(wAuto, kChkAvailW / 2));
                        const int col2X = kChkLeft + clampedEchoW + kChkGap2;
                        lo.chkEcho = {kChkLeft, y, clampedEchoW, kChkH};
                        lo.chkAutostart = {col2X, y, std::max(1, kChkRight - col2X), kChkH};
                    }
                    y += kChkRowStep;
                    lo.chkMonitor = {kChkLeft, y, std::min(std::max(wMon, 214), kChkAvailW), kChkH};
                    y += kChkRowStep;
                }
            } else {
                const bool useDefaults = (widthHints.chkAutostartW <= 0 && widthHints.chkMonitorW <= 0);
                if (useDefaults) {
                    lo.chkAutostart = {18, y, 152, kChkH};
                    lo.chkMonitor = {188, y, 210, kChkH};
                    y += kChkRowStep;
                } else {
                    const int wAuto =
                        (widthHints.chkAutostartW > 0) ? std::clamp(widthHints.chkAutostartW, 80, kChkAvailW) : 152;
                    const int wMon =
                        (widthHints.chkMonitorW > 0) ? std::clamp(widthHints.chkMonitorW, 80, kChkAvailW) : 210;
                    if ((kChkLeft + wAuto + kChkGap2 + wMon) <= kChkRight) {
                        const int monX = ((std::max(188, kChkLeft + wAuto + 12) + wMon) <= kChkRight)
                                             ? std::max(188, kChkLeft + wAuto + 12)
                                             : (kChkLeft + wAuto + kChkGap2);
                        lo.chkAutostart = {kChkLeft, y, wAuto, kChkH};
                        lo.chkMonitor = {monX, y, std::min(wMon, kChkRight - monX), kChkH};
                        y += kChkRowStep;
                    } else {
                        lo.chkAutostart = {kChkLeft, y, std::min(wAuto, kChkAvailW), kChkH};
                        y += kChkRowStep;
                        lo.chkMonitor = {kChkLeft, y, std::min(wMon, kChkAvailW), kChkH};
                        y += kChkRowStep;
                    }
                }
            }
        }

        if (lo.showTelemetry) {
            lo.chkPresenceWake = {18, y, 214, 22};
            lo.chkTelemetry = {244, y, 222, 22};
        } else {
            lo.chkPresenceWake = {18, y, 448, 22};
            lo.chkTelemetry = {};
        }
        y += 26;

        lo.lblMuteHotkey = {18, y + 2, 96, 20};
        lo.hkMute = {118, y, 186, 24};
        lo.btnMuteHotkeyApply = {312, y, 74, 24};
        lo.btnMuteHotkeyClear = {392, y, 74, 24};
        y += 28;

        lo.contentHeight = y - lo.viewportTop;
    } else {
        // Watch Lab tab: Card 1 (Door Sentinel) + Card 2 (Room EQ, Sensor Telemetry & Desk Alert Test)
        constexpr int kCardX = 14;
        constexpr int kCardW = kClientWidth - 28;
        constexpr int kInnerX = kCardX + 12;
        constexpr int kInnerW = kCardW - 24;

        int y = lo.viewportTop + 6;

        // Card 1: Door Sentinel (top 30px reserved for card title)
        int cy = y + 30;
        lo.chkLabDoorSentinel = {kInnerX, cy, kInnerW, 22};
        cy += 28;

        lo.lblLabDoorAction = {kInnerX, cy + 4, 96, 20};
        lo.cbLabDoorAction = {kInnerX + 100, cy, kInnerW - 100, 160};
        cy += 30;

        lo.lblLabDoorSens = {kInnerX, cy + 3, 96, 20};
        {
            const int segX = kInnerX + 100;
            const int segTotalW = kInnerW - 100;
            const int segGap = 4;
            const int segW = (segTotalW - segGap * 2) / 3;
            lo.btnLabDoorSensLow = {segX, cy, segW, 24};
            lo.btnLabDoorSensMed = {segX + segW + segGap, cy, segW, 24};
            lo.btnLabDoorSensHigh = {segX + (segW + segGap) * 2, cy, segTotalW - (segW + segGap) * 2, 24};
        }
        cy += 30;

        {
            const int btnGap = 6;
            const int btnW = (kInnerW - btnGap * 2) / 3;
            lo.btnLabDoorUpload = {kInnerX, cy, btnW, 26};
            lo.btnLabDoorReset = {kInnerX + btnW + btnGap, cy, btnW, 26};
            lo.btnLabDoorDryRun = {kInnerX + (btnW + btnGap) * 2, cy, kInnerW - (btnW + btnGap) * 2, 26};
        }
        cy += 30;

        lo.lblLabDoorHint = {kInnerX, cy, kInnerW, 18};
        cy += 22;

        lo.labDoorCardRect = {kCardX, y, kCardW, cy - y + 4};
        y = lo.labDoorCardRect.y + lo.labDoorCardRect.h + 8;

        // Card 2: Room EQ & Alerts (top 30px reserved for card title; includes live Sensor Telemetry & Room EQ curve)
        int ey = y + 30;
        lo.chkLabRoomEq = {kInnerX, ey, kInnerW, 22};
        ey += 28;

        SensorPanelConfig effectiveSensor = sensorPanel;
        effectiveSensor.showRoomEq = true;
        lo.sensorPanel = effectiveSensor;
        const int sensorRows = effectiveSensor.activeCount();
        lo.showSensorPanel = true;
        lo.sensorPanelTop = ey;
        int totalRowsH = kSensorPanelRoomEqHeight;
        if (effectiveSensor.showLight) totalRowsH += kSensorPanelRowHeight;
        if (effectiveSensor.showBaro) totalRowsH += kSensorPanelRowHeight;
        lo.sensorPanelHeight = kSensorPanelPadV * 2 + totalRowsH + (sensorRows - 1) * kSensorPanelRowGap;
        lo.sensorPanelRect = {kInnerX, lo.sensorPanelTop, kInnerW, lo.sensorPanelHeight};
        int rowY = lo.sensorPanelTop + kSensorPanelPadV;
        auto allocRow = [&](bool enabled, int rowHeight, UiRect& dst) {
            if (!enabled) return;
            dst = {kInnerX + 8, rowY, kInnerW - 16, rowHeight};
            rowY += rowHeight + kSensorPanelRowGap;
        };
        allocRow(effectiveSensor.showLight, kSensorPanelRowHeight, lo.sensorRowLight);
        allocRow(effectiveSensor.showBaro, kSensorPanelRowHeight, lo.sensorRowBaro);
        allocRow(true, kSensorPanelRoomEqHeight, lo.sensorRowRoomEq);
        {
            const int eqRight = lo.sensorRowRoomEq.x + lo.sensorRowRoomEq.w - 8;
            lo.btnRoomEqCal = {eqRight - 74, lo.sensorRowRoomEq.y + 8, 74, 24};
            lo.btnRoomEqCancel = lo.btnRoomEqCal;
            lo.btnRoomEqReset = {eqRight - 78, lo.sensorRowRoomEq.y + lo.sensorRowRoomEq.h - 32, 78, 24};
        }
        ey = lo.sensorPanelTop + lo.sensorPanelHeight + 8;

        lo.btnLabTestAlert = {kInnerX, ey, kInnerW, 26};
        ey += 26 + 10;

        lo.labEqCardRect = {kCardX, y, kCardW, ey - y};
        y = lo.labEqCardRect.y + lo.labEqCardRect.h + 8;

        lo.contentHeight = y - lo.viewportTop;
    }

    // Fixed bottom footer (optional persistent feedback bar + 5 core action buttons)
    lo.footerHeight = kFooterActionBarHeight + (showFeedbackBar ? (kFeedbackBarHeight + kFeedbackBarGap) : 0);
    lo.desiredClientHeight = lo.viewportTop + lo.contentHeight + lo.footerHeight;
    if (maxClientHeight > 0) {
        const int minClientH = lo.viewportTop + kMinViewportHeight + lo.footerHeight;
        lo.clientHeight = std::min(lo.desiredClientHeight, std::max(minClientH, maxClientHeight));
    } else {
        lo.clientHeight = lo.desiredClientHeight;
    }
    lo.viewportHeight = std::max(kMinViewportHeight, lo.clientHeight - lo.viewportTop - lo.footerHeight);
    lo.viewportBottom = lo.viewportTop + lo.viewportHeight;
    lo.maxScrollY = std::max(0, lo.contentHeight - lo.viewportHeight);
    lo.needsVScroll = (lo.maxScrollY > 0);
    lo.footerTop = lo.viewportBottom;

    int fy = lo.footerTop + kFooterButtonsTopPad;
    if (lo.showFeedbackBar) {
        lo.feedbackBarRect = {14, fy, kClientWidth - 28, kFeedbackBarHeight};
        lo.btnFeedbackClose = {lo.feedbackBarRect.x + lo.feedbackBarRect.w - 24, fy + 4, 20, 20};
        fy += kFeedbackBarHeight + kFeedbackBarGap;
    }

    lo.btnConnect = {18, fy, 84, kFooterButtonsHeight};
    lo.btnMute = {110, fy, 84, kFooterButtonsHeight};
    lo.btnRefresh = {202, fy, 84, kFooterButtonsHeight};
    lo.btnExportDiag = {294, fy, 84, kFooterButtonsHeight};
    lo.btnTray = {386, fy, 84, kFooterButtonsHeight};

    return lo;
}

inline bool shouldDefaultBannerCollapsed(ModePref mode, bool duplexActive, const SetupBannerState& banner,
                                         int maxClientHeight, bool localMonitorEnabled = false, bool wifiPaired = true,
                                         bool showWifiMismatch = false,
                                         const SensorPanelConfig& sensorPanel = SensorPanelConfig{},
                                         bool showTelemetry = false,
                                         const LayoutWidthHints& widthHints = LayoutWidthHints{},
                                         NoiseSuppressionMode noiseSuppression = NoiseSuppressionMode::Off,
                                         bool showFeedbackBar = false) {
    if (!banner.visible || maxClientHeight <= 0) {
        return false;
    }
    const SetupBannerState expanded = computeSetupBannerState(
        mode, !banner.needVbCable && banner.vbCableHealth != VbCableHealthStatus::InputDisabled, banner.needAdb,
        /*collapsed=*/false, banner.vbCableHealth, banner.needWatchApp, banner.needDefaultMicHint,
        banner.needBtPairing);
    const WindowLayout expandedLayout = computeWindowLayout(
        mode, duplexActive, expanded, localMonitorEnabled, wifiPaired, showWifiMismatch, sensorPanel, showTelemetry,
        widthHints, noiseSuppression, MainTab::General, 0, showFeedbackBar);
    return expandedLayout.desiredClientHeight > maxClientHeight;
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

inline std::wstring formatUsbDeviceLabel(const UsbDeviceInfo& dev, ResolvedLanguage lang = getActiveLanguage()) {
    const std::wstring wSerial = utf8ToWide(dev.serial);
    const std::wstring wModel = utf8ToWide(dev.model);
    std::wstring label;
    if (!wModel.empty()) {
        label = wModel + L"  [" + wSerial + L"]";
    } else {
        label = wSerial;
    }
    if (dev.isWatch) {
        label += L" · ";
        label += tr(StrId::UsbDeviceWatchTag, lang);
    }
    return label;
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
    if (st.connected || st.paused || !st.wifiPaired || pendingPairingCodeDisplay.empty()) {
        return;
    }
    if ((mode == ModePref::Wifi || mode == ModePref::WifiMic || mode == ModePref::Auto) && st.wifiError.empty()) {
        st.transport = tr(StrId::StatusWaitingPairing, lang);
        st.detail = std::wstring(tr(StrId::DetailWaitingPairingCodePrefix, lang)) + pendingPairingCodeDisplay;
    }
}

struct StatusCopyInput {
    bool paused = false;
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
    bool hasPairedBtDevice = true;
    std::wstring btMacStr;
};

inline void populatePlainStatusCopy(const StatusCopyInput& in, EngineStatus& st,
                                    ResolvedLanguage lang = getActiveLanguage()) {
    if (in.paused) {
        st.connected = false;
        st.paused = true;
        st.activeTransport = ActiveTransport::None;
        st.duplexActive = false;
        st.transport = tr(StrId::StatusPaused, lang);
        st.detail = tr(StrId::DetailPaused, lang);
        st.diagnosticDetail = L"paused";
        return;
    }
    st.paused = false;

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
        if (!in.hasPairedBtDevice) {
            st.detail = tr(StrId::DetailBtNoDevices, lang);
            st.diagnosticDetail = L"bt-list-empty";
        } else {
            st.detail = tr(StrId::DetailWaitingBtWatch, lang);
        }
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
        if (st.vbCableHealth.needsDefaultCaptureHint()) {
            return {StatusFooterTone::Subtle, tr(StrId::FooterVbNotDefaultMic, lang)};
        }
        break;
    }
    return {StatusFooterTone::Subtle, tr(StrId::FooterVirtualMicReady, lang)};
}
} // namespace nomi
