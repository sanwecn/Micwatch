// Unit tests for speaker-routing safety gating, setup banner layout logic,
// output combobox placeholder mapping, and missing-ADB status diagnostics.
// Build & run on Linux:
//   g++ -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/setup_gating_test.cpp -o /tmp/setup_gating_test && /tmp/setup_gating_test

#include "../src/config.hpp"
#include "../src/setup_logic.hpp"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

namespace {

void testResolveOutputSelectionWithoutVbCable() {
    std::vector<nomi::AudioDeviceInfo> outputs = {
        {L"dev-speakers", L"扬声器 (Realtek(R) Audio)", true},
        {L"dev-hdmi", L"HDMI Monitor Audio", false},
    };

    // First run with no saved device: MUST return -1 (pause output), never physical speaker index 0.
    assert(nomi::resolveOutputSelection(outputs, L"") == -1);

    // Stale saved device ID when VB-Cable is absent: MUST also return -1.
    assert(nomi::resolveOutputSelection(outputs, L"dev-removed-cable") == -1);

    // Explicit saved physical device (advanced user manual override): MUST respect saved choice.
    assert(nomi::resolveOutputSelection(outputs, L"dev-speakers") == 0);
    assert(nomi::resolveOutputSelection(outputs, L"dev-hdmi") == 1);

    std::printf("[PASS] resolveOutputSelection without VB-Cable\n");
}

void testResolveOutputSelectionWithVbCable() {
    std::vector<nomi::AudioDeviceInfo> outputs = {
        {L"dev-speakers", L"扬声器 (Realtek(R) Audio)", true},
        {L"dev-vbcable", L"CABLE Input (VB-Audio Virtual Cable)", false},
    };

    // Empty preferred ID (e.g. after installing VB-Cable and clicking Re-check): auto-select VB-Cable.
    assert(nomi::resolveOutputSelection(outputs, L"") == 1);

    // Stale preferred ID: auto-select VB-Cable.
    assert(nomi::resolveOutputSelection(outputs, L"dev-stale") == 1);

    // Explicit saved physical device still honored.
    assert(nomi::resolveOutputSelection(outputs, L"dev-speakers") == 0);

    std::printf("[PASS] resolveOutputSelection with VB-Cable\n");
}

void testOutputComboPlaceholderMapping() {
    // When VB-Cable is absent (placeholder at index 0, 2 physical devices at indices 1 and 2)
    assert(nomi::deviceIndexToOutputComboIndex(-1, true) == 0);
    assert(nomi::deviceIndexToOutputComboIndex(0, true) == 1);
    assert(nomi::deviceIndexToOutputComboIndex(1, true) == 2);

    assert(nomi::outputComboIndexToDeviceIndex(0, true, 2) == -1);
    assert(nomi::outputComboIndexToDeviceIndex(1, true, 2) == 0);
    assert(nomi::outputComboIndexToDeviceIndex(2, true, 2) == 1);
    assert(nomi::outputComboIndexToDeviceIndex(3, true, 2) == -1);

    // When VB-Cable is installed (no placeholder)
    assert(nomi::deviceIndexToOutputComboIndex(0, false) == 0);
    assert(nomi::deviceIndexToOutputComboIndex(1, false) == 1);
    assert(nomi::outputComboIndexToDeviceIndex(0, false, 2) == 0);
    assert(nomi::outputComboIndexToDeviceIndex(1, false, 2) == 1);
    assert(nomi::outputComboIndexToDeviceIndex(-1, false, 2) == -1);

    std::printf("[PASS] output combobox placeholder index mapping\n");
}

void testSetupBannerStates() {
    // Both VB-Cable and ADB missing in USB mode -> 2 rows visible
    auto usbBoth = nomi::computeSetupBannerState(nomi::ModePref::Usb, false, true);
    assert(usbBoth.visible);
    assert(usbBoth.needVbCable);
    assert(usbBoth.needAdb);
    assert(usbBoth.missingCount == 2);
    assert(usbBoth.layoutOffsetY > 0);

    // Both missing in Auto mode -> 2 rows visible
    auto autoBoth = nomi::computeSetupBannerState(nomi::ModePref::Auto, false, true);
    assert(autoBoth == usbBoth);

    // Switch to Wi-Fi while ADB is still missing and VB-Cable is missing -> ADB row hidden, 1 row remains
    auto wifiVbOnly = nomi::computeSetupBannerState(nomi::ModePref::Wifi, false, true);
    assert(wifiVbOnly.visible);
    assert(wifiVbOnly.needVbCable);
    assert(!wifiVbOnly.needAdb);
    assert(wifiVbOnly.missingCount == 1);
    assert(wifiVbOnly.layoutOffsetY > 0);
    assert(wifiVbOnly.layoutOffsetY < usbBoth.layoutOffsetY);

    // Switch to Wi-Fi / Wi-Fi Mic / Bluetooth when VB-Cable is ready and ADB is missing -> banner collapsed!
    for (nomi::ModePref m : {nomi::ModePref::Wifi, nomi::ModePref::WifiMic, nomi::ModePref::Bluetooth}) {
        auto collapsed = nomi::computeSetupBannerState(m, true, true);
        assert(!collapsed.visible);
        assert(!collapsed.needVbCable);
        assert(!collapsed.needAdb);
        assert(collapsed.missingCount == 0);
        assert(collapsed.bannerHeight == 0);
        assert(collapsed.layoutOffsetY == 0);
    }

    // USB mode with VB-Cable ready and ADB ready -> banner collapsed, default height restored
    auto allReady = nomi::computeSetupBannerState(nomi::ModePref::Usb, true, false);
    assert(!allReady.visible);
    assert(allReady.layoutOffsetY == 0);

    std::printf("[PASS] setup banner visibility and layout offset states\n");
}

void testDisconnectedStatusDetails() {
    // USB mode: ADB missing, USB dock plugged in -> explicit USB dock + missing adb.exe notice
    auto usbDockMissingAdb = nomi::formatDisconnectedDetail(
        nomi::ModePref::Usb, false, true, true, L"", L"");
    assert(usbDockMissingAdb.find(L"USB 底座") != std::wstring::npos);
    assert(usbDockMissingAdb.find(L"adb.exe") != std::wstring::npos);
    assert(usbDockMissingAdb.find(L"正在拉起") == std::wstring::npos);

    // USB mode: ADB missing, no dock plugged in -> explicit missing adb.exe notice (no endless loading)
    auto usbNoDockMissingAdb = nomi::formatDisconnectedDetail(
        nomi::ModePref::Usb, false, true, false, L"", L"");
    assert(usbNoDockMissingAdb.find(L"adb.exe") != std::wstring::npos);
    assert(usbNoDockMissingAdb.find(L"正在拉起") == std::wstring::npos);

    // USB mode: ADB starting (not missing, not yet reachable) -> loading message
    auto usbStarting = nomi::formatDisconnectedDetail(
        nomi::ModePref::Usb, false, false, false, L"", L"");
    assert(usbStarting.find(L"正在拉起 ADB 服务") != std::wstring::npos);

    // Auto mode: ADB missing + USB dock present -> surfaces missing ADB clearly
    auto autoDockMissingAdb = nomi::formatDisconnectedDetail(
        nomi::ModePref::Auto, false, true, true, L"", L"");
    assert(autoDockMissingAdb.find(L"USB 底座") != std::wstring::npos);
    assert(autoDockMissingAdb.find(L"adb.exe") != std::wstring::npos);

    // Auto mode: ADB missing + no USB dock -> normal auto listen text
    auto autoNoDockMissingAdb = nomi::formatDisconnectedDetail(
        nomi::ModePref::Auto, false, true, false, L"", L"");
    assert(autoNoDockMissingAdb == L"自动监听 USB 底座 / Wi-Fi...");

    // Wi-Fi mode: ignores ADB missing completely
    auto wifiMissingAdb = nomi::formatDisconnectedDetail(
        nomi::ModePref::Wifi, false, true, true, L"", L"");
    assert(wifiMissingAdb == L"局域网搜索手表 Wi-Fi...");

    std::printf("[PASS] disconnected status detail formatting\n");
}

} // namespace

int main() {
    testResolveOutputSelectionWithoutVbCable();
    testResolveOutputSelectionWithVbCable();
    testOutputComboPlaceholderMapping();
    testSetupBannerStates();
    testDisconnectedStatusDetails();
    std::printf("ALL SETUP GATING TESTS PASSED\n");
    return 0;
}
