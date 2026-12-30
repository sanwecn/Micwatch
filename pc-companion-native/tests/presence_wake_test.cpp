// Unit tests for ambient-light presence wake protocol parsing, display-state guard policy,
// and config INI persistence.

#include "../src/config.hpp"
#include "../src/presence_wake.hpp"
#include "../src/protocol.hpp"

#include <cassert>
#include <cstdio>

namespace {

void testPresenceWakePayloadParsing() {
    const uint8_t dropPayload[6] = {
        nomi::PRESENCE_WAKE_VERSION,
        nomi::PRESENCE_REASON_LIGHT_DROP,
        0x04,
        0xA1, // 1185 lux
        0x00,
        0x5C // 92 lux
    };
    nomi::PresenceWakeEvent ev{};
    assert(nomi::parsePresenceWakePayload(dropPayload, sizeof(dropPayload), ev));
    assert(ev.version == nomi::PRESENCE_WAKE_VERSION);
    assert(ev.reason == nomi::PRESENCE_REASON_LIGHT_DROP);
    assert(ev.baselineLux == 1185u);
    assert(ev.currentLux == 92u);

    const uint8_t risePayload[6] = {
        nomi::PRESENCE_WAKE_VERSION,
        nomi::PRESENCE_REASON_LIGHT_RISE,
        0x00,
        0x02, // 2 lux
        0x01,
        0x5E // 350 lux
    };
    assert(nomi::parsePresenceWakePayload(risePayload, sizeof(risePayload), ev));
    assert(ev.reason == nomi::PRESENCE_REASON_LIGHT_RISE);
    assert(ev.baselineLux == 2u);
    assert(ev.currentLux == 350u);

    // Reject truncated or wrong-version payloads
    assert(!nomi::parsePresenceWakePayload(nullptr, 6, ev));
    assert(!nomi::parsePresenceWakePayload(dropPayload, 5, ev));
    uint8_t badVer[6] = {0x02, 0x01, 0, 100, 0, 10};
    assert(!nomi::parsePresenceWakePayload(badVer, sizeof(badVer), ev));
}

void testDisplayPowerStateGuardAndCooldowns() {
    nomi::PresenceWakePolicy policy;
    assert(policy.isEnabled());
    assert(policy.displayState() == nomi::DisplayPowerState::Unknown);

    // Unknown or On or Dimmed must NOT wake
    assert(policy.evaluate(10000ULL) == nomi::PresenceWakeDecision::IgnoredDisplayNotOff);
    policy.onDisplayStateChanged(nomi::DisplayPowerState::On, 11000ULL);
    assert(policy.evaluate(20000ULL) == nomi::PresenceWakeDecision::IgnoredDisplayNotOff);
    policy.onDisplayStateChanged(nomi::DisplayPowerState::Dimmed, 25000ULL);
    assert(policy.evaluate(35000ULL) == nomi::PresenceWakeDecision::IgnoredDisplayNotOff);

    // Transition to Off at t=40000: within 6000ms display-off cooldown (monitor backlight drop)
    policy.onDisplayStateChanged(nomi::DisplayPowerState::Off, 40000ULL);
    assert(policy.evaluate(40500ULL) == nomi::PresenceWakeDecision::IgnoredDisplayOffCooldown);
    assert(policy.evaluate(45999ULL) == nomi::PresenceWakeDecision::IgnoredDisplayOffCooldown);

    // Redundant Off notification must not push cooldown forward
    policy.onDisplayStateChanged(nomi::DisplayPowerState::Off, 45000ULL);
    assert(policy.evaluate(46000ULL) == nomi::PresenceWakeDecision::WakeDisplay);

    // Post-wake refractory cooldown (5000ms) blocks duplicate pulses
    assert(policy.evaluate(46500ULL) == nomi::PresenceWakeDecision::IgnoredPostWakeCooldown);
    assert(policy.evaluate(50999ULL) == nomi::PresenceWakeDecision::IgnoredPostWakeCooldown);
    assert(policy.evaluate(51000ULL) == nomi::PresenceWakeDecision::WakeDisplay);

    // Turning back On then Off again re-arms the 6000ms display-off cooldown
    policy.onDisplayStateChanged(nomi::DisplayPowerState::On, 51200ULL);
    assert(policy.evaluate(60000ULL) == nomi::PresenceWakeDecision::IgnoredDisplayNotOff);
    policy.onDisplayStateChanged(nomi::DisplayPowerState::Off, 70000ULL);
    assert(policy.evaluate(73000ULL) == nomi::PresenceWakeDecision::IgnoredDisplayOffCooldown);

    // Disabled policy always ignores even after cooldown
    policy.setEnabled(false);
    assert(policy.evaluate(80000ULL) == nomi::PresenceWakeDecision::IgnoredDisabled);
    policy.setEnabled(true);
    assert(policy.evaluate(80000ULL) == nomi::PresenceWakeDecision::WakeDisplay);
}

void testConfigPresenceWakePersistence() {
    nomi::AppConfig defCfg;
    assert(defCfg.presenceWake);

    nomi::AppConfig offCfg;
    offCfg.presenceWake = false;
    std::wstring ini = nomi::serializeAppConfigIni(offCfg);
    assert(ini.find(L"presence_wake=0") != std::wstring::npos);
    nomi::AppConfig parsedOff = nomi::parseAppConfigIni(ini);
    assert(!parsedOff.presenceWake);

    nomi::AppConfig onCfg;
    onCfg.presenceWake = true;
    std::wstring iniOn = nomi::serializeAppConfigIni(onCfg);
    assert(iniOn.find(L"presence_wake=1") != std::wstring::npos);
    nomi::AppConfig parsedOn = nomi::parseAppConfigIni(iniOn);
    assert(parsedOn.presenceWake);
}

} // namespace

int main() {
    testPresenceWakePayloadParsing();
    testDisplayPowerStateGuardAndCooldowns();
    testConfigPresenceWakePersistence();
    std::printf("[PASS] presence_wake_test\n");
    return 0;
}
