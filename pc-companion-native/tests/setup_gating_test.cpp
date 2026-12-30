// Unit tests for speaker-routing safety gating, setup banner layout logic,
// output combobox placeholder mapping, hotplug VB-Cable auto-selection, and missing-ADB status diagnostics.

#include "../src/config.hpp"
#include "../src/setup_logic.hpp"
#include "../src/ui_layout.hpp"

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
    auto watchOnlyUsb = nomi::computeSetupBannerState(nomi::ModePref::Usb, true, false, /*collapsed=*/false,
                                                      nomi::VbCableHealthStatus::Healthy, /*watchAppMissing=*/true);
    assert(watchOnlyUsb.visible);
    assert(!watchOnlyUsb.needVbCable);
    assert(!watchOnlyUsb.needAdb);
    assert(watchOnlyUsb.needWatchApp);
    assert(watchOnlyUsb.missingCount == 1);
    assert(watchOnlyUsb.bannerHeight ==
           nomi::kSetupBannerHeaderHeight + nomi::kSetupBannerRowHeight + nomi::kSetupBannerBottomPad);
    assert(watchOnlyUsb.layoutOffsetY == watchOnlyUsb.bannerHeight + nomi::kSetupBannerGapBelow);

    auto vbAndWatchAuto = nomi::computeSetupBannerState(nomi::ModePref::Auto, false, false, /*collapsed=*/false,
                                                        nomi::VbCableHealthStatus::Healthy, /*watchAppMissing=*/true);
    assert(vbAndWatchAuto.visible);
    assert(vbAndWatchAuto.needVbCable);
    assert(!vbAndWatchAuto.needAdb);
    assert(vbAndWatchAuto.needWatchApp);
    assert(vbAndWatchAuto.missingCount == 2);
    assert(vbAndWatchAuto.bannerHeight ==
           nomi::kSetupBannerHeaderHeight + 2 * nomi::kSetupBannerRowHeight + nomi::kSetupBannerBottomPad);

    auto repairAndWatchUsb = nomi::computeSetupBannerState(nomi::ModePref::Usb, true, false, /*collapsed=*/false,
                                                           nomi::VbCableHealthStatus::InputMutedOrLowVolume,
                                                           /*watchAppMissing=*/true);
    assert(repairAndWatchUsb.visible);
    assert(repairAndWatchUsb.needVbRepair);
    assert(repairAndWatchUsb.needSoundSettings);
    assert(repairAndWatchUsb.needWatchApp);
    assert(repairAndWatchUsb.missingCount == 2);

    auto collapsedWatch = nomi::computeSetupBannerState(nomi::ModePref::Usb, false, false, /*collapsed=*/true,
                                                        nomi::VbCableHealthStatus::Healthy, /*watchAppMissing=*/true);
    assert(collapsedWatch.visible);
    assert(collapsedWatch.collapsed);
    assert(collapsedWatch.needVbCable);
    assert(collapsedWatch.needWatchApp);
    assert(collapsedWatch.missingCount == 2);
    assert(collapsedWatch.bannerHeight == nomi::kSetupBannerHeaderHeight);

    // When ADB is missing, needWatchApp is suppressed (ADB row takes precedence)
    auto adbMissingSuppressesWatch = nomi::computeSetupBannerState(nomi::ModePref::Usb, true, true, /*collapsed=*/false,
                                                                   nomi::VbCableHealthStatus::Healthy,
                                                                   /*watchAppMissing=*/true);
    assert(adbMissingSuppressesWatch.needAdb);
    assert(!adbMissingSuppressesWatch.needWatchApp);
    assert(adbMissingSuppressesWatch.missingCount == 1);

    // Non-USB modes hide needWatchApp
    for (nomi::ModePref m : {nomi::ModePref::Wifi, nomi::ModePref::WifiMic, nomi::ModePref::Bluetooth}) {
        auto nonUsbWatch = nomi::computeSetupBannerState(m, true, false, /*collapsed=*/false,
                                                         nomi::VbCableHealthStatus::Healthy, /*watchAppMissing=*/true);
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

void testVbCableHealthClassification() {
    // 1. Missing driver vs CABLE Input disabled
    {
        nomi::VbCableHealth h;
        h.probed = true;
        assert(nomi::classifyVbCableHealth(h) == nomi::VbCableHealthStatus::MissingDriver);

        // Installed but disabled CABLE Input classifies as InputDisabled (not MissingDriver)
        h.inputFound = true;
        h.inputActive = false;
        assert(nomi::classifyVbCableHealth(h) == nomi::VbCableHealthStatus::InputDisabled);
    }

    // 2. CABLE Input muted or below 5% volume (independent muteKnown / volumeKnown flags)
    {
        nomi::VbCableHealth h;
        h.probed = true;
        h.inputFound = true;
        h.inputActive = true;
        h.inputMuteKnown = true;
        h.inputMuted = true;
        h.inputVolumeKnown = false;
        h.inputVolumeScalar = 1.0f;
        h.outputFound = true;
        h.outputActive = true;
        h.outputIsDefaultConsole = true;
        assert(nomi::classifyVbCableHealth(h) == nomi::VbCableHealthStatus::InputMutedOrLowVolume);

        // If muteKnown is false, stale inputMuted=true must NOT trigger false positive
        h.inputMuteKnown = false;
        assert(nomi::classifyVbCableHealth(h) == nomi::VbCableHealthStatus::Healthy);

        h.inputMuteKnown = true;
        h.inputMuted = false;
        h.inputVolumeKnown = true;
        h.inputVolumeScalar = 0.0f;
        assert(nomi::classifyVbCableHealth(h) == nomi::VbCableHealthStatus::InputMutedOrLowVolume);

        h.inputVolumeScalar = 0.049f;
        assert(nomi::classifyVbCableHealth(h) == nomi::VbCableHealthStatus::InputMutedOrLowVolume);

        // Exactly 5% is considered audible (not low volume)
        h.inputVolumeScalar = 0.05f;
        assert(nomi::classifyVbCableHealth(h) == nomi::VbCableHealthStatus::Healthy);
    }

    // 3. CABLE Output disabled or missing
    {
        nomi::VbCableHealth h;
        h.probed = true;
        h.inputFound = true;
        h.inputActive = true;
        h.inputMuteKnown = true;
        h.inputVolumeKnown = true;
        h.inputVolumeScalar = 1.0f;
        h.outputFound = false;
        h.outputActive = false;
        assert(nomi::classifyVbCableHealth(h) == nomi::VbCableHealthStatus::OutputDisabledOrMissing);

        h.outputFound = true;
        h.outputActive = false;
        assert(nomi::classifyVbCableHealth(h) == nomi::VbCableHealthStatus::OutputDisabledOrMissing);
    }

    // 4. CABLE Output muted or below 5% volume
    {
        nomi::VbCableHealth h;
        h.probed = true;
        h.inputFound = true;
        h.inputActive = true;
        h.inputMuteKnown = true;
        h.inputVolumeKnown = true;
        h.inputVolumeScalar = 1.0f;
        h.outputFound = true;
        h.outputActive = true;
        h.outputMuteKnown = true;
        h.outputMuted = true;
        h.outputVolumeKnown = true;
        h.outputVolumeScalar = 0.8f;
        h.outputIsDefaultConsole = true;
        assert(nomi::classifyVbCableHealth(h) == nomi::VbCableHealthStatus::OutputMutedOrLowVolume);

        h.outputMuted = false;
        h.outputVolumeScalar = 0.02f;
        assert(nomi::classifyVbCableHealth(h) == nomi::VbCableHealthStatus::OutputMutedOrLowVolume);

        h.outputVolumeScalar = 0.05f;
        assert(nomi::classifyVbCableHealth(h) == nomi::VbCableHealthStatus::Healthy);
    }

    // 5. CABLE Output active and audible, NOT default Windows mic -> still Healthy (no intrusive false positive)
    {
        nomi::VbCableHealth h;
        h.probed = true;
        h.inputFound = true;
        h.inputActive = true;
        h.inputMuteKnown = true;
        h.inputVolumeKnown = true;
        h.inputVolumeScalar = 1.0f;
        h.outputFound = true;
        h.outputActive = true;
        h.outputMuteKnown = true;
        h.outputVolumeKnown = true;
        h.outputVolumeScalar = 1.0f;
        h.outputIsDefaultConsole = false;
        h.outputIsDefaultComm = false;
        assert(!h.isDefaultCapture());
        assert(nomi::classifyVbCableHealth(h) == nomi::VbCableHealthStatus::Healthy);

        h.outputIsDefaultComm = true;
        assert(h.isDefaultCapture());
        assert(nomi::classifyVbCableHealth(h) == nomi::VbCableHealthStatus::Healthy);

        h.outputIsDefaultComm = false;
        h.outputIsDefaultConsole = true;
        assert(h.isDefaultCapture());
        assert(nomi::classifyVbCableHealth(h) == nomi::VbCableHealthStatus::Healthy);
    }

    std::printf("[PASS] VB-Cable health state classification\n");
}

void testSetupBannerAndFooterHealthStates() {
    // Banner visibility & button flags for every VB-Cable health state
    {
        auto bHealthy =
            nomi::computeSetupBannerState(nomi::ModePref::Wifi, true, false, false, nomi::VbCableHealthStatus::Healthy);
        assert(!bHealthy.visible);
        assert(!bHealthy.hasVbCableRow());
        assert(bHealthy.missingCount == 0);

        // InputDisabled with vbCableFound=false must show Sound Settings (NOT Download VB-Cable)
        auto bInDisabled = nomi::computeSetupBannerState(nomi::ModePref::Wifi, false, false, false,
                                                         nomi::VbCableHealthStatus::InputDisabled);
        assert(bInDisabled.visible);
        assert(!bInDisabled.needVbCable);
        assert(!bInDisabled.needVbRepair);
        assert(bInDisabled.needSoundSettings);
        assert(bInDisabled.vbCableHealth == nomi::VbCableHealthStatus::InputDisabled);
        assert(bInDisabled.hasVbCableRow());
        assert(bInDisabled.missingCount == 1);

        auto bInMuted = nomi::computeSetupBannerState(nomi::ModePref::Wifi, true, false, false,
                                                      nomi::VbCableHealthStatus::InputMutedOrLowVolume);
        assert(bInMuted.visible);
        assert(!bInMuted.needVbCable);
        assert(bInMuted.needVbRepair);
        assert(bInMuted.needSoundSettings);
        assert(bInMuted.hasVbCableRow());
        assert(bInMuted.missingCount == 1);

        auto bOutMuted = nomi::computeSetupBannerState(nomi::ModePref::Usb, true, true, false,
                                                       nomi::VbCableHealthStatus::OutputMutedOrLowVolume);
        assert(bOutMuted.visible);
        assert(!bOutMuted.needVbCable);
        assert(bOutMuted.needVbRepair);
        assert(bOutMuted.needSoundSettings);
        assert(bOutMuted.needAdb);
        assert(bOutMuted.missingCount == 2);

        auto bOutDisabled = nomi::computeSetupBannerState(nomi::ModePref::Wifi, true, false, false,
                                                          nomi::VbCableHealthStatus::OutputDisabledOrMissing);
        assert(bOutDisabled.visible);
        assert(!bOutDisabled.needVbCable);
        assert(!bOutDisabled.needVbRepair);
        assert(bOutDisabled.needSoundSettings);
        assert(bOutDisabled.missingCount == 1);

        // Collapsed banner retains health status and shrinks height to header
        auto bCollapsed = nomi::computeSetupBannerState(nomi::ModePref::Wifi, true, false, true,
                                                        nomi::VbCableHealthStatus::InputMutedOrLowVolume);
        assert(bCollapsed.visible && bCollapsed.collapsed);
        assert(bCollapsed.bannerHeight == nomi::kSetupBannerHeaderHeight);
    }

    // resolveStatusFooter across all unhealthy states in both Chinese and English
    for (nomi::ResolvedLanguage lang : {nomi::ResolvedLanguage::Chinese, nomi::ResolvedLanguage::English}) {
        nomi::EngineStatus st;
        st.vbcableFound = true;
        st.vbCableHealth.probed = true;

        const nomi::VbCableHealthStatus unhealthyStates[] = {
            nomi::VbCableHealthStatus::MissingDriver,          nomi::VbCableHealthStatus::InputDisabled,
            nomi::VbCableHealthStatus::InputMutedOrLowVolume,  nomi::VbCableHealthStatus::OutputDisabledOrMissing,
            nomi::VbCableHealthStatus::OutputMutedOrLowVolume,
        };
        for (auto hs : unhealthyStates) {
            st.vbCableHealth.status = hs;
            auto f = nomi::resolveStatusFooter(st, L"", false, lang);
            assert(f.tone == nomi::StatusFooterTone::Warning);
            assert(f.text != nomi::tr(nomi::StrId::FooterVirtualMicReady, lang));
            assert(!f.text.empty());
        }

        // InputDisabled with vbcableFound=false (user manually chose physical device) shows InputDisabled warning
        st.vbcableFound = false;
        st.outputPaused = false;
        st.vbCableHealth.status = nomi::VbCableHealthStatus::InputDisabled;
        auto fInDis = nomi::resolveStatusFooter(st, L"", false, lang);
        assert(fInDis.tone == nomi::StatusFooterTone::Warning);
        assert(fInDis.text == nomi::tr(nomi::StrId::FooterVbInputDisabled, lang));

        // Healthy state (even when CABLE Output is not default mic) returns Subtle + ready copy
        st.vbcableFound = true;
        st.vbCableHealth.outputIsDefaultConsole = false;
        st.vbCableHealth.outputIsDefaultComm = false;
        st.vbCableHealth.status = nomi::VbCableHealthStatus::Healthy;
        auto fReady = nomi::resolveStatusFooter(st, L"", false, lang);
        assert(fReady.tone == nomi::StatusFooterTone::Subtle);
        assert(fReady.text == nomi::tr(nomi::StrId::FooterVirtualMicReady, lang));

        // Higher-priority states (outputPaused, errorCode, validationHint) still take precedence over VB-Cable health
        st.vbCableHealth.status = nomi::VbCableHealthStatus::InputMutedOrLowVolume;
        st.outputPaused = true;
        auto fPaused = nomi::resolveStatusFooter(st, L"", false, lang);
        assert(fPaused.tone == nomi::StatusFooterTone::Warning);
        assert(fPaused.text == nomi::tr(nomi::StrId::FooterOutputPaused, lang));

        st.outputPaused = false;
        st.errorCode = L"WASAPI_OPEN_FAIL";
        auto fErr = nomi::resolveStatusFooter(st, L"", false, lang);
        assert(fErr.tone == nomi::StatusFooterTone::Error);

        auto fHint = nomi::resolveStatusFooter(st, L"Hint test", true, lang);
        assert(fHint.tone == nomi::StatusFooterTone::Warning);
        assert(fHint.text == L"Hint test");
    }

    std::printf("[PASS] setup banner and status footer VB-Cable health states\n");
}

void testAdbDeviceClassificationAndTargetSelection() {
    // 1. ro.build.characteristics classification
    assert(nomi::classifyAdbCharacteristics("watch") == nomi::AdbDeviceKind::Watch);
    assert(nomi::classifyAdbCharacteristics("nosdcard,watch\r\n") == nomi::AdbDeviceKind::Watch);
    assert(nomi::classifyAdbCharacteristics("default, WATCH ") == nomi::AdbDeviceKind::Watch);
    assert(nomi::classifyAdbCharacteristics("default") == nomi::AdbDeviceKind::NonWatch);
    assert(nomi::classifyAdbCharacteristics("phone,nosdcard") == nomi::AdbDeviceKind::NonWatch);
    assert(nomi::classifyAdbCharacteristics("") == nomi::AdbDeviceKind::Unknown);
    assert(nomi::classifyAdbCharacteristics("   \r\n") == nomi::AdbDeviceKind::Unknown);

    // 2. Model sanitization
    assert(nomi::sanitizeAdbModelString("  Pixel Watch 2\r\n") == L"Pixel Watch 2");
    assert(nomi::sanitizeAdbModelString("Watch\x01\x02\tPro\n") == L"Watch Pro");

    // 3. Phone listed BEFORE Wear OS watch -> auto-selects watch without touching phone
    {
        const std::vector<nomi::UsbAdbDeviceInfo> devices = {
            {"PHONE01", L"Pixel 8", nomi::AdbDeviceKind::NonWatch, nomi::WatchAppState::Missing},
            {"WATCH01", L"Pixel Watch 2", nomi::AdbDeviceKind::Watch, nomi::WatchAppState::Missing},
        };
        const auto res = nomi::resolveUsbWatchTarget(devices, "", nomi::ResolvedLanguage::English);
        assert(res.targetSerial == "WATCH01");
        assert(res.targetModel == L"Pixel Watch 2");
        assert(res.targetLabel == L"Pixel Watch 2 (WATCH01)");
        assert(res.targetAppState == nomi::WatchAppState::Missing);
        assert(!res.selectionRequired);
        assert(!res.showPicker);
    }

    // 4. Single confirmed watch -> auto-selects watch
    {
        const std::vector<nomi::UsbAdbDeviceInfo> devices = {
            {"WATCH01", L"Galaxy Watch 6", nomi::AdbDeviceKind::Watch, nomi::WatchAppState::Installed},
        };
        const auto res = nomi::resolveUsbWatchTarget(devices, "", nomi::ResolvedLanguage::English);
        assert(res.targetSerial == "WATCH01");
        assert(res.targetAppState == nomi::WatchAppState::Installed);
        assert(!res.selectionRequired);
        assert(!res.showPicker);
    }

    // 5. Single confirmed phone or single unknown device -> NEVER auto-select for sideloading
    {
        const std::vector<nomi::UsbAdbDeviceInfo> phoneOnly = {
            {"PHONE01", L"Pixel 8", nomi::AdbDeviceKind::NonWatch, nomi::WatchAppState::Missing},
        };
        const auto resPhone = nomi::resolveUsbWatchTarget(phoneOnly, "", nomi::ResolvedLanguage::English);
        assert(resPhone.targetSerial.empty());
        assert(!resPhone.selectionRequired);
        assert(!resPhone.showPicker);

        const std::vector<nomi::UsbAdbDeviceInfo> unknownOnly = {
            {"DEV01", L"Android", nomi::AdbDeviceKind::Unknown, nomi::WatchAppState::Missing},
        };
        const auto resUnknown = nomi::resolveUsbWatchTarget(unknownOnly, "", nomi::ResolvedLanguage::English);
        assert(resUnknown.targetSerial.empty());
    }

    // 6. Two watches online -> requires explicit user selection from banner picker
    {
        const std::vector<nomi::UsbAdbDeviceInfo> twoWatches = {
            {"WATCH01", L"Pixel Watch 2", nomi::AdbDeviceKind::Watch, nomi::WatchAppState::Missing},
            {"WATCH02", L"Galaxy Watch 6", nomi::AdbDeviceKind::Watch, nomi::WatchAppState::Missing},
        };
        const auto unresolved = nomi::resolveUsbWatchTarget(twoWatches, "", nomi::ResolvedLanguage::English);
        assert(unresolved.targetSerial.empty());
        assert(unresolved.selectionRequired);
        assert(unresolved.showPicker);
        assert(unresolved.hasAnyCandidateMissing);

        // Selecting Watch 2 explicitly unlocks target while keeping picker visible
        const auto selected = nomi::resolveUsbWatchTarget(twoWatches, "WATCH02", nomi::ResolvedLanguage::English);
        assert(selected.targetSerial == "WATCH02");
        assert(selected.targetModel == L"Galaxy Watch 6");
        assert(!selected.selectionRequired);
        assert(selected.showPicker);
    }

    // 7. Two ambiguous USB devices (no confirmed watch) -> requires explicit selection
    {
        const std::vector<nomi::UsbAdbDeviceInfo> ambiguous = {
            {"DEV01", L"Android A", nomi::AdbDeviceKind::Unknown, nomi::WatchAppState::Missing},
            {"DEV02", L"Android B", nomi::AdbDeviceKind::NonWatch, nomi::WatchAppState::Missing},
        };
        const auto unresolved = nomi::resolveUsbWatchTarget(ambiguous, "", nomi::ResolvedLanguage::English);
        assert(unresolved.targetSerial.empty());
        assert(unresolved.selectionRequired);
        assert(unresolved.showPicker);

        const auto selected = nomi::resolveUsbWatchTarget(ambiguous, "DEV01", nomi::ResolvedLanguage::English);
        assert(selected.targetSerial == "DEV01");
        assert(!selected.selectionRequired);
        assert(selected.showPicker);
    }

    std::printf("[PASS] ADB watch classification and multi-device target selection\n");
}

void testAdbErrorParsingAndDiagnosticSanitization() {
    assert(nomi::classifyAdbErrorOutput("Failure [INSTALL_FAILED_INSUFFICIENT_STORAGE]") ==
           nomi::AdbErrorCategory::InsufficientStorage);
    assert(nomi::classifyAdbErrorOutput("Failure [INSTALL_FAILED_UPDATE_INCOMPATIBLE: signatures do not match]") ==
           nomi::AdbErrorCategory::SignatureMismatch);
    assert(nomi::classifyAdbErrorOutput("Failure [INSTALL_FAILED_USER_RESTRICTED: Install canceled by user]") ==
           nomi::AdbErrorCategory::UserRestricted);
    assert(
        nomi::classifyAdbErrorOutput("adb.exe: device unauthorized.\nThis adb server's $ADB_VENDOR_KEYS is not set") ==
        nomi::AdbErrorCategory::Unauthorized);
    assert(nomi::classifyAdbErrorOutput("adb.exe: device offline") == nomi::AdbErrorCategory::Offline);
    assert(nomi::classifyAdbErrorOutput("", /*timedOut=*/true) == nomi::AdbErrorCategory::Timeout);
    assert(nomi::classifyAdbErrorOutput("some unrecognized failure") == nomi::AdbErrorCategory::Unknown);

    assert(nomi::mapAdbErrorToStrId(nomi::AdbErrorCategory::InsufficientStorage, nomi::AdbInstallStep::Install) ==
           nomi::StrId::ErrWatchApkInsufficientStorage);
    assert(nomi::mapAdbErrorToStrId(nomi::AdbErrorCategory::SignatureMismatch, nomi::AdbInstallStep::Install) ==
           nomi::StrId::ErrWatchApkSignatureMismatch);
    assert(nomi::mapAdbErrorToStrId(nomi::AdbErrorCategory::Unauthorized, nomi::AdbInstallStep::Grant) ==
           nomi::StrId::ErrWatchApkUnauthorized);
    assert(nomi::mapAdbErrorToStrId(nomi::AdbErrorCategory::UserRestricted, nomi::AdbInstallStep::Install) ==
           nomi::StrId::ErrWatchApkUserRestricted);
    assert(nomi::mapAdbErrorToStrId(nomi::AdbErrorCategory::Offline, nomi::AdbInstallStep::Start) ==
           nomi::StrId::ErrWatchApkOffline);
    assert(nomi::mapAdbErrorToStrId(nomi::AdbErrorCategory::Timeout, nomi::AdbInstallStep::Install) ==
           nomi::StrId::ErrWatchApkTimeout);
    assert(nomi::mapAdbErrorToStrId(nomi::AdbErrorCategory::Unknown, nomi::AdbInstallStep::Install) ==
           nomi::StrId::ErrWatchApkInstallFail);
    assert(nomi::mapAdbErrorToStrId(nomi::AdbErrorCategory::Unknown, nomi::AdbInstallStep::Grant) ==
           nomi::StrId::ErrWatchApkGrantFail);
    assert(nomi::mapAdbErrorToStrId(nomi::AdbErrorCategory::Unknown, nomi::AdbInstallStep::Start) ==
           nomi::StrId::ErrWatchApkStartFail);

    // Sanitizer strips control chars, redacts Windows local & UNC paths, and caps length
    const std::string dirty = "adb: failed to install C:\\Users\\alice\\Downloads\\NomiWatchMic.apk\r\n\x07"
                              "from \\\\fileserver\\share\\watch.apk: Failure [INSTALL_FAILED_INSUFFICIENT_STORAGE]";
    const std::wstring sanitized = nomi::sanitizeAdbDiagnosticOutput(dirty, 160u);
    assert(sanitized.find(L"alice") == std::wstring::npos);
    assert(sanitized.find(L"fileserver") == std::wstring::npos);
    assert(sanitized.find(L"<path>") != std::wstring::npos);
    assert(sanitized.find(L"INSTALL_FAILED_INSUFFICIENT_STORAGE") != std::wstring::npos);
    assert(sanitized.find(L'\r') == std::wstring::npos);
    assert(sanitized.find(L'\n') == std::wstring::npos);
    assert(sanitized.find(L'\x07') == std::wstring::npos);

    const std::string huge(10000u, 'A');
    const std::wstring capped = nomi::sanitizeAdbDiagnosticOutput(huge, 64u);
    assert(capped.size() == 64u);
    assert(capped.substr(61u) == L"...");

    std::printf("[PASS] ADB error parsing and diagnostic output sanitization\n");
}

void testWatchAppRecoveryBannerAndMultiDeviceCopy() {
    // 1. Installed-but-needs-launch transitions banner into watchAppNeedsLaunch (not Missing)
    auto needsLaunch = nomi::computeSetupBannerState(nomi::ModePref::Usb, true, false, /*collapsed=*/false,
                                                     nomi::VbCableHealthStatus::Healthy, /*watchAppMissing=*/false,
                                                     /*watchAppNeedsLaunch=*/true, /*watchAppSelectTarget=*/false,
                                                     /*showWatchTargetPicker=*/false);
    assert(needsLaunch.visible);
    assert(needsLaunch.needWatchApp);
    assert(needsLaunch.watchAppNeedsLaunch);
    assert(!needsLaunch.watchAppSelectTarget);
    assert(!needsLaunch.showWatchTargetPicker);
    assert(needsLaunch.missingCount == 1);

    // 2. Multi-device selection required shows target picker in banner
    auto selectTarget = nomi::computeSetupBannerState(nomi::ModePref::Auto, true, false, /*collapsed=*/false,
                                                      nomi::VbCableHealthStatus::Healthy, /*watchAppMissing=*/false,
                                                      /*watchAppNeedsLaunch=*/false, /*watchAppSelectTarget=*/true,
                                                      /*showWatchTargetPicker=*/true);
    assert(selectTarget.visible);
    assert(selectTarget.needWatchApp);
    assert(selectTarget.watchAppSelectTarget);
    assert(selectTarget.showWatchTargetPicker);
    assert(!selectTarget.watchAppNeedsLaunch);

    // 3. formatDisconnectedDetail & populatePlainStatusCopy for NeedsLaunch, multi-device selection, and watch label
    for (nomi::ModePref m : {nomi::ModePref::Usb, nomi::ModePref::Auto}) {
        const std::wstring enSelect = nomi::formatDisconnectedDetail(m, true, false, true, L"", L"", false, false,
                                                                     nomi::ResolvedLanguage::English, false, true);
        assert(enSelect.find(L"Multiple USB devices") != std::wstring::npos);

        const std::wstring enNeedsLaunch = nomi::formatDisconnectedDetail(
            m, true, false, true, L"Pixel Watch 2", L"", false, false, nomi::ResolvedLanguage::English, true, false);
        assert(enNeedsLaunch.find(L"Pixel Watch 2") != std::wstring::npos);
        assert(enNeedsLaunch.find(L"Retry Launch") != std::wstring::npos);

        nomi::StatusCopyInput in;
        in.mode = m;
        in.adbReachable = true;
        in.hasUsbDevice = true;
        in.selectedWatchLabel = L"Pixel Watch 2";
        in.watchAppNeedsLaunch = true;
        nomi::EngineStatus st;
        nomi::populatePlainStatusCopy(in, st, nomi::ResolvedLanguage::English);
        assert(st.detail.find(L"Pixel Watch 2") != std::wstring::npos);
        assert(st.detail.find(L"Retry Launch") != std::wstring::npos);

        in.watchAppNeedsLaunch = false;
        in.usbTargetSelectionRequired = true;
        nomi::populatePlainStatusCopy(in, st, nomi::ResolvedLanguage::English);
        assert(st.detail.find(L"Multiple USB devices") != std::wstring::npos);
    }

    std::printf("[PASS] watch app recovery banner and multi-device status copy\n");
}

} // namespace

int main() {
    testResolveOutputSelectionWithoutVbCable();
    testResolveOutputSelectionWithVbCable();
    testAutoRefreshVbCableSelection();
    testOutputComboPlaceholderMapping();
    testSetupBannerStates();
    testDisconnectedStatusDetails();
    testVbCableHealthClassification();
    testSetupBannerAndFooterHealthStates();
    testAdbDeviceClassificationAndTargetSelection();
    testAdbErrorParsingAndDiagnosticSanitization();
    testWatchAppRecoveryBannerAndMultiDeviceCopy();
    std::printf("ALL SETUP GATING TESTS PASSED\n");
    return 0;
}
