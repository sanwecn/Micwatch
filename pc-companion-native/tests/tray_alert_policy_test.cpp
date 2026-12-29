// Unit tests for TrayAlertPolicy, tray icon state selection, tooltip formatting, and AppConfig defaults.
// Build & run on Linux:
//   g++ -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/tray_alert_policy_test.cpp -o /tmp/tray_alert_policy_test && /tmp/tray_alert_policy_test
//   clang++ -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/tray_alert_policy_test.cpp -o /tmp/tray_alert_policy_test_clang && /tmp/tray_alert_policy_test_clang

#include "../src/alert_policy.hpp"
#include "../src/config.hpp"

#include <cassert>
#include <cstdio>
#include <string>

namespace {

void testLowBatteryTriggerAndHysteresis() {
    nomi::TrayAlertPolicy policy;

    // Connected at 50%: no low-battery alert
    auto d = policy.update(true, false, 50, false);
    assert(!d.triggerLowBattery);
    assert(!d.triggerUnexpectedDisconnect);
    assert(d.iconState == nomi::TrayIconState::Connected);
    assert(policy.isLowBatteryArmed());

    // 16% is just above threshold: still no alert
    d = policy.update(true, false, 16, false);
    assert(!d.triggerLowBattery);
    assert(d.iconState == nomi::TrayIconState::Connected);
    assert(policy.isLowBatteryArmed());

    // 15% triggers low-battery alert once and disarms
    d = policy.update(true, false, 15, false);
    assert(d.triggerLowBattery);
    assert(d.lowBatteryPercent == 15);
    assert(!d.triggerUnexpectedDisconnect);
    assert(d.iconState == nomi::TrayIconState::LowBattery);
    assert(!policy.isLowBatteryArmed());

    // Dropping further (14%, 1%) does not re-trigger while disarmed
    d = policy.update(true, false, 14, false);
    assert(!d.triggerLowBattery);
    assert(d.iconState == nomi::TrayIconState::LowBattery);

    d = policy.update(true, false, 1, false);
    assert(!d.triggerLowBattery);
    assert(d.iconState == nomi::TrayIconState::LowBattery);

    // Rising into hysteresis band (16%..19%) does NOT re-arm
    for (int batt : {16, 17, 18, 19}) {
        d = policy.update(true, false, batt, false);
        assert(!d.triggerLowBattery);
        assert(!policy.isLowBatteryArmed());
        assert(d.iconState == nomi::TrayIconState::Connected);
    }

    // Dropping back to 15% from 19% must NOT re-trigger
    d = policy.update(true, false, 15, false);
    assert(!d.triggerLowBattery);
    assert(d.iconState == nomi::TrayIconState::LowBattery);

    // Rising to 20% re-arms
    d = policy.update(true, false, 20, false);
    assert(!d.triggerLowBattery);
    assert(policy.isLowBatteryArmed());
    assert(d.iconState == nomi::TrayIconState::Connected);

    // Dropping to 15% after 20% re-triggers
    d = policy.update(true, false, 15, false);
    assert(d.triggerLowBattery);
    assert(d.lowBatteryPercent == 15);
    assert(!policy.isLowBatteryArmed());
    assert(d.iconState == nomi::TrayIconState::LowBattery);

    std::printf("[PASS] Low-battery 15%% trigger and 20%% hysteresis re-arming\n");
}

void testLowBatteryRearmOnReconnect() {
    nomi::TrayAlertPolicy policy;

    auto d = policy.update(true, false, 12, false);
    assert(d.triggerLowBattery);
    assert(d.lowBatteryPercent == 12);
    assert(!policy.isLowBatteryArmed());

    // Disconnect (expected)
    d = policy.update(false, false, -1, true);
    assert(!d.triggerLowBattery);
    assert(!d.triggerUnexpectedDisconnect);
    assert(d.iconState == nomi::TrayIconState::Idle);
    assert(policy.isLowBatteryArmed());

    // Reconnect at 12% should trigger again
    d = policy.update(true, false, 12, false);
    assert(d.triggerLowBattery);
    assert(d.lowBatteryPercent == 12);
    assert(d.iconState == nomi::TrayIconState::LowBattery);

    // Also verify reconnect with initial unknown battery (-1) followed by 1%
    d = policy.update(false, false, -1, true);
    assert(!d.triggerUnexpectedDisconnect);

    d = policy.update(true, false, -1, false);
    assert(!d.triggerLowBattery);
    assert(d.iconState == nomi::TrayIconState::Connected);
    assert(policy.isLowBatteryArmed());

    d = policy.update(true, false, 1, false);
    assert(d.triggerLowBattery);
    assert(d.lowBatteryPercent == 1);
    assert(d.iconState == nomi::TrayIconState::LowBattery);

    std::printf("[PASS] Low-battery re-arming on reconnect\n");
}

void testInvalidBatteryValuesIgnored() {
    nomi::TrayAlertPolicy policy;

    // Invalid values on initial connect must never trigger or set LowBattery icon
    for (int bad : {-100, -1, 0, 101, 255}) {
        auto d = policy.update(true, false, bad, false);
        assert(!d.triggerLowBattery);
        assert(d.iconState == nomi::TrayIconState::Connected);
        assert(policy.isLowBatteryArmed());
    }

    // Trigger at 10% to disarm
    auto d = policy.update(true, false, 10, false);
    assert(d.triggerLowBattery);
    assert(!policy.isLowBatteryArmed());

    // Out-of-range values (> 100 or <= 0) must NOT re-arm the alert
    for (int bad : {-1, 0, 101, 255}) {
        d = policy.update(true, false, bad, false);
        assert(!d.triggerLowBattery);
        assert(!policy.isLowBatteryArmed());
        assert(d.iconState == nomi::TrayIconState::Connected);
    }

    // Dropping back to 10% still must not re-trigger because invalid values did not re-arm
    d = policy.update(true, false, 10, false);
    assert(!d.triggerLowBattery);

    std::printf("[PASS] Invalid battery values (<=0, >100) ignored\n");
}

void testIntentionalVsUnexpectedDisconnect() {
    nomi::TrayAlertPolicy policy;

    // Startup idle updates never trigger unexpected disconnect
    auto d = policy.update(false, false, -1, false);
    assert(!d.triggerUnexpectedDisconnect);
    assert(d.iconState == nomi::TrayIconState::Idle);

    d = policy.update(false, false, -1, false);
    assert(!d.triggerUnexpectedDisconnect);

    // Connect then drop unexpectedly
    d = policy.update(true, false, 80, false);
    assert(!d.triggerUnexpectedDisconnect);

    d = policy.update(false, false, -1, false);
    assert(d.triggerUnexpectedDisconnect);
    assert(d.iconState == nomi::TrayIconState::Idle);

    // Subsequent idle update must NOT re-trigger disconnect
    d = policy.update(false, false, -1, false);
    assert(!d.triggerUnexpectedDisconnect);

    // Connect then intentional disconnect (e.g. setMode, reconnectUsb, setBluetoothTarget, stop, USB preemption)
    d = policy.update(true, false, 80, false);
    assert(!d.triggerUnexpectedDisconnect);

    d = policy.update(false, false, -1, true);
    assert(!d.triggerUnexpectedDisconnect);
    assert(d.iconState == nomi::TrayIconState::Idle);

    // Verify EngineStatus overload mirrors the same behavior
    nomi::EngineStatus st;
    st.connected = true;
    st.battery = 60;
    d = policy.update(st);
    assert(!d.triggerUnexpectedDisconnect);
    assert(d.iconState == nomi::TrayIconState::Connected);

    st.connected = false;
    st.battery = -1;
    st.lastDisconnectExpected = false;
    d = policy.update(st);
    assert(d.triggerUnexpectedDisconnect);
    assert(d.iconState == nomi::TrayIconState::Idle);

    std::printf("[PASS] Intentional vs unexpected disconnect alerts\n");
}

void testTrayIconStateSelection() {
    // Disconnected is always Idle regardless of muted or battery
    assert(nomi::selectTrayIconState(false, false, 80) == nomi::TrayIconState::Idle);
    assert(nomi::selectTrayIconState(false, true, 80) == nomi::TrayIconState::Idle);
    assert(nomi::selectTrayIconState(false, false, 10) == nomi::TrayIconState::Idle);
    assert(nomi::selectTrayIconState(false, true, 10) == nomi::TrayIconState::Idle);

    // Connected & muted takes priority over LowBattery and Connected
    assert(nomi::selectTrayIconState(true, true, 80) == nomi::TrayIconState::Muted);
    assert(nomi::selectTrayIconState(true, true, 10) == nomi::TrayIconState::Muted);
    assert(nomi::selectTrayIconState(true, true, -1) == nomi::TrayIconState::Muted);

    // Connected & unmuted & valid low battery (1..15) -> LowBattery
    assert(nomi::selectTrayIconState(true, false, 1) == nomi::TrayIconState::LowBattery);
    assert(nomi::selectTrayIconState(true, false, 15) == nomi::TrayIconState::LowBattery);

    // Connected & unmuted & normal or invalid battery -> Connected
    assert(nomi::selectTrayIconState(true, false, 16) == nomi::TrayIconState::Connected);
    assert(nomi::selectTrayIconState(true, false, 100) == nomi::TrayIconState::Connected);
    assert(nomi::selectTrayIconState(true, false, -1) == nomi::TrayIconState::Connected);
    assert(nomi::selectTrayIconState(true, false, 0) == nomi::TrayIconState::Connected);
    assert(nomi::selectTrayIconState(true, false, 101) == nomi::TrayIconState::Connected);

    std::printf("[PASS] Tray icon state selection\n");
}

void testTooltipFormattingAndConfigDefaults() {
    nomi::EngineStatus st;
    st.connected = false;
    assert(nomi::formatTrayTooltip(st) == L"Micwatch · 未连接");

    st.connected = true;
    st.transport = L"USB 有线 (48kHz · 10ms)";
    st.battery = 85;
    st.muted = false;
    std::wstring tip = nomi::formatTrayTooltip(st);
    assert(tip.find(L"USB 有线") != std::wstring::npos);
    assert(tip.find(L"电量 85%") != std::wstring::npos);
    assert(tip.find(L"[已静音]") == std::wstring::npos);

    st.muted = true;
    st.battery = 12;
    tip = nomi::formatTrayTooltip(st);
    assert(tip.find(L"[已静音]") != std::wstring::npos);
    assert(tip.find(L"低电量 12%") != std::wstring::npos);

    // Invalid battery omitted from tooltip
    st.muted = false;
    st.battery = -1;
    tip = nomi::formatTrayTooltip(st);
    assert(tip.find(L"%") == std::wstring::npos);

    // Long transport name clamped to <= 127 wide chars for NOTIFYICONDATAW::szTip
    st.transport = std::wstring(200, L'A');
    st.battery = 50;
    tip = nomi::formatTrayTooltip(st);
    assert(tip.size() == 127);

    // AppConfig default for flashOnDisconnect is true
    nomi::AppConfig cfg;
    assert(cfg.flashOnDisconnect == true);
    assert(nomi::parseBoolOrDefault(L"0", true) == false);
    assert(nomi::parseBoolOrDefault(L"1", false) == true);
    assert(nomi::parseBoolOrDefault(L"invalid", true) == true);

    std::printf("[PASS] Tooltip formatting and AppConfig::flashOnDisconnect defaults\n");
}

} // namespace

int main() {
    testLowBatteryTriggerAndHysteresis();
    testLowBatteryRearmOnReconnect();
    testInvalidBatteryValuesIgnored();
    testIntentionalVsUnexpectedDisconnect();
    testTrayIconStateSelection();
    testTooltipFormattingAndConfigDefaults();
    std::printf("ALL TRAY ALERT POLICY TESTS PASSED\n");
    return 0;
}
