#include "../src/protocol.hpp"
#include "../src/setup_logic.hpp"
#include "../src/ui_layout.hpp"

#include <cassert>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::string readFileText(const char* path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        return {};
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

void testEvaluateWatchVersionCompatibility() {
    using nomi::EXPECTED_WATCH_VERSION_CODE;
    using nomi::MIN_COMPATIBLE_WATCH_VERSION_CODE;
    using nomi::WatchVersionCompatibility;

    assert(MIN_COMPATIBLE_WATCH_VERSION_CODE == 8u);
    assert(EXPECTED_WATCH_VERSION_CODE == 9u);

    assert(nomi::evaluateWatchVersionCompatibility(0u) == WatchVersionCompatibility::WatchTooOld);
    assert(nomi::evaluateWatchVersionCompatibility(MIN_COMPATIBLE_WATCH_VERSION_CODE - 1u) ==
           WatchVersionCompatibility::WatchTooOld);
    assert(nomi::evaluateWatchVersionCompatibility(MIN_COMPATIBLE_WATCH_VERSION_CODE) ==
           WatchVersionCompatibility::Compatible);
    assert(nomi::evaluateWatchVersionCompatibility(EXPECTED_WATCH_VERSION_CODE) ==
           WatchVersionCompatibility::Compatible);
    assert(nomi::evaluateWatchVersionCompatibility(EXPECTED_WATCH_VERSION_CODE + 1u) ==
           WatchVersionCompatibility::PcTooOld);
}

void testTrackerTelemetryAndDebounce() {
    using nomi::WatchVersionCompatibility;

    nomi::WatchVersionCompatibilityTracker tracker;
    assert(!tracker.watchVersionKnown());
    assert(tracker.watchVersionCode() == 0u);
    assert(tracker.compatibility() == WatchVersionCompatibility::Compatible);
    assert(tracker.incompatibleExtensionPackets() == 0u);

    // Watch below minimum threshold
    auto obs1 = tracker.observeTelemetryVersion(7u);
    assert(obs1.compat == WatchVersionCompatibility::WatchTooOld);
    assert(obs1.newlyReported);
    assert(obs1.stateChanged);
    assert(tracker.watchVersionKnown());
    assert(tracker.watchVersionCode() == 7u);

    // Second telemetry in same session must be debounced (no duplicate report)
    auto obs2 = tracker.observeTelemetryVersion(7u);
    assert(obs2.compat == WatchVersionCompatibility::WatchTooOld);
    assert(!obs2.newlyReported);
    assert(!obs2.stateChanged);

    // Disconnect / reconnect reset
    tracker.reset();
    assert(!tracker.watchVersionKnown());
    assert(tracker.watchVersionCode() == 0u);
    assert(tracker.compatibility() == WatchVersionCompatibility::Compatible);

    // Legacy watch reporting versionCode == 0
    auto obsZero = tracker.observeTelemetryVersion(0u);
    assert(obsZero.compat == WatchVersionCompatibility::WatchTooOld);
    assert(obsZero.newlyReported);
    assert(tracker.watchVersionKnown());
    assert(tracker.watchVersionCode() == 0u);

    // Reset and connect to newer watch (PC too old)
    tracker.reset();
    auto obsNewer = tracker.observeTelemetryVersion(nomi::EXPECTED_WATCH_VERSION_CODE + 2u);
    assert(obsNewer.compat == WatchVersionCompatibility::PcTooOld);
    assert(obsNewer.newlyReported);

    // Reset and connect to compatible watch
    tracker.reset();
    auto obsOk = tracker.observeTelemetryVersion(nomi::EXPECTED_WATCH_VERSION_CODE);
    assert(obsOk.compat == WatchVersionCompatibility::Compatible);
    assert(!obsOk.newlyReported);
    assert(tracker.watchVersionKnown());
    assert(tracker.watchVersionCode() == nomi::EXPECTED_WATCH_VERSION_CODE);
}

