// Unit tests for speaker-routing safety gating, setup banner layout logic,
// output combobox placeholder mapping, hotplug VB-Cable auto-selection, and missing-ADB status diagnostics.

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

    assert(nomi::resolveOutputSelection(outputs, L"") == 1);
    assert(nomi::resolveOutputSelection(outputs, L"dev-stale") == 1);
    assert(nomi::resolveOutputSelection(outputs, L"dev-speakers") == 0);

    std::printf("[PASS] resolveOutputSelection with VB-Cable\n");
}

void testAutoRefreshVbCableSelection() {
    std::vector<nomi::AudioDeviceInfo> beforeInstall = {
        {L"{spk-1}", L"Speakers (Realtek Audio)", true},
        {L"{hdmi-1}", L"Monitor Audio (NVIDIA)", false},
    };
    std::vector<nomi::AudioDeviceInfo> afterInstall = {
        {L"{spk-1}", L"Speakers (Realtek Audio)", true},
        {L"{vbc-1}", L"CABLE Input (VB-Audio Virtual Cable)", false},
        {L"{hdmi-1}", L"Monitor Audio (NVIDIA)", false},
    };

    // Scenario A: First-time user (paused / no saved output), VB-Cable newly installed -> auto-selects CABLE Input
    int selA = nomi::resolveAutoRefreshOutputSelection(afterInstall, L"", L"", /*wasVbCableFound=*/false,
                                                       /*nowVbCableFound=*/true);
    assert(selA == 1);
    assert(afterInstall[selA].id == L"{vbc-1}");

    // Scenario B: Unrelated USB headset plugged in while VB-Cable was already present -> preserves active selection
    std::vector<nomi::AudioDeviceInfo> withUsbHeadset = afterInstall;
    withUsbHeadset.push_back({L"{usb-hs}", L"USB Gaming Headset", false});
    int selB = nomi::resolveAutoRefreshOutputSelection(withUsbHeadset, L"{vbc-1}", L"", /*wasVbCableFound=*/true,
                                                       /*nowVbCableFound=*/true);
    assert(selB == 1);
    assert(withUsbHeadset[selB].id == L"{vbc-1}");

    // Scenario C: Unrelated USB headset plugged in while VB-Cable is still absent -> stays paused (-1) if no override
    std::vector<nomi::AudioDeviceInfo> beforePlusUsb = beforeInstall;
    beforePlusUsb.push_back({L"{usb-hs}", L"USB Gaming Headset", false});
    int selC = nomi::resolveAutoRefreshOutputSelection(beforePlusUsb, L"", L"", /*wasVbCableFound=*/false,
                                                       /*nowVbCableFound=*/false);
    assert(selC == -1);

    // Scenario D: User explicitly saved a custom physical output device in config.ini -> preserved even when VB-Cable appears
    int selD = nomi::resolveAutoRefreshOutputSelection(afterInstall, L"{hdmi-1}", L"{hdmi-1}",
                                                       /*wasVbCableFound=*/false, /*nowVbCableFound=*/true);
    assert(selD == 2);
    assert(afterInstall[selD].id == L"{hdmi-1}");

    // Scenario E: Saved config device is gone and VB-Cable newly appears -> selects CABLE Input
    int selE = nomi::resolveAutoRefreshOutputSelection(afterInstall, L"{old-gone}", L"{old-gone}",
                                                       /*wasVbCableFound=*/false, /*nowVbCableFound=*/true);
    assert(selE == 1);
    assert(afterInstall[selE].id == L"{vbc-1}");

    std::printf("[PASS] auto-refresh VB-Cable hotplug selection\n");
}

