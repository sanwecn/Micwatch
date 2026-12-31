#include "../src/accessibility_logic.hpp"

#include <array>
#include <cassert>
#include <iostream>
#include <string>

static void testStatusHeaderA11yText() {
    nomi::EngineStatus st;
    st.connected = true;
    st.transport = L"USB Wired";
    st.bufferMs = 14.2f;
    st.battery = 82;
    st.dropouts = 3;
    st.detail = L"48kHz";

    nomi::StatusFooterDisplay footer{nomi::StatusFooterTone::Subtle, L"Virtual mic ready"};
    const std::wstring text = nomi::buildStatusHeaderA11yText(st, footer, true, nomi::ResolvedLanguage::English);
    assert(text.find(L"USB Wired") != std::wstring::npos);
    assert(text.find(nomi::tr(nomi::StrId::StatusMutedBadge, nomi::ResolvedLanguage::English)) != std::wstring::npos);
    assert(text.find(L"14.2ms") != std::wstring::npos);
    assert(text.find(L"82%") != std::wstring::npos);
    assert(text.find(L"3") != std::wstring::npos);
    assert(text.find(L"Virtual mic ready") != std::wstring::npos);

    nomi::EngineStatus disc;
    disc.connected = false;
    disc.transport = L"Waiting for watch";
    disc.detail = L"Plug USB or open Wi-Fi mode";
    const std::wstring discText = nomi::buildStatusHeaderA11yText(disc, footer, false, nomi::ResolvedLanguage::English);
    assert(discText.find(L"Waiting for watch") != std::wstring::npos);
    assert(discText.find(L"Plug USB or open Wi-Fi mode") != std::wstring::npos);
    std::cout << "[PASS] buildStatusHeaderA11yText (connected/muted/disconnected)" << std::endl;
}

static void testSetupBannerAndWifiMismatchA11yText() {
    nomi::EngineStatus st;
    st.usbHardwarePresent = true;

    const nomi::SetupBannerState expanded = nomi::computeSetupBannerState(
        nomi::ModePref::Usb, false, true, false, nomi::VbCableHealthStatus::MissingDriver, false, false, false);
    const std::wstring expText = nomi::buildSetupBannerA11yText(expanded, st, nomi::ResolvedLanguage::English);
    assert(!expText.empty());
    assert(expText.find(L"VB-Cable") != std::wstring::npos);
    assert(expText.find(L"ADB") != std::wstring::npos);

    const nomi::SetupBannerState collapsed = nomi::computeSetupBannerState(
        nomi::ModePref::Usb, false, true, true, nomi::VbCableHealthStatus::MissingDriver, false, false, false);
    const std::wstring colText = nomi::buildSetupBannerA11yText(collapsed, st, nomi::ResolvedLanguage::English);
    assert(!colText.empty());
    assert(colText.size() < expText.size());

    const nomi::SetupBannerState hidden = nomi::computeSetupBannerState(
        nomi::ModePref::Wifi, true, false, false, nomi::VbCableHealthStatus::Healthy, false, false, false);
    assert(nomi::buildSetupBannerA11yText(hidden, st, nomi::ResolvedLanguage::English).empty());

    assert(nomi::buildWifiMismatchA11yText(false, nomi::ResolvedLanguage::English).empty());
    const std::wstring mismatch = nomi::buildWifiMismatchA11yText(true, nomi::ResolvedLanguage::English);
    assert(!mismatch.empty());
    std::cout << "[PASS] buildSetupBannerA11yText and buildWifiMismatchA11yText" << std::endl;
}

static void testSensorTelemetryA11yText() {
    nomi::SensorPanelConfig cfg;
    cfg.showLight = true;
    cfg.showBaro = true;
    cfg.showRoomEq = true;

    nomi::SensorLiveSnapshot snap;
    snap.capabilitiesKnown = true;
    snap.lightSupported = true;
    snap.lightValid = true;
    snap.currentLux = 120;
    snap.baselineLux = 95;
    snap.baroSupported = true;
    snap.baroValid = true;
    snap.baroDeltaPa = 2.4f;
    snap.baroBaseHpa = 1013.2f;

    nomi::EngineStatus st;
    st.connected = true;
    st.activeTransport = nomi::ActiveTransport::Usb;

    const std::array<float, nomi::RoomEqBank::kNumBands> gains = {1.5f, 0.0f, -1.0f, 0.5f};
    const std::wstring text = nomi::buildSensorTelemetryA11yText(true, cfg, snap, st, false, nomi::StrId::Count, true,
                                                                 gains, nomi::ResolvedLanguage::English);
    assert(text.find(L"120 / 95 lux") != std::wstring::npos);
    assert(text.find(L"+2.4Pa 1013.2hPa") != std::wstring::npos);
    assert(text.find(nomi::tr(nomi::StrId::RoomEqStatusActive, nomi::ResolvedLanguage::English)) != std::wstring::npos);

    assert(nomi::buildSensorTelemetryA11yText(false, cfg, snap, st, false, nomi::StrId::Count, true, gains,
                                              nomi::ResolvedLanguage::English)
               .empty());
    std::cout << "[PASS] buildSensorTelemetryA11yText" << std::endl;
}