void testExtensionPayloadVersionMismatchAndTracker() {
    using nomi::WatchVersionCompatibility;

    // Verify all four PC-received extension parsers reject mismatched version byte
    const uint8_t badPresence[nomi::PRESENCE_WAKE_PAYLOAD_LEN] = {0x02, 0x01, 0x00, 0x10, 0x00, 0x20};
    nomi::PresenceWakeEvent pw{};
    const bool pwOk = nomi::parsePresenceWakePayload(badPresence, sizeof(badPresence), pw);
    assert(!pwOk);

    const uint8_t badDoor[nomi::DOOR_EVENT_PAYLOAD_LEN] = {0x02, 0x01, 0x00, 0x20, 0x00, 0x05, 0x01, 0x00};
    nomi::DoorPressureEvent door{};
    const bool doorOk = nomi::parseDoorEventPayload(badDoor, sizeof(badDoor), door);
    assert(!doorOk);

    const uint8_t badSensor[nomi::SENSOR_LIVE_PAYLOAD_LEN] = {0x02, 0x03, 0, 1, 0, 2, 0, 3, 0, 32, 0, 100};
    nomi::SensorLivePacket sensor{};
    const bool sensorOk = nomi::parseSensorLivePayload(badSensor, sizeof(badSensor), sensor);
    assert(!sensorOk);

    const uint8_t badAcoustic[nomi::ACOUSTIC_CMD_PAYLOAD_LEN] = {0x02, nomi::ACOUSTIC_CMD_CANCEL_RIR_SWEEP, 0x00, 0x00};
    nomi::AcousticCmdPacket cmd{};
    const bool cmdOk = nomi::parseAcousticCmdPayload(badAcoustic, sizeof(badAcoustic), cmd);
    assert(!cmdOk);

    nomi::WatchVersionCompatibilityTracker tracker;
    auto obs1 = tracker.observeIncompatibleExtensionPacket();
    assert(obs1.compat == WatchVersionCompatibility::ExtensionVersionMismatch);
    assert(obs1.newlyReported);
    assert(obs1.stateChanged);
    assert(tracker.incompatibleExtensionPackets() == 1u);

    auto obs2 = tracker.observeIncompatibleExtensionPacket();
    assert(obs2.compat == WatchVersionCompatibility::ExtensionVersionMismatch);
    assert(!obs2.newlyReported);
    assert(tracker.incompatibleExtensionPackets() == 2u);

    // Compatible telemetry after extension mismatch preserves ExtensionVersionMismatch
    auto obsTel = tracker.observeTelemetryVersion(nomi::EXPECTED_WATCH_VERSION_CODE);
    assert(obsTel.compat == WatchVersionCompatibility::ExtensionVersionMismatch);

    // Reset clears extension mismatch and counter
    tracker.reset();
    assert(tracker.compatibility() == WatchVersionCompatibility::Compatible);
    assert(tracker.incompatibleExtensionPackets() == 0u);
}

void testSetupBannerAndWindowLayoutForVersionCompat() {
    using nomi::ModePref;
    using nomi::VbCableHealthStatus;
    using nomi::WatchVersionCompatibility;

    // Compatible: no banner
    const auto bCompat =
        nomi::computeSetupBannerState(ModePref::Usb, true, false, false, VbCableHealthStatus::Healthy, false, false,
                                      false, WatchVersionCompatibility::Compatible, true);
    assert(!bCompat.visible);
    assert(!bCompat.needVersionCompat);
    assert(bCompat.bannerHeight == 0);

    // WatchTooOld + USB ready -> 1 row with one-click update button
    const auto bWatchOldUsb =
        nomi::computeSetupBannerState(ModePref::Usb, true, false, false, VbCableHealthStatus::Healthy, false, false,
                                      false, WatchVersionCompatibility::WatchTooOld, /*canOneClickUpdateWatch=*/true);
    assert(bWatchOldUsb.visible);
    assert(bWatchOldUsb.needVersionCompat);
    assert(bWatchOldUsb.canOneClickUpdateWatch);
    assert(bWatchOldUsb.missingCount == 1);
    assert(bWatchOldUsb.bannerHeight ==
           nomi::kSetupBannerHeaderHeight + nomi::kSetupBannerRowHeight + nomi::kSetupBannerBottomPad);

    const auto loUsb = nomi::computeWindowLayout(ModePref::Usb, false, bWatchOldUsb);
    assert(loUsb.showBannerVersionCompat);
    assert(loUsb.showBannerUpdateWatchBtn);
    assert(loUsb.btnSetupUpdateWatch.w >= 110);
    assert(loUsb.btnSetupUpdateWatch.h == 26);

    // WatchTooOld + Wi-Fi only (no USB dock) -> 1 row without update button
    const auto bWatchOldWifi =
        nomi::computeSetupBannerState(ModePref::Wifi, true, false, false, VbCableHealthStatus::Healthy, false, false,
                                      false, WatchVersionCompatibility::WatchTooOld, /*canOneClickUpdateWatch=*/false);
    assert(bWatchOldWifi.visible);
    assert(bWatchOldWifi.needVersionCompat);
    assert(!bWatchOldWifi.canOneClickUpdateWatch);
    const auto loWifi = nomi::computeWindowLayout(ModePref::Wifi, true, bWatchOldWifi);
    assert(loWifi.showBannerVersionCompat);
    assert(!loWifi.showBannerUpdateWatchBtn);

    // PcTooOld -> never shows Watch APK update button even if USB dock is online
    const auto bPcOld = nomi::computeSetupBannerState(ModePref::Auto, true, false, false, VbCableHealthStatus::Healthy,
                                                      false, false, false, WatchVersionCompatibility::PcTooOld,
                                                      /*canOneClickUpdateWatch=*/true);
    assert(bPcOld.visible);
    assert(bPcOld.needVersionCompat);
    assert(!bPcOld.canOneClickUpdateWatch);
    const auto loPcOld = nomi::computeWindowLayout(ModePref::Auto, false, bPcOld);
    assert(loPcOld.showBannerVersionCompat);
    assert(!loPcOld.showBannerUpdateWatchBtn);

    // Collapsed banner shrinks height to header only
    const auto bCollapsed =
        nomi::computeSetupBannerState(ModePref::Usb, true, false, /*collapsed=*/true, VbCableHealthStatus::Healthy,
                                      false, false, false, WatchVersionCompatibility::WatchTooOld, true);
    assert(bCollapsed.visible);
    assert(bCollapsed.collapsed);
    assert(bCollapsed.bannerHeight == nomi::kSetupBannerHeaderHeight);
}