void testOutputComboPlaceholderMapping() {
    assert(nomi::deviceIndexToOutputComboIndex(-1, true) == 0);
    assert(nomi::deviceIndexToOutputComboIndex(0, true) == 1);
    assert(nomi::deviceIndexToOutputComboIndex(1, true) == 2);

    assert(nomi::outputComboIndexToDeviceIndex(0, true, 2) == -1);
    assert(nomi::outputComboIndexToDeviceIndex(1, true, 2) == 0);
    assert(nomi::outputComboIndexToDeviceIndex(2, true, 2) == 1);
    assert(nomi::outputComboIndexToDeviceIndex(3, true, 2) == -1);

    assert(nomi::deviceIndexToOutputComboIndex(0, false) == 0);
    assert(nomi::deviceIndexToOutputComboIndex(1, false) == 1);
    assert(nomi::outputComboIndexToDeviceIndex(0, false, 2) == 0);
    assert(nomi::outputComboIndexToDeviceIndex(1, false, 2) == 1);
    assert(nomi::outputComboIndexToDeviceIndex(-1, false, 2) == -1);

    std::printf("[PASS] output combobox placeholder index mapping\n");
}

void testSetupBannerStates() {
    auto usbBoth = nomi::computeSetupBannerState(nomi::ModePref::Usb, false, true);
    assert(usbBoth.visible);
    assert(usbBoth.needVbCable);
    assert(usbBoth.needAdb);
    assert(usbBoth.missingCount == 2);
    assert(usbBoth.layoutOffsetY > 0);

    auto autoBoth = nomi::computeSetupBannerState(nomi::ModePref::Auto, false, true);
    assert(autoBoth == usbBoth);

    auto wifiVbOnly = nomi::computeSetupBannerState(nomi::ModePref::Wifi, false, true);
    assert(wifiVbOnly.visible);
    assert(wifiVbOnly.needVbCable);
    assert(!wifiVbOnly.needAdb);
    assert(wifiVbOnly.missingCount == 1);
    assert(wifiVbOnly.layoutOffsetY > 0);
    assert(wifiVbOnly.layoutOffsetY < usbBoth.layoutOffsetY);

    for (nomi::ModePref m : {nomi::ModePref::Wifi, nomi::ModePref::WifiMic, nomi::ModePref::Bluetooth}) {
        auto collapsed = nomi::computeSetupBannerState(m, true, true);
        assert(!collapsed.visible);
        assert(!collapsed.needVbCable);
        assert(!collapsed.needAdb);
        assert(collapsed.missingCount == 0);
        assert(collapsed.bannerHeight == 0);
        assert(collapsed.layoutOffsetY == 0);
    }

    auto allReady = nomi::computeSetupBannerState(nomi::ModePref::Usb, true, false);
    assert(!allReady.visible);
    assert(!allReady.collapsed);
    assert(allReady.layoutOffsetY == 0);

    // Collapsed setup banner retains missingCount & visibility while shrinking to 1 summary row
    auto collapsedBoth = nomi::computeSetupBannerState(nomi::ModePref::Auto, false, true, /*collapsed=*/true);
    assert(collapsedBoth.visible);
    assert(collapsedBoth.collapsed);
    assert(collapsedBoth.needVbCable);
    assert(collapsedBoth.needAdb);
    assert(!collapsedBoth.needWatchApp);
    assert(collapsedBoth.missingCount == 2);
    assert(collapsedBoth.bannerHeight == nomi::kSetupBannerHeaderHeight);
    assert(collapsedBoth.bannerHeight < autoBoth.bannerHeight);
    assert(collapsedBoth.layoutOffsetY == nomi::kSetupBannerHeaderHeight + nomi::kSetupBannerGapBelow);

    // Watch app missing on connected USB watch (ADB reachable)
    auto watchOnlyUsb =
        nomi::computeSetupBannerState(nomi::ModePref::Usb, true, false, /*collapsed=*/false, /*watchAppMissing=*/true);
    assert(watchOnlyUsb.visible);
    assert(!watchOnlyUsb.needVbCable);
    assert(!watchOnlyUsb.needAdb);
    assert(watchOnlyUsb.needWatchApp);
    assert(watchOnlyUsb.missingCount == 1);
    assert(watchOnlyUsb.bannerHeight ==
           nomi::kSetupBannerHeaderHeight + nomi::kSetupBannerRowHeight + nomi::kSetupBannerBottomPad);
    assert(watchOnlyUsb.layoutOffsetY == watchOnlyUsb.bannerHeight + nomi::kSetupBannerGapBelow);

    auto vbAndWatchAuto = nomi::computeSetupBannerState(nomi::ModePref::Auto, false, false, /*collapsed=*/false,
                                                        /*watchAppMissing=*/true);
    assert(vbAndWatchAuto.visible);
    assert(vbAndWatchAuto.needVbCable);
    assert(!vbAndWatchAuto.needAdb);
    assert(vbAndWatchAuto.needWatchApp);
    assert(vbAndWatchAuto.missingCount == 2);
    assert(vbAndWatchAuto.bannerHeight ==
           nomi::kSetupBannerHeaderHeight + 2 * nomi::kSetupBannerRowHeight + nomi::kSetupBannerBottomPad);

    auto collapsedWatch =
        nomi::computeSetupBannerState(nomi::ModePref::Usb, false, false, /*collapsed=*/true, /*watchAppMissing=*/true);
    assert(collapsedWatch.visible);
    assert(collapsedWatch.collapsed);
    assert(collapsedWatch.needVbCable);
    assert(collapsedWatch.needWatchApp);
    assert(collapsedWatch.missingCount == 2);
    assert(collapsedWatch.bannerHeight == nomi::kSetupBannerHeaderHeight);

    // When ADB is missing, needWatchApp is suppressed (ADB row takes precedence)
    auto adbMissingSuppressesWatch =
        nomi::computeSetupBannerState(nomi::ModePref::Usb, true, true, /*collapsed=*/false, /*watchAppMissing=*/true);
    assert(adbMissingSuppressesWatch.needAdb);
    assert(!adbMissingSuppressesWatch.needWatchApp);
    assert(adbMissingSuppressesWatch.missingCount == 1);

    // Non-USB modes hide needWatchApp
    for (nomi::ModePref m : {nomi::ModePref::Wifi, nomi::ModePref::WifiMic, nomi::ModePref::Bluetooth}) {
        auto nonUsbWatch = nomi::computeSetupBannerState(m, true, false, /*collapsed=*/false, /*watchAppMissing=*/true);
        assert(!nonUsbWatch.visible);
        assert(!nonUsbWatch.needWatchApp);
        assert(nonUsbWatch.missingCount == 0);
        assert(nonUsbWatch.bannerHeight == 0);
        assert(nonUsbWatch.layoutOffsetY == 0);
    }

    std::printf("[PASS] setup banner visibility, collapsed summary, and layout offset states\n");
}

