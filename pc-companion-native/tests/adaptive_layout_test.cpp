// Unit tests for adaptive mode-scoped layout, Bluetooth friendly labels, and plain status copy.
// Build & run on Linux:
//   g++ -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/adaptive_layout_test.cpp -o /tmp/adaptive_layout_test && /tmp/adaptive_layout_test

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
    return a.x < (b.x + b.w) && (a.x + a.w) > b.x &&
           a.y < (b.y + b.h) && (a.y + a.h) > b.y;
}

bool containsSubstring(const std::wstring& hay, const std::wstring& needle) {
    return hay.find(needle) != std::wstring::npos;
}

void assertNoForbiddenJargon(const std::wstring& text) {
    const std::vector<std::wstring> forbidden = {
        L"WASAPI", L"Native C++20", L"5037", L"SPP", L"WinUSB",
        L"0 adb.exe", L"ADB", L"127.0.0.1", L"AA:BB:CC:DD:EE:FF", L"WATCH123456"
    };
    for (const auto& token : forbidden) {
        assert(!containsSubstring(text, token));
    }
}

void verifyLayoutGeometry(nomi::ModePref mode, bool duplexActive) {
    const nomi::WindowLayout lo = nomi::computeWindowLayout(mode, duplexActive);
    assert(lo.clientWidth == nomi::kClientWidth);
    assert(lo.clientHeight > lo.headerHeight);

    auto visualCombo = [](const nomi::UiRect& r) {
        return nomi::UiRect{r.x, r.y, r.w, nomi::kComboVisualHeight};
    };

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
        {"lblMic", lo.lblMic},
        {"slMic", lo.slMic},
        {"lblMicVal", lo.lblMicVal},
        {"chkGate", lo.chkGate},
        {"chkAutostart", lo.chkAutostart},
        {"btnMute", lo.btnMute},
        {"btnRefresh", lo.btnRefresh},
        {"btnTray", lo.btnTray},
    };

    if (lo.showBt) {
        visible.push_back({"lblBt", lo.lblBt});
        visible.push_back({"cbBt", visualCombo(lo.cbBt)});
    }
    if (lo.showSpeaker) {
        visible.push_back({"lblLoop", lo.lblLoop});
        visible.push_back({"cbLoop", visualCombo(lo.cbLoop)});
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
                std::fprintf(stderr, "OVERLAP in mode=%d duplex=%d between %s and %s\n",
                             static_cast<int>(mode), duplexActive ? 1 : 0,
                             visible[i].name, visible[j].name);
                assert(false);
            }
        }
    }
}

void testModeVisibilityAndLayout() {
    // 1. USB mode: compact, no BT, no speaker controls/meter
    {
        auto lo = nomi::computeWindowLayout(nomi::ModePref::Usb, false);
        assert(!lo.showBt);
        assert(!lo.showSpeaker);
        assert(!lo.showSpeakerMeter);
        assert(lo.headerHeight == nomi::kHeaderHeightCompact);
        assert(lo.chkAutostart.x == 142);
        verifyLayoutGeometry(nomi::ModePref::Usb, false);
    }

    // 2. Wi-Fi Mic-Only mode: compact, no BT, no speaker controls/meter
    {
        auto lo = nomi::computeWindowLayout(nomi::ModePref::WifiMic, false);
        assert(!lo.showBt);
        assert(!lo.showSpeaker);
        assert(!lo.showSpeakerMeter);
        assert(lo.headerHeight == nomi::kHeaderHeightCompact);
        verifyLayoutGeometry(nomi::ModePref::WifiMic, false);
    }

    // 3. Wi-Fi Necklace mode: speaker controls & meter visible, no BT
    {
        auto lo = nomi::computeWindowLayout(nomi::ModePref::Wifi, false);
        assert(!lo.showBt);
        assert(lo.showSpeaker);
        assert(lo.showSpeakerMeter);
        assert(lo.headerHeight == nomi::kHeaderHeightDuplex);
        assert(lo.chkAutostart.x == 318);
        assert(lo.clientHeight > nomi::computeWindowLayout(nomi::ModePref::Usb, false).clientHeight);
        verifyLayoutGeometry(nomi::ModePref::Wifi, false);
    }

    // 4. Bluetooth mode: BT row visible, no speaker controls/meter
    {
        auto lo = nomi::computeWindowLayout(nomi::ModePref::Bluetooth, false);
        assert(lo.showBt);
        assert(!lo.showSpeaker);
        assert(!lo.showSpeakerMeter);
        assert(lo.headerHeight == nomi::kHeaderHeightCompact);
        assert(lo.clientHeight > nomi::computeWindowLayout(nomi::ModePref::Usb, false).clientHeight);
        verifyLayoutGeometry(nomi::ModePref::Bluetooth, false);
    }

    // 5. Auto mode idle / USB -> compact; Auto mode with Wi-Fi duplex active -> reveals speaker controls & meter
    {
        auto loIdle = nomi::computeWindowLayout(nomi::ModePref::Auto, false);
        auto loDuplex = nomi::computeWindowLayout(nomi::ModePref::Auto, true);
        assert(!loIdle.showBt && !loIdle.showSpeaker && !loIdle.showSpeakerMeter);
        assert(!loDuplex.showBt && loDuplex.showSpeaker && loDuplex.showSpeakerMeter);
        assert(loDuplex.clientHeight > loIdle.clientHeight);
        verifyLayoutGeometry(nomi::ModePref::Auto, false);
        verifyLayoutGeometry(nomi::ModePref::Auto, true);
    }

    std::printf("[PASS] Mode visibility and non-overlapping layout across all 5 modes + Auto duplex\n");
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
    // USB connected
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

    // Wi-Fi duplex connected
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
        assert(st.diagnosticDetail == L"192.168.1.42");
        assertNoForbiddenJargon(st.transport);
        assertNoForbiddenJargon(st.detail);
    }

    // Wi-Fi mic-only connected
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
        assertNoForbiddenJargon(st.transport);
        assertNoForbiddenJargon(st.detail);
    }

    // Bluetooth connected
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

    // Disconnected states across all 5 modes
    for (nomi::ModePref m : {nomi::ModePref::Auto, nomi::ModePref::Usb, nomi::ModePref::Wifi,
                             nomi::ModePref::WifiMic, nomi::ModePref::Bluetooth}) {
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

} // namespace

int main() {
    testModeVisibilityAndLayout();
    testBluetoothDeviceLabels();
    testPlainStatusCopyAndStructuredFields();
    std::printf("ALL ADAPTIVE LAYOUT TESTS PASSED\n");
    return 0;
}
