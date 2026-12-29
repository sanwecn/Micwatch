// Unit tests for dependency banner state, missing-ADB status formatting,
// debounced auto-refresh output selection, and Wi-Fi firewall rule generation.
// Build & run on Linux:
//   g++ -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/dependency_banner_test.cpp -o /tmp/dependency_banner_test && /tmp/dependency_banner_test
//   clang++ -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/dependency_banner_test.cpp -o /tmp/dependency_banner_test_clang && /tmp/dependency_banner_test_clang

#include "../src/setup_helper.hpp"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

namespace {

using nomi::AudioDeviceInfo;
using nomi::DependencyBannerState;
using nomi::EngineStatus;
using nomi::ModePref;

void testMissingAdbStatusFormatting() {
    // Before first check: still starting ADB
    std::wstring starting = nomi::formatUsbDisconnectedDetail(false, false, false, L"", L"");
    assert(starting.find(L"正在拉起 ADB 服务") != std::wstring::npos);

    // Checked and binary found, but 5037 not reachable yet: still starting ADB
    std::wstring launching = nomi::formatUsbDisconnectedDetail(false, true, true, L"", L"");
    assert(launching.find(L"正在拉起 ADB 服务") != std::wstring::npos);

    // Checked and no adb.exe binary found: explicit missing-ADB message (never stalls)
    std::wstring missing = nomi::formatUsbDisconnectedDetail(false, true, false, L"", L"");
    assert(missing.find(L"adb.exe") != std::wstring::npos);
    assert(missing.find(L"Platform-Tools") != std::wstring::npos);
    assert(missing.find(L"正在拉起 ADB 服务") == std::wstring::npos);

    // Reachable with serial present
    std::wstring serial = nomi::formatUsbDisconnectedDetail(true, true, true, L"MIWATCH01", L"");
    assert(serial.find(L"MIWATCH01") != std::wstring::npos);

    // Reachable with diagnostic state
    std::wstring diag = nomi::formatUsbDisconnectedDetail(true, true, true, L"", L"USB 设备未授权");
    assert(diag == L"USB 设备未授权");

    // Reachable idle
    std::wstring idle = nomi::formatUsbDisconnectedDetail(true, true, true, L"", L"");
    assert(idle.find(L"等待 USB 底座连接") != std::wstring::npos);

    std::printf("[PASS] testMissingAdbStatusFormatting\n");
}

void testDependencyBannerVisibility() {
    // Case 1: Fully configured and connected -> 0 rows
    EngineStatus ok;
    ok.connected = true;
    ok.vbcableFound = true;
    ok.adbReachable = true;
    ok.adbChecked = true;
    ok.adbBinaryFound = true;
    DependencyBannerState bOk = nomi::computeDependencyBannerState(ok, ModePref::Auto, true);
    assert(!bOk.any());
    assert(bOk.visibleRowCount() == 0);

    // Case 2: Fresh PC without VB-Cable and without adb.exe in USB mode -> 2 rows (VB-Cable + ADB, no Wi-Fi)
    EngineStatus fresh;
    fresh.connected = false;
    fresh.vbcableFound = false;
    fresh.adbReachable = false;
    fresh.adbChecked = true;
    fresh.adbBinaryFound = false;
    DependencyBannerState bUsb = nomi::computeDependencyBannerState(fresh, ModePref::Usb, true);
    assert(bUsb.showVbCable);
    assert(bUsb.showAdbMissing);
    assert(!bUsb.showWifiFirewall);
    assert(bUsb.visibleRowCount() == 2);

    // Case 3: Auto mode immediately after launch -> VB-Cable + ADB, Wi-Fi firewall not yet shown
    DependencyBannerState bAutoEarly = nomi::computeDependencyBannerState(fresh, ModePref::Auto, false);
    assert(bAutoEarly.showVbCable);
    assert(bAutoEarly.showAdbMissing);
    assert(!bAutoEarly.showWifiFirewall);
    assert(bAutoEarly.visibleRowCount() == 2);

    // Case 4: Auto mode staying disconnected -> all 3 rows shown
    DependencyBannerState bAutoLate = nomi::computeDependencyBannerState(fresh, ModePref::Auto, true);
    assert(bAutoLate.showVbCable);
    assert(bAutoLate.showAdbMissing);
    assert(bAutoLate.showWifiFirewall);
    assert(bAutoLate.visibleRowCount() == 3);

    // Case 5: Wi-Fi / Wi-Fi Mic-Only mode disconnected with VB-Cable installed -> only Wi-Fi firewall row (no ADB row)
    EngineStatus wifiDisc = fresh;
    wifiDisc.vbcableFound = true;
    DependencyBannerState bWifi = nomi::computeDependencyBannerState(wifiDisc, ModePref::Wifi, false);
    assert(!bWifi.showVbCable);
    assert(!bWifi.showAdbMissing);
    assert(bWifi.showWifiFirewall);
    assert(bWifi.visibleRowCount() == 1);

    DependencyBannerState bWifiMic = nomi::computeDependencyBannerState(wifiDisc, ModePref::WifiMic, false);
    assert(!bWifiMic.showVbCable);
    assert(!bWifiMic.showAdbMissing);
    assert(bWifiMic.showWifiFirewall);

    // Case 6: Bluetooth mode disconnected with VB-Cable installed -> 0 rows
    DependencyBannerState bBt = nomi::computeDependencyBannerState(wifiDisc, ModePref::Bluetooth, true);
    assert(!bBt.any());

    // Case 7: Connected over Wi-Fi without VB-Cable -> only VB-Cable row remains
    EngineStatus wifiConn = fresh;
    wifiConn.connected = true;
    DependencyBannerState bConnNoVb = nomi::computeDependencyBannerState(wifiConn, ModePref::Wifi, true);
    assert(bConnNoVb.showVbCable);
    assert(!bConnNoVb.showAdbMissing);
    assert(!bConnNoVb.showWifiFirewall);
    assert(bConnNoVb.visibleRowCount() == 1);

    std::printf("[PASS] testDependencyBannerVisibility\n");
}

void testAutoRefreshOutputSelection() {
    std::vector<AudioDeviceInfo> beforeInstall = {
        {L"{spk-1}", L"Speakers (Realtek Audio)", true},
        {L"{hdmi-1}", L"Monitor Audio (NVIDIA)", false},
    };
    std::vector<AudioDeviceInfo> afterInstall = {
        {L"{spk-1}", L"Speakers (Realtek Audio)", true},
        {L"{vbc-1}", L"CABLE Input (VB-Audio Virtual Cable)", false},
        {L"{hdmi-1}", L"Monitor Audio (NVIDIA)", false},
    };

    // Scenario A: First-time user (no saved outputDeviceId), VB-Cable newly installed -> auto-selects CABLE Input
    int selA = nomi::resolveAutoRefreshOutputSelection(
        afterInstall, L"{spk-1}", L"", /*wasVbCableFound=*/false, /*nowVbCableFound=*/true);
    assert(selA == 1);
    assert(afterInstall[selA].id == L"{vbc-1}");

    // Scenario B: Unrelated USB headset plugged in while VB-Cable was already present -> preserves active selection
    std::vector<AudioDeviceInfo> withUsbHeadset = afterInstall;
    withUsbHeadset.push_back({L"{usb-hs}", L"USB Gaming Headset", false});
    int selB = nomi::resolveAutoRefreshOutputSelection(
        withUsbHeadset, L"{vbc-1}", L"", /*wasVbCableFound=*/true, /*nowVbCableFound=*/true);
    assert(selB == 1);
    assert(withUsbHeadset[selB].id == L"{vbc-1}");

    // Scenario C: Unrelated USB headset plugged in while VB-Cable is still absent -> preserves current output
    std::vector<AudioDeviceInfo> beforePlusUsb = beforeInstall;
    beforePlusUsb.push_back({L"{usb-hs}", L"USB Gaming Headset", false});
    int selC = nomi::resolveAutoRefreshOutputSelection(
        beforePlusUsb, L"{hdmi-1}", L"", /*wasVbCableFound=*/false, /*nowVbCableFound=*/false);
    assert(selC == 1);
    assert(beforePlusUsb[selC].id == L"{hdmi-1}");

    // Scenario D: User explicitly saved a custom output device in config.ini -> preserved even if VB-Cable appears
    int selD = nomi::resolveAutoRefreshOutputSelection(
        afterInstall, L"{hdmi-1}", L"{hdmi-1}", /*wasVbCableFound=*/false, /*nowVbCableFound=*/true);
    assert(selD == 2);
    assert(afterInstall[selD].id == L"{hdmi-1}");

    // Scenario E: Saved config device is no longer present and VB-Cable newly appears -> selects CABLE Input
    int selE = nomi::resolveAutoRefreshOutputSelection(
        afterInstall, L"{old-gone}", L"{old-gone}", /*wasVbCableFound=*/false, /*nowVbCableFound=*/true);
    assert(selE == 1);
    assert(afterInstall[selE].id == L"{vbc-1}");

    std::printf("[PASS] testAutoRefreshOutputSelection\n");
}

void testFirewallNetshCommandGeneration() {
    std::wstring args = nomi::buildFirewallNetshArgs();
    assert(args.find(L"netsh advfirewall firewall delete rule") != std::wstring::npos);
    assert(args.find(L"netsh advfirewall firewall add rule") != std::wstring::npos);
    assert(args.find(L"dir=in") != std::wstring::npos);
    assert(args.find(L"action=allow") != std::wstring::npos);
    assert(args.find(L"protocol=UDP") != std::wstring::npos);
    assert(args.find(L"localport=19678,19679,19680") != std::wstring::npos);
    assert(args.find(nomi::kFirewallRuleName) != std::wstring::npos);

    std::printf("[PASS] testFirewallNetshCommandGeneration\n");
}

} // namespace

int main() {
    testMissingAdbStatusFormatting();
    testDependencyBannerVisibility();
    testAutoRefreshOutputSelection();
    testFirewallNetshCommandGeneration();
    std::printf("ALL DEPENDENCY BANNER TESTS PASSED\n");
    return 0;
}