void testDisconnectedStatusDetails() {
    nomi::setActiveLanguage(nomi::ResolvedLanguage::Chinese);
    auto usbDockMissingAdb = nomi::formatDisconnectedDetail(nomi::ModePref::Usb, false, true, true, L"", L"");
    assert(usbDockMissingAdb.find(L"USB 底座") != std::wstring::npos);
    assert(usbDockMissingAdb.find(L"adb.exe") != std::wstring::npos);
    assert(usbDockMissingAdb.find(L"正在拉起") == std::wstring::npos);

    auto usbNoDockMissingAdb = nomi::formatDisconnectedDetail(nomi::ModePref::Usb, false, true, false, L"", L"");
    assert(usbNoDockMissingAdb.find(L"adb.exe") != std::wstring::npos);
    assert(usbNoDockMissingAdb.find(L"正在拉起") == std::wstring::npos);

    auto usbStarting = nomi::formatDisconnectedDetail(nomi::ModePref::Usb, false, false, false, L"", L"");
    assert(usbStarting.find(L"正在拉起 ADB 服务") != std::wstring::npos);

    auto autoDockMissingAdb = nomi::formatDisconnectedDetail(nomi::ModePref::Auto, false, true, true, L"", L"");
    assert(autoDockMissingAdb.find(L"USB 底座") != std::wstring::npos);
    assert(autoDockMissingAdb.find(L"adb.exe") != std::wstring::npos);

    auto autoNoDockMissingAdb = nomi::formatDisconnectedDetail(nomi::ModePref::Auto, false, true, false, L"", L"");
    assert(autoNoDockMissingAdb == L"自动监听 USB 底座 / Wi-Fi...");

    auto wifiMissingAdb = nomi::formatDisconnectedDetail(nomi::ModePref::Wifi, false, true, true, L"", L"");
    assert(wifiMissingAdb == L"局域网搜索手表 Wi-Fi...");

    auto usbWatchMissing = nomi::formatDisconnectedDetail(nomi::ModePref::Usb, true, false, true, L"WATCH01", L"",
                                                          /*watchAppMissing=*/true, /*watchAppInstalling=*/false);
    assert(usbWatchMissing.find(L"WATCH01") != std::wstring::npos);
    assert(usbWatchMissing.find(L"未检测到手表应用") != std::wstring::npos);

    auto usbWatchInstalling = nomi::formatDisconnectedDetail(nomi::ModePref::Usb, true, false, true, L"WATCH01", L"",
                                                             /*watchAppMissing=*/true, /*watchAppInstalling=*/true);
    assert(usbWatchInstalling.find(L"WATCH01") != std::wstring::npos);
    assert(usbWatchInstalling.find(L"安装应用") != std::wstring::npos);

    auto autoWatchMissing = nomi::formatDisconnectedDetail(nomi::ModePref::Auto, true, false, true, L"WATCH01", L"",
                                                           /*watchAppMissing=*/true, /*watchAppInstalling=*/false);
    assert(autoWatchMissing.find(L"WATCH01") != std::wstring::npos);
    assert(autoWatchMissing.find(L"未检测到手表应用") != std::wstring::npos);

    auto autoWatchInstalling = nomi::formatDisconnectedDetail(nomi::ModePref::Auto, true, false, true, L"WATCH01", L"",
                                                              /*watchAppMissing=*/true, /*watchAppInstalling=*/true);
    assert(autoWatchInstalling.find(L"WATCH01") != std::wstring::npos);
    assert(autoWatchInstalling.find(L"安装应用") != std::wstring::npos);

    // English output check
    nomi::setActiveLanguage(nomi::ResolvedLanguage::English);
    assert(nomi::formatDisconnectedDetail(nomi::ModePref::Auto, false, true, false, L"", L"") ==
           L"Auto listening on USB / Wi-Fi...");
    assert(nomi::formatDisconnectedDetail(nomi::ModePref::Wifi, false, true, true, L"", L"") ==
           L"Searching LAN for watch Wi-Fi...");
    auto enUsbWatchMissing = nomi::formatDisconnectedDetail(nomi::ModePref::Usb, true, false, true, L"WATCH01", L"",
                                                            /*watchAppMissing=*/true, /*watchAppInstalling=*/false);
    assert(enUsbWatchMissing.find(L"WATCH01") != std::wstring::npos);
    assert(enUsbWatchMissing.find(L"watch app not found") != std::wstring::npos);
    auto enUsbWatchInstalling = nomi::formatDisconnectedDetail(nomi::ModePref::Usb, true, false, true, L"WATCH01", L"",
                                                               /*watchAppMissing=*/true, /*watchAppInstalling=*/true);
    assert(enUsbWatchInstalling.find(L"WATCH01") != std::wstring::npos);
    assert(enUsbWatchInstalling.find(L"Installing app on USB watch") != std::wstring::npos);
    auto enAutoWatchMissing = nomi::formatDisconnectedDetail(nomi::ModePref::Auto, true, false, true, L"WATCH01", L"",
                                                             /*watchAppMissing=*/true, /*watchAppInstalling=*/false);
    assert(enAutoWatchMissing.find(L"WATCH01") != std::wstring::npos);
    assert(enAutoWatchMissing.find(L"watch app not found") != std::wstring::npos);

    std::printf("[PASS] disconnected status detail formatting\n");
}

} // namespace

int main() {
    testResolveOutputSelectionWithoutVbCable();
    testResolveOutputSelectionWithVbCable();
    testAutoRefreshVbCableSelection();
    testOutputComboPlaceholderMapping();
    testSetupBannerStates();
    testDisconnectedStatusDetails();
    std::printf("ALL SETUP GATING TESTS PASSED\n");
    return 0;
}
