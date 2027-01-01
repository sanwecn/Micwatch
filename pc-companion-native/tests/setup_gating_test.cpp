// Unit tests for speaker-routing safety gating, setup banner layout logic,
// output combobox placeholder mapping, hotplug VB-Cable auto-selection, and missing-ADB status diagnostics.

#include "../src/config.hpp"
#include "../src/setup_logic.hpp"
#include "../src/ui_layout.hpp"
#include "../src/ui_timer_policy.hpp"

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

    // Bluetooth pairing missing: shown only in Bluetooth mode
    {
        auto btOnly = nomi::computeSetupBannerState(nomi::ModePref::Bluetooth, true, false, /*collapsed=*/false,
                                                    nomi::VbCableHealthStatus::Healthy, /*watchAppMissing=*/false,
                                                    /*outputNotDefaultCapture=*/false, /*btPairingMissing=*/true);
        assert(btOnly.visible);
        assert(!btOnly.needVbCable);
        assert(!btOnly.needAdb);
        assert(!btOnly.needWatchApp);
        assert(btOnly.needBtPairing);
        assert(btOnly.missingCount == 1);
        assert(btOnly.bannerHeight ==
               nomi::kSetupBannerHeaderHeight + nomi::kSetupBannerRowHeight + nomi::kSetupBannerBottomPad);
        assert(btOnly.layoutOffsetY == btOnly.bannerHeight + nomi::kSetupBannerGapBelow);

        auto btAndVb = nomi::computeSetupBannerState(nomi::ModePref::Bluetooth, false, false, /*collapsed=*/false,
                                                     nomi::VbCableHealthStatus::Healthy, /*watchAppMissing=*/false,
                                                     /*outputNotDefaultCapture=*/false, /*btPairingMissing=*/true);
        assert(btAndVb.visible);
        assert(btAndVb.needVbCable);
        assert(btAndVb.needBtPairing);
        assert(btAndVb.missingCount == 2);
        assert(btAndVb.bannerHeight ==
               nomi::kSetupBannerHeaderHeight + 2 * nomi::kSetupBannerRowHeight + nomi::kSetupBannerBottomPad);

        auto btCollapsed = nomi::computeSetupBannerState(nomi::ModePref::Bluetooth, false, false, /*collapsed=*/true,
                                                         nomi::VbCableHealthStatus::Healthy, /*watchAppMissing=*/false,
                                                         /*outputNotDefaultCapture=*/false, /*btPairingMissing=*/true);
        assert(btCollapsed.visible && btCollapsed.collapsed);
        assert(btCollapsed.needVbCable && btCollapsed.needBtPairing);
        assert(btCollapsed.missingCount == 2);
        assert(btCollapsed.bannerHeight == nomi::kSetupBannerHeaderHeight);

        for (nomi::ModePref m :
             {nomi::ModePref::Auto, nomi::ModePref::Usb, nomi::ModePref::Wifi, nomi::ModePref::WifiMic}) {
            auto nonBt = nomi::computeSetupBannerState(m, true, false, /*collapsed=*/false,
                                                       nomi::VbCableHealthStatus::Healthy, /*watchAppMissing=*/false,
                                                       /*outputNotDefaultCapture=*/false, /*btPairingMissing=*/true);
            assert(!nonBt.visible);
            assert(!nonBt.needBtPairing);
            assert(nonBt.missingCount == 0);
            assert(nonBt.bannerHeight == 0);
            assert(nonBt.layoutOffsetY == 0);
        }
    }

    std::printf("[PASS] setup banner visibility, collapsed summary, and layout offset states\n");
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
        assert(!bHealthy.needDefaultMicHint);
        assert(!bHealthy.needSoundSettings);
        assert(!bHealthy.hasVbCableRow());
        assert(bHealthy.missingCount == 0);

        // Healthy with outputNotDefaultCapture=true shows informational banner with Sound Settings button only
        auto bNotDefault = nomi::computeSetupBannerState(nomi::ModePref::Wifi, true, false, false,
                                                         nomi::VbCableHealthStatus::Healthy, false, true);
        assert(bNotDefault.visible);
        assert(!bNotDefault.needVbCable);
        assert(!bNotDefault.needVbRepair);
        assert(bNotDefault.needDefaultMicHint);
        assert(bNotDefault.needSoundSettings);
        assert(bNotDefault.vbCableHealth == nomi::VbCableHealthStatus::Healthy);
        assert(bNotDefault.hasVbCableRow());
        assert(bNotDefault.missingCount == 1);

        // shouldDefaultBannerCollapsed forwards needDefaultMicHint when computing expanded height
        const auto loNotDefaultExpanded = nomi::computeWindowLayout(nomi::ModePref::Wifi, false, bNotDefault);
        assert(nomi::shouldDefaultBannerCollapsed(nomi::ModePref::Wifi, false, bNotDefault,
                                                  loNotDefaultExpanded.clientHeight - 1));
        assert(!nomi::shouldDefaultBannerCollapsed(nomi::ModePref::Wifi, false, bNotDefault,
                                                   loNotDefaultExpanded.clientHeight));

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

        // Healthy + probed + not default capture returns Subtle + non-default mic hint
        st.vbcableFound = true;
        st.vbCableHealth.probed = true;
        st.vbCableHealth.outputIsDefaultConsole = false;
        st.vbCableHealth.outputIsDefaultComm = false;
        st.vbCableHealth.status = nomi::VbCableHealthStatus::Healthy;
        assert(st.vbCableHealth.needsDefaultCaptureHint());
        auto fNotDefault = nomi::resolveStatusFooter(st, L"", false, lang);
        assert(fNotDefault.tone == nomi::StatusFooterTone::Subtle);
        assert(fNotDefault.text == nomi::tr(nomi::StrId::FooterVbNotDefaultMic, lang));

        // Healthy + probed + default console capture returns Subtle + ready copy
        st.vbCableHealth.outputIsDefaultConsole = true;
        st.vbCableHealth.outputIsDefaultComm = false;
        assert(!st.vbCableHealth.needsDefaultCaptureHint());
        auto fReadyConsole = nomi::resolveStatusFooter(st, L"", false, lang);
        assert(fReadyConsole.tone == nomi::StatusFooterTone::Subtle);
        assert(fReadyConsole.text == nomi::tr(nomi::StrId::FooterVirtualMicReady, lang));

        // Healthy + probed + default communications capture returns Subtle + ready copy
        st.vbCableHealth.outputIsDefaultConsole = false;
        st.vbCableHealth.outputIsDefaultComm = true;
        assert(!st.vbCableHealth.needsDefaultCaptureHint());
        auto fReadyComm = nomi::resolveStatusFooter(st, L"", false, lang);
        assert(fReadyComm.tone == nomi::StatusFooterTone::Subtle);
        assert(fReadyComm.text == nomi::tr(nomi::StrId::FooterVirtualMicReady, lang));

        // Healthy + unprobed + not default capture does NOT show false hint before WASAPI enumeration completes
        st.vbCableHealth.probed = false;
        st.vbCableHealth.outputIsDefaultConsole = false;
        st.vbCableHealth.outputIsDefaultComm = false;
        assert(!st.vbCableHealth.needsDefaultCaptureHint());
        auto fUnprobed = nomi::resolveStatusFooter(st, L"", false, lang);
        assert(fUnprobed.tone == nomi::StatusFooterTone::Subtle);
        assert(fUnprobed.text == nomi::tr(nomi::StrId::FooterVirtualMicReady, lang));
        st.vbCableHealth.probed = true;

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

