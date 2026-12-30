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
                          bool localMonitorEnabled = false) {
    const nomi::WindowLayout lo = nomi::computeWindowLayout(mode, duplexActive, banner, localMonitorEnabled);
    assert(lo.clientWidth == nomi::kClientWidth);
    assert(lo.clientHeight > lo.headerHeight);

    auto visualCombo = [](const nomi::UiRect& r) { return nomi::UiRect{r.x, r.y, r.w, nomi::kComboVisualHeight}; };

    std::vector<NamedRect> visible = {
        {"lblModeTitle", lo.lblModeTitle},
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
        {"lblMic", lo.lblMic},
        {"slMic", lo.slMic},
        {"lblMicVal", lo.lblMicVal},
        {"chkGate", lo.chkGate},
        {"chkAutostart", lo.chkAutostart},
        {"chkMonitor", lo.chkMonitor},
        {"btnMute", lo.btnMute},
        {"btnRefresh", lo.btnRefresh},
        {"btnExportDiag", lo.btnExportDiag},
        {"btnTray", lo.btnTray},
    };

    if (lo.showBanner) {
        visible.push_back({"btnSetupToggle", lo.btnSetupToggle});
        visible.push_back({"btnSetupRecheck", lo.btnSetupRecheck});
    }
    if (lo.showBannerVbCable) {
        visible.push_back({"btnSetupVbCable", lo.btnSetupVbCable});
    }
    if (lo.showBannerAdb) {
        visible.push_back({"btnSetupAdb", lo.btnSetupAdb});
        visible.push_back({"btnSetupWifi", lo.btnSetupWifi});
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
        visible.push_back({"lblWifiPairStatus", lo.lblWifiPairStatus});
        visible.push_back({"btnWifiRotateKey", lo.btnWifiRotateKey});
        visible.push_back({"btnWifiUnpair", lo.btnWifiUnpair});
    }
    if (lo.showLoopDevice) {
        visible.push_back({"lblLoop", lo.lblLoop});
        visible.push_back({"cbLoop", visualCombo(lo.cbLoop)});
    }
    if (lo.showSpeaker) {
        visible.push_back({"lblSpk", lo.lblSpk});
        visible.push_back({"slSpk", lo.slSpk});
        visible.push_back({"lblSpkVal", lo.lblSpkVal});
        visible.push_back({"chkEcho", lo.chkEcho});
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

void testModeVisibilityAndLayout() {
    // 1. USB mode: compact, no BT, no Wi-Fi controls, no speaker controls/meter
    {
        auto lo = nomi::computeWindowLayout(nomi::ModePref::Usb, false);
        assert(!lo.showBt);
        assert(!lo.showWifi);
        assert(!lo.showSpeaker);
        assert(!lo.showSpeakerMeter);
        assert(lo.headerHeight == nomi::kHeaderHeightCompact);
        assert(lo.chkAutostart.x == 142);
        verifyLayoutGeometry(nomi::ModePref::Usb, false);
    }

    // 2. Wi-Fi Mic-Only mode: Wi-Fi controls visible, no BT, no speaker controls/meter
    {
        auto lo = nomi::computeWindowLayout(nomi::ModePref::WifiMic, false);
        assert(!lo.showBt);
        assert(lo.showWifi);
        assert(!lo.showSpeaker);
        assert(!lo.showSpeakerMeter);
        assert(lo.headerHeight == nomi::kHeaderHeightCompact);
        verifyLayoutGeometry(nomi::ModePref::WifiMic, false);
    }

    // 3. Wi-Fi Necklace mode: Wi-Fi controls + speaker controls & meter visible, no BT
    {
        auto lo = nomi::computeWindowLayout(nomi::ModePref::Wifi, false);
        assert(!lo.showBt);
        assert(lo.showWifi);
        assert(lo.showSpeaker);
        assert(lo.showSpeakerMeter);
        assert(lo.headerHeight == nomi::kHeaderHeightDuplex);
        assert(lo.chkAutostart.x == 318);
        assert(lo.clientHeight > nomi::computeWindowLayout(nomi::ModePref::Usb, false).clientHeight);
        verifyLayoutGeometry(nomi::ModePref::Wifi, false);
    }

    // 4. Bluetooth mode: BT row visible, no Wi-Fi controls, no speaker controls/meter
    {
        auto lo = nomi::computeWindowLayout(nomi::ModePref::Bluetooth, false);
        assert(lo.showBt);
        assert(!lo.showWifi);
        assert(!lo.showSpeaker);
        assert(!lo.showSpeakerMeter);
        assert(lo.headerHeight == nomi::kHeaderHeightCompact);
        assert(lo.clientHeight > nomi::computeWindowLayout(nomi::ModePref::Usb, false).clientHeight);
        verifyLayoutGeometry(nomi::ModePref::Bluetooth, false);
    }

    // 5. Auto mode: Wi-Fi controls visible; idle -> compact header, duplex -> reveals speaker controls & meter
    {
        auto loIdle = nomi::computeWindowLayout(nomi::ModePref::Auto, false);
        auto loDuplex = nomi::computeWindowLayout(nomi::ModePref::Auto, true);
        assert(!loIdle.showBt && loIdle.showWifi && !loIdle.showSpeaker && !loIdle.showSpeakerMeter);
        assert(!loDuplex.showBt && loDuplex.showWifi && loDuplex.showSpeaker && loDuplex.showSpeakerMeter);
        assert(loDuplex.clientHeight > loIdle.clientHeight);
        verifyLayoutGeometry(nomi::ModePref::Auto, false);
        verifyLayoutGeometry(nomi::ModePref::Auto, true);
    }

    // 6. Verify non-overlapping layout WITH 1-row and 2-row setup banners across all modes
    for (nomi::ModePref m : {nomi::ModePref::Auto, nomi::ModePref::Usb, nomi::ModePref::Wifi, nomi::ModePref::WifiMic,
                             nomi::ModePref::Bluetooth}) {
        auto bVb = nomi::computeSetupBannerState(m, false, false);
        auto bBoth = nomi::computeSetupBannerState(m, false, true);
        verifyLayoutGeometry(m, false, bVb);
        verifyLayoutGeometry(m, false, bBoth);
        if (m == nomi::ModePref::Auto || m == nomi::ModePref::Wifi) {
            verifyLayoutGeometry(m, true, bBoth);
        }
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
        assert(st.transport == L"Wi-Fi 项链");
        assert(st.diagnosticDetail == L"192.168.1.42");
        assertNoForbiddenJargon(st.transport);
        assertNoForbiddenJargon(st.detail);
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

    std::printf("[PASS] Structured EngineStatus fields and plain Chinese status copy\n");
}

void verifyClampedLayoutRegions(nomi::ModePref mode, bool duplexActive, const nomi::SetupBannerState& banner,
                                int workAreaHeightPx, int nonClientHeightPx, unsigned int dpi,
                                bool localMonitorEnabled = false) {
    const int maxClientHeight = nomi::computeMaxClientHeightLogical(workAreaHeightPx, nonClientHeightPx, dpi);
    const nomi::WindowLayout unclamped = nomi::computeWindowLayout(mode, duplexActive, banner, localMonitorEnabled, 0);
    const nomi::WindowLayout lo =
        nomi::computeWindowLayout(mode, duplexActive, banner, localMonitorEnabled, maxClientHeight);

    assert(lo.clientWidth == nomi::kClientWidth);
    assert(lo.clientHeight <= maxClientHeight);
    assert(lo.bodyTop == lo.headerHeight);
    assert(lo.footerTop == lo.bodyTop + lo.bodyViewportHeight);
    assert(lo.clientHeight == lo.footerTop + lo.footerHeight);

    const bool expectScroll = (unclamped.clientHeight > maxClientHeight);
    assert(lo.scrollable == expectScroll);
    if (expectScroll) {
        assert(lo.maxScrollY > 0);
        assert(lo.bodyContentHeight > lo.bodyViewportHeight);
        assert(lo.bodyContentWidth == nomi::kClientWidth - nomi::kDefaultScrollbarWidth);
    } else {
        assert(lo.maxScrollY == 0);
        assert(lo.bodyContentHeight == lo.bodyViewportHeight);
        assert(lo.bodyContentWidth == nomi::kClientWidth);
    }

    // Physical window height must never exceed rcWork height
    const int scaledClientH = (lo.clientHeight * static_cast<int>(dpi) + 48) / 96;
    const int physicalWinH = scaledClientH + nonClientHeightPx;
    assert(physicalWinH <= workAreaHeightPx);

    // Verify all 4 footer buttons stay pinned inside the footer strip
    const std::vector<NamedRect> footerBtns = {
        {"btnMute", lo.btnMute},
        {"btnRefresh", lo.btnRefresh},
        {"btnExportDiag", lo.btnExportDiag},
        {"btnTray", lo.btnTray},
    };
    for (const auto& btn : footerBtns) {
        assert(btn.rect.x >= 0 && (btn.rect.x + btn.rect.w) <= lo.clientWidth);
        assert(btn.rect.y >= lo.footerTop && (btn.rect.y + btn.rect.h) <= lo.clientHeight);
    }
    for (size_t i = 0; i < footerBtns.size(); ++i) {
        for (size_t j = i + 1; j < footerBtns.size(); ++j) {
            assert(!rectsOverlap(footerBtns[i].rect, footerBtns[j].rect));
        }
    }

    // Verify middle controls fit within bodyContentWidth and do not overlap each other
    auto visualCombo = [](const nomi::UiRect& r) { return nomi::UiRect{r.x, r.y, r.w, nomi::kComboVisualHeight}; };
    std::vector<NamedRect> bodyControls = {
        {"lblModeTitle", lo.lblModeTitle},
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
        {"lblMic", lo.lblMic},
        {"slMic", lo.slMic},
        {"lblMicVal", lo.lblMicVal},
        {"chkGate", lo.chkGate},
        {"chkAutostart", lo.chkAutostart},
        {"chkMonitor", lo.chkMonitor},
    };
    if (lo.showBanner) {
        bodyControls.push_back({"btnSetupToggle", lo.btnSetupToggle});
        bodyControls.push_back({"btnSetupRecheck", lo.btnSetupRecheck});
    }
    if (lo.showBannerVbCable) {
        bodyControls.push_back({"btnSetupVbCable", lo.btnSetupVbCable});
    }
    if (lo.showBannerAdb) {
        bodyControls.push_back({"btnSetupAdb", lo.btnSetupAdb});
        bodyControls.push_back({"btnSetupWifi", lo.btnSetupWifi});
    }
    if (lo.showBt) {
        bodyControls.push_back({"lblBt", lo.lblBt});
        bodyControls.push_back({"cbBt", visualCombo(lo.cbBt)});
    }
    if (lo.showWifi) {
        bodyControls.push_back({"lblWifiIp", lo.lblWifiIp});
        bodyControls.push_back({"edWifiIp", lo.edWifiIp});
        bodyControls.push_back({"lblWifiPort", lo.lblWifiPort});
        bodyControls.push_back({"edWifiPort", lo.edWifiPort});
        bodyControls.push_back({"btnWifiApply", lo.btnWifiApply});
        bodyControls.push_back({"lblWifiBind", lo.lblWifiBind});
        bodyControls.push_back({"cbWifiBind", visualCombo(lo.cbWifiBind)});
        bodyControls.push_back({"lblWifiPair", lo.lblWifiPair});
        bodyControls.push_back({"lblWifiPairStatus", lo.lblWifiPairStatus});
        bodyControls.push_back({"btnWifiRotateKey", lo.btnWifiRotateKey});
        bodyControls.push_back({"btnWifiUnpair", lo.btnWifiUnpair});
    }
    if (lo.showLoopDevice) {
        bodyControls.push_back({"lblLoop", lo.lblLoop});
        bodyControls.push_back({"cbLoop", visualCombo(lo.cbLoop)});
    }
    if (lo.showSpeaker) {
        bodyControls.push_back({"lblSpk", lo.lblSpk});
        bodyControls.push_back({"slSpk", lo.slSpk});
        bodyControls.push_back({"lblSpkVal", lo.lblSpkVal});
        bodyControls.push_back({"chkEcho", lo.chkEcho});
    }

    for (const auto& item : bodyControls) {
        assert(item.rect.w > 0 && item.rect.h > 0);
        assert(item.rect.x >= 0 && (item.rect.x + item.rect.w) <= lo.bodyContentWidth);
        assert(item.rect.y >= lo.bodyTop && (item.rect.y + item.rect.h) <= (lo.bodyTop + lo.bodyContentHeight));
    }
    for (size_t i = 0; i < bodyControls.size(); ++i) {
        for (size_t j = i + 1; j < bodyControls.size(); ++j) {
            if (rectsOverlap(bodyControls[i].rect, bodyControls[j].rect)) {
                std::fprintf(stderr,
                             "CLAMPED OVERLAP mode=%d duplex=%d banner=%d collapsed=%d dpi=%u between %s and %s\n",
                             static_cast<int>(mode), duplexActive ? 1 : 0, banner.missingCount,
                             banner.collapsed ? 1 : 0, dpi, bodyControls[i].name, bodyControls[j].name);
                assert(false);
            }
        }
    }
}

void testWorkAreaClampingAndScrollableLayout() {
    struct DisplayCase {
        const char* name;
        int workHeightPx;
        int nonClientHeightPx;
        unsigned int dpi;
    };
    const DisplayCase displays[] = {
        {"1920x1080@150%", 1032, 48, 144},
        {"1366x768@100%", 728, 32, 96},
        {"2560x1440@100%", 1400, 32, 96},
    };

    for (const auto& disp : displays) {
        for (nomi::ModePref m : {nomi::ModePref::Auto, nomi::ModePref::Usb, nomi::ModePref::Wifi,
                                 nomi::ModePref::WifiMic, nomi::ModePref::Bluetooth}) {
            const std::vector<nomi::SetupBannerState> banners = {
                nomi::SetupBannerState{},
                nomi::computeSetupBannerState(m, false, false, false),
                nomi::computeSetupBannerState(m, false, true, false),
                nomi::computeSetupBannerState(m, false, true, true),
            };
            for (const auto& b : banners) {
                verifyClampedLayoutRegions(m, false, b, disp.workHeightPx, disp.nonClientHeightPx, disp.dpi, false);
                verifyClampedLayoutRegions(m, false, b, disp.workHeightPx, disp.nonClientHeightPx, disp.dpi, true);
                if (m == nomi::ModePref::Auto || m == nomi::ModePref::Wifi) {
                    verifyClampedLayoutRegions(m, true, b, disp.workHeightPx, disp.nonClientHeightPx, disp.dpi, false);
                }
            }
        }
    }

    // Verify unclamped USB mode omits scrollbar on 1080p@150% and 768p@100%
    {
        const int max1080 = nomi::computeMaxClientHeightLogical(1032, 48, 144);
        const int max768 = nomi::computeMaxClientHeightLogical(728, 32, 96);
        auto loUsb1080 =
            nomi::computeWindowLayout(nomi::ModePref::Usb, false, nomi::SetupBannerState{}, false, max1080);
        auto loUsb768 = nomi::computeWindowLayout(nomi::ModePref::Usb, false, nomi::SetupBannerState{}, false, max768);
        assert(!loUsb1080.scrollable && loUsb1080.maxScrollY == 0);
        assert(!loUsb768.scrollable && loUsb768.maxScrollY == 0);

        // Auto duplex + expanded 2-row banner MUST clamp and scroll on both laptop displays
        auto bBoth = nomi::computeSetupBannerState(nomi::ModePref::Auto, false, true, false);
        auto loAuto1080 = nomi::computeWindowLayout(nomi::ModePref::Auto, true, bBoth, false, max1080);
        auto loAuto768 = nomi::computeWindowLayout(nomi::ModePref::Auto, true, bBoth, false, max768);
        assert(loAuto1080.scrollable && loAuto1080.maxScrollY > 0 && loAuto1080.clientHeight <= max1080);
        assert(loAuto768.scrollable && loAuto768.maxScrollY > 0 && loAuto768.clientHeight <= max768);
    }

    // Verify clampWindowRectToWorkArea shifts top upward when growing from USB to Wi-Fi on 768p
    {
        auto b = nomi::clampWindowRectToWorkArea(400, 220, 504, 670, 0, 0, 1366, 728, false);
        assert(b.height == 670);
        assert(b.y + b.height <= 728);
        assert(b.y == 58);
        assert(b.y >= 0);

        // Oversized window clamps height to rcWork and anchors to workTop
        auto oversized = nomi::clampWindowRectToWorkArea(400, 100, 504, 900, 0, 40, 1366, 728, false);
        assert(oversized.height == 688);
        assert(oversized.y == 40);
        assert(oversized.y + oversized.height == 728);

        // Centering in work area stays within bounds
        auto centered = nomi::clampWindowRectToWorkArea(0, 0, 504, 600, 0, 0, 1366, 728, true);
        assert(centered.x == (1366 - 504) / 2);
        assert(centered.y == (728 - 600) / 2);
        assert(centered.y + centered.height <= 728);
    }

    std::printf("[PASS] Work-area clamping, pinned header/footer, and scrollable body across all 5 modes & DPIs\n");
}

void testBannerAutoCollapseAndScrollVisibility() {
    // 1080p@150%: maxClientHeight = 656; Auto idle with 2-row banner (expanded ~698) defaults to collapsed
    const int max1080 = nomi::computeMaxClientHeightLogical(1032, 48, 144);
    const int max1440 = nomi::computeMaxClientHeightLogical(1400, 32, 96);
    auto bAutoBoth = nomi::computeSetupBannerState(nomi::ModePref::Auto, false, true, false);
    assert(nomi::shouldDefaultBannerCollapsed(nomi::ModePref::Auto, false, bAutoBoth, max1080));
    assert(!nomi::shouldDefaultBannerCollapsed(nomi::ModePref::Auto, false, bAutoBoth, max1440));

    // Collapsed banner hides detail row buttons and reduces body content height
    auto bCollapsed = nomi::computeSetupBannerState(nomi::ModePref::Auto, false, true, true);
    auto loExpanded = nomi::computeWindowLayout(nomi::ModePref::Auto, false, bAutoBoth, false, max1080);
    auto loCollapsed = nomi::computeWindowLayout(nomi::ModePref::Auto, false, bCollapsed, false, max1080);
    assert(loCollapsed.showBanner);
    assert(loCollapsed.bannerCollapsed);
    assert(!loCollapsed.showBannerVbCable);
    assert(!loCollapsed.showBannerAdb);
    assert(loCollapsed.bodyContentHeight < loExpanded.bodyContentHeight);

    // Scroll clamping & scroll-into-view behavior
    assert(nomi::clampScrollOffset(-20, 600, 400) == 0);
    assert(nomi::clampScrollOffset(250, 600, 400) == 200);
    assert(nomi::clampScrollOffset(50, 350, 400) == 0);

    // Item already visible -> scroll unchanged
    assert(nomi::computeScrollOffsetForVisibility(50, 400, 700, 100, 130, 8) == 50);
    // Item below viewport -> scrolls down to reveal bottom + margin
    assert(nomi::computeScrollOffsetForVisibility(0, 400, 700, 420, 450, 8) == 58);
    // Item above viewport -> scrolls up to reveal top - margin
    assert(nomi::computeScrollOffsetForVisibility(200, 400, 700, 80, 110, 8) == 72);
    // Unclamped viewport -> always 0
    assert(nomi::computeScrollOffsetForVisibility(100, 500, 400, 200, 230, 8) == 0);

    std::printf("[PASS] Banner auto-collapse policy and keyboard focus scroll-into-view math\n");
}

void testInlineMonitorLayoutAndLabels() {
    // Non-duplex modes: compact when monitor unchecked, reveal lblLoop/cbLoop + accent when checked
    for (nomi::ModePref m :
         {nomi::ModePref::Usb, nomi::ModePref::WifiMic, nomi::ModePref::Bluetooth, nomi::ModePref::Auto}) {
        const auto loOff = nomi::computeWindowLayout(m, false, nomi::SetupBannerState{}, false);
        const auto loOn = nomi::computeWindowLayout(m, false, nomi::SetupBannerState{}, true);

        assert(!loOff.showSpeaker);
        assert(!loOff.showLoopDevice);
        assert(!loOff.showMonitorAccent);

        assert(!loOn.showSpeaker);
        assert(!loOn.showSpeakerMeter);
        assert(loOn.showLoopDevice);
        assert(loOn.showMonitorAccent);
        assert(loOn.headerHeight == nomi::kHeaderHeightCompact);
        assert(loOn.clientHeight == loOff.clientHeight + 34);
        assert(std::wstring(nomi::loopDeviceLabel(loOn.showSpeaker)) == L"监听播放设备:");

        verifyLayoutGeometry(m, false, nomi::SetupBannerState{}, false);
        verifyLayoutGeometry(m, false, nomi::SetupBannerState{}, true);

        const auto bannerBoth = nomi::computeSetupBannerState(m, false, true);
        verifyLayoutGeometry(m, false, bannerBoth, true);
    }

    // Duplex modes (Wi-Fi Necklace and duplex Auto): cbLoop always shown, no extra height jump, duplex label
    for (auto [m, duplex] : std::vector<std::pair<nomi::ModePref, bool>>{
             {nomi::ModePref::Wifi, false}, {nomi::ModePref::Wifi, true}, {nomi::ModePref::Auto, true}}) {
        const auto loOff = nomi::computeWindowLayout(m, duplex, nomi::SetupBannerState{}, false);
        const auto loOn = nomi::computeWindowLayout(m, duplex, nomi::SetupBannerState{}, true);

        assert(loOff.showSpeaker && loOff.showLoopDevice && !loOff.showMonitorAccent);
        assert(loOn.showSpeaker && loOn.showLoopDevice && !loOn.showMonitorAccent);
        assert(loOn.clientHeight == loOff.clientHeight);
        assert(std::wstring(nomi::loopDeviceLabel(loOn.showSpeaker)) == L"电脑内录源:");

        verifyLayoutGeometry(m, duplex, nomi::SetupBannerState{}, true);
    }

    std::printf("[PASS] Inline monitor device layout, accent state, and dynamic labels\n");
}

void assertNoRawFooterCodes(const std::wstring& text) {
    const std::vector<std::wstring> rawTokens = {L"WASAPI_", L"UDP_", L"HRESULT", L"WSA", L"0x"};
    for (const auto& token : rawTokens) {
        assert(!containsSubstring(text, token));
    }
}

void testPlainDiagnosticErrorMappingAndFooterPrecedence() {
    const std::vector<std::wstring> allCodes = {
        L"WASAPI_OPEN_FAIL", L"WASAPI_RENDER_ERR", L"WASAPI_LOOPBACK_OPEN_FAIL", L"WASAPI_LOOPBACK_ERR",
        L"UDP_BIND_FAIL",    L"UDP_SOCKET_FAIL",   L"UDP_BIND_IP_INVALID",       L"UNKNOWN_DIAG_CODE",
    };
    for (const auto& code : allCodes) {
        const std::wstring plain = nomi::formatPlainDiagnosticError(code);
        assert(!plain.empty());
        assertNoRawFooterCodes(plain);
    }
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

} // namespace

int main() {
    testModeVisibilityAndLayout();
    testWorkAreaClampingAndScrollableLayout();
    testBannerAutoCollapseAndScrollVisibility();
    testBluetoothDeviceLabels();
    testPlainStatusCopyAndStructuredFields();
    testInlineMonitorLayoutAndLabels();
    testPlainDiagnosticErrorMappingAndFooterPrecedence();
    std::printf("ALL ADAPTIVE LAYOUT TESTS PASSED\n");
    return 0;
}
