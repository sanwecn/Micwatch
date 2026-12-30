#include "../src/door_sentinel.hpp"

#include <cassert>
#include <iostream>

int main() {
    using namespace nomi;
    // Exercise both active languages independently of the Windows display language.
    setActiveLanguage(ResolvedLanguage::English);

    // 1. Wire parsing test (signed negative & positive deltaDeciPa)
    {
        uint8_t pkt[DOOR_EVENT_PAYLOAD_LEN] = {
            DOOR_EVENT_VERSION,
            DOOR_KIND_OPEN_DROP,
            0xFF,
            0xC0, // -64 dPa = -6.4 Pa
            0x00,
            0x06, // 0.6 Pa noise
            0x00,
            0xF0 // 240 ms
        };
        DoorPressureEvent ev{};
        assert(parseDoorEventPayload(pkt, sizeof(pkt), ev));
        assert(ev.kind == DOOR_KIND_OPEN_DROP);
        assert(ev.deltaDeciPa == -64);
        assert(ev.noiseDeciPa == 6);
        assert(ev.durationMs == 240);
        assert(formatDoorWatchBannerUtf8(ev) == "DOOR -6.4Pa");
        assert(formatDoorWatchBannerUtf8(ev, ResolvedLanguage::English) == "DOOR -6.4Pa");
        const std::string zhBanner = formatDoorWatchBannerUtf8(ev, ResolvedLanguage::Chinese);
        assert(zhBanner == "推门 -6.4Pa");
        assert(zhBanner.size() < 48);
        assert(formatDoorPressureDelta(ev.deltaDeciPa) == L"-6.4 Pa");
    }

    // 2. Reject invalid version / kind / short payload
    {
        DoorPressureEvent ev{};
        uint8_t shortBuf[4] = {DOOR_EVENT_VERSION, DOOR_KIND_OPEN_DROP, 0, 0};
        assert(!parseDoorEventPayload(shortBuf, sizeof(shortBuf), ev));
        uint8_t badKind[DOOR_EVENT_PAYLOAD_LEN] = {DOOR_EVENT_VERSION, 0x99, 0, 0, 0, 0, 0, 0};
        assert(!parseDoorEventPayload(badKind, sizeof(badKind), ev));
    }

    // 3. Policy gating & cooldown
    {
        DoorSentinelPolicy policy(4000);
        assert(policy.evaluate(1000) == DoorSentinelDecision::Disabled);

        policy.setEnabled(true);
        policy.setAction(DoorSentinelAction::MediaPlayPause);
        assert(policy.evaluate(1000) == DoorSentinelDecision::TriggerMediaPlayPause);
        assert(policy.evaluate(2500) == DoorSentinelDecision::Cooldown);
        assert(policy.evaluate(4999) == DoorSentinelDecision::Cooldown);

        policy.setAction(DoorSentinelAction::BossKeyMinimizeAll);
        assert(policy.evaluate(5000) == DoorSentinelDecision::TriggerBossKeyMinimizeAll);
    }

    // 4. Action string round-trip
    {
        assert(parseDoorSentinelAction(doorSentinelActionToString(DoorSentinelAction::NotifyOnly)) ==
               DoorSentinelAction::NotifyOnly);
        assert(parseDoorSentinelAction(doorSentinelActionToString(DoorSentinelAction::MediaPlayPause)) ==
               DoorSentinelAction::MediaPlayPause);
        assert(parseDoorSentinelAction(doorSentinelActionToString(DoorSentinelAction::BossKeyMinimizeAll)) ==
               DoorSentinelAction::BossKeyMinimizeAll);
    }

    // 5. TYPE_SENSOR_LIVE 12-byte wire payload parsing
    {
        // baseHpa = 1004.92 -> offset = 20492 = 0x500C, delta = -42 dPa = -4.2 Pa = 0xFFD6
        uint8_t liveBuf[SENSOR_LIVE_PAYLOAD_LEN] = {
            SENSOR_LIVE_VERSION,
            static_cast<uint8_t>(SENSOR_LIVE_HAS_LIGHT | SENSOR_LIVE_HAS_BARO),
            0x00,
            0x2A, // currentLux = 42
            0x00,
            0x73, // baselineLux = 115
            0xFF,
            0xD6, // baroDeltaDeciPa = -42
            0x00,
            0x20, // baroThresholdDeciPa = 32 (3.2 Pa)
            0x50,
            0x0C // baroBaseCentiHpaOffset = 20492 -> 1004.92 hPa
        };
        SensorLivePacket pkt{};
        assert(parseSensorLivePayload(liveBuf, sizeof(liveBuf), pkt));
        assert(pkt.hasLight() && pkt.hasBaro());
        assert(pkt.currentLux == 42);
        assert(pkt.baselineLux == 115);
        assert(pkt.baroDeltaDeciPa == -42);
        assert(pkt.baroThresholdDeciPa == 32);
        assert(std::fabs(pkt.baroBaseHpa() - 1004.92) < 0.015);
    }

    // 6. Sensitivity presets, wire codes, and dry-run SendInput guard
    {
        assert(parseDoorSentinelSensitivity(doorSentinelSensitivityToString(DoorSentinelSensitivity::Low)) ==
               DoorSentinelSensitivity::Low);
        assert(parseDoorSentinelSensitivity(doorSentinelSensitivityToString(DoorSentinelSensitivity::Medium)) ==
               DoorSentinelSensitivity::Medium);
        assert(parseDoorSentinelSensitivity(doorSentinelSensitivityToString(DoorSentinelSensitivity::High)) ==
               DoorSentinelSensitivity::High);
        assert(parseDoorSentinelSensitivity(L"unknown") == DoorSentinelSensitivity::Medium);

        assert(doorSentinelSensitivityToWireByte(DoorSentinelSensitivity::Medium) == DOOR_SENSITIVITY_MEDIUM);
        assert(doorSentinelSensitivityToWireByte(DoorSentinelSensitivity::Low) == DOOR_SENSITIVITY_LOW);
        assert(doorSentinelSensitivityToWireByte(DoorSentinelSensitivity::High) == DOOR_SENSITIVITY_HIGH);

        assert(std::fabs(doorSentinelSensitivityThresholdPa(DoorSentinelSensitivity::Low) - 5.0f) < 0.01f);
        assert(std::fabs(doorSentinelSensitivityThresholdPa(DoorSentinelSensitivity::Medium) - 3.2f) < 0.01f);
        assert(std::fabs(doorSentinelSensitivityThresholdPa(DoorSentinelSensitivity::High) - 2.0f) < 0.01f);

        // Live trigger executes media/boss key; dry-run NEVER executes system input actions
        assert(shouldExecuteDoorSentinelSystemAction(DoorSentinelDecision::TriggerMediaPlayPause, false));
        assert(shouldExecuteDoorSentinelSystemAction(DoorSentinelDecision::TriggerBossKeyMinimizeAll, false));
        assert(!shouldExecuteDoorSentinelSystemAction(DoorSentinelDecision::TriggerNotifyOnly, false));
        assert(!shouldExecuteDoorSentinelSystemAction(DoorSentinelDecision::TriggerMediaPlayPause, true));
        assert(!shouldExecuteDoorSentinelSystemAction(DoorSentinelDecision::TriggerBossKeyMinimizeAll, true));
        assert(!shouldExecuteDoorSentinelSystemAction(DoorSentinelDecision::TriggerNotifyOnly, true));

        DoorPressureEvent dryEv{};
        dryEv.kind = DOOR_KIND_OPEN_DROP;
        dryEv.deltaDeciPa = -48;
        assert(formatDoorWatchBannerUtf8(dryEv, false) == "DOOR -4.8Pa");
        assert(formatDoorWatchBannerUtf8(dryEv, true) == "TEST DOOR -4.8Pa");
        setActiveLanguage(ResolvedLanguage::Chinese);
        assert(formatDoorWatchBannerUtf8(dryEv) == "推门 -4.8Pa");
        assert(formatDoorWatchBannerUtf8(dryEv, true) == "测试 推门 -4.8Pa");
        setActiveLanguage(ResolvedLanguage::English);
    }

    // 7. TYPE_SENSOR_LIVE capability & watch-pause flags and SensorRowState resolution
    {
        uint8_t capBuf[SENSOR_LIVE_PAYLOAD_LEN] = {
            SENSOR_LIVE_VERSION,
            static_cast<uint8_t>(SENSOR_LIVE_CAP_KNOWN | SENSOR_LIVE_HW_HAS_LIGHT | SENSOR_LIVE_PAUSED_ON_WATCH),
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            32,
            0,
            0,
        };
        SensorLivePacket pkt{};
        assert(parseSensorLivePayload(capBuf, sizeof(capBuf), pkt));
        assert(!pkt.hasLight() && !pkt.hasBaro());
        assert(pkt.capabilitiesKnown());
        assert(pkt.hwHasLight());
        assert(!pkt.hwHasPressure());
        assert(pkt.pausedOnWatch());

        // State priority: Disconnected -> Waiting; PausedOnWatch > Unsupported (when capabilitiesKnown) > Live > Waiting
        assert(resolveSensorRowState(false, false, true, false, true) == SensorRowState::Waiting);
        assert(resolveSensorRowState(true, false, true, false, true) == SensorRowState::PausedOnWatch);
        assert(resolveSensorRowState(true, false, true, false, false) == SensorRowState::Unsupported);
        assert(resolveSensorRowState(true, false, false, false, false) == SensorRowState::Waiting); // legacy watch
        assert(resolveSensorRowState(true, true, true, true, false) == SensorRowState::Live);
        assert(resolveSensorRowState(true, false, true, true, false) == SensorRowState::Waiting);
    }

    std::cout << "door_sentinel_test PASSED\n";
    return 0;
}