void testHeaderStatusDefaultCaptureTransitions() {
    nomi::EngineStatus prev;
    prev.vbcableFound = true;
    prev.vbCableHealth.probed = false;
    prev.vbCableHealth.status = nomi::VbCableHealthStatus::Healthy;
    prev.vbCableHealth.outputIsDefaultConsole = false;
    prev.vbCableHealth.outputIsDefaultComm = false;

    nomi::EngineStatus next = prev;
    assert(!nomi::hasHeaderStatusChanged(prev, next));

    // Probed transition triggers header repaint
    next.vbCableHealth.probed = true;
    assert(nomi::hasHeaderStatusChanged(prev, next));

    // Console default capture transition triggers header repaint
    prev = next;
    next.vbCableHealth.outputIsDefaultConsole = true;
    assert(nomi::hasHeaderStatusChanged(prev, next));

    // Switching from console default to comm default keeps isDefaultCapture() true -> no spurious repaint
    prev = next;
    next.vbCableHealth.outputIsDefaultConsole = false;
    next.vbCableHealth.outputIsDefaultComm = true;
    assert(!nomi::hasHeaderStatusChanged(prev, next));

    // Losing default capture triggers header repaint
    prev = next;
    next.vbCableHealth.outputIsDefaultComm = false;
    assert(nomi::hasHeaderStatusChanged(prev, next));

    // Output route switching away from / back to CABLE Input triggers header repaint
    prev = next;
    next.outputIsVbCable = false;
    assert(nomi::hasHeaderStatusChanged(prev, next));
    prev = next;
    next.outputIsVbCable = true;
    assert(nomi::hasHeaderStatusChanged(prev, next));

    std::printf("[PASS] header status default capture transitions\n");
}

