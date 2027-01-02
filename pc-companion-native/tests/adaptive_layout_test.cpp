// Unit tests for adaptive mode-scoped layout (including Wi-Fi settings, buffer preset,
// local monitor, export diagnostics, and setup banner), Bluetooth friendly labels, and plain status copy.

#include "../src/protocol.hpp"
#include "../src/ui_layout.hpp"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

namespace {

struct NamedRect {
    const char* name;
    nomi::UiRect rect;
};

bool rectsOverlap(const nomi::UiRect& a, const nomi::UiRect& b) {
    return a.x < (b.x + b.w) && (a.x + a.w) > b.x && a.y < (b.y + b.h) && (a.y + a.h) > b.y;
}

bool containsSubstring(const std::wstring& hay, const std::wstring& needle) {
    return hay.find(needle) != std::wstring::npos;
}

void assertNoForbiddenJargon(const std::wstring& text) {
    const std::vector<std::wstring> forbidden = {
        L"WASAPI",    L"Native C++20",      L"5037",       L"SPP", L"WinUSB", L"0 adb.exe", L"ADB",
        L"127.0.0.1", L"AA:BB:CC:DD:EE:FF", L"WATCH123456"};
    for (const auto& token : forbidden) {
        assert(!containsSubstring(text, token));
    }
}

void verifyLayoutGeometry(nomi::ModePref mode, bool duplexActive,
                          const nomi::SetupBannerState& banner = nomi::SetupBannerState{},
                          bool localMonitorEnabled = false, bool wifiPaired = true, bool showWifiMismatch = false,
                          bool showTelemetry = false,
                          const nomi::LayoutWidthHints& widthHints = nomi::LayoutWidthHints{},
                          nomi::NoiseSuppressionMode noiseSuppression = nomi::NoiseSuppressionMode::Off) {
    const nomi::WindowLayout lo =
        nomi::computeWindowLayout(mode, duplexActive, banner, localMonitorEnabled, wifiPaired, showWifiMismatch,
                                  nomi::SensorPanelConfig{}, showTelemetry, widthHints, noiseSuppression);
    assert(lo.clientWidth == nomi::kClientWidth);
    assert(lo.clientHeight > lo.headerHeight);
    assert(lo.showTelemetry == showTelemetry);
    assert(lo.showNoiseLevel == (noiseSuppression != nomi::NoiseSuppressionMode::Off));

    auto visualCombo = [](const nomi::UiRect& r) { return nomi::UiRect{r.x, r.y, r.w, nomi::kComboVisualHeight}; };

    std::vector<NamedRect> visible = {
        {"lblModeTitle", lo.lblModeTitle},
        {"lblLanguage", lo.lblLanguage},
        {"cbLanguage", visualCombo(lo.cbLanguage)},
        {"rbAuto", lo.rbAuto},
        {"rbUsb", lo.rbUsb},
        {"rbWifi", lo.rbWifi},
        {"rbWifiMic", lo.rbWifiMic},
        {"rbBt", lo.rbBt},
        {"lblAudioTitle", lo.lblAudioTitle},
        {"lblOut", lo.lblOut},
        {"cbOut", visualCombo(lo.cbOut)},
        {"lblBufferPreset", lo.lblBufferPreset},
        {"cbBufferPreset", visualCombo(lo.cbBufferPreset)},
        {"lblNoiseSupp", lo.lblNoiseSupp},
        {"cbNoiseSupp", visualCombo(lo.cbNoiseSupp)},
        {"lblMic", lo.lblMic},
        {"slMic", lo.slMic},
        {"lblMicVal", lo.lblMicVal},
        {"chkAutostart", lo.chkAutostart},
        {"chkMonitor", lo.chkMonitor},
        {"chkPresenceWake", lo.chkPresenceWake},
        {"lblMuteHotkey", lo.lblMuteHotkey},
        {"hkMute", lo.hkMute},
        {"btnMuteHotkeyApply", lo.btnMuteHotkeyApply},
        {"btnMuteHotkeyClear", lo.btnMuteHotkeyClear},
        {"btnConnect", lo.btnConnect},
        {"btnMute", lo.btnMute},
        {"btnRefresh", lo.btnRefresh},
        {"btnExportDiag", lo.btnExportDiag},
        {"btnTray", lo.btnTray},
    };
    if (lo.showTelemetry) {
        visible.push_back({"chkTelemetry", lo.chkTelemetry});
        assert(lo.chkPresenceWake.w == 214);
        assert(lo.chkTelemetry.w == 222 && lo.chkTelemetry.h == 22);
    } else {
        assert(lo.chkPresenceWake.x == 18 && lo.chkPresenceWake.w == 448 && lo.chkPresenceWake.h == 22);
        assert(lo.chkTelemetry.w == 0 && lo.chkTelemetry.h == 0);
    }
    assert(lo.hkMute.y >= lo.chkMonitor.y + lo.chkMonitor.h);
    assert(lo.hkMute.y + lo.hkMute.h <= lo.btnConnect.y);
    assert(lo.btnConnect.y == lo.btnMute.y && lo.btnMute.y == lo.btnRefresh.y &&
           lo.btnRefresh.y == lo.btnExportDiag.y && lo.btnExportDiag.y == lo.btnTray.y);
    assert(lo.btnConnect.x + lo.btnConnect.w < lo.btnMute.x);
    assert(lo.btnMute.x + lo.btnMute.w < lo.btnRefresh.x);
    assert(lo.btnRefresh.x + lo.btnRefresh.w < lo.btnExportDiag.x);
    assert(lo.btnExportDiag.x + lo.btnExportDiag.w < lo.btnTray.x);

    if (lo.showBanner) {
        visible.push_back({"btnSetupToggle", lo.btnSetupToggle});
        visible.push_back({"btnSetupRecheck", lo.btnSetupRecheck});
    }
    if (lo.showBannerVbCable) {
        visible.push_back({"btnSetupVbCable", lo.btnSetupVbCable});
    }
    if (lo.showBannerVbRepair) {
        visible.push_back({"btnSetupVbRepair", lo.btnSetupVbRepair});
    }
    if (lo.showBannerSoundSettings) {
        visible.push_back({"btnSetupSoundSettings", lo.btnSetupSoundSettings});
    }
    if (lo.showBannerUseVbCable) {
        visible.push_back({"btnSetupUseVbCable", lo.btnSetupUseVbCable});
    }
    if (lo.showBannerDismissDefaultMic) {
        visible.push_back({"btnSetupDismissDefaultMic", lo.btnSetupDismissDefaultMic});
    }
    if (lo.showBannerAdb) {
        visible.push_back({"btnSetupAdb", lo.btnSetupAdb});
        visible.push_back({"btnSetupWifi", lo.btnSetupWifi});
    }
    if (lo.showBannerWatchApp) {
        visible.push_back({"btnSetupInstallApk", lo.btnSetupInstallApk});
    }
    if (lo.showBannerBtPairing) {
        visible.push_back({"btnSetupBtSettings", lo.btnSetupBtSettings});
    }
    if (lo.showUsb) {
        visible.push_back({"lblUsb", lo.lblUsb});
        visible.push_back({"cbUsb", visualCombo(lo.cbUsb)});
    }
    if (lo.showBt) {
        visible.push_back({"lblBt", lo.lblBt});
        visible.push_back({"cbBt", visualCombo(lo.cbBt)});
    }
    if (lo.showWifi) {
        visible.push_back({"lblWifiIp", lo.lblWifiIp});
        visible.push_back({"edWifiIp", lo.edWifiIp});
        visible.push_back({"lblWifiPort", lo.lblWifiPort});
        visible.push_back({"edWifiPort", lo.edWifiPort});
        visible.push_back({"btnWifiApply", lo.btnWifiApply});
        visible.push_back({"lblWifiBind", lo.lblWifiBind});
        visible.push_back({"cbWifiBind", visualCombo(lo.cbWifiBind)});
        visible.push_back({"lblWifiPair", lo.lblWifiPair});
        if (lo.showWifiPairedControls) {
            visible.push_back({"lblWifiPairStatus", lo.lblWifiPairStatus});
            visible.push_back({"btnWifiRotateKey", lo.btnWifiRotateKey});
            visible.push_back({"btnWifiUnpair", lo.btnWifiUnpair});
        }
        if (lo.showWifiUnpairedControls) {
            visible.push_back({"edWifiPairCode", lo.edWifiPairCode});
            visible.push_back({"btnWifiPairRefresh", lo.btnWifiPairRefresh});
            visible.push_back({"btnWifiPairConfirm", lo.btnWifiPairConfirm});
        }
    }
    if (lo.showWifiMismatch) {
        visible.push_back({"btnWifiMismatchUsb", lo.btnWifiMismatchUsb});
        assert(lo.wifiMismatchStrip.w > 0 && lo.wifiMismatchStrip.h > 0);
        assert(lo.wifiMismatchStrip.y >= lo.btnWifiRotateKey.y + lo.btnWifiRotateKey.h);
        assert(lo.wifiMismatchStrip.y + lo.wifiMismatchStrip.h <= lo.lblAudioTitle.y);
    }
    if (lo.showLoopDevice) {
        visible.push_back({"lblLoop", lo.lblLoop});
        visible.push_back({"cbLoop", visualCombo(lo.cbLoop)});
    }
    if (lo.showNoiseLevel) {
        visible.push_back({"lblNoiseLevel", lo.lblNoiseLevel});
        visible.push_back({"slNoiseLevel", lo.slNoiseLevel});
        visible.push_back({"lblNoiseLevelVal", lo.lblNoiseLevelVal});
    }
    if (lo.showSpeaker) {
        visible.push_back({"lblSpk", lo.lblSpk});
        visible.push_back({"slSpk", lo.slSpk});
        visible.push_back({"lblSpkVal", lo.lblSpkVal});
        visible.push_back({"chkEcho", lo.chkEcho});
    }
    if (lo.showMonitorControls) {
        visible.push_back({"lblMonitorDev", lo.lblMonitorDev});
        visible.push_back({"cbMonitorDev", visualCombo(lo.cbMonitorDev)});
        visible.push_back({"lblMonitorVol", lo.lblMonitorVol});
        visible.push_back({"slMonitorVol", lo.slMonitorVol});
        visible.push_back({"lblMonitorVolVal", lo.lblMonitorVolVal});
    }

    for (const auto& item : visible) {
        assert(item.rect.w > 0 && item.rect.h > 0);
        assert(item.rect.x >= 0 && (item.rect.x + item.rect.w) <= lo.clientWidth);
        assert(item.rect.y >= lo.headerHeight && (item.rect.y + item.rect.h) <= lo.clientHeight);
    }

    for (size_t i = 0; i < visible.size(); ++i) {
        for (size_t j = i + 1; j < visible.size(); ++j) {
            if (rectsOverlap(visible[i].rect, visible[j].rect)) {
                std::fprintf(stderr, "OVERLAP in mode=%d duplex=%d banner=%d between %s and %s\n",
                             static_cast<int>(mode), duplexActive ? 1 : 0, banner.missingCount, visible[i].name,
                             visible[j].name);
                assert(false);
            }
        }
    }
}

void testUsbRowVisibilityAndDeviceLabels() {
    assert(nomi::shouldShowUsbRow(nomi::ModePref::Auto));
    assert(nomi::shouldShowUsbRow(nomi::ModePref::Usb));
    assert(!nomi::shouldShowUsbRow(nomi::ModePref::Wifi));
    assert(!nomi::shouldShowUsbRow(nomi::ModePref::WifiMic));
    assert(!nomi::shouldShowUsbRow(nomi::ModePref::Bluetooth));

    const nomi::UsbDeviceInfo watch{"WATCH123", "Pixel Watch 3", true};
    const nomi::UsbDeviceInfo phone{"PHONE456", "Pixel 9", false};
    const nomi::UsbDeviceInfo unknownModel{"SER789", "", true};

    assert(nomi::formatUsbDeviceLabel(watch, nomi::ResolvedLanguage::English) == L"Pixel Watch 3  [WATCH123] · Watch");
    assert(nomi::formatUsbDeviceLabel(watch, nomi::ResolvedLanguage::Chinese) == L"Pixel Watch 3  [WATCH123] · 手表");
    assert(nomi::formatUsbDeviceLabel(phone, nomi::ResolvedLanguage::English) == L"Pixel 9  [PHONE456]");
    assert(nomi::formatUsbDeviceLabel(unknownModel, nomi::ResolvedLanguage::English) == L"SER789 · Watch");
    std::printf("[PASS] USB row visibility and device label formatting\n");
}

void testModeVisibilityAndLayout() {
    // 1. USB mode: compact with USB device row, no BT, no Wi-Fi controls, no speaker controls/meter
    {
        auto lo = nomi::computeWindowLayout(nomi::ModePref::Usb, false);
        assert(lo.showUsb);
        assert(!lo.showBt);
        assert(!lo.showWifi);
        assert(!lo.showSpeaker);
        assert(!lo.showSpeakerMeter);
        assert(!lo.showTelemetry);
        assert(lo.headerHeight == nomi::kHeaderHeightCompact);
        assert(lo.chkAutostart.x == 18);
        verifyLayoutGeometry(nomi::ModePref::Usb, false, nomi::SetupBannerState{}, false, true, false, false);
        verifyLayoutGeometry(nomi::ModePref::Usb, false, nomi::SetupBannerState{}, false, true, false, true);
    }

    // 2. Wi-Fi Mic-Only mode: Wi-Fi controls visible, no USB/BT, no speaker controls/meter
    {
        auto lo = nomi::computeWindowLayout(nomi::ModePref::WifiMic, false);
        assert(!lo.showUsb);
        assert(!lo.showBt);
        assert(lo.showWifi);
        assert(!lo.showSpeaker);
        assert(!lo.showSpeakerMeter);
        assert(lo.headerHeight == nomi::kHeaderHeightCompact);
        verifyLayoutGeometry(nomi::ModePref::WifiMic, false);
    }

    // 3. Wi-Fi Necklace mode: Wi-Fi controls + speaker controls & meter visible, no USB/BT
    {
        auto lo = nomi::computeWindowLayout(nomi::ModePref::Wifi, false);
        assert(!lo.showUsb);
        assert(!lo.showBt);
        assert(lo.showWifi);
        assert(lo.showSpeaker);
        assert(lo.showSpeakerMeter);
        assert(lo.headerHeight == nomi::kHeaderHeightDuplex);
        assert(lo.chkAutostart.x == 172);
        assert(lo.clientHeight > nomi::computeWindowLayout(nomi::ModePref::Usb, false).clientHeight);
        verifyLayoutGeometry(nomi::ModePref::Wifi, false, nomi::SetupBannerState{}, false, true, false, false);
        verifyLayoutGeometry(nomi::ModePref::Wifi, false, nomi::SetupBannerState{}, false, true, false, true);
    }

    // 4. Bluetooth mode: BT row visible, no USB/Wi-Fi controls, no speaker controls/meter
    {
        auto lo = nomi::computeWindowLayout(nomi::ModePref::Bluetooth, false);
        assert(!lo.showUsb);
        assert(lo.showBt);
        assert(!lo.showWifi);
        assert(!lo.showSpeaker);
        assert(!lo.showSpeakerMeter);
        assert(lo.headerHeight == nomi::kHeaderHeightCompact);
        assert(lo.clientHeight > nomi::computeWindowLayout(nomi::ModePref::Usb, false).clientHeight);
        verifyLayoutGeometry(nomi::ModePref::Bluetooth, false);
    }

    // 5. Auto mode: USB + Wi-Fi controls visible; idle -> compact header, duplex -> reveals speaker controls & meter
    {
        auto loIdle = nomi::computeWindowLayout(nomi::ModePref::Auto, false);
        auto loDuplex = nomi::computeWindowLayout(nomi::ModePref::Auto, true);
        assert(loIdle.showUsb && !loIdle.showBt && loIdle.showWifi && !loIdle.showSpeaker && !loIdle.showSpeakerMeter);
        assert(loDuplex.showUsb && !loDuplex.showBt && loDuplex.showWifi && loDuplex.showSpeaker &&
               loDuplex.showSpeakerMeter);
        assert(loDuplex.clientHeight > loIdle.clientHeight);
        verifyLayoutGeometry(nomi::ModePref::Auto, false);
        verifyLayoutGeometry(nomi::ModePref::Auto, true);
    }

    // 6. Verify non-overlapping layout WITH 1-row, 2-row, and collapsed setup banners across all modes (paired &
    // unpaired Wi-Fi)
    for (nomi::ModePref m : {nomi::ModePref::Auto, nomi::ModePref::Usb, nomi::ModePref::Wifi, nomi::ModePref::WifiMic,
                             nomi::ModePref::Bluetooth}) {
        auto bVb = nomi::computeSetupBannerState(m, false, false);
        auto bBoth = nomi::computeSetupBannerState(m, false, true);
        auto bCollapsed = nomi::computeSetupBannerState(m, false, true, /*collapsed=*/true);
        auto bWatch = nomi::computeSetupBannerState(m, true, false, /*collapsed=*/false,
                                                    nomi::VbCableHealthStatus::Healthy, /*watchAppMissing=*/true);
        auto bVbWatch = nomi::computeSetupBannerState(m, false, false, /*collapsed=*/false,
                                                      nomi::VbCableHealthStatus::Healthy, /*watchAppMissing=*/true);
        auto bWatchCollapsed = nomi::computeSetupBannerState(
            m, false, false, /*collapsed=*/true, nomi::VbCableHealthStatus::Healthy, /*watchAppMissing=*/true);
        auto bRepair =
            nomi::computeSetupBannerState(m, true, true, false, nomi::VbCableHealthStatus::InputMutedOrLowVolume);
        auto bRepairWatch = nomi::computeSetupBannerState(
            m, true, false, false, nomi::VbCableHealthStatus::InputMutedOrLowVolume, /*watchAppMissing=*/true);
        auto bInputDisabled =
            nomi::computeSetupBannerState(m, false, true, false, nomi::VbCableHealthStatus::InputDisabled);
        auto bSoundOnly =
            nomi::computeSetupBannerState(m, true, true, false, nomi::VbCableHealthStatus::OutputDisabledOrMissing);
        auto bBtPairing = nomi::computeSetupBannerState(m, true, false, false, nomi::VbCableHealthStatus::Healthy,
                                                        false, false, /*btPairingMissing=*/true);
        auto bVbBtPairing = nomi::computeSetupBannerState(m, false, false, false, nomi::VbCableHealthStatus::Healthy,
                                                          false, false, /*btPairingMissing=*/true);
        auto bBtPairingCollapsed = nomi::computeSetupBannerState(m, false, false, /*collapsed=*/true,
                                                                 nomi::VbCableHealthStatus::Healthy, false, false,
                                                                 /*btPairingMissing=*/true);
        const bool expectWatchRow = (m == nomi::ModePref::Auto || m == nomi::ModePref::Usb);
        const bool expectBtRow = (m == nomi::ModePref::Bluetooth);
        assert(nomi::computeWindowLayout(m, false, bWatch).showBannerWatchApp == expectWatchRow);
        assert(nomi::computeWindowLayout(m, false, bVbWatch).showBannerWatchApp == expectWatchRow);
        assert(nomi::computeWindowLayout(m, false, bRepairWatch).showBannerWatchApp == expectWatchRow);
        assert(!nomi::computeWindowLayout(m, false, bWatchCollapsed).showBannerWatchApp);
        assert(nomi::computeWindowLayout(m, false, bBtPairing).showBannerBtPairing == expectBtRow);
        assert(nomi::computeWindowLayout(m, false, bVbBtPairing).showBannerBtPairing == expectBtRow);
        assert(!nomi::computeWindowLayout(m, false, bBtPairingCollapsed).showBannerBtPairing);
        for (bool wifiPaired : {false, true}) {
            verifyLayoutGeometry(m, false, bVb, false, wifiPaired);
            verifyLayoutGeometry(m, false, bBoth, false, wifiPaired);
            verifyLayoutGeometry(m, false, bCollapsed, false, wifiPaired);
            verifyLayoutGeometry(m, false, bWatch, false, wifiPaired);
            verifyLayoutGeometry(m, false, bVbWatch, false, wifiPaired);
            verifyLayoutGeometry(m, false, bWatchCollapsed, false, wifiPaired);
            verifyLayoutGeometry(m, false, bRepair, false, wifiPaired);
            verifyLayoutGeometry(m, false, bRepairWatch, false, wifiPaired);
            verifyLayoutGeometry(m, false, bInputDisabled, false, wifiPaired);
            verifyLayoutGeometry(m, false, bSoundOnly, false, wifiPaired);
            verifyLayoutGeometry(m, false, bBtPairing, false, wifiPaired);
            verifyLayoutGeometry(m, false, bVbBtPairing, false, wifiPaired);
            verifyLayoutGeometry(m, false, bBtPairingCollapsed, false, wifiPaired);
            if (m == nomi::ModePref::Auto || m == nomi::ModePref::Wifi) {
                verifyLayoutGeometry(m, true, bBoth, false, wifiPaired);
                verifyLayoutGeometry(m, true, bCollapsed, false, wifiPaired);
                verifyLayoutGeometry(m, true, bVbWatch, false, wifiPaired);
                verifyLayoutGeometry(m, true, bRepair, false, wifiPaired);
                verifyLayoutGeometry(m, true, bRepairWatch, false, wifiPaired);
                verifyLayoutGeometry(m, true, bInputDisabled, false, wifiPaired);
                verifyLayoutGeometry(m, true, bSoundOnly, false, wifiPaired);
            }
        }
    }

    // 7. Verify unpaired Wi-Fi mode shows inline pairing controls and hides paired controls
    {
        auto loUnpaired =
            nomi::computeWindowLayout(nomi::ModePref::Wifi, false, nomi::SetupBannerState{}, false, false);
        assert(loUnpaired.showWifi);
        assert(loUnpaired.showWifiUnpairedControls);
        assert(!loUnpaired.showWifiPairedControls);
        assert(loUnpaired.edWifiPairCode.w > 0 && loUnpaired.btnWifiPairRefresh.w > 0 &&
               loUnpaired.btnWifiPairConfirm.w > 0);

        auto loPaired = nomi::computeWindowLayout(nomi::ModePref::Wifi, false, nomi::SetupBannerState{}, false, true);
        assert(loPaired.showWifi);
        assert(loPaired.showWifiPairedControls);
        assert(!loPaired.showWifiUnpairedControls);
        assert(loPaired.lblWifiPairStatus.w > 0 && loPaired.btnWifiRotateKey.w > 0 && loPaired.btnWifiUnpair.w > 0);
    }

    std::printf(
        "[PASS] Mode visibility and non-overlapping layout across all 5 modes, Auto duplex, and setup banners\n");
}

void testBluetoothDeviceLabels() {
    std::vector<nomi::BtDeviceInfo> uniqueDevices = {
        {L"Xiaomi Watch S4", L"AA:BB:CC:DD:EE:FF", 0xAABBCCDDEEFFULL},
        {L"Redmi Watch 5", L"11:22:33:44:55:66", 0x112233445566ULL},
    };
    auto labels = nomi::formatBluetoothDeviceLabels(uniqueDevices);
    assert(labels.size() == 2);
    assert(labels[0] == L"Xiaomi Watch S4");
    assert(labels[1] == L"Redmi Watch 5");
    assert(labels[0].find(L'[') == std::wstring::npos);

    std::vector<nomi::BtDeviceInfo> duplicateDevices = {
        {L"Xiaomi Watch S4", L"AA:BB:CC:DD:12:34", 0xAABBCCDD1234ULL},
        {L"xiaomi watch s4 ", L"AA:BB:CC:DD:ab:cd", 0xAABBCCDDABCDULL},
        {L"   ", L"00:11:22:33:44:55", 0x001122334455ULL},
    };
    auto dupLabels = nomi::formatBluetoothDeviceLabels(duplicateDevices);
    assert(dupLabels.size() == 3);
    assert(dupLabels[0] == L"Xiaomi Watch S4 (1234)");
    assert(dupLabels[1] == L"xiaomi watch s4 (ABCD)");
    assert(dupLabels[2] == L"蓝牙设备");
    for (const auto& l : dupLabels) {
        assert(l.find(L'[') == std::wstring::npos);
        assert(l.find(L':') == std::wstring::npos);
    }

    std::printf("[PASS] Bluetooth friendly device labels & duplicate 4-char suffix\n");
}

void testPlainStatusCopyAndStructuredFields() {
    {
        nomi::StatusCopyInput in;
        in.usbConnected = true;
        in.activeUsbSerial = L"WATCH123456";
        nomi::EngineStatus st;
        nomi::populatePlainStatusCopy(in, st);
        assert(st.connected);
        assert(st.activeTransport == nomi::ActiveTransport::Usb);
        assert(!st.duplexActive);
        assert(st.transport == L"USB 有线");
        assert(st.detail == L"已连接手表");
        assert(!st.diagnosticDetail.empty());
        assertNoForbiddenJargon(st.transport);
        assertNoForbiddenJargon(st.detail);
    }

    {
        nomi::StatusCopyInput in;
        in.wifiConnected = true;
        in.wifiDuplexActive = true;
        in.wifiPeerIp = L"192.168.1.42";
        nomi::EngineStatus st;
        nomi::populatePlainStatusCopy(in, st);
        assert(st.connected);
        assert(st.activeTransport == nomi::ActiveTransport::WifiDuplex);
        assert(st.duplexActive);
        assert(st.transport == L"Wi-Fi 双工");
        assert(st.detail == L"双向音频已连接");
        assert(st.diagnosticDetail == L"192.168.1.42");
        assertNoForbiddenJargon(st.transport);
        assertNoForbiddenJargon(st.detail);

        in.localMonitorActive = true;
        in.localMonitorPlaying = true;
        nomi::EngineStatus stMon;
        nomi::populatePlainStatusCopy(in, stMon);
        assert(stMon.connected);
        assert(stMon.duplexActive);
        assert(stMon.transport == L"Wi-Fi 双工");
        assert(containsSubstring(stMon.detail, L"本机试音中"));
        assert(containsSubstring(stMon.detail, L"已暂停手表外放"));
        assertNoForbiddenJargon(stMon.transport);
        assertNoForbiddenJargon(stMon.detail);
    }

    {
        nomi::StatusCopyInput in;
        in.wifiConnected = true;
        in.wifiDuplexActive = false;
        in.wifiPeerIp = L"192.168.1.42";
        nomi::EngineStatus st;
        nomi::populatePlainStatusCopy(in, st);
        assert(st.connected);
        assert(st.activeTransport == nomi::ActiveTransport::WifiMic);
        assert(!st.duplexActive);
        assert(st.transport == L"Wi-Fi 纯麦");
        assertNoForbiddenJargon(st.transport);
        assertNoForbiddenJargon(st.detail);
    }

    {
        nomi::StatusCopyInput in;
        in.btConnected = true;
        in.btMacStr = L"AA:BB:CC:DD:EE:FF";
        nomi::EngineStatus st;
        nomi::populatePlainStatusCopy(in, st);
        assert(st.connected);
        assert(st.activeTransport == nomi::ActiveTransport::Bluetooth);
        assert(!st.duplexActive);
        assert(st.diagnosticDetail == L"AA:BB:CC:DD:EE:FF");
        assertNoForbiddenJargon(st.transport);
        assertNoForbiddenJargon(st.detail);
    }

    for (nomi::ModePref m : {nomi::ModePref::Auto, nomi::ModePref::Usb, nomi::ModePref::Wifi, nomi::ModePref::WifiMic,
                             nomi::ModePref::Bluetooth}) {
        for (bool adbReachable : {false, true}) {
            for (bool hasUsb : {false, true}) {
                nomi::StatusCopyInput in;
                in.mode = m;
                in.adbReachable = adbReachable;
                in.hasUsbDevice = hasUsb;
                in.firstUsbSerial = L"WATCH123456";
                nomi::EngineStatus st;
                nomi::populatePlainStatusCopy(in, st);
                assert(!st.connected);
                assert(st.activeTransport == nomi::ActiveTransport::None);
                assert(!st.duplexActive);
                assertNoForbiddenJargon(st.transport);
                assertNoForbiddenJargon(st.detail);
            }
        }
    }

    // Verify unpaired Wi-Fi / Wi-Fi Mic never show active LAN search text
    for (nomi::ModePref m : {nomi::ModePref::Wifi, nomi::ModePref::WifiMic}) {
        nomi::StatusCopyInput in;
        in.mode = m;
        in.wifiPaired = false;
        nomi::EngineStatus st;
        nomi::populatePlainStatusCopy(in, st);
        assert(!st.connected);
        assert(st.transport == L"Wi-Fi 未配对");
        assert(!containsSubstring(st.detail, L"局域网搜索"));
        assert(containsSubstring(st.detail, L"配对码"));
        assert(st.diagnosticDetail == L"wifi-unpaired");
        assertNoForbiddenJargon(st.transport);
        assertNoForbiddenJargon(st.detail);

        // Once paired, normal LAN discovery copy resumes
        in.wifiPaired = true;
        nomi::EngineStatus stPaired;
        nomi::populatePlainStatusCopy(in, stPaired);
        assert(!stPaired.connected);
        assert(stPaired.transport == L"未连接");
        assert(containsSubstring(stPaired.detail, L"局域网搜索手表 Wi-Fi"));
    }

    // Verify pairing code display formatting and digits-only 6-digit validation helpers
    {
        assert(nomi::formatWifiPairingCodeDisplay("482915") == L"482 915");
        std::string norm;
        assert(nomi::normalizeWifiPairingCodeInput(L"482 915", norm));
        assert(norm == "482915");
        assert(nomi::normalizeWifiPairingCodeInput(L" 012-345 ", norm));
        assert(norm == "012345");
        // Letters, wrong lengths, and non-ASCII must be rejected to match the watch numeric keypad 1:1
        assert(!nomi::normalizeWifiPairingCodeInput(L" ab-12 34 ", norm));
        assert(norm.empty());
        assert(!nomi::normalizeWifiPairingCodeInput(L"12345a", norm));
        assert(norm.empty());
        assert(!nomi::normalizeWifiPairingCodeInput(L"12345", norm));
        assert(norm.empty());
        assert(!nomi::normalizeWifiPairingCodeInput(L"1234567", norm));
        assert(norm.empty());
        assert(!nomi::normalizeWifiPairingCodeInput(L"   12-34 ", norm));
        assert(norm.empty());
        assert(!nomi::normalizeWifiPairingCodeInput(L"配对码123", norm));
        assert(norm.empty());
    }

    // Verify fail-safe random pairing code generation (never silently falls back to "000000")
    {
        std::wstring display;
        // Deterministic valid RNG bytes: 0x00075E4B == 482891 -> "482 891"
        bool ok = nomi::generateRandomWifiPairingCodeDisplayWithRng(
            [](uint8_t* dst, size_t len) {
                assert(len == 4);
                dst[0] = 0x00;
                dst[1] = 0x07;
                dst[2] = 0x5E;
                dst[3] = 0x4B;
                return true;
            },
            display);
        assert(ok);
        assert(display == L"482 891");

        // RNG failure must return false and leave display empty (never "000 000")
        display = L"stale";
        bool failRng =
            nomi::generateRandomWifiPairingCodeDisplayWithRng([](uint8_t*, size_t) { return false; }, display);
        assert(!failRng);
        assert(display.empty());

        // Rejection-sampling exhaustion (all 0xFFFFFFFF >= kLimit) must return false and leave display empty
        display = L"stale";
        bool exhausted = nomi::generateRandomWifiPairingCodeDisplayWithRng(
            [](uint8_t* dst, size_t len) {
                for (size_t i = 0; i < len; ++i) dst[i] = 0xFF;
                return true;
            },
            display);
        assert(!exhausted);
        assert(display.empty());
    }

    // Verify active pairing code stays visible in status header & pair label until Wi-Fi handshake completes
    {
        assert(nomi::formatWifiPairStatusLabel(false, L"", L"482 915") == L"未配对");
        assert(nomi::formatWifiPairStatusLabel(true, L"ABCDEF123456", L"482 915") == L"配对码: 482 915");
        assert(nomi::formatWifiPairStatusLabel(true, L"ABCDEF123456", L"") == L"已配对 (ABCDEF12)");
        assert(nomi::formatWifiPairStatusLabel(true, L"", L"") == L"已配对 (加密)");

        nomi::StatusCopyInput in;
        in.mode = nomi::ModePref::Wifi;
        in.wifiPaired = true;
        nomi::EngineStatus st;
        st.wifiPaired = true;
        st.wifiPairingPending = true;
        nomi::populatePlainStatusCopy(in, st);
        assert(!nomi::shouldClearPendingWifiPairingCode(st));
        nomi::applyPendingWifiPairingOverlay(st, in.mode, L"482 915");
        assert(st.transport == L"等待手表配对");
        assert(st.detail == L"正在等待手表输入配对码: 482 915");

        // Once watch completes authenticated Wi-Fi handshake, pending code is cleared
        nomi::EngineStatus stWifiConn;
        stWifiConn.wifiPaired = true;
        stWifiConn.connected = true;
        stWifiConn.activeTransport = nomi::ActiveTransport::WifiDuplex;
        assert(nomi::shouldClearPendingWifiPairingCode(stWifiConn));

        nomi::EngineStatus stWifiMicConn;
        stWifiMicConn.wifiPaired = true;
        stWifiMicConn.connected = true;
        stWifiMicConn.activeTransport = nomi::ActiveTransport::WifiMic;
        assert(nomi::shouldClearPendingWifiPairingCode(stWifiMicConn));

        // Unpairing also clears pending code
        nomi::EngineStatus stUnpaired;
        stUnpaired.wifiPaired = false;
        assert(nomi::shouldClearPendingWifiPairingCode(stUnpaired));
    }

    // Verify watch app missing / installing plain status copy in USB and Auto modes
    for (nomi::ModePref m : {nomi::ModePref::Usb, nomi::ModePref::Auto}) {
        nomi::StatusCopyInput in;
        in.mode = m;
        in.adbReachable = true;
        in.hasUsbDevice = true;
        in.firstUsbSerial = L"WATCH123456";
        in.watchAppMissing = true;
        in.watchAppInstalling = false;
        nomi::EngineStatus stMissing;
        nomi::populatePlainStatusCopy(in, stMissing);
        assert(!stMissing.connected);
        assert(containsSubstring(stMissing.detail, L"尚未安装手表应用"));
        assertNoForbiddenJargon(stMissing.transport);
        assertNoForbiddenJargon(stMissing.detail);

        in.watchAppInstalling = true;
        nomi::EngineStatus stInstalling;
        nomi::populatePlainStatusCopy(in, stInstalling);
        assert(!stInstalling.connected);
        assert(containsSubstring(stInstalling.detail, L"正在向 USB 手表安装应用"));
        assertNoForbiddenJargon(stInstalling.transport);
        assertNoForbiddenJargon(stInstalling.detail);
    }

    // Verify unpaired vs paired Bluetooth plain status copy and diagnosticDetail
    {
        nomi::StatusCopyInput in;
        in.mode = nomi::ModePref::Bluetooth;
        in.hasPairedBtDevice = false;
        nomi::EngineStatus stUnpaired;
        nomi::populatePlainStatusCopy(in, stUnpaired);
        assert(!stUnpaired.connected);
        assert(stUnpaired.detail == nomi::tr(nomi::StrId::DetailBtNoDevices, nomi::ResolvedLanguage::Chinese));
        assert(stUnpaired.diagnosticDetail == L"bt-list-empty");
        assertNoForbiddenJargon(stUnpaired.transport);
        assertNoForbiddenJargon(stUnpaired.detail);

        in.hasPairedBtDevice = true;
        nomi::EngineStatus stPaired;
        nomi::populatePlainStatusCopy(in, stPaired);
        assert(!stPaired.connected);
        assert(stPaired.detail == nomi::tr(nomi::StrId::DetailWaitingBtWatch, nomi::ResolvedLanguage::Chinese));
        assert(stPaired.diagnosticDetail.empty());
        assertNoForbiddenJargon(stPaired.transport);
        assertNoForbiddenJargon(stPaired.detail);
    }

    std::printf("[PASS] Structured EngineStatus fields and plain Chinese status copy\n");
}

void testWifiKeyConfirmStateAndMismatchLayout() {
    // Pending USB sync status label formatting
    assert(nomi::formatWifiPairStatusLabel(true, L"ABCDEF123456", L"", true) == L"已配对 (ABCDEF12) · 待同步");
    assert(nomi::formatWifiPairStatusLabel(true, L"", L"", true) == L"已配对 · 待同步");

    // Verify non-overlapping layout with persistent Wi-Fi mismatch recovery strip across Wi-Fi modes
    for (nomi::ModePref m : {nomi::ModePref::Auto, nomi::ModePref::Wifi, nomi::ModePref::WifiMic}) {
        auto loNormal = nomi::computeWindowLayout(m, false, nomi::SetupBannerState{}, false, true, false);
        auto loMismatch = nomi::computeWindowLayout(m, false, nomi::SetupBannerState{}, false, true, true);
        auto loUnpaired = nomi::computeWindowLayout(m, false, nomi::SetupBannerState{}, false, false, true);
        assert(!loNormal.showWifiMismatch);
        assert(loMismatch.showWifiMismatch);
        assert(!loUnpaired.showWifiMismatch);
        assert(loMismatch.clientHeight > loNormal.clientHeight);
        verifyLayoutGeometry(m, false, nomi::SetupBannerState{}, false, true, true);
        verifyLayoutGeometry(m, false, nomi::SetupBannerState{}, true, true, true);
    }
    // USB & Bluetooth modes hide Wi-Fi mismatch strip
    assert(!nomi::computeWindowLayout(nomi::ModePref::Usb, false, nomi::SetupBannerState{}, false, true, true)
                .showWifiMismatch);
    assert(!nomi::computeWindowLayout(nomi::ModePref::Bluetooth, false, nomi::SetupBannerState{}, false, true, true)
                .showWifiMismatch);

    // 5-second inline two-step confirmation policy
    nomi::WifiKeyConfirmState confirm;
    assert(!confirm.isAnyArmed(1000ULL));
    assert(confirm.buttonLabel(nomi::WifiKeyConfirmAction::RotateKey, 1000ULL) == L"轮换密钥");
    assert(confirm.buttonLabel(nomi::WifiKeyConfirmAction::Unpair, 1000ULL) == L"解除配对");

    // First click arms RotateKey without confirming
    assert(!confirm.onActionClicked(nomi::WifiKeyConfirmAction::RotateKey, 1000ULL));
    assert(confirm.isArmed(nomi::WifiKeyConfirmAction::RotateKey, 1000ULL));
    assert(!confirm.isArmed(nomi::WifiKeyConfirmAction::Unpair, 1000ULL));
    assert(confirm.buttonLabel(nomi::WifiKeyConfirmAction::RotateKey, 1000ULL) == L"确认轮换 (5s)");
    assert(confirm.buttonLabel(nomi::WifiKeyConfirmAction::RotateKey, 2500ULL) == L"确认轮换 (4s)");

    // Clicking Unpair while RotateKey is armed switches arming to Unpair without executing
    assert(!confirm.onActionClicked(nomi::WifiKeyConfirmAction::Unpair, 2500ULL));
    assert(confirm.isArmed(nomi::WifiKeyConfirmAction::Unpair, 2500ULL));
    assert(!confirm.isArmed(nomi::WifiKeyConfirmAction::RotateKey, 2500ULL));
    assert(confirm.buttonLabel(nomi::WifiKeyConfirmAction::Unpair, 2500ULL) == L"确认解除 (5s)");

    // Second click on Unpair within 5s confirms and disarms
    assert(confirm.onActionClicked(nomi::WifiKeyConfirmAction::Unpair, 6000ULL));
    assert(!confirm.isAnyArmed(6000ULL));

    // Timeout after 5s disarms safely
    assert(!confirm.onActionClicked(nomi::WifiKeyConfirmAction::RotateKey, 10000ULL));
    assert(!confirm.expireIfNeeded(14999ULL));
    assert(confirm.expireIfNeeded(15000ULL));
    assert(!confirm.isAnyArmed(15000ULL));
    assert(!confirm.onActionClicked(nomi::WifiKeyConfirmAction::RotateKey, 15000ULL));

    std::printf("[PASS] Wi-Fi key 5s inline confirmation policy & persistent mismatch strip layout\n");
}

void testInlineMonitorLayoutAndLabels() {
    // Non-duplex modes: cbLoop stays hidden; checking monitor reveals dedicated cbMonitorDev + slMonitorVol + accent
    for (nomi::ModePref m :
         {nomi::ModePref::Usb, nomi::ModePref::WifiMic, nomi::ModePref::Bluetooth, nomi::ModePref::Auto}) {
        const auto loOff = nomi::computeWindowLayout(m, false, nomi::SetupBannerState{}, false);
        const auto loOn = nomi::computeWindowLayout(m, false, nomi::SetupBannerState{}, true);

        assert(!loOff.showSpeaker);
        assert(!loOff.showLoopDevice);
        assert(!loOff.showMonitorControls);
        assert(!loOff.showMonitorAccent);

        assert(!loOn.showSpeaker);
        assert(!loOn.showSpeakerMeter);
        assert(!loOn.showLoopDevice);
        assert(loOn.showMonitorControls);
        assert(loOn.showMonitorAccent);
        assert(loOn.headerHeight == nomi::kHeaderHeightCompact);
        assert(loOn.clientHeight == loOff.clientHeight + 60);
        assert(loOn.slMonitorVol.y >= loOn.cbMonitorDev.y + nomi::kComboVisualHeight);

        verifyLayoutGeometry(m, false, nomi::SetupBannerState{}, false);
        verifyLayoutGeometry(m, false, nomi::SetupBannerState{}, true);

        const auto bannerBoth = nomi::computeSetupBannerState(m, false, true);
        verifyLayoutGeometry(m, false, bannerBoth, true);
    }

    // Duplex modes (Wi-Fi Duplex and duplex Auto): cbLoop always shown; checking monitor reveals separate monitor rows
    for (auto [m, duplex] : std::vector<std::pair<nomi::ModePref, bool>>{
             {nomi::ModePref::Wifi, false}, {nomi::ModePref::Wifi, true}, {nomi::ModePref::Auto, true}}) {
        const auto loOff = nomi::computeWindowLayout(m, duplex, nomi::SetupBannerState{}, false);
        const auto loOn = nomi::computeWindowLayout(m, duplex, nomi::SetupBannerState{}, true);

        assert(loOff.showSpeaker && loOff.showLoopDevice && !loOff.showMonitorControls && !loOff.showMonitorAccent);
        assert(loOn.showSpeaker && loOn.showLoopDevice && loOn.showMonitorControls && loOn.showMonitorAccent);
        assert(loOn.clientHeight == loOff.clientHeight + 60);
        assert(loOn.cbMonitorDev.y > loOn.cbLoop.y);
        assert(loOn.slMonitorVol.y >= loOn.cbMonitorDev.y + nomi::kComboVisualHeight);

        verifyLayoutGeometry(m, duplex, nomi::SetupBannerState{}, false);
        verifyLayoutGeometry(m, duplex, nomi::SetupBannerState{}, true);
    }

    std::printf("[PASS] Dedicated monitor output & volume layout in USB and Wi-Fi Duplex modes\n");
}

void assertNoRawFooterCodes(const std::wstring& text) {
    const std::vector<std::wstring> rawTokens = {L"WASAPI_", L"UDP_", L"HRESULT", L"WSA", L"0x"};
    for (const auto& token : rawTokens) {
        assert(!containsSubstring(text, token));
    }
}

void testPlainDiagnosticErrorMappingAndFooterPrecedence() {
    const std::vector<std::wstring> allCodes = {
        L"WASAPI_OPEN_FAIL",    L"WASAPI_RENDER_ERR",        L"WASAPI_LOOPBACK_OPEN_FAIL",
        L"WASAPI_LOOPBACK_ERR", L"WASAPI_MONITOR_OPEN_FAIL", L"UDP_BIND_FAIL",
        L"UDP_SOCKET_FAIL",     L"UDP_BIND_IP_INVALID",      L"UNKNOWN_DIAG_CODE",
    };
    for (const auto& code : allCodes) {
        const std::wstring plain = nomi::formatPlainDiagnosticError(code);
        assert(!plain.empty());
        assertNoRawFooterCodes(plain);
    }
    assert(nomi::formatPlainDiagnosticError(L"WASAPI_MONITOR_OPEN_FAIL") ==
           nomi::tr(nomi::StrId::ErrWasapiMonitorOpenFail, nomi::ResolvedLanguage::Chinese));
    assert(nomi::formatPlainDiagnosticError(L"WASAPI_MONITOR_OPEN_FAIL", nomi::ResolvedLanguage::English) ==
           nomi::tr(nomi::StrId::ErrWasapiMonitorOpenFail, nomi::ResolvedLanguage::English));
    assert(nomi::formatPlainDiagnosticError(L"").empty());

    // Wi-Fi applied confirmation hint formatting
    assert(nomi::formatWifiAppliedHint(L"192.168.1.50", 19679) == L"已应用 Wi-Fi 配置 (192.168.1.50:19679)");
    assert(nomi::formatWifiAppliedHint(L"", 20000) == L"已应用 Wi-Fi 配置 (端口 20000)");
    assert(nomi::formatWifiAppliedHint(L"", nomi::UDP_UPLINK_PORT) == L"已应用 Wi-Fi 配置");

    // 1. Active validationHint takes precedence over persistent st.errorCode and st.wifiError
    {
        nomi::EngineStatus st;
        st.vbcableFound = true;
        st.errorCode = L"UDP_BIND_FAIL";
        st.errorSummary = L"port 19679 WSA=10048";
        st.wifiError = L"Wi-Fi 端口绑定失败";

        const std::wstring hint = nomi::formatWifiAppliedHint(L"192.168.1.50", 19679);
        const auto activeFooter = nomi::resolveStatusFooter(st, hint, true);
        assert(activeFooter.tone == nomi::StatusFooterTone::Warning);
        assert(activeFooter.text == hint);
        assertNoRawFooterCodes(activeFooter.text);

        // Once the 6-second hint expires, fallback to plain-language error copy (never raw code)
        const auto expiredFooter = nomi::resolveStatusFooter(st, hint, false);
        assert(expiredFooter.tone == nomi::StatusFooterTone::Error);
        assert(expiredFooter.text == nomi::formatPlainDiagnosticError(L"UDP_BIND_FAIL"));
        assertNoRawFooterCodes(expiredFooter.text);
    }

    // 2. Rotate key / unpair hints also win over WASAPI_OPEN_FAIL while active
    {
        nomi::EngineStatus st;
        st.vbcableFound = true;
        st.errorCode = L"WASAPI_OPEN_FAIL";
        st.errorSummary = L"Initialize hr=0x88890004";

        const std::wstring rotateHint = L"已轮换 Wi-Fi 密钥并通过 USB 自动同步至手表";
        const auto activeFooter = nomi::resolveStatusFooter(st, rotateHint, true);
        assert(activeFooter.tone == nomi::StatusFooterTone::Warning);
        assert(activeFooter.text == rotateHint);

        const auto expiredFooter = nomi::resolveStatusFooter(st, rotateHint, false);
        assert(expiredFooter.tone == nomi::StatusFooterTone::Error);
        assert(expiredFooter.text == nomi::formatPlainDiagnosticError(L"WASAPI_OPEN_FAIL"));
        assertNoRawFooterCodes(expiredFooter.text);
    }

    // 3. Raw WSA text inside wifiError is sanitized if ever present
    {
        nomi::EngineStatus st;
        st.vbcableFound = true;
        st.wifiError = L"Wi-Fi 端口绑定失败 (WSA 10048)";
        const auto f = nomi::resolveStatusFooter(st, L"", false);
        assert(f.tone == nomi::StatusFooterTone::Warning);
        assertNoRawFooterCodes(f.text);
    }

    // 4. Lower-precedence states: monitor suppressed -> output paused -> no VB-Cable -> ready
    {
        nomi::EngineStatus st;
        st.vbcableFound = true;
        st.localMonitorActive = true;
        st.localMonitorSuppressed = true;
        const auto fMon = nomi::resolveStatusFooter(st, L"", false);
        assert(fMon.tone == nomi::StatusFooterTone::Warning);
        assert(containsSubstring(fMon.text, L"已暂停本机监听"));

        st.localMonitorSuppressed = false;
        st.connected = true;
        st.duplexActive = true;
        st.localMonitorPlaying = false;
        const auto fMonPending = nomi::resolveStatusFooter(st, L"", false);
        assert(fMonPending.tone == nomi::StatusFooterTone::Warning);
        assert(containsSubstring(fMonPending.text, L"已暂停手表外放"));
        assert(!containsSubstring(fMonPending.text, L"本机试音中"));

        st.localMonitorPlaying = true;
        const auto fMonPause = nomi::resolveStatusFooter(st, L"", false);
        assert(fMonPause.tone == nomi::StatusFooterTone::Warning);
        assert(containsSubstring(fMonPause.text, L"本机试音中"));
        assert(containsSubstring(fMonPause.text, L"已暂停手表外放"));

        // WASAPI_MONITOR_OPEN_FAIL error takes precedence over monitor-pauses-watch-speaker warning
        st.localMonitorPlaying = false;
        st.errorCode = L"WASAPI_MONITOR_OPEN_FAIL";
        const auto fMonErr = nomi::resolveStatusFooter(st, L"", false);
        assert(fMonErr.tone == nomi::StatusFooterTone::Error);
        assert(fMonErr.text == nomi::formatPlainDiagnosticError(L"WASAPI_MONITOR_OPEN_FAIL"));
        assertNoRawFooterCodes(fMonErr.text);

        // Clearing monitor error and disabling local monitor restores normal footer states
        st.errorCode.clear();
        st.localMonitorActive = false;
        st.localMonitorPlaying = false;
        st.connected = false;
        st.duplexActive = false;
        st.outputPaused = true;
        const auto fPaused = nomi::resolveStatusFooter(st, L"", false);
        assert(fPaused.tone == nomi::StatusFooterTone::Warning);
        assert(containsSubstring(fPaused.text, L"已暂停扬声器输出"));

        st.outputPaused = false;
        st.vbcableFound = false;
        const auto fNoVb = nomi::resolveStatusFooter(st, L"", false);
        assert(fNoVb.tone == nomi::StatusFooterTone::Warning);
        assert(containsSubstring(fNoVb.text, L"未安装 VB-Cable"));

        st.vbcableFound = true;
        const auto fReady = nomi::resolveStatusFooter(st, L"", false);
        assert(fReady.tone == nomi::StatusFooterTone::Subtle);
        assert(fReady.text == L"虚拟麦克风已就绪");
    }

    std::printf("[PASS] Plain diagnostic error mapping and status footer precedence\n");
}

void testCollapsibleBannerAndWorkAreaClamping() {
    // 1. Auto-collapse policy: 1080p@150% (maxClientHeight=656) auto-collapses Auto idle 2-row banner,
    //    whereas 1440p@100% (maxClientHeight=1368) keeps it expanded.
    const int max1080 = nomi::computeMaxClientHeightLogical(1032, 48, 144);
    const int max768 = nomi::computeMaxClientHeightLogical(728, 32, 96);
    const int max1440 = nomi::computeMaxClientHeightLogical(1400, 32, 96);
    assert(max1080 == 656);
    assert(max768 == 696);
    assert(max1440 == 1368);

    const auto bAutoBoth = nomi::computeSetupBannerState(nomi::ModePref::Auto, false, true, false);
    const auto bCollapsed = nomi::computeSetupBannerState(nomi::ModePref::Auto, false, true, true);
    assert(nomi::shouldDefaultBannerCollapsed(nomi::ModePref::Auto, false, bAutoBoth, max1080));
    // With the USB device row visible in Auto mode, 2-row expanded banner (726px) auto-collapses on 768p (696px)
    assert(nomi::shouldDefaultBannerCollapsed(nomi::ModePref::Auto, false, bAutoBoth, max768));
    assert(nomi::shouldDefaultBannerCollapsed(nomi::ModePref::Auto, true, bAutoBoth, max768));
    assert(!nomi::shouldDefaultBannerCollapsed(nomi::ModePref::Auto, false, bAutoBoth, max1440));
    assert(!nomi::shouldDefaultBannerCollapsed(nomi::ModePref::Auto, false, nomi::SetupBannerState{}, max1080));

    // Collapsed banner hides detail row buttons and shrinks clientHeight enough to fit 1080p@150%
    const auto loExpanded = nomi::computeWindowLayout(nomi::ModePref::Auto, false, bAutoBoth, false);
    const auto loCollapsed = nomi::computeWindowLayout(nomi::ModePref::Auto, false, bCollapsed, false);
    const auto loDuplexCollapsed = nomi::computeWindowLayout(nomi::ModePref::Auto, true, bCollapsed, false);
    assert(loCollapsed.showBanner);
    assert(loCollapsed.bannerCollapsed);
    assert(!loCollapsed.showBannerVbCable);
    assert(!loCollapsed.showBannerAdb);
    assert(loCollapsed.clientHeight < loExpanded.clientHeight);
    assert(loCollapsed.clientHeight <= max1080);
    assert(loDuplexCollapsed.clientHeight <= max1440);

    // Watch app row accounted for by auto-collapse check
    const auto bAutoVbWatch = nomi::computeSetupBannerState(nomi::ModePref::Auto, false, false, /*collapsed=*/false,
                                                            nomi::VbCableHealthStatus::Healthy,
                                                            /*watchAppMissing=*/true);
    const auto loAutoVbWatch = nomi::computeWindowLayout(nomi::ModePref::Auto, false, bAutoVbWatch, false);
    assert(loAutoVbWatch.showBannerWatchApp);
    assert(
        nomi::shouldDefaultBannerCollapsed(nomi::ModePref::Auto, false, bAutoVbWatch, loAutoVbWatch.clientHeight - 1));
    assert(!nomi::shouldDefaultBannerCollapsed(nomi::ModePref::Auto, false, bAutoVbWatch, loAutoVbWatch.clientHeight));

    // Bluetooth pairing row accounted for by auto-collapse check
    const auto bBtVbPair = nomi::computeSetupBannerState(nomi::ModePref::Bluetooth, false, false, /*collapsed=*/false,
                                                         nomi::VbCableHealthStatus::Healthy, false, false,
                                                         /*btPairingMissing=*/true);
    const auto loBtVbPair = nomi::computeWindowLayout(nomi::ModePref::Bluetooth, false, bBtVbPair, false);
    assert(loBtVbPair.showBannerBtPairing);
    assert(
        nomi::shouldDefaultBannerCollapsed(nomi::ModePref::Bluetooth, false, bBtVbPair, loBtVbPair.clientHeight - 1));
    assert(!nomi::shouldDefaultBannerCollapsed(nomi::ModePref::Bluetooth, false, bBtVbPair, loBtVbPair.clientHeight));

    // Local monitor row accounted for by auto-collapse check
    const auto loMonExpanded = nomi::computeWindowLayout(nomi::ModePref::Usb, false, bAutoBoth, true);
    assert(nomi::shouldDefaultBannerCollapsed(nomi::ModePref::Usb, false, bAutoBoth, loMonExpanded.clientHeight - 1,
                                              true));
    assert(
        !nomi::shouldDefaultBannerCollapsed(nomi::ModePref::Usb, false, bAutoBoth, loMonExpanded.clientHeight, true));

    // 2. Work-area clamping & re-centering math
    // Upward shift when growing from USB to Wi-Fi near bottom of 768p work area
    {
        auto b = nomi::clampWindowRectToWorkArea(400, 220, 504, 670, 0, 0, 1366, 728, false);
        assert(b.width == 504);
        assert(b.height == 670);
        assert(b.x == 400);
        assert(b.y == 58);
        assert(b.y >= 0 && b.y + b.height <= 728);
    }

    // Oversized window clamps height to rcWork and anchors to workTop
    {
        auto oversized = nomi::clampWindowRectToWorkArea(400, 100, 504, 900, 0, 40, 1366, 728, false);
        assert(oversized.height == 688);
        assert(oversized.y == 40);
        assert(oversized.y + oversized.height == 728);
    }

    // Centering in work area stays within bounds (including offset monitor work area)
    {
        auto centered = nomi::clampWindowRectToWorkArea(0, 0, 504, 600, 100, 40, 1466, 768, true);
        assert(centered.x == 100 + (1366 - 504) / 2);
        assert(centered.y == 40 + (728 - 600) / 2);
        assert(centered.y >= 40 && centered.y + centered.height <= 768);
    }

    std::printf("[PASS] Collapsible setup banner auto-collapse policy and work-area clamping/re-centering\n");
}

void testTrayMuteMenuLabelFormatting() {
    assert(nomi::formatTrayMuteMenuLabel(false, L"Ctrl+Shift+M", nomi::ResolvedLanguage::Chinese) ==
           L"静音麦克风\tCtrl+Shift+M");
    assert(nomi::formatTrayMuteMenuLabel(true, L"F9", nomi::ResolvedLanguage::Chinese) == L"取消静音\tF9");
    assert(nomi::formatTrayMuteMenuLabel(false, L"", nomi::ResolvedLanguage::Chinese) == L"静音麦克风");
    assert(nomi::formatTrayMuteMenuLabel(true, L"", nomi::ResolvedLanguage::Chinese) == L"取消静音");
    assert(nomi::formatTrayMuteMenuLabel(false, L"Ctrl+Win+M", nomi::ResolvedLanguage::English) ==
           L"Mute Mic\tCtrl+Win+M");
    assert(nomi::formatTrayMuteMenuLabel(true, L"F9", nomi::ResolvedLanguage::English) == L"Unmute\tF9");
    assert(nomi::formatTrayMuteMenuLabel(false, L"", nomi::ResolvedLanguage::English) == L"Mute Mic");
    assert(nomi::formatTrayMuteMenuLabel(true, L"", nomi::ResolvedLanguage::English) == L"Unmute");
    std::printf("[PASS] Tray mute menu label shortcut formatting\n");
}

void testSensorTelemetryAdaptiveLayout() {
    using namespace nomi;
    const SetupBannerState noBanner{};
    const WindowLayout base = computeWindowLayout(ModePref::Usb, false, noBanner, false, true, false);
    assert(!base.showSensorPanel);
    assert(base.sensorPanelHeight == 0);

    SensorPanelConfig oneSensor{};
    oneSensor.showLight = true;
    const WindowLayout lo1 = computeWindowLayout(ModePref::Usb, false, noBanner, false, true, false, oneSensor);
    assert(lo1.showSensorPanel);
    assert(lo1.sensorPanelTop == lo1.headerHeight + 2);
    assert(lo1.sensorPanelHeight == kSensorPanelPadV * 2 + kSensorPanelRowHeight);
    assert(lo1.clientHeight > base.clientHeight);
    assert(lo1.lblModeTitle.y > lo1.sensorPanelRect.y + lo1.sensorPanelRect.h);

    SensorPanelConfig allThree{true, true, true};
    const WindowLayout lo3 = computeWindowLayout(ModePref::Usb, false, noBanner, false, true, false, allThree);
    assert(lo3.showSensorPanel);
    assert(lo3.clientHeight > lo1.clientHeight);
    // Rows must be strictly stacked with zero overlap inside sensorPanelRect
    assert(lo3.sensorRowLight.y + lo3.sensorRowLight.h <= lo3.sensorRowBaro.y);
    assert(lo3.sensorRowBaro.y + lo3.sensorRowBaro.h <= lo3.sensorRowRoomEq.y);
    assert(lo3.sensorRowRoomEq.y + lo3.sensorRowRoomEq.h <= lo3.sensorPanelRect.y + lo3.sensorPanelRect.h);
    assert(lo3.sensorRowRoomEq.h == kSensorPanelRoomEqHeight);
    assert(lo3.clientWidth == kClientWidth);
    assert(lo3.btnRoomEqCal.w > 0 && lo3.btnRoomEqCal.h > 0);
    assert(lo3.btnRoomEqCancel.w > 0 && lo3.btnRoomEqCancel.h > 0);
    assert(lo3.btnRoomEqReset.w > 0 && lo3.btnRoomEqReset.h > 0);
    assert(lo3.btnRoomEqReset.x >= lo3.sensorRowRoomEq.x);
    assert(lo3.btnRoomEqReset.x + lo3.btnRoomEqReset.w <= lo3.sensorRowRoomEq.x + lo3.sensorRowRoomEq.w);
    assert(lo3.btnRoomEqCal.x >= lo3.sensorRowRoomEq.x);
    assert(lo3.btnRoomEqCal.x + lo3.btnRoomEqCal.w <= lo3.sensorRowRoomEq.x + lo3.sensorRowRoomEq.w);
    assert(lo3.btnRoomEqCancel.x == lo3.btnRoomEqCal.x && lo3.btnRoomEqCancel.w == lo3.btnRoomEqCal.w);
    assert(lo3.btnRoomEqCal.y >= lo3.sensorRowRoomEq.y);
    assert(lo3.btnRoomEqCal.y + lo3.btnRoomEqCal.h <= lo3.btnRoomEqReset.y);
    assert(lo3.btnRoomEqReset.y + lo3.btnRoomEqReset.h <= lo3.sensorRowRoomEq.y + lo3.sensorRowRoomEq.h);
    assert(lo3.lblModeTitle.y > lo3.sensorPanelRect.y + lo3.sensorPanelRect.h);

    // Setup banner shifts cleanly below sensor panel without overlapping
    const SetupBannerState withBanner = computeSetupBannerState(ModePref::Usb, false, false, false);
    const WindowLayout loBanner = computeWindowLayout(ModePref::Usb, false, withBanner, false, true, false, allThree);
    assert(loBanner.showBanner && loBanner.showSensorPanel);
    assert(loBanner.bannerTop >= loBanner.sensorPanelRect.y + loBanner.sensorPanelRect.h);
    assert(loBanner.lblModeTitle.y > loBanner.bannerTop + loBanner.bannerHeight);
    assert(!shouldDefaultBannerCollapsed(ModePref::Usb, false, withBanner, loBanner.clientHeight, false, true, false,
                                         allThree, true));
    assert(shouldDefaultBannerCollapsed(ModePref::Usb, false, withBanner, loBanner.clientHeight - 1, false, true, false,
                                        allThree, true));
    std::printf("[PASS] Hardware-driven adaptive sensor telemetry panel layout (0..3 sensors)\n");
}

void testPausedStatusCopyAndFiveButtonBar() {
    // Five-button bottom bar fits cleanly inside kClientWidth with symmetric margins
    const auto lo = nomi::computeWindowLayout(nomi::ModePref::Auto, false);
    assert(lo.btnConnect.x == 18);
    assert(lo.btnTray.x + lo.btnTray.w <= nomi::kClientWidth - 18);
    assert(lo.btnConnect.h == 32 && lo.btnMute.h == 32 && lo.btnRefresh.h == 32 && lo.btnExportDiag.h == 32 &&
           lo.btnTray.h == 32);

    // Paused status copy overrides even transient connected flags and avoids jargon
    nomi::StatusCopyInput in;
    in.paused = true;
    in.usbConnected = true;
    in.wifiConnected = true;
    in.wifiDuplexActive = true;
    in.wifiPaired = true;
    in.mode = nomi::ModePref::Auto;

    nomi::EngineStatus enSt;
    nomi::populatePlainStatusCopy(in, enSt, nomi::ResolvedLanguage::English);
    assert(!enSt.connected);
    assert(enSt.paused);
    assert(enSt.activeTransport == nomi::ActiveTransport::None);
    assert(!enSt.duplexActive);
    assert(enSt.transport == L"Paused");
    assert(enSt.detail == L"Disconnected. Click Connect to resume.");
    assert(enSt.diagnosticDetail == L"paused");
    assertNoForbiddenJargon(enSt.transport);
    assertNoForbiddenJargon(enSt.detail);

    // Pending Wi-Fi pairing overlay must not overwrite paused status copy
    enSt.wifiPaired = true;
    nomi::applyPendingWifiPairingOverlay(enSt, nomi::ModePref::Wifi, L"482 915", nomi::ResolvedLanguage::English);
    assert(enSt.transport == L"Paused");
    assert(enSt.detail == L"Disconnected. Click Connect to resume.");

    nomi::EngineStatus zhSt;
    nomi::populatePlainStatusCopy(in, zhSt, nomi::ResolvedLanguage::Chinese);
    assert(!zhSt.connected);
    assert(zhSt.paused);
    assert(zhSt.transport == L"已暂停");
    assert(zhSt.detail == L"已手动断开，点击「连接」恢复");
    assertNoForbiddenJargon(zhSt.transport);
    assertNoForbiddenJargon(zhSt.detail);

    std::printf("[PASS] Paused status copy and five-button bottom bar geometry\n");
}

void testDynamicTextMeasurementWidthHints() {
    using namespace nomi;

    // Realistic widened English text-measurement hints (e.g. 125%-150% DPI English labels)
    LayoutWidthHints enHints;
    enHints.rbAutoW = 62;
    enHints.rbUsbW = 98;
    enHints.rbWifiW = 112;
    enHints.rbWifiMicW = 90;
    enHints.rbBtW = 94;
    enHints.btnSetupSoundSettingsW = 114;
    enHints.btnSetupVbRepairW = 84;
    enHints.btnSetupUseVbCableW = 126;
    enHints.btnSetupDismissDefaultMicW = 102;
    enHints.btnSetupBtSettingsW = 132;
    enHints.chkEchoW = 172;
    enHints.chkAutostartW = 216;
    enHints.chkMonitorW = 198;

    // 1. Duplex checkboxes wrap cleanly to two columns when three columns exceed kClientWidth
    const WindowLayout loDefDuplex = computeWindowLayout(ModePref::Wifi, false);
    const WindowLayout loEnDuplex = computeWindowLayout(ModePref::Wifi, false, SetupBannerState{}, false, true, false,
                                                        SensorPanelConfig{}, false, enHints);
    assert(loDefDuplex.chkEcho.y == loDefDuplex.chkAutostart.y);
    assert(loDefDuplex.chkAutostart.y == loDefDuplex.chkMonitor.y);
    assert(loEnDuplex.chkEcho.y == loEnDuplex.chkAutostart.y);
    assert(loEnDuplex.chkMonitor.y > loEnDuplex.chkEcho.y);
    assert(loEnDuplex.chkEcho.w >= enHints.chkEchoW);
    assert(loEnDuplex.chkAutostart.w >= enHints.chkAutostartW);
    assert(loEnDuplex.chkMonitor.w >= enHints.chkMonitorW);
    assert(!rectsOverlap(loEnDuplex.chkEcho, loEnDuplex.chkAutostart));
    assert(!rectsOverlap(loEnDuplex.chkAutostart, loEnDuplex.chkMonitor));
    assert(loEnDuplex.chkAutostart.x + loEnDuplex.chkAutostart.w <= kClientWidth - 14);
    assert(loEnDuplex.clientHeight > loDefDuplex.clientHeight);

    // Non-duplex mode also accommodates widened English ChkAutostart without overlap
    const WindowLayout loEnUsb = computeWindowLayout(ModePref::Usb, false, SetupBannerState{}, false, true, false,
                                                     SensorPanelConfig{}, false, enHints);
    assert(loEnUsb.chkAutostart.w >= enHints.chkAutostartW);
    assert(!rectsOverlap(loEnUsb.chkAutostart, loEnUsb.chkMonitor));
    assert(loEnUsb.chkAutostart.x + loEnUsb.chkAutostart.w <= kClientWidth - 14);

    // 2. Setup banner Sound Settings button expands to fit measured English text without overlapping Quick Fix
    const SetupBannerState repairBanner =
        computeSetupBannerState(ModePref::Wifi, true, false, false, VbCableHealthStatus::InputMutedOrLowVolume);
    const WindowLayout loRepair = computeWindowLayout(ModePref::Wifi, false, repairBanner, false, true, false,
                                                      SensorPanelConfig{}, false, enHints);
    assert(loRepair.showBannerVbRepair && loRepair.showBannerSoundSettings);
    assert(loRepair.btnSetupSoundSettings.w >= enHints.btnSetupSoundSettingsW);
    assert(loRepair.btnSetupVbRepair.w >= enHints.btnSetupVbRepairW);
    assert(loRepair.btnSetupVbRepair.x + loRepair.btnSetupVbRepair.w < loRepair.btnSetupSoundSettings.x);

    // 2b. Setup banner Bluetooth Settings button expands to fit measured English text within banner bounds
    const SetupBannerState btBanner = computeSetupBannerState(ModePref::Bluetooth, false, false, false,
                                                              VbCableHealthStatus::Healthy, false, false, true);
    const WindowLayout loBtBanner = computeWindowLayout(ModePref::Bluetooth, false, btBanner, false, true, false,
                                                        SensorPanelConfig{}, false, enHints);
    assert(loBtBanner.showBannerBtPairing);
    assert(loBtBanner.btnSetupBtSettings.w >= enHints.btnSetupBtSettingsW);
    assert(loBtBanner.btnSetupBtSettings.x + loBtBanner.btnSetupBtSettings.w <= 464);
    verifyLayoutGeometry(ModePref::Bluetooth, false, btBanner, false, true, false, false, enHints);

    // 2c. Setup banner route-fix and dismissible default-mic hint rows stay within bounds and never overlap
    const SetupBannerState routeFixBanner =
        computeSetupBannerState(ModePref::Wifi, true, false, false, VbCableHealthStatus::Healthy, false, true, false,
                                /*outputNotVbCable=*/true, /*dismissDefaultMicHint=*/true);
    const WindowLayout loRouteFix = computeWindowLayout(ModePref::Wifi, false, routeFixBanner, false, true, false,
                                                        SensorPanelConfig{}, false, enHints);
    assert(loRouteFix.showBannerUseVbCable);
    assert(!loRouteFix.showBannerSoundSettings && !loRouteFix.showBannerDismissDefaultMic);
    assert(loRouteFix.btnSetupUseVbCable.w >= enHints.btnSetupUseVbCableW);
    assert(loRouteFix.btnSetupUseVbCable.x + loRouteFix.btnSetupUseVbCable.w <= 464);
    assert(shouldDefaultBannerCollapsed(ModePref::Wifi, false, routeFixBanner, loRouteFix.clientHeight - 1, false, true,
                                        false, SensorPanelConfig{}, false, enHints));
    assert(!shouldDefaultBannerCollapsed(ModePref::Wifi, false, routeFixBanner, loRouteFix.clientHeight, false, true,
                                         false, SensorPanelConfig{}, false, enHints));
    verifyLayoutGeometry(ModePref::Wifi, false, routeFixBanner, false, true, false, false, enHints);

    const SetupBannerState defaultMicBanner =
        computeSetupBannerState(ModePref::Wifi, true, false, false, VbCableHealthStatus::Healthy, false, true, false,
                                /*outputNotVbCable=*/false, /*dismissDefaultMicHint=*/false);
    const WindowLayout loDefaultMic = computeWindowLayout(ModePref::Wifi, false, defaultMicBanner, false, true, false,
                                                          SensorPanelConfig{}, false, enHints);
    assert(loDefaultMic.showBannerSoundSettings && loDefaultMic.showBannerDismissDefaultMic);
    assert(loDefaultMic.btnSetupSoundSettings.w >= enHints.btnSetupSoundSettingsW);
    assert(loDefaultMic.btnSetupDismissDefaultMic.w >= enHints.btnSetupDismissDefaultMicW);
    assert(loDefaultMic.btnSetupDismissDefaultMic.x + loDefaultMic.btnSetupDismissDefaultMic.w <
           loDefaultMic.btnSetupSoundSettings.x);
    assert(loDefaultMic.btnSetupSoundSettings.x + loDefaultMic.btnSetupSoundSettings.w <= 464);
    verifyLayoutGeometry(ModePref::Wifi, false, defaultMicBanner, false, true, false, false, enHints);

    // Dismissing default-mic hint collapses the setup banner completely (layoutOffsetY: 96 -> 0)
    const SetupBannerState dismissedBanner =
        computeSetupBannerState(ModePref::Wifi, true, false, false, VbCableHealthStatus::Healthy, false, true, false,
                                /*outputNotVbCable=*/false, /*dismissDefaultMicHint=*/true);
    const WindowLayout loDismissed = computeWindowLayout(ModePref::Wifi, false, dismissedBanner, false, true, false,
                                                         SensorPanelConfig{}, false, enHints);
    assert(defaultMicBanner.layoutOffsetY == 96);
    assert(dismissedBanner.layoutOffsetY == 0);
    assert(!loDismissed.showBanner);
    assert(loDefaultMic.clientHeight - loDismissed.clientHeight == defaultMicBanner.bannerHeight + 6);

    // 3. Zero overlaps across all modes, duplex states, and banners with widened English hints
    for (ModePref m : {ModePref::Auto, ModePref::Usb, ModePref::Wifi, ModePref::WifiMic, ModePref::Bluetooth}) {
        const auto bRepair = computeSetupBannerState(m, true, true, false, VbCableHealthStatus::InputMutedOrLowVolume);
        const auto bSoundOnly =
            computeSetupBannerState(m, true, true, false, VbCableHealthStatus::OutputDisabledOrMissing);
        const auto bBoth = computeSetupBannerState(m, false, true, false);
        verifyLayoutGeometry(m, false, SetupBannerState{}, false, true, false, false, enHints);
        verifyLayoutGeometry(m, false, bRepair, false, true, false, false, enHints);
        verifyLayoutGeometry(m, false, bSoundOnly, false, true, false, false, enHints);
        verifyLayoutGeometry(m, false, bBoth, true, false, false, false, enHints);
        if (m == ModePref::Auto || m == ModePref::Wifi) {
            verifyLayoutGeometry(m, true, SetupBannerState{}, false, true, false, false, enHints);
            verifyLayoutGeometry(m, true, bRepair, true, true, true, false, enHints);
        }
    }

    // 4. Extreme wide radio button hints wrap cleanly to two rows without exceeding kClientWidth
    LayoutWidthHints wideRadios = enHints;
    wideRadios.rbAutoW = 72;
    wideRadios.rbUsbW = 110;
    wideRadios.rbWifiW = 128;
    wideRadios.rbWifiMicW = 108;
    wideRadios.rbBtW = 110;
    const WindowLayout loWideRadios = computeWindowLayout(ModePref::Auto, true, SetupBannerState{}, false, true, false,
                                                          SensorPanelConfig{}, false, wideRadios);
    assert(loWideRadios.rbBt.y > loWideRadios.rbAuto.y);
    verifyLayoutGeometry(ModePref::Auto, true, SetupBannerState{}, false, true, false, false, wideRadios);

    std::printf("[PASS] Dynamic text-measurement width hints, button sizing, and duplex checkbox wrapping\n");
}

void testNoiseLevelSliderConditionalLayout() {
    using namespace nomi;

    for (ModePref m : {ModePref::Auto, ModePref::Usb, ModePref::Wifi, ModePref::WifiMic, ModePref::Bluetooth}) {
        const WindowLayout loOff = computeWindowLayout(m, false);
        const WindowLayout loRnn =
            computeWindowLayout(m, false, SetupBannerState{}, false, true, false, SensorPanelConfig{}, false,
                                LayoutWidthHints{}, NoiseSuppressionMode::Rnnoise);
        const WindowLayout loGate =
            computeWindowLayout(m, false, SetupBannerState{}, false, true, false, SensorPanelConfig{}, false,
                                LayoutWidthHints{}, NoiseSuppressionMode::LegacyGate);
        assert(!loOff.showNoiseLevel);
        assert(loOff.slNoiseLevel.w == 0 && loOff.slNoiseLevel.h == 0);
        assert(loRnn.showNoiseLevel && loGate.showNoiseLevel);
        assert(loRnn.clientHeight == loOff.clientHeight + 30);
        assert(loGate.clientHeight == loOff.clientHeight + 30);
        assert(loRnn.slNoiseLevel.y > loRnn.cbNoiseSupp.y);
        assert(loRnn.slMic.y > loRnn.slNoiseLevel.y);
        verifyLayoutGeometry(m, true, SetupBannerState{}, true, true, false, true, LayoutWidthHints{},
                             NoiseSuppressionMode::Rnnoise);
        verifyLayoutGeometry(m, false, SetupBannerState{}, true, true, false, false, LayoutWidthHints{},
                             NoiseSuppressionMode::LegacyGate);

        verifyLayoutGeometry(m, false, SetupBannerState{}, false, true, false, false, LayoutWidthHints{},
                             NoiseSuppressionMode::Off);
        verifyLayoutGeometry(m, false, SetupBannerState{}, false, true, false, false, LayoutWidthHints{},
                             NoiseSuppressionMode::Rnnoise);
        verifyLayoutGeometry(m, false, SetupBannerState{}, false, true, false, false, LayoutWidthHints{},
                             NoiseSuppressionMode::LegacyGate);
    }

    const SetupBannerState bBoth = computeSetupBannerState(ModePref::Usb, false, true, false);
    const WindowLayout loWithNoise =
        computeWindowLayout(ModePref::Usb, false, bBoth, false, true, false, SensorPanelConfig{}, false,
                            LayoutWidthHints{}, NoiseSuppressionMode::Rnnoise);
    assert(shouldDefaultBannerCollapsed(ModePref::Usb, false, bBoth, loWithNoise.clientHeight - 1, false, true, false,
                                        SensorPanelConfig{}, false, LayoutWidthHints{}, NoiseSuppressionMode::Rnnoise));
    assert(!shouldDefaultBannerCollapsed(ModePref::Usb, false, bBoth, loWithNoise.clientHeight, false, true, false,
                                         SensorPanelConfig{}, false, LayoutWidthHints{},
                                         NoiseSuppressionMode::Rnnoise));

    std::printf("[PASS] Conditional noise level slider layout and banner collapse\n");
}

void testPendingWifiPairingLayoutAutoActivationAndI18n() {
    using namespace nomi;

    // 1. Pending pairing state shows status + Refresh + Cancel/Unpair without overlap, hides Rotate/Edit/Confirm
    const WindowLayout loPending =
        computeWindowLayout(ModePref::Wifi, false, SetupBannerState{}, false, /*wifiPaired=*/true, false,
                            SensorPanelConfig{}, false, LayoutWidthHints{}, NoiseSuppressionMode::Off,
                            /*wifiPairingPending=*/true);
    assert(loPending.showWifi);
    assert(loPending.showWifiPendingPairControls);
    assert(!loPending.showWifiPairedControls);
    assert(!loPending.showWifiUnpairedControls);
    assert(loPending.lblWifiPairStatus.w > 0);
    assert(loPending.btnWifiPairRefresh.w > 0);
    assert(loPending.btnWifiUnpair.w > 0);
    assert(loPending.btnWifiRotateKey.w == 0);
    assert(loPending.edWifiPairCode.w == 0);
    assert(loPending.btnWifiPairConfirm.w == 0);
    assert(!rectsOverlap(loPending.lblWifiPair, loPending.lblWifiPairStatus));
    assert(!rectsOverlap(loPending.lblWifiPairStatus, loPending.btnWifiPairRefresh));
    assert(!rectsOverlap(loPending.btnWifiPairRefresh, loPending.btnWifiUnpair));

    // 2. Auto-activation gating triggers only on visible explicit Wi-Fi mode unpaired entry (never Auto or minimized)
    assert(shouldAutoActivateWifiPairingForMode(ModePref::Wifi));
    assert(shouldAutoActivateWifiPairingForMode(ModePref::WifiMic));
    assert(!shouldAutoActivateWifiPairingForMode(ModePref::Auto));
    assert(!shouldAutoActivateWifiPairingForMode(ModePref::Usb));
    assert(!shouldAutoActivateWifiPairingForMode(ModePref::Bluetooth));
    assert(shouldAutoActivateWifiPairingCode(ModePref::Wifi, true, true, false, false, false, false));
    assert(shouldAutoActivateWifiPairingCode(ModePref::WifiMic, true, true, false, false, false, false));
    assert(!shouldAutoActivateWifiPairingCode(ModePref::Auto, true, true, false, false, false, false));
    assert(!shouldAutoActivateWifiPairingCode(ModePref::Auto, true, false, false, false, false, false));
    assert(!shouldAutoActivateWifiPairingCode(ModePref::Wifi, true, false, false, false, false, false));
    assert(!shouldAutoActivateWifiPairingCode(ModePref::Wifi, false, true, false, false, false, false));
    assert(!shouldAutoActivateWifiPairingCode(ModePref::Wifi, true, true, true, false, false, false));
    assert(!shouldAutoActivateWifiPairingCode(ModePref::Wifi, true, true, false, true, false, false));
    assert(!shouldAutoActivateWifiPairingCode(ModePref::Wifi, true, true, false, false, true, false));
    assert(!shouldAutoActivateWifiPairingCode(ModePref::Wifi, true, true, false, false, false, true));

    // 3. Bilingual cancel button and manual-edit hint strings
    assert(std::wstring(tr(StrId::BtnWifiPairCancel, ResolvedLanguage::Chinese)) == L"取消配对");
    assert(std::wstring(tr(StrId::BtnWifiPairCancel, ResolvedLanguage::English)) == L"Cancel");
    assert(containsSubstring(tr(StrId::HintPairCodeEditingNotActive, ResolvedLanguage::Chinese), L"尚未激活"));
    assert(containsSubstring(tr(StrId::HintPairCodeEditingNotActive, ResolvedLanguage::English), L"not active yet"));

    // 3b. Wi-Fi pairing status warning highlight helper covers persist failure and pairing code suppression
    assert(!shouldHighlightWifiPairStatus(/*wifiPaired=*/false, true, true, false));
    assert(!shouldHighlightWifiPairStatus(/*wifiPaired=*/false, true, false, false));
    assert(!shouldHighlightWifiPairStatus(/*wifiPaired=*/false, false, true, false));
    assert(shouldHighlightWifiPairStatus(/*wifiPaired=*/true, /*wifiKeyPersistFailed=*/true, false, false));
    assert(shouldHighlightWifiPairStatus(/*wifiPaired=*/true, /*wifiKeyPersistFailed=*/true, true, true));
    assert(shouldHighlightWifiPairStatus(/*wifiPaired=*/true, false, /*wifiKeySyncPending=*/true,
                                         /*hasPendingPairingCode=*/false));
    assert(!shouldHighlightWifiPairStatus(/*wifiPaired=*/true, false, /*wifiKeySyncPending=*/true,
                                          /*hasPendingPairingCode=*/true));
    assert(!shouldHighlightWifiPairStatus(/*wifiPaired=*/true, false, false, false));

    // 4. Auto-mode USB sync -> unplug (no Wi-Fi connection): display code clears and 1st Unpair click cannot delete
    {
        std::wstring pendingDisplay = L"482 915";
        WifiKeyConfirmState confirm;

        // Step A: Pending pairing code generated in Auto mode
        EngineStatus stPending;
        stPending.wifiPaired = true;
        stPending.wifiPairingPending = true;
        stPending.connected = false;
        stPending.activeTransport = ActiveTransport::None;
        assert(!shouldClearPendingWifiPairingCode(stPending));
        assert(isWifiPairingPendingForUi(stPending));
        assert(shouldAllowSingleClickWifiPairingCancel(stPending));

        // Step B: USB connects and syncs key -> engine clears wifiPairingPending
        EngineStatus stUsbSynced;
        stUsbSynced.wifiPaired = true;
        stUsbSynced.wifiPairingPending = false;
        stUsbSynced.connected = true;
        stUsbSynced.activeTransport = ActiveTransport::Usb;
        assert(shouldClearPendingWifiPairingCode(stUsbSynced));
        if (shouldClearPendingWifiPairingCode(stUsbSynced)) {
            pendingDisplay.clear();
        }
        assert(pendingDisplay.empty());
        assert(!isWifiPairingPendingForUi(stUsbSynced));
        assert(!shouldAllowSingleClickWifiPairingCancel(stUsbSynced));

        // Step C: USB unplugged (disconnected, never connected over Wi-Fi)
        EngineStatus stDisconnected;
        stDisconnected.wifiPaired = true;
        stDisconnected.wifiPairingPending = false;
        stDisconnected.connected = false;
        stDisconnected.activeTransport = ActiveTransport::None;
        assert(shouldClearPendingWifiPairingCode(stDisconnected));
        assert(!isWifiPairingPendingForUi(stDisconnected));
        assert(!shouldAllowSingleClickWifiPairingCancel(stDisconnected));

        // Simulate UI Unpair click handler: first click must arm confirmation, NOT invoke unpairWifi()
        bool unpairInvoked = false;
        auto simulateUnpairClick = [&](const EngineStatus& st, uint64_t nowMs) {
            const bool isPendingPair = shouldAllowSingleClickWifiPairingCancel(st);
            if (!isPendingPair && !confirm.onActionClicked(WifiKeyConfirmAction::Unpair, nowMs)) {
                return;
            }
            unpairInvoked = true;
        };
        simulateUnpairClick(stDisconnected, 1000);
        assert(!unpairInvoked);
        assert(confirm.isArmed(WifiKeyConfirmAction::Unpair, 1000));
        // Second click within timeout confirms unpair
        simulateUnpairClick(stDisconnected, 2000);
        assert(unpairInvoked);
    }

    // 5. PC DPAPI save failure distinguishes active session from saved state and surfaces retryable feedback
    {
        EngineStatus stSaveFail;
        stSaveFail.wifiPaired = true;
        stSaveFail.wifiPairingPending = true;
        stSaveFail.wifiKeyPersistFailed = true;
        stSaveFail.wifiKeyIdHex = L"ABCDEF123456";
        stSaveFail.connected = true;
        stSaveFail.activeTransport = ActiveTransport::WifiDuplex;

        assert(shouldClearPendingWifiPairingCode(stSaveFail));
        assert(!isWifiPairingPendingForUi(stSaveFail));
        assert(!shouldAllowSingleClickWifiPairingCancel(stSaveFail));

        assert(formatWifiPairStatusLabel(true, L"ABCDEF123456", L"", false, ResolvedLanguage::Chinese, true) ==
               L"已配对 (ABCDEF12) · 未保存");
        assert(formatWifiPairStatusLabel(true, L"ABCDEF123456", L"", false, ResolvedLanguage::English, true) ==
               L"Paired (ABCDEF12) · Not Saved");
        assert(formatWifiPairStatusLabel(true, L"", L"", false, ResolvedLanguage::Chinese, true) == L"已配对 · 未保存");
        assert(formatWifiPairStatusLabel(true, L"", L"", false, ResolvedLanguage::English, true) ==
               L"Paired · Not Saved");

        const auto footerZh = resolveStatusFooter(stSaveFail, L"", false, ResolvedLanguage::Chinese);
        assert(footerZh.tone == StatusFooterTone::Error);
        assert(containsSubstring(footerZh.text, L"重试保存"));
        const auto footerEn = resolveStatusFooter(stSaveFail, L"", false, ResolvedLanguage::English);
        assert(footerEn.tone == StatusFooterTone::Error);
        assert(containsSubstring(footerEn.text, L"Retry Save"));

        assert(std::wstring(tr(StrId::BtnWifiRetrySave, ResolvedLanguage::Chinese)) == L"重试保存");
        assert(std::wstring(tr(StrId::BtnWifiRetrySave, ResolvedLanguage::English)) == L"Retry Save");
        assert(containsSubstring(formatPlainDiagnosticError(L"WIFI_PSK_SAVE_FAIL", ResolvedLanguage::Chinese),
                                 L"重试保存"));
        assert(containsSubstring(formatPlainDiagnosticError(L"WIFI_PSK_SAVE_FAIL", ResolvedLanguage::English),
                                 L"Retry Save"));

        // Even if a pairing code display string is passed, save failure must NEVER be shadowed by waiting-for-code hint
        const auto footerSaveFailWithCode =
            resolveStatusFooter(stSaveFail, L"", false, ResolvedLanguage::Chinese, L"123 456");
        assert(footerSaveFailWithCode.tone == StatusFooterTone::Error);
        assert(containsSubstring(footerSaveFailWithCode.text, L"重试保存"));
        assert(!containsSubstring(footerSaveFailWithCode.text, L"123 456"));
    }

    // 6. Pending pairing footer hint is generated ONLY in active pending state (no 6s validationHint residual),
    //    and wifiKeyPersistInFlight disables single-click cancel and hides the pending code hint immediately.
    {
        EngineStatus stPending;
        stPending.vbcableFound = true;
        stPending.wifiPaired = true;
        stPending.wifiPairingPending = true;
        stPending.wifiPskGeneration = 5;

        const auto footerPendingZh = resolveStatusFooter(stPending, L"", false, ResolvedLanguage::Chinese, L"123 456");
        assert(footerPendingZh.tone == StatusFooterTone::Warning);
        assert(containsSubstring(footerPendingZh.text, L"正在等待手表输入配对码"));
        assert(containsSubstring(footerPendingZh.text, L"123 456"));

        const auto footerPendingEn = resolveStatusFooter(stPending, L"", false, ResolvedLanguage::English, L"123 456");
        assert(footerPendingEn.tone == StatusFooterTone::Warning);
        assert(containsSubstring(footerPendingEn.text, L"Waiting for watch to enter code"));
        assert(containsSubstring(footerPendingEn.text, L"123 456"));

        // Once persistence is in-flight, single-click cancel is disabled and waiting-for-code hint disappears
        EngineStatus stInFlight = stPending;
        stInFlight.wifiKeyPersistInFlight = true;
        assert(!isWifiPairingPendingForUi(stInFlight));
        assert(!shouldAllowSingleClickWifiPairingCancel(stInFlight));
        assert(shouldClearPendingWifiPairingCode(stInFlight));
        const auto footerInFlight = resolveStatusFooter(stInFlight, L"", false, ResolvedLanguage::Chinese, L"123 456");
        assert(!containsSubstring(footerInFlight.text, L"正在等待手表输入配对码"));
        assert(!containsSubstring(footerInFlight.text, L"123 456"));

        // Once confirmed (wifiPairingPending=false), waiting-for-code hint is not shown even if code string were passed
        EngineStatus stConfirmed = stPending;
        stConfirmed.wifiPairingPending = false;
        const auto footerConfirmed =
            resolveStatusFooter(stConfirmed, L"", false, ResolvedLanguage::Chinese, L"123 456");
        assert(footerConfirmed.tone == StatusFooterTone::Subtle);
        assert(!containsSubstring(footerConfirmed.text, L"正在等待手表输入配对码"));
    }

    std::printf("[PASS] Pending Wi-Fi pairing layout, auto-activation gating, USB-sync confirm, and save-failure UI\n");
}

void testLocalMonitorTopFooterConsistencyAndRecovery() {
    auto evalDuplexSnapshot = [](bool monActive, bool monSuppressed, bool monPlaying, const std::wstring& errCode,
                                 nomi::ResolvedLanguage lang) {
        nomi::EngineStatus st;
        st.vbcableFound = true;
        st.localMonitorActive = monActive;
        st.localMonitorSuppressed = monSuppressed;
        st.localMonitorPlaying = monActive && !monSuppressed && monPlaying;
        st.errorCode = errCode;

        nomi::StatusCopyInput in;
        in.wifiConnected = true;
        in.wifiDuplexActive = true;
        in.wifiPeerIp = L"192.168.1.42";
        in.localMonitorActive = st.localMonitorActive;
        in.localMonitorSuppressed = st.localMonitorSuppressed;
        in.localMonitorPlaying = st.localMonitorPlaying;
        in.errorCode = st.errorCode;

        nomi::populatePlainStatusCopy(in, st, lang);
        const auto footer = nomi::resolveStatusFooter(st, L"", false, lang);
        return std::make_pair(st, footer);
    };

    for (nomi::ResolvedLanguage lang : {nomi::ResolvedLanguage::Chinese, nomi::ResolvedLanguage::English}) {
        const std::wstring topActiveClaim =
            (lang == nomi::ResolvedLanguage::Chinese) ? L"本机试音中" : L"Local monitor active";
        const std::wstring footerActiveClaim =
            (lang == nomi::ResolvedLanguage::Chinese) ? L"本机试音中" : L"Local speaker monitor active";

        // 1. Same-endpoint suppression -> pending reopen -> recovery -> disable
        {
            const auto [stSup, fSup] = evalDuplexSnapshot(true, true, false, L"", lang);
            assert(stSup.detail == nomi::tr(nomi::StrId::StatusWifiDuplexWatchSpeakerPaused, lang));
            assert(!containsSubstring(stSup.detail, topActiveClaim));
            assert(fSup.tone == nomi::StatusFooterTone::Warning);
            assert(fSup.text == nomi::tr(nomi::StrId::FooterMonitorSuppressed, lang));

            // Even if playing flag were transiently true while suppressed, top & footer stay suppressed/paused
            const auto [stSupRace, fSupRace] = evalDuplexSnapshot(true, true, true, L"", lang);
            assert(stSupRace.detail == nomi::tr(nomi::StrId::StatusWifiDuplexWatchSpeakerPaused, lang));
            assert(!containsSubstring(stSupRace.detail, topActiveClaim));
            assert(fSupRace.tone == nomi::StatusFooterTone::Warning);
            assert(fSupRace.text == nomi::tr(nomi::StrId::FooterMonitorSuppressed, lang));

            // Monitor switched off conflicting endpoint, opening new stream (not yet playing)
            const auto [stOpening, fOpening] = evalDuplexSnapshot(true, false, false, L"", lang);
            assert(stOpening.detail == nomi::tr(nomi::StrId::StatusWifiDuplexWatchSpeakerPaused, lang));
            assert(!containsSubstring(stOpening.detail, topActiveClaim));
            assert(fOpening.tone == nomi::StatusFooterTone::Warning);
            assert(fOpening.text == nomi::tr(nomi::StrId::FooterWatchSpeakerPaused, lang));
            assert(!containsSubstring(fOpening.text, footerActiveClaim));

            // Recovered: stream started playing on distinct endpoint
            const auto [stRec, fRec] = evalDuplexSnapshot(true, false, true, L"", lang);
            assert(stRec.detail == nomi::tr(nomi::StrId::StatusWifiDuplexMonitorPaused, lang));
            assert(containsSubstring(stRec.detail, topActiveClaim));
            assert(fRec.tone == nomi::StatusFooterTone::Warning);
            assert(fRec.text == nomi::tr(nomi::StrId::FooterMonitorPausesWatchSpeaker, lang));
            assert(containsSubstring(fRec.text, footerActiveClaim));

            // Monitor disabled: back to normal Wi-Fi Duplex connected
            const auto [stOff, fOff] = evalDuplexSnapshot(false, false, false, L"", lang);
            assert(stOff.detail == nomi::tr(nomi::StrId::StatusWifiDuplexConnected, lang));
            assert(fOff.tone == nomi::StatusFooterTone::Subtle);
            assert(fOff.text == nomi::tr(nomi::StrId::FooterVirtualMicReady, lang));
        }

        // 2. Device open failure -> recovery -> disable
        {
            const auto [stFail, fFail] = evalDuplexSnapshot(true, false, false, L"WASAPI_MONITOR_OPEN_FAIL", lang);
            assert(stFail.detail == nomi::tr(nomi::StrId::StatusWifiDuplexWatchSpeakerPaused, lang));
            assert(!containsSubstring(stFail.detail, topActiveClaim));
            assert(fFail.tone == nomi::StatusFooterTone::Error);
            assert(fFail.text == nomi::tr(nomi::StrId::ErrWasapiMonitorOpenFail, lang));
            assertNoRawFooterCodes(fFail.text);

            // Even if playing flag were stale alongside WASAPI_MONITOR_OPEN_FAIL, top must not claim active
            const auto [stFailRace, fFailRace] =
                evalDuplexSnapshot(true, false, true, L"WASAPI_MONITOR_OPEN_FAIL", lang);
            assert(stFailRace.detail == nomi::tr(nomi::StrId::StatusWifiDuplexWatchSpeakerPaused, lang));
            assert(!containsSubstring(stFailRace.detail, topActiveClaim));
            assert(fFailRace.tone == nomi::StatusFooterTone::Error);
            assert(fFailRace.text == nomi::tr(nomi::StrId::ErrWasapiMonitorOpenFail, lang));

            // Recovered after device reselected / reopened successfully
            const auto [stRec, fRec] = evalDuplexSnapshot(true, false, true, L"", lang);
            assert(stRec.detail == nomi::tr(nomi::StrId::StatusWifiDuplexMonitorPaused, lang));
            assert(containsSubstring(stRec.detail, topActiveClaim));
            assert(fRec.tone == nomi::StatusFooterTone::Warning);
            assert(fRec.text == nomi::tr(nomi::StrId::FooterMonitorPausesWatchSpeaker, lang));
            assert(containsSubstring(fRec.text, footerActiveClaim));

            // Monitor disabled after failure/recovery
            const auto [stOff, fOff] = evalDuplexSnapshot(false, false, false, L"", lang);
            assert(stOff.detail == nomi::tr(nomi::StrId::StatusWifiDuplexConnected, lang));
            assert(fOff.tone == nomi::StatusFooterTone::Subtle);
            assert(fOff.text == nomi::tr(nomi::StrId::FooterVirtualMicReady, lang));
        }
    }

    std::printf("[PASS] Local monitor top/footer consistency across suppression, open failure, playback & recovery\n");
}

void testTieredFeedbackDismissDefaultMicVbRepairAndHotkeyWarningLayout() {
    using nomi::ResolvedLanguage;
    using nomi::StatusFeedbackState;
    using nomi::StatusFeedbackTier;
    using nomi::StatusFooterTone;

    // 1. Tiered feedback lifecycle: transient expires at 6000 ms; persistent survives indefinitely until cleared
    {
        StatusFeedbackState fb;
        assert(!fb.isActive(0));
        fb.setTransient(L"Global mute hotkey enabled (Ctrl+Shift+M)", 1000ULL, StatusFooterTone::Warning);
        assert(fb.tier == StatusFeedbackTier::Transient);
        assert(fb.isActive(1000ULL));
        assert(fb.isActive(6999ULL));
        assert(!fb.isActive(7000ULL));

        // Persistent error (e.g. startup --minimized hotkey conflict or VB-Cable repair failure) never auto-expires
        fb.setPersistent(L"Hint: Global hotkey Ctrl+Shift+M is in use", StatusFooterTone::Error);
        assert(fb.tier == StatusFeedbackTier::Persistent);
        assert(fb.isActive(0ULL));
        assert(fb.isActive(7000ULL));
        assert(fb.isActive(600000ULL));

        nomi::EngineStatus st;
        st.vbcableFound = true;
        st.outputIsVbCable = true;
        st.vbCableHealth.status = nomi::VbCableHealthStatus::Healthy;
        const auto errFooter = nomi::resolveStatusFooter(st, fb.text, fb.isActive(600000ULL), ResolvedLanguage::English,
                                                         L"", false, fb.tone);
        assert(errFooter.tone == StatusFooterTone::Error);
        assert(errFooter.text == fb.text);

        fb.clear();
        assert(!fb.isActive(600000ULL));
        const auto readyFooter = nomi::resolveStatusFooter(st, fb.text, fb.isActive(600000ULL),
                                                           ResolvedLanguage::English, L"", false, fb.tone);
        assert(readyFooter.tone == StatusFooterTone::Subtle);
        assert(readyFooter.text == nomi::tr(nomi::StrId::FooterVirtualMicReady, ResolvedLanguage::English));
    }

    // 2. dismissDefaultMicHint = true suppresses FooterVbNotDefaultMic in both EN and ZH
    for (ResolvedLanguage lang : {ResolvedLanguage::English, ResolvedLanguage::Chinese}) {
        nomi::EngineStatus st;
        st.vbcableFound = true;
        st.outputIsVbCable = true;
        st.vbCableHealth.status = nomi::VbCableHealthStatus::Healthy;
        st.vbCableHealth.probed = true;
        st.vbCableHealth.outputIsDefaultConsole = false;
        st.vbCableHealth.outputIsDefaultComm = false;
        assert(st.vbCableHealth.needsDefaultCaptureHint());

        const auto withHint = nomi::resolveStatusFooter(st, L"", false, lang, L"", /*dismissDefaultMicHint=*/false);
        assert(withHint.tone == StatusFooterTone::Subtle);
        assert(withHint.text == nomi::tr(nomi::StrId::FooterVbNotDefaultMic, lang));

        const auto dismissed = nomi::resolveStatusFooter(st, L"", false, lang, L"", /*dismissDefaultMicHint=*/true);
        assert(dismissed.tone == StatusFooterTone::Subtle);
        assert(dismissed.text == nomi::tr(nomi::StrId::FooterVirtualMicReady, lang));
    }

    // 3. VB-Cable repair HRESULT error mapper returns human-readable guidance without raw "hr=0x"
    {
        const uint32_t sampleHrs[] = {
            0x80070005u, // E_ACCESSDENIED
            0x800702E4u, // ERROR_ELEVATION_REQUIRED
            0x80070490u, // E_NOTFOUND
            0x88890004u, // AUDCLNT_E_DEVICE_INVALIDATED
            0x8889000Au, // AUDCLNT_E_DEVICE_IN_USE
            0x88890010u, // AUDCLNT_E_SERVICE_NOT_RUNNING
            0x80004005u, // E_FAIL (generic)
        };
        for (ResolvedLanguage lang : {ResolvedLanguage::English, ResolvedLanguage::Chinese}) {
            for (uint32_t hr : sampleHrs) {
                const std::wstring msg = nomi::formatVbCableRepairErrorHint(hr, lang);
                assert(!msg.empty());
                assert(!containsSubstring(msg, L"hr=0x"));
                assert(!containsSubstring(msg, L"0x"));
                assertNoForbiddenJargon(msg);
            }
            assert(nomi::formatVbCableRepairErrorHint(0x80070005u, lang) ==
                   nomi::tr(nomi::StrId::HintVbRepairErrAccessDenied, lang));
            assert(nomi::formatVbCableRepairErrorHint(0x80070490u, lang) ==
                   nomi::tr(nomi::StrId::HintVbRepairErrDeviceMissing, lang));
            assert(nomi::formatVbCableRepairErrorHint(0x8889000Au, lang) ==
                   nomi::tr(nomi::StrId::HintVbRepairErrDeviceBusy, lang));
            assert(nomi::formatVbCableRepairErrorHint(0x80004005u, lang) ==
                   nomi::tr(nomi::StrId::HintVbRepairErrGeneric, lang));
        }
    }

    // 4. Inline hotkey warning & expanded 2-line header card geometry across modes and tight height limits
    {
        nomi::HotkeyBinding defBinding;
        assert(nomi::parseHotkeyString(nomi::kDefaultMuteHotkey, defBinding));
        const nomi::HotkeyUiStatus conflictSt{nomi::HotkeyHealthStatus::Conflict, defBinding};
        const nomi::HotkeyUiStatus regFailSt{nomi::HotkeyHealthStatus::RegisterFailed, defBinding};
        const nomi::HotkeyUiStatus activeSt{nomi::HotkeyHealthStatus::Active, {}};

        for (ResolvedLanguage lang : {ResolvedLanguage::English, ResolvedLanguage::Chinese}) {
            assert(nomi::formatHotkeyInlineWarning(activeSt, lang).empty());
            const std::wstring conflictWarn = nomi::formatHotkeyInlineWarning(conflictSt, lang);
            const std::wstring regFailWarn = nomi::formatHotkeyInlineWarning(regFailSt, lang);
            assert(containsSubstring(conflictWarn, L"Ctrl+Shift+M"));
            assert(containsSubstring(regFailWarn, L"Ctrl+Shift+M"));
            assert(conflictWarn != regFailWarn);
        }

        const nomi::SensorPanelConfig fullSensors{true, true, true};

        for (nomi::ModePref mode : {nomi::ModePref::Auto, nomi::ModePref::Usb, nomi::ModePref::Wifi,
                                    nomi::ModePref::WifiMic, nomi::ModePref::Bluetooth}) {
            const nomi::SetupBannerState modeBanner = nomi::computeSetupBannerState(
                mode, /*vbcableFound=*/false, /*adbMissing=*/true, /*collapsed=*/false,
                nomi::VbCableHealthStatus::MissingDriver, /*watchAppMissing=*/true, /*outputNotDefaultCapture=*/false,
                /*btPairingMissing=*/false, /*outputNotVbCable=*/false, /*dismissDefaultMicHint=*/false);
            for (bool duplex : {false, true}) {
                const auto loNormal = nomi::computeWindowLayout(
                    mode, duplex, modeBanner, /*localMonitorEnabled=*/true, /*wifiPaired=*/true,
                    /*showWifiMismatch=*/true, fullSensors, /*showTelemetry=*/true, nomi::LayoutWidthHints{},
                    nomi::NoiseSuppressionMode::Rnnoise, /*wifiPairingPending=*/false, /*showHotkeyWarning=*/false);
                const auto loWarn = nomi::computeWindowLayout(
                    mode, duplex, modeBanner, /*localMonitorEnabled=*/true, /*wifiPaired=*/true,
                    /*showWifiMismatch=*/true, fullSensors, /*showTelemetry=*/true, nomi::LayoutWidthHints{},
                    nomi::NoiseSuppressionMode::Rnnoise, /*wifiPairingPending=*/false, /*showHotkeyWarning=*/true);

                assert(loWarn.clientWidth == nomi::kClientWidth);
                assert(loWarn.headerHeight ==
                       (loWarn.showSpeakerMeter ? nomi::kHeaderHeightDuplex : nomi::kHeaderHeightCompact));
                assert(!loNormal.showHotkeyWarning && loNormal.lblMuteHotkeyWarn.h == 0);
                assert(loWarn.showHotkeyWarning && loWarn.lblMuteHotkeyWarn.h > 0 && loWarn.lblMuteHotkeyWarn.w > 0);
                assert(loWarn.lblMuteHotkeyWarn.x >= 0 &&
                       loWarn.lblMuteHotkeyWarn.x + loWarn.lblMuteHotkeyWarn.w <= loWarn.clientWidth);
                assert(loWarn.lblMuteHotkeyWarn.y >= loWarn.hkMute.y + loWarn.hkMute.h);
                assert(loWarn.lblMuteHotkeyWarn.y + loWarn.lblMuteHotkeyWarn.h <= loWarn.btnConnect.y);
                assert(!rectsOverlap(loWarn.lblMuteHotkeyWarn, loWarn.hkMute));
                assert(!rectsOverlap(loWarn.lblMuteHotkeyWarn, loWarn.btnMuteHotkeyApply));
                assert(!rectsOverlap(loWarn.lblMuteHotkeyWarn, loWarn.btnMuteHotkeyClear));
                assert(!rectsOverlap(loWarn.lblMuteHotkeyWarn, loWarn.btnConnect));
                assert(!rectsOverlap(loWarn.lblMuteHotkeyWarn, loWarn.btnTray));
                assert(loWarn.clientHeight == loNormal.clientHeight + 20);

                // Tight maxClientHeight between normal and warning triggers banner auto-collapse
                const bool collapseNormal = nomi::shouldDefaultBannerCollapsed(
                    mode, duplex, modeBanner, loNormal.clientHeight, /*localMonitorEnabled=*/true, /*wifiPaired=*/true,
                    /*showWifiMismatch=*/true, fullSensors, /*showTelemetry=*/true, nomi::LayoutWidthHints{},
                    nomi::NoiseSuppressionMode::Rnnoise, /*wifiPairingPending=*/false, /*showHotkeyWarning=*/false);
                const bool collapseWarn = nomi::shouldDefaultBannerCollapsed(
                    mode, duplex, modeBanner, loNormal.clientHeight, /*localMonitorEnabled=*/true, /*wifiPaired=*/true,
                    /*showWifiMismatch=*/true, fullSensors, /*showTelemetry=*/true, nomi::LayoutWidthHints{},
                    nomi::NoiseSuppressionMode::Rnnoise, /*wifiPairingPending=*/false, /*showHotkeyWarning=*/true);
                assert(!collapseNormal);
                assert(collapseWarn);
            }
        }
    }

    std::printf("[PASS] Tiered feedback, dismissDefaultMicHint footer sync, VB-Cable error map & hotkey warn layout\n");
}

void testWifiKeyConfirmFeedbackLifecycle() {
    using nomi::ResolvedLanguage;
    using nomi::StatusFeedbackState;
    using nomi::StatusFooterTone;
    using nomi::WifiKeyConfirmAction;
    using nomi::WifiKeyConfirmState;

    nomi::EngineStatus diagSt;
    diagSt.vbcableFound = true;
    diagSt.outputIsVbCable = true;
    diagSt.vbCableHealth.status = nomi::VbCableHealthStatus::Healthy;
    diagSt.errorCode = L"UDP_BIND_FAIL";

    for (ResolvedLanguage lang : {ResolvedLanguage::English, ResolvedLanguage::Chinese}) {
        const std::wstring expectedDiag = nomi::tr(nomi::StrId::ErrUdpBindFail, lang);

        struct ConfirmCase {
            WifiKeyConfirmAction action;
            nomi::StrId idleLabelId;
            nomi::StrId armedLabelId;
            nomi::StrId hintId;
        };
        const ConfirmCase cases[] = {
            {WifiKeyConfirmAction::RotateKey, nomi::StrId::BtnWifiRotateKey, nomi::StrId::BtnWifiConfirmRotate,
             nomi::StrId::HintConfirmRotateUsb},
            {WifiKeyConfirmAction::RotateKey, nomi::StrId::BtnWifiRotateKey, nomi::StrId::BtnWifiConfirmRotate,
             nomi::StrId::HintConfirmRotateNoUsb},
            {WifiKeyConfirmAction::Unpair, nomi::StrId::BtnWifiUnpair, nomi::StrId::BtnWifiConfirmUnpair,
             nomi::StrId::HintConfirmUnpairUsb},
            {WifiKeyConfirmAction::Unpair, nomi::StrId::BtnWifiUnpair, nomi::StrId::BtnWifiConfirmUnpair,
             nomi::StrId::HintConfirmUnpairNoUsb},
        };

        for (const auto& c : cases) {
            // 1. Boundary transitions at +4999 ms, +5000 ms, +5001 ms: button and footer stay synchronized
            {
                WifiKeyConfirmState confirm;
                StatusFeedbackState feedback;
                const uint64_t t0 = 10000ULL;
                const std::wstring confirmHint = nomi::tr(c.hintId, lang);
                const std::wstring idleBtn = nomi::tr(c.idleLabelId, lang);
                const std::wstring armed1sBtn = std::wstring(nomi::tr(c.armedLabelId, lang)) + L" (1s)";

                assert(!confirm.onActionClicked(c.action, t0));
                feedback.setPersistent(confirmHint, StatusFooterTone::Warning);

                // 4999 ms: still armed (1s left) and footer shows confirm hint
                assert(!nomi::expireWifiKeyConfirmAndSyncFeedback(confirm, feedback, t0 + 4999ULL, lang));
                assert(confirm.isArmed(c.action, t0 + 4999ULL));
                assert(confirm.buttonLabel(c.action, t0 + 4999ULL, lang) == armed1sBtn);
                assert(feedback.isActive(t0 + 4999ULL));
                const auto foot4999 = nomi::resolveStatusFooter(diagSt, feedback.text, feedback.isActive(t0 + 4999ULL),
                                                                lang, L"", false, feedback.tone);
                assert(foot4999.tone == StatusFooterTone::Warning);
                assert(foot4999.text == confirmHint);

                // 5000 ms: expireIfNeeded() returns true -> button reverts and confirm hint clears, revealing diag
                assert(nomi::expireWifiKeyConfirmAndSyncFeedback(confirm, feedback, t0 + 5000ULL, lang));
                assert(!confirm.isAnyArmed(t0 + 5000ULL));
                assert(confirm.buttonLabel(c.action, t0 + 5000ULL, lang) == idleBtn);
                assert(!feedback.isActive(t0 + 5000ULL));
                assert(feedback.text.empty());
                const auto foot5000 = nomi::resolveStatusFooter(diagSt, feedback.text, feedback.isActive(t0 + 5000ULL),
                                                                lang, L"", false, feedback.tone);
                assert(foot5000.tone == StatusFooterTone::Error);
                assert(foot5000.text == expectedDiag);

                // 5001 ms: remains disarmed, button idle, and underlying diagnostic remains visible
                assert(!nomi::expireWifiKeyConfirmAndSyncFeedback(confirm, feedback, t0 + 5001ULL, lang));
                assert(!confirm.isAnyArmed(t0 + 5001ULL));
                assert(confirm.buttonLabel(c.action, t0 + 5001ULL, lang) == idleBtn);
                assert(!feedback.isActive(t0 + 5001ULL));
                const auto foot5001 = nomi::resolveStatusFooter(diagSt, feedback.text, feedback.isActive(t0 + 5001ULL),
                                                                lang, L"", false, feedback.tone);
                assert(foot5001.tone == StatusFooterTone::Error);
                assert(foot5001.text == expectedDiag);
            }

            // 2. Active cancel / disarm before expiry clears that action's confirm hint immediately
            {
                WifiKeyConfirmState confirm;
                StatusFeedbackState feedback;
                const uint64_t t0 = 20000ULL;
                assert(!confirm.onActionClicked(c.action, t0));
                feedback.setPersistent(nomi::tr(c.hintId, lang), StatusFooterTone::Warning);

                assert(nomi::disarmWifiKeyConfirmAndSyncFeedback(confirm, feedback, lang));
                assert(!confirm.isAnyArmed(t0 + 1000ULL));
                assert(confirm.buttonLabel(c.action, t0 + 1000ULL, lang) == nomi::tr(c.idleLabelId, lang));
                assert(!feedback.isActive(t0 + 1000ULL));
                const auto footAfterDisarm = nomi::resolveStatusFooter(
                    diagSt, feedback.text, feedback.isActive(t0 + 1000ULL), lang, L"", false, feedback.tone);
                assert(footAfterDisarm.tone == StatusFooterTone::Error);
                assert(footAfterDisarm.text == expectedDiag);
            }

            // 3. Second-click confirmation clears that action's confirm hint without touching other messages
            {
                WifiKeyConfirmState confirm;
                StatusFeedbackState feedback;
                const uint64_t t0 = 25000ULL;
                assert(!confirm.onActionClicked(c.action, t0));
                feedback.setPersistent(nomi::tr(c.hintId, lang), StatusFooterTone::Warning);
                assert(confirm.onActionClicked(c.action, t0 + 1500ULL));
                assert(nomi::clearWifiKeyConfirmFeedback(feedback, c.action, lang));
                assert(!feedback.isActive(t0 + 1500ULL));
            }

            // 4. Replaced by a new error from another source: expiry at 5000 ms preserves the new error
            {
                WifiKeyConfirmState confirm;
                StatusFeedbackState feedback;
                const uint64_t t0 = 30000ULL;
                const std::wstring otherError = nomi::formatVbCableRepairErrorHint(0x80070005u, lang);

                assert(!confirm.onActionClicked(c.action, t0));
                feedback.setPersistent(nomi::tr(c.hintId, lang), StatusFooterTone::Warning);
                feedback.setPersistent(otherError, StatusFooterTone::Error);

                // 4999 ms: button still armed, footer shows new error
                assert(!nomi::expireWifiKeyConfirmAndSyncFeedback(confirm, feedback, t0 + 4999ULL, lang));
                assert(confirm.isArmed(c.action, t0 + 4999ULL));
                assert(feedback.text == otherError);

                // 5000 ms: confirm disarms and button reverts, but new error from another source is preserved
                assert(!nomi::expireWifiKeyConfirmAndSyncFeedback(confirm, feedback, t0 + 5000ULL, lang));
                assert(!confirm.isAnyArmed(t0 + 5000ULL));
                assert(confirm.buttonLabel(c.action, t0 + 5000ULL, lang) == nomi::tr(c.idleLabelId, lang));
                assert(feedback.isActive(t0 + 5000ULL));
                const auto foot5000 = nomi::resolveStatusFooter(diagSt, feedback.text, feedback.isActive(t0 + 5000ULL),
                                                                lang, L"", false, feedback.tone);
                assert(foot5000.tone == StatusFooterTone::Error);
                assert(foot5000.text == otherError);

                // 5001 ms: new error remains preserved
                assert(!nomi::expireWifiKeyConfirmAndSyncFeedback(confirm, feedback, t0 + 5001ULL, lang));
                assert(feedback.isActive(t0 + 5001ULL));
                const auto foot5001 = nomi::resolveStatusFooter(diagSt, feedback.text, feedback.isActive(t0 + 5001ULL),
                                                                lang, L"", false, feedback.tone);
                assert(foot5001.tone == StatusFooterTone::Error);
                assert(foot5001.text == otherError);
            }

            // 5. Replaced by a new error from another source: active disarm preserves the new error
            {
                WifiKeyConfirmState confirm;
                StatusFeedbackState feedback;
                const uint64_t t0 = 40000ULL;
                const std::wstring otherError = nomi::tr(nomi::StrId::HintInvalidPort, lang);

                assert(!confirm.onActionClicked(c.action, t0));
                feedback.setPersistent(nomi::tr(c.hintId, lang), StatusFooterTone::Warning);
                feedback.setPersistent(otherError, StatusFooterTone::Warning);

                assert(!nomi::disarmWifiKeyConfirmAndSyncFeedback(confirm, feedback, lang));
                assert(!confirm.isAnyArmed(t0 + 500ULL));
                assert(confirm.buttonLabel(c.action, t0 + 500ULL, lang) == nomi::tr(c.idleLabelId, lang));
                assert(feedback.isActive(t0 + 500ULL));
                const auto footAfterDisarm = nomi::resolveStatusFooter(
                    diagSt, feedback.text, feedback.isActive(t0 + 500ULL), lang, L"", false, feedback.tone);
                assert(footAfterDisarm.tone == StatusFooterTone::Warning);
                assert(footAfterDisarm.text == otherError);
            }
        }
    }

    std::printf(
        "[PASS] Wi-Fi key confirm expiry (4999/5000/5001 ms), active disarm & error-replacement preservation\n");
}

void testScopedFeedbackRetryAndContextLeave() {
    using nomi::ModePref;
    using nomi::ResolvedLanguage;
    using nomi::StatusFeedbackSource;
    using nomi::StatusFeedbackState;
    using nomi::StatusFooterTone;
    using nomi::WifiKeyConfirmAction;
    using nomi::WifiKeyConfirmState;

    nomi::EngineStatus healthySt;
    healthySt.vbcableFound = true;
    healthySt.outputIsVbCable = true;
    healthySt.vbCableHealth.status = nomi::VbCableHealthStatus::Healthy;

    nomi::EngineStatus deviceErrSt = healthySt;
    deviceErrSt.errorCode = L"WASAPI_OPEN_FAIL";

    nomi::EngineStatus keySaveErrSt = healthySt;
    keySaveErrSt.wifiPaired = true;
    keySaveErrSt.wifiKeyPersistFailed = true;

    for (ResolvedLanguage lang : {ResolvedLanguage::English, ResolvedLanguage::Chinese}) {
        const std::wstring autostartErr = nomi::tr(nomi::StrId::HintAutostartUpdateFailed, lang);
        const std::wstring readyFooter = nomi::tr(nomi::StrId::FooterVirtualMicReady, lang);
        const std::wstring deviceErrFooter = nomi::tr(nomi::StrId::ErrWasapiOpenFail, lang);
        const std::wstring keySaveErrFooter = nomi::tr(nomi::StrId::FooterWifiKeyPersistFailed, lang);

        // 1. Autostart write failure -> retry success clears stale HintAutostartUpdateFailed and unmasks diagnostics
        {
            StatusFeedbackState feedback;
            const uint64_t t0 = 50000ULL;

            // Success with no prior error is a no-op
            assert(!nomi::syncFeedbackAfterAutostartUpdate(feedback, /*succeeded=*/true, lang));
            assert(!feedback.isActive(t0));

            // Failure sets persistent Error feedback with Autostart source
            assert(nomi::syncFeedbackAfterAutostartUpdate(feedback, /*succeeded=*/false, lang));
            assert(feedback.isActive(t0 + 60000ULL));
            assert(feedback.tone == StatusFooterTone::Error);
            assert(feedback.source == StatusFeedbackSource::Autostart);
            assert(feedback.text == autostartErr);

            // While unresolved, it takes precedence in resolveStatusFooter
            const auto maskedDev = nomi::resolveStatusFooter(deviceErrSt, feedback.text, feedback.isActive(t0), lang,
                                                             L"", false, feedback.tone);
            assert(maskedDev.text == autostartErr);

            // Retry succeeds -> clears HintAutostartUpdateFailed, revealing healthy footer or underlying diagnostics
            assert(nomi::syncFeedbackAfterAutostartUpdate(feedback, /*succeeded=*/true, lang));
            assert(!feedback.isActive(t0 + 1000ULL));
            assert(feedback.text.empty());

            const auto footHealthy = nomi::resolveStatusFooter(
                healthySt, feedback.text, feedback.isActive(t0 + 1000ULL), lang, L"", false, feedback.tone);
            assert(footHealthy.tone == StatusFooterTone::Subtle);
            assert(footHealthy.text == readyFooter);

            const auto footDev = nomi::resolveStatusFooter(deviceErrSt, feedback.text, feedback.isActive(t0 + 1000ULL),
                                                           lang, L"", false, feedback.tone);
            assert(footDev.tone == StatusFooterTone::Error);
            assert(footDev.text == deviceErrFooter);

            const auto footKey = nomi::resolveStatusFooter(keySaveErrSt, feedback.text, feedback.isActive(t0 + 1000ULL),
                                                           lang, L"", false, feedback.tone);
            assert(footKey.tone == StatusFooterTone::Error);
            assert(footKey.text == keySaveErrFooter);
        }

        // 2. Autostart retry success does NOT clear a newer error from another source
        {
            StatusFeedbackState feedback;
            const uint64_t t0 = 60000ULL;
            const std::wstring otherError = nomi::tr(nomi::StrId::HintWifiKeySaveFailed, lang);

            assert(nomi::syncFeedbackAfterAutostartUpdate(feedback, /*succeeded=*/false, lang));
            feedback.setPersistent(otherError, StatusFooterTone::Error, StatusFeedbackSource::General);

            assert(!nomi::syncFeedbackAfterAutostartUpdate(feedback, /*succeeded=*/true, lang));
            assert(feedback.isActive(t0));
            assert(feedback.text == otherError);
            const auto foot = nomi::resolveStatusFooter(healthySt, feedback.text, feedback.isActive(t0), lang, L"",
                                                        false, feedback.tone);
            assert(foot.tone == StatusFooterTone::Error);
            assert(foot.text == otherError);
        }

        // 3. Leaving Wi-Fi editing panel (switching to USB / Bluetooth) clears stale Wi-Fi input hints
        const nomi::StrId wifiInputHints[] = {
            nomi::StrId::HintInvalidIpv4,
            nomi::StrId::HintInvalidPort,
            nomi::StrId::HintEnter6Digits,
            nomi::StrId::HintPairCodeEditingNotActive,
        };
        for (nomi::StrId hintId : wifiInputHints) {
            const std::wstring hintText = nomi::tr(hintId, lang);

            // Staying in modes that still show Wi-Fi panel preserves the input hint
            for (ModePref wifiVisibleMode : {ModePref::Auto, ModePref::Wifi, ModePref::WifiMic}) {
                WifiKeyConfirmState confirm;
                StatusFeedbackState feedback;
                feedback.setPersistent(hintText, StatusFooterTone::Warning, StatusFeedbackSource::WifiPanelInput);

                assert(!nomi::syncFeedbackOnModeChange(confirm, feedback, wifiVisibleMode, lang));
                assert(feedback.isActive(70000ULL));
                assert(feedback.text == hintText);
            }

            // Switching to USB or Bluetooth hides Wi-Fi panel -> clears stale hint and unmasks underlying diagnostic
            for (ModePref nonWifiMode : {ModePref::Usb, ModePref::Bluetooth}) {
                WifiKeyConfirmState confirm;
                StatusFeedbackState feedback;
                feedback.setPersistent(hintText, StatusFooterTone::Warning, StatusFeedbackSource::WifiPanelInput);

                assert(nomi::syncFeedbackOnModeChange(confirm, feedback, nonWifiMode, lang));
                assert(!feedback.isActive(70000ULL));
                assert(feedback.text.empty());

                const auto footDev = nomi::resolveStatusFooter(deviceErrSt, feedback.text, feedback.isActive(70000ULL),
                                                               lang, L"", false, feedback.tone);
                assert(footDev.tone == StatusFooterTone::Error);
                assert(footDev.text == deviceErrFooter);

                const auto footKey = nomi::resolveStatusFooter(keySaveErrSt, feedback.text, feedback.isActive(70000ULL),
                                                               lang, L"", false, feedback.tone);
                assert(footKey.tone == StatusFooterTone::Error);
                assert(footKey.text == keySaveErrFooter);
            }
        }

        // 4. Switching away from Wi-Fi panel disarms active Wi-Fi confirm & clears its confirm hint
        {
            WifiKeyConfirmState confirm;
            StatusFeedbackState feedback;
            const uint64_t t0 = 80000ULL;
            assert(!confirm.onActionClicked(WifiKeyConfirmAction::RotateKey, t0));
            feedback.setPersistent(nomi::tr(nomi::StrId::HintConfirmRotateNoUsb, lang), StatusFooterTone::Warning,
                                   StatusFeedbackSource::WifiKeyConfirm);

            assert(nomi::syncFeedbackOnModeChange(confirm, feedback, ModePref::Usb, lang));
            assert(!confirm.isAnyArmed(t0 + 500ULL));
            assert(!feedback.isActive(t0 + 500ULL));
        }

        // 5. Switching to USB / Bluetooth does NOT clear a newer error from another source
        {
            WifiKeyConfirmState confirm;
            StatusFeedbackState feedback;
            const std::wstring vbRepairErr = nomi::formatVbCableRepairErrorHint(0x80070005u, lang);

            feedback.setPersistent(nomi::tr(nomi::StrId::HintInvalidIpv4, lang), StatusFooterTone::Warning,
                                   StatusFeedbackSource::WifiPanelInput);
            feedback.setPersistent(vbRepairErr, StatusFooterTone::Error, StatusFeedbackSource::VbCableRepair);

            assert(!nomi::syncFeedbackOnModeChange(confirm, feedback, ModePref::Usb, lang));
            assert(feedback.isActive(90000ULL));
            assert(feedback.text == vbRepairErr);

            const auto foot = nomi::resolveStatusFooter(healthySt, feedback.text, feedback.isActive(90000ULL), lang,
                                                        L"", false, feedback.tone);
            assert(foot.tone == StatusFooterTone::Error);
            assert(foot.text == vbRepairErr);
        }

        // 6. Leaving hotkey edit clears only HintHotkeyNeedModifier and preserves pending-apply / other errors
        {
            StatusFeedbackState feedback;
            feedback.setPersistent(nomi::tr(nomi::StrId::HintHotkeyNeedModifier, lang), StatusFooterTone::Warning,
                                   StatusFeedbackSource::HotkeyEdit);
            assert(nomi::clearHotkeyEditInvalidFeedback(feedback, lang));
            assert(!feedback.isActive(95000ULL));

            feedback.setPersistent(nomi::tr(nomi::StrId::HintHotkeyPendingApply, lang), StatusFooterTone::Warning,
                                   StatusFeedbackSource::HotkeyEdit);
            assert(!nomi::clearHotkeyEditInvalidFeedback(feedback, lang));
            assert(feedback.isActive(95000ULL));

            feedback.setPersistent(autostartErr, StatusFooterTone::Error, StatusFeedbackSource::Autostart);
            assert(!nomi::clearHotkeyEditInvalidFeedback(feedback, lang));
            assert(feedback.text == autostartErr);
        }
    }

    std::printf(
        "[PASS] Scoped feedback cleanup on autostart retry, mode context leave & competing diagnostic preservation\n");
}

} // namespace

int main() {
    nomi::setActiveLanguage(nomi::ResolvedLanguage::Chinese);
    testModeVisibilityAndLayout();
    testUsbRowVisibilityAndDeviceLabels();
    testCollapsibleBannerAndWorkAreaClamping();
    testBluetoothDeviceLabels();
    testPlainStatusCopyAndStructuredFields();
    testWifiKeyConfirmStateAndMismatchLayout();
    testInlineMonitorLayoutAndLabels();
    testPlainDiagnosticErrorMappingAndFooterPrecedence();
    testLocalMonitorTopFooterConsistencyAndRecovery();
    testTrayMuteMenuLabelFormatting();
    testSensorTelemetryAdaptiveLayout();
    testPausedStatusCopyAndFiveButtonBar();
    testDynamicTextMeasurementWidthHints();
    testNoiseLevelSliderConditionalLayout();
    testPendingWifiPairingLayoutAutoActivationAndI18n();
    testTieredFeedbackDismissDefaultMicVbRepairAndHotkeyWarningLayout();
    testWifiKeyConfirmFeedbackLifecycle();
    testScopedFeedbackRetryAndContextLeave();
    std::printf("ALL ADAPTIVE LAYOUT TESTS PASSED\n");
    return 0;
}
