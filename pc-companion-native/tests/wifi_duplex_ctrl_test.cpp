// Unit tests for Wi-Fi TYPE_CTRL FLAG_DUPLEX synchronization, mute-toggle flag
// preservation, and rate-limited resend recovery when UDP control packets drop.

#include "../src/monitor_logic.hpp"

#include <cassert>
#include <cstdint>
#include <cstdio>

namespace {

void testBuildWifiControlFlags() {
    assert(nomi::buildWifiControlFlags(false, false) == 0u);
    assert(nomi::buildWifiControlFlags(true, false) == nomi::FLAG_MUTED);
    assert(nomi::buildWifiControlFlags(false, true) == nomi::FLAG_DUPLEX);
    assert(nomi::buildWifiControlFlags(true, true) == static_cast<uint8_t>(nomi::FLAG_MUTED | nomi::FLAG_DUPLEX));
    std::printf("[PASS] buildWifiControlFlags combines FLAG_MUTED and FLAG_DUPLEX\n");
}

void testShouldWantWifiDuplex() {
    assert(nomi::shouldWantWifiDuplex(nomi::ModePref::Auto, nomi::FLAG_DUPLEX));
    assert(nomi::shouldWantWifiDuplex(nomi::ModePref::Wifi, nomi::FLAG_DUPLEX));
    assert(nomi::shouldWantWifiDuplex(nomi::ModePref::Wifi, nomi::FLAG_DUPLEX | nomi::FLAG_MUTED));
    assert(!nomi::shouldWantWifiDuplex(nomi::ModePref::Auto, 0u));
    assert(!nomi::shouldWantWifiDuplex(nomi::ModePref::Wifi, nomi::FLAG_MUTED));
    assert(!nomi::shouldWantWifiDuplex(nomi::ModePref::WifiMic, nomi::FLAG_DUPLEX));
    assert(!nomi::shouldWantWifiDuplex(nomi::ModePref::WifiMic, nomi::FLAG_DUPLEX | nomi::FLAG_MUTED));
    std::printf("[PASS] shouldWantWifiDuplex enforces ModePref::WifiMic override\n");
}

void testMuteTogglePreservesDuplexFlag() {
    // Active duplex in Auto/Wifi preserves FLAG_DUPLEX across mute toggles
    bool keepInWifi = nomi::shouldKeepWifiDuplexOnMuteToggle(nomi::ModePref::Wifi, true);
    assert(keepInWifi);
    assert(nomi::buildWifiControlFlags(true, keepInWifi) == static_cast<uint8_t>(nomi::FLAG_MUTED | nomi::FLAG_DUPLEX));
    assert(nomi::buildWifiControlFlags(false, keepInWifi) == nomi::FLAG_DUPLEX);

    bool keepInAuto = nomi::shouldKeepWifiDuplexOnMuteToggle(nomi::ModePref::Auto, true);
    assert(keepInAuto);
    assert(nomi::buildWifiControlFlags(true, keepInAuto) == static_cast<uint8_t>(nomi::FLAG_MUTED | nomi::FLAG_DUPLEX));

    // Inactive duplex (e.g. watch in Mode.WIFI_MIC) or PC ModePref::WifiMic keeps FLAG_DUPLEX clear
    assert(!nomi::shouldKeepWifiDuplexOnMuteToggle(nomi::ModePref::Auto, false));
    assert(!nomi::shouldKeepWifiDuplexOnMuteToggle(nomi::ModePref::Wifi, false));
    assert(!nomi::shouldKeepWifiDuplexOnMuteToggle(nomi::ModePref::WifiMic, true));
    assert(!nomi::shouldKeepWifiDuplexOnMuteToggle(nomi::ModePref::WifiMic, false));
    assert(nomi::buildWifiControlFlags(true, false) == nomi::FLAG_MUTED);
    std::printf("[PASS] Mute toggle preserves FLAG_DUPLEX only when duplex is active and allowed\n");
}

void testRateLimitedDuplexCtrlResend() {
    // First mismatch sends immediately when lastCtrlSentMs == 0
    assert(nomi::shouldResendWifiDuplexCtrl(nomi::ModePref::WifiMic, nomi::FLAG_DUPLEX, 1000u, 0u));

    // Within 500ms cooldown: suppressed
    assert(!nomi::shouldResendWifiDuplexCtrl(nomi::ModePref::WifiMic, nomi::FLAG_DUPLEX, 1200u, 1000u));
    assert(!nomi::shouldResendWifiDuplexCtrl(nomi::ModePref::WifiMic, nomi::FLAG_DUPLEX, 1499u, 1000u));

    // At or past 500ms cooldown: resends so dropped UDP TYPE_CTRL packets recover
    assert(nomi::shouldResendWifiDuplexCtrl(nomi::ModePref::WifiMic, nomi::FLAG_DUPLEX, 1500u, 1000u));
    assert(
        nomi::shouldResendWifiDuplexCtrl(nomi::ModePref::WifiMic, nomi::FLAG_DUPLEX | nomi::FLAG_MUTED, 1600u, 1000u));

    // Once watch clears FLAG_DUPLEX or PC leaves WifiMic: no resend
    assert(!nomi::shouldResendWifiDuplexCtrl(nomi::ModePref::WifiMic, 0u, 2000u, 0u));
    assert(!nomi::shouldResendWifiDuplexCtrl(nomi::ModePref::WifiMic, nomi::FLAG_MUTED, 2000u, 0u));
    assert(!nomi::shouldResendWifiDuplexCtrl(nomi::ModePref::Wifi, nomi::FLAG_DUPLEX, 2000u, 0u));
    assert(!nomi::shouldResendWifiDuplexCtrl(nomi::ModePref::Auto, nomi::FLAG_DUPLEX, 2000u, 0u));
    std::printf("[PASS] Rate-limited TYPE_CTRL resend recovers dropped duplex disable packets\n");
}

} // namespace

int main() {
    testBuildWifiControlFlags();
    testShouldWantWifiDuplex();
    testMuteTogglePreservesDuplexFlag();
    testRateLimitedDuplexCtrlResend();
    std::printf("ALL WIFI DUPLEX CTRL TESTS PASSED\n");
    return 0;
}