static void testLiveRegionAnnouncerThrottlingAndNoAudioStorm() {
    nomi::LiveRegionAnnouncer announcer;
    nomi::StatusFooterDisplay okFooter{nomi::StatusFooterTone::Subtle, L"Ready"};
    nomi::StatusFooterDisplay warnFooter1{nomi::StatusFooterTone::Warning, L"Warning A"};
    nomi::StatusFooterDisplay warnFooter2{nomi::StatusFooterTone::Warning, L"Warning B"};
    nomi::StatusFooterDisplay errFooter{nomi::StatusFooterTone::Error, L"Error C"};

    // Initial baseline does not spam
    auto d0 = announcer.evaluate(false, false, false, okFooter, 1000ULL);
    assert(!d0.notifyStatusHeader && !d0.notifyWifiMismatch);

    // Steady-state calls (simulating high-frequency audio meter ticks) produce zero events
    for (uint64_t t = 1016ULL; t < 2000ULL; t += 16ULL) {
        auto dt = announcer.evaluate(false, false, false, okFooter, t);
        assert(!dt.notifyStatusHeader && !dt.notifyWifiMismatch);
    }

    // Connection change announces immediately
    auto dConn = announcer.evaluate(true, false, false, okFooter, 2000ULL);
    assert(dConn.notifyStatusHeader && !dConn.notifyWifiMismatch);

    // Mute toggle announces immediately even within 500ms of connect
    auto dMute = announcer.evaluate(true, true, false, okFooter, 2050ULL);
    assert(dMute.notifyStatusHeader && !dMute.notifyWifiMismatch);

    // Warning footer within throttle window is suppressed, then allowed after 500ms
    auto dWarnFast = announcer.evaluate(true, true, false, warnFooter1, 2200ULL);
    assert(!dWarnFast.notifyStatusHeader);
    auto dWarnLater = announcer.evaluate(true, true, false, warnFooter2, 2600ULL);
    assert(dWarnLater.notifyStatusHeader);

    // Wi-Fi mismatch appearing announces mismatch strip
    auto dMismatch = announcer.evaluate(true, true, true, warnFooter2, 2650ULL);
    assert(!dMismatch.notifyStatusHeader && dMismatch.notifyWifiMismatch);

    // Repeated mismatch state does not re-announce
    auto dMismatchAgain = announcer.evaluate(true, true, true, warnFooter2, 3500ULL);
    assert(!dMismatchAgain.notifyWifiMismatch);

    // Error footer after throttle announces
    auto dErr = announcer.evaluate(true, true, true, errFooter, 3600ULL);
    assert(dErr.notifyStatusHeader);
    std::cout << "[PASS] LiveRegionAnnouncer transitions, throttling, and audio-tick silence" << std::endl;
}

static void testFocusMigrationOnLayoutHide() {
    // Starting calibration: btnRoomEqCal hides -> focus moves to btnRoomEqCancel
    assert(nomi::resolveFocusTargetOnLayoutHide(nomi::FocusedControlKind::RoomEqCal, true, true, false) ==
           nomi::FocusMigrationTarget::RoomEqCancel);
    // Canceling/finishing calibration: btnRoomEqCancel hides -> focus moves to btnRoomEqCal
    assert(nomi::resolveFocusTargetOnLayoutHide(nomi::FocusedControlKind::RoomEqCancel, true, false, false) ==
           nomi::FocusMigrationTarget::RoomEqCal);
    // Hiding entire Room EQ section while on Cal, Cancel, or Reset -> ActiveModeRadio
    assert(nomi::resolveFocusTargetOnLayoutHide(nomi::FocusedControlKind::RoomEqCal, false, false, false) ==
           nomi::FocusMigrationTarget::ActiveModeRadio);
    assert(nomi::resolveFocusTargetOnLayoutHide(nomi::FocusedControlKind::RoomEqCancel, false, true, false) ==
           nomi::FocusMigrationTarget::ActiveModeRadio);
    assert(nomi::resolveFocusTargetOnLayoutHide(nomi::FocusedControlKind::RoomEqReset, false, false, false) ==
           nomi::FocusMigrationTarget::ActiveModeRadio);
    // Staying visible keeps focus
    assert(nomi::resolveFocusTargetOnLayoutHide(nomi::FocusedControlKind::RoomEqReset, true, false, false) ==
           nomi::FocusMigrationTarget::KeepCurrent);
    // Hiding slNoiseLevel -> ActiveModeRadio; keeping it visible -> KeepCurrent
    assert(nomi::resolveFocusTargetOnLayoutHide(nomi::FocusedControlKind::NoiseLevel, true, false, false) ==
           nomi::FocusMigrationTarget::ActiveModeRadio);
    assert(nomi::resolveFocusTargetOnLayoutHide(nomi::FocusedControlKind::NoiseLevel, true, false, true) ==
           nomi::FocusMigrationTarget::KeepCurrent);
    // Other hidden controls -> ActiveModeRadio; visible control -> KeepCurrent
    assert(nomi::resolveFocusTargetOnLayoutHide(nomi::FocusedControlKind::OtherHiddenControl, true, false, true) ==
           nomi::FocusMigrationTarget::ActiveModeRadio);
    assert(nomi::resolveFocusTargetOnLayoutHide(nomi::FocusedControlKind::Other, true, false, true) ==
           nomi::FocusMigrationTarget::KeepCurrent);
    std::cout << "[PASS] resolveFocusTargetOnLayoutHide (Room EQ, NoiseLevel, fallback)" << std::endl;
}

int main() {
    testStatusHeaderA11yText();
    testSetupBannerAndWifiMismatchA11yText();
    testSensorTelemetryA11yText();
    testLiveRegionAnnouncerThrottlingAndNoAudioStorm();
    testFocusMigrationOnLayoutHide();
    std::cout << "ALL ACCESSIBILITY LOGIC TESTS PASSED" << std::endl;
    return 0;
}