void testConnectedStatusCopyLocalization() {
    using nomi::ResolvedLanguage;
    using nomi::WatchVersionCompatibility;

    nomi::StatusCopyInput in;
    in.usbConnected = true;
    in.watchVersionCompat = WatchVersionCompatibility::WatchTooOld;

    nomi::EngineStatus stEn;
    nomi::populatePlainStatusCopy(in, stEn, ResolvedLanguage::English);
    assert(stEn.connected);
    assert(stEn.detail == nomi::tr(nomi::StrId::StatusConnectedWatchOutdated, ResolvedLanguage::English));

    nomi::EngineStatus stZh;
    nomi::populatePlainStatusCopy(in, stZh, ResolvedLanguage::Chinese);
    assert(stZh.connected);
    assert(stZh.detail == nomi::tr(nomi::StrId::StatusConnectedWatchOutdated, ResolvedLanguage::Chinese));

    in.usbConnected = false;
    in.wifiConnected = true;
    in.wifiDuplexActive = true;
    in.watchVersionCompat = WatchVersionCompatibility::PcTooOld;
    nomi::EngineStatus stWifiPcOld;
    nomi::populatePlainStatusCopy(in, stWifiPcOld, ResolvedLanguage::English);
    assert(stWifiPcOld.connected);
    assert(stWifiPcOld.detail == nomi::tr(nomi::StrId::StatusConnectedPcOutdated, ResolvedLanguage::English));

    // Bluetooth stays outside extension protocol version negotiation
    in.wifiConnected = false;
    in.btConnected = true;
    in.watchVersionCompat = WatchVersionCompatibility::WatchTooOld;
    nomi::EngineStatus stBt;
    nomi::populatePlainStatusCopy(in, stBt, ResolvedLanguage::English);
    assert(stBt.connected);
    assert(stBt.detail == nomi::tr(nomi::StrId::StatusWatchConnected, ResolvedLanguage::English));
}

void testTransportsWiringCheck() {
    std::string src = readFileText("pc-companion-native/src/transports.hpp");
    if (src.empty()) {
        src = readFileText("../src/transports.hpp");
    }
    assert(!src.empty());
    assert(src.find("WATCH_VERSION_TOO_OLD") != std::string::npos);
    assert(src.find("PC_VERSION_TOO_OLD") != std::string::npos);
    assert(src.find("EXT_PROTO_VERSION_MISMATCH") != std::string::npos);
    assert(src.find("recordIncompatibleExtensionPacket") != std::string::npos);
    assert(src.find("versionCompat_.reset()") != std::string::npos);
}

} // namespace

int main() {
    testEvaluateWatchVersionCompatibility();
    testTrackerTelemetryAndDebounce();
    testExtensionPayloadVersionMismatchAndTracker();
    testSetupBannerAndWindowLayoutForVersionCompat();
    testConnectedStatusCopyLocalization();
    testTransportsWiringCheck();
    std::cout << "version_compat_test passed!\n";
    return 0;
}