void testOutputRouteTruthAndDismissibleDefaultMicHint() {
    // 1. isOutputDeviceVbCable helper
    const std::vector<nomi::AudioDeviceInfo> outputs = {
        {L"dev-speakers", L"Speakers (Realtek(R) Audio)", true},
        {L"dev-vbcable", L"CABLE Input (VB-Audio Virtual Cable)", false},
        {L"dev-headset", L"USB Headset", false},
    };
    assert(nomi::isOutputDeviceVbCable(outputs, L"dev-vbcable"));
    assert(!nomi::isOutputDeviceVbCable(outputs, L"dev-speakers"));
    assert(!nomi::isOutputDeviceVbCable(outputs, L"dev-headset"));
    assert(!nomi::isOutputDeviceVbCable(outputs, L""));
    assert(!nomi::isOutputDeviceVbCable(outputs, L"dev-unknown"));

    // 2. resolveStatusFooter returns Warning (never FooterVirtualMicReady) when output is not CABLE Input
    for (nomi::ResolvedLanguage lang : {nomi::ResolvedLanguage::Chinese, nomi::ResolvedLanguage::English}) {
        nomi::EngineStatus st;
        st.vbcableFound = true;
        st.outputPaused = false;
        st.outputIsVbCable = false;
        st.vbCableHealth.probed = true;
        st.vbCableHealth.status = nomi::VbCableHealthStatus::Healthy;
        st.vbCableHealth.outputIsDefaultConsole = true;

        auto fNotRouted = nomi::resolveStatusFooter(st, L"", false, lang);
        assert(fNotRouted.tone == nomi::StatusFooterTone::Warning);
        assert(fNotRouted.text == nomi::tr(nomi::StrId::FooterOutputNotVbCable, lang));
        assert(fNotRouted.text != nomi::tr(nomi::StrId::FooterVirtualMicReady, lang));

        // Even when CABLE Output is not default mic, route mismatch warning takes precedence
        st.vbCableHealth.outputIsDefaultConsole = false;
        auto fNotRoutedAndNotDefault = nomi::resolveStatusFooter(st, L"", false, lang);
        assert(fNotRoutedAndNotDefault.tone == nomi::StatusFooterTone::Warning);
        assert(fNotRoutedAndNotDefault.text == nomi::tr(nomi::StrId::FooterOutputNotVbCable, lang));

        // Once routed back to CABLE Input, footer recovers immediately
        st.outputIsVbCable = true;
        st.vbCableHealth.outputIsDefaultConsole = true;
        auto fRecovered = nomi::resolveStatusFooter(st, L"", false, lang);
        assert(fRecovered.tone == nomi::StatusFooterTone::Subtle);
        assert(fRecovered.text == nomi::tr(nomi::StrId::FooterVirtualMicReady, lang));

        // outputPaused still takes precedence over outputIsVbCable=false
        st.outputIsVbCable = false;
        st.outputPaused = true;
        auto fPaused = nomi::resolveStatusFooter(st, L"", false, lang);
        assert(fPaused.tone == nomi::StatusFooterTone::Warning);
        assert(fPaused.text == nomi::tr(nomi::StrId::FooterOutputPaused, lang));
    }

    // 3. computeSetupBannerState: dismissDefaultMicHint hides only the default-mic hint, never real faults or route mismatch
    {
        // Healthy + routed to CABLE Input + not default capture + dismissed -> banner completely hidden (0px)
        auto bDismissed = nomi::computeSetupBannerState(
            nomi::ModePref::Wifi, /*vbCableFound=*/true, /*adbMissing=*/false, /*collapsed=*/false,
            nomi::VbCableHealthStatus::Healthy, /*watchAppMissing=*/false, /*outputNotDefaultCapture=*/true,
            /*btPairingMissing=*/false, /*outputNotVbCable=*/false, /*dismissDefaultMicHint=*/true);
        assert(!bDismissed.visible);
        assert(!bDismissed.needDefaultMicHint);
        assert(!bDismissed.needSoundSettings);
        assert(!bDismissed.needVbRouteFix);
        assert(!bDismissed.hasVbCableRow());
        assert(bDismissed.missingCount == 0);
        assert(bDismissed.bannerHeight == 0);
        assert(bDismissed.layoutOffsetY == 0);

        // Same state, but output switched to physical speaker (outputNotVbCable=true) -> banner MUST reappear with route fix
        auto bRouteFix = nomi::computeSetupBannerState(
            nomi::ModePref::Wifi, /*vbCableFound=*/true, /*adbMissing=*/false, /*collapsed=*/false,
            nomi::VbCableHealthStatus::Healthy, /*watchAppMissing=*/false, /*outputNotDefaultCapture=*/true,
            /*btPairingMissing=*/false, /*outputNotVbCable=*/true, /*dismissDefaultMicHint=*/true);
        assert(bRouteFix.visible);
        assert(bRouteFix.needVbRouteFix);
        assert(!bRouteFix.needDefaultMicHint);
        assert(!bRouteFix.needSoundSettings);
        assert(bRouteFix.hasVbCableRow());
        assert(bRouteFix.missingCount == 1);
        assert(bRouteFix.layoutOffsetY == nomi::kSetupBannerHeaderHeight + nomi::kSetupBannerRowHeight +
                                              nomi::kSetupBannerBottomPad + nomi::kSetupBannerGapBelow);

        // Unhealthy VB-Cable states MUST NOT be suppressed even when dismissDefaultMicHint=true
        const nomi::VbCableHealthStatus faults[] = {
            nomi::VbCableHealthStatus::MissingDriver,          nomi::VbCableHealthStatus::InputDisabled,
            nomi::VbCableHealthStatus::InputMutedOrLowVolume,  nomi::VbCableHealthStatus::OutputDisabledOrMissing,
            nomi::VbCableHealthStatus::OutputMutedOrLowVolume,
        };
        for (auto fault : faults) {
            const bool found = (fault != nomi::VbCableHealthStatus::MissingDriver &&
                                fault != nomi::VbCableHealthStatus::InputDisabled);
            auto bFault = nomi::computeSetupBannerState(
                nomi::ModePref::Wifi, found, /*adbMissing=*/false, /*collapsed=*/false, fault,
                /*watchAppMissing=*/false, /*outputNotDefaultCapture=*/true, /*btPairingMissing=*/false,
                /*outputNotVbCable=*/false, /*dismissDefaultMicHint=*/true);
            assert(bFault.visible);
            assert(bFault.hasVbCableRow());
            assert(bFault.missingCount == 1);
            assert(!bFault.needDefaultMicHint);
        }
    }

    // 4. AppConfig INI persistence and backward compatibility for dismiss_default_mic_hint
    {
        nomi::AppConfig defCfg;
        assert(!defCfg.dismissDefaultMicHint);
        const std::wstring defIni = nomi::serializeAppConfigIni(defCfg);
        assert(defIni.find(L"dismiss_default_mic_hint=0\r\n") != std::wstring::npos);
        assert(!nomi::parseAppConfigIni(defIni).dismissDefaultMicHint);

        // Legacy config.ini without the key falls back cleanly to false
        const nomi::AppConfig legacyCfg = nomi::parseAppConfigIni(L"[Settings]\r\nmode=wifi\r\n");
        assert(!legacyCfg.dismissDefaultMicHint);

        // Persisted true round-trips cleanly
        nomi::AppConfig dismissedCfg;
        dismissedCfg.dismissDefaultMicHint = true;
        const std::wstring dismissedIni = nomi::serializeAppConfigIni(dismissedCfg);
        assert(dismissedIni.find(L"dismiss_default_mic_hint=1\r\n") != std::wstring::npos);
        assert(nomi::parseAppConfigIni(dismissedIni).dismissDefaultMicHint);
    }

    std::printf("[PASS] output route truth, one-click route fix, and dismissible default mic hint\n");
}

} // namespace

int main() {
    testResolveOutputSelectionWithoutVbCable();
    testResolveOutputSelectionWithVbCable();
    testAutoRefreshVbCableSelection();
    testOutputComboPlaceholderMapping();
    testSetupBannerStates();
    testVbCableHealthClassification();
    testSetupBannerAndFooterHealthStates();
    testHeaderStatusDefaultCaptureTransitions();
    testOutputRouteTruthAndDismissibleDefaultMicHint();
    std::printf("ALL SETUP GATING TESTS PASSED\n");
    return 0;
}
