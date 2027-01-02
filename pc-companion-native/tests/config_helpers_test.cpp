// Portable C++20 unit tests for config.hpp helpers.
// Build & run on Linux:
//   clang++ -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/config_helpers_test.cpp -o /tmp/config_helpers_test && /tmp/config_helpers_test
//   g++ -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/config_helpers_test.cpp -o /tmp/config_helpers_test && /tmp/config_helpers_test

#include "../src/config.hpp"
#include "../src/transport_helpers.hpp"

#include <cassert>
#include <cstdio>
#include <vector>

namespace {

void testContainsInsensitive() {
    assert(nomi::containsInsensitive(L"CABLE Input (VB-Audio Virtual Cable)", L"cable input"));
    assert(nomi::containsInsensitive(L"CABLE Input (VB-Audio Virtual Cable)", L"VB-AUDIO"));
    assert(nomi::containsInsensitive(L"Xiaomi Watch S3", L"xiaomi"));
    assert(nomi::containsInsensitive(L"Xiaomi Watch S3", L"WATCH"));
    assert(nomi::containsInsensitive(L"Mi Band", L"mi"));
    assert(nomi::containsInsensitive(L"anything", L""));
    assert(nomi::containsInsensitive(L"", L""));
    assert(!nomi::containsInsensitive(L"", L"a"));
    assert(!nomi::containsInsensitive(L"short", L"longer needle"));
    assert(!nomi::containsInsensitive(L"Speakers (Realtek)", L"cable input"));
    std::printf("[PASS] containsInsensitive\n");
}

void testMicGainToSliderPos() {
    assert(nomi::micGainToSliderPos(-1.0f) == nomi::kMicSliderMin);
    assert(nomi::micGainToSliderPos(0.0f) == nomi::kMicSliderMin);
    assert(nomi::micGainToSliderPos(0.49f) == nomi::kMicSliderMin);
    assert(nomi::micGainToSliderPos(0.5f) == 5);
    assert(nomi::micGainToSliderPos(1.0f) == 10);
    assert(nomi::micGainToSliderPos(1.24f) == 12);
    assert(nomi::micGainToSliderPos(1.26f) == 13);
    assert(nomi::micGainToSliderPos(4.0f) == nomi::kMicSliderMax);
    assert(nomi::micGainToSliderPos(5.5f) == nomi::kMicSliderMax);
    std::printf("[PASS] micGainToSliderPos\n");
}

void testSpeakerGainToSliderPos() {
    assert(nomi::speakerGainToSliderPos(-0.5f) == nomi::kSpkSliderMin);
    assert(nomi::speakerGainToSliderPos(0.0f) == nomi::kSpkSliderMin);
    assert(nomi::speakerGainToSliderPos(0.19f) == nomi::kSpkSliderMin);
    assert(nomi::speakerGainToSliderPos(0.2f) == 2);
    assert(nomi::speakerGainToSliderPos(1.0f) == 10);
    assert(nomi::speakerGainToSliderPos(1.44f) == 14);
    assert(nomi::speakerGainToSliderPos(1.46f) == 15);
    assert(nomi::speakerGainToSliderPos(2.0f) == nomi::kSpkSliderMax);
    assert(nomi::speakerGainToSliderPos(3.0f) == nomi::kSpkSliderMax);
    std::printf("[PASS] speakerGainToSliderPos\n");
}

void testMonitorGainSliderMappingAndIniPersistence() {
    // Slider mapping & clamping
    assert(nomi::monitorGainToSliderPos(-0.5f) == nomi::kMonitorSliderMin);
    assert(nomi::monitorGainToSliderPos(0.0f) == 0);
    assert(nomi::monitorGainToSliderPos(0.25f) == 25);
    assert(nomi::monitorGainToSliderPos(0.504f) == 50);
    assert(nomi::monitorGainToSliderPos(0.506f) == 51);
    assert(nomi::monitorGainToSliderPos(1.0f) == nomi::kMonitorSliderMax);
    assert(nomi::monitorGainToSliderPos(2.5f) == nomi::kMonitorSliderMax);
    assert(nomi::monitorGainToSliderPos(std::nanf("")) == nomi::kMonitorSliderMax);

    assert(std::fabs(nomi::monitorSliderPosToGain(-10) - 0.0f) < 1e-6f);
    assert(std::fabs(nomi::monitorSliderPosToGain(0) - 0.0f) < 1e-6f);
    assert(std::fabs(nomi::monitorSliderPosToGain(55) - 0.55f) < 1e-6f);
    assert(std::fabs(nomi::monitorSliderPosToGain(100) - 1.0f) < 1e-6f);
    assert(std::fabs(nomi::monitorSliderPosToGain(150) - 1.0f) < 1e-6f);

    // Defaults
    nomi::AppConfig defCfg;
    assert(std::fabs(defCfg.monitorGain - 1.0f) < 1e-6f);
    assert(defCfg.monitorDeviceId.empty());
    std::wstring defIni = nomi::serializeAppConfigIni(defCfg);
    assert(defIni.find(L"monitor_device_id=\r\n") != std::wstring::npos);
    assert(defIni.find(L"monitor_gain=1.00\r\n") != std::wstring::npos);
    nomi::AppConfig defParsed = nomi::parseAppConfigIni(defIni);
    assert(std::fabs(defParsed.monitorGain - 1.0f) < 1e-4f);
    assert(defParsed.monitorDeviceId.empty());

    const auto legacy = nomi::parseAppConfigIni(L"[Settings]\nloopback_device_id=headphones\n");
    assert(legacy.monitorDeviceId == L"headphones");
    const auto explicitDefault =
        nomi::parseAppConfigIni(L"[Settings]\nmonitor_device_id=\nloopback_device_id=headphones\n");
    assert(explicitDefault.loopbackDeviceId == L"headphones");
    assert(explicitDefault.monitorDeviceId.empty());

    // Round-trip with custom monitor device and gain independent of loopback device
    nomi::AppConfig cfg;
    cfg.loopbackDeviceId = L"{0.0.0.00000000}.{loopback-speakers}";
    cfg.monitorDeviceId = L"{0.0.0.00000000}.{monitor-headphones}";
    cfg.monitorGain = 0.35f;
    std::wstring ini = nomi::serializeAppConfigIni(cfg);
    assert(ini.find(L"loopback_device_id={0.0.0.00000000}.{loopback-speakers}\r\n") != std::wstring::npos);
    assert(ini.find(L"monitor_device_id={0.0.0.00000000}.{monitor-headphones}\r\n") != std::wstring::npos);
    assert(ini.find(L"monitor_gain=0.35\r\n") != std::wstring::npos);

    nomi::AppConfig parsed = nomi::parseAppConfigIni(ini);
    assert(parsed.loopbackDeviceId == cfg.loopbackDeviceId);
    assert(parsed.monitorDeviceId == cfg.monitorDeviceId);
    assert(std::fabs(parsed.monitorGain - 0.35f) < 1e-4f);

    // Out-of-range & invalid clamping
    nomi::AppConfig clampedLow = nomi::parseAppConfigIni(L"[Settings]\r\nmonitor_gain=-0.25\r\n");
    assert(std::fabs(clampedLow.monitorGain - 0.0f) < 1e-6f);
    nomi::AppConfig clampedHigh = nomi::parseAppConfigIni(L"[Settings]\r\nmonitor_gain=4.0\r\n");
    assert(std::fabs(clampedHigh.monitorGain - 1.0f) < 1e-6f);
    nomi::AppConfig invalidVal = nomi::parseAppConfigIni(L"[Settings]\r\nmonitor_gain=abc\r\n");
    assert(std::fabs(invalidVal.monitorGain - 1.0f) < 1e-6f);
    nomi::AppConfig muteVal = nomi::parseAppConfigIni(L"[Settings]\r\nmonitor_gain=0\r\n");
    assert(std::fabs(muteVal.monitorGain - 0.0f) < 1e-6f);

    std::printf("[PASS] monitorGainSliderMappingAndIniPersistence\n");
}

void testResolveOutputSelection() {
    std::vector<nomi::AudioDeviceInfo> empty;
    assert(nomi::resolveOutputSelection(empty, L"id-1") == -1);

    std::vector<nomi::AudioDeviceInfo> devices = {
        {L"id-spk", L"Speakers (Realtek)", true},
        {L"id-vb", L"CABLE Input (VB-Audio Virtual Cable)", false},
        {L"id-hdmi", L"HDMI Audio", false},
    };
    assert(nomi::resolveOutputSelection(devices, L"id-hdmi") == 2);
    assert(nomi::resolveOutputSelection(devices, L"id-spk") == 0);
    assert(nomi::resolveOutputSelection(devices, L"id-missing") == 1);
    assert(nomi::resolveOutputSelection(devices, L"") == 1);

    std::vector<nomi::AudioDeviceInfo> noCable = {
        {L"id-spk", L"Speakers (Realtek)", true},
        {L"id-hdmi", L"HDMI Audio", false},
    };
    // Without VB-Cable and without an explicitly saved matching device, output safely pauses (-1).
    assert(nomi::resolveOutputSelection(noCable, L"") == -1);
    assert(nomi::resolveOutputSelection(noCable, L"id-missing") == -1);
    assert(nomi::resolveOutputSelection(noCable, L"id-spk") == 0);
    std::printf("[PASS] resolveOutputSelection\n");
}

void testResolveBluetoothSelection() {
    std::vector<nomi::BtDeviceInfo> empty;
    assert(nomi::resolveBluetoothSelection(empty, L"AA:BB:CC:DD:EE:FF") == -1);

    std::vector<nomi::BtDeviceInfo> devices = {
        {L"Desk Headphones", L"11:22:33:44:55:66", 0x112233445566ULL},
        {L"Xiaomi S3", L"AA:BB:CC:DD:EE:FF", 0xAABBCCDDEEFFULL},
        {L"Other Speaker", L"22:33:44:55:66:77", 0x223344556677ULL},
    };
    assert(nomi::resolveBluetoothSelection(devices, L"22:33:44:55:66:77") == 2);
    assert(nomi::resolveBluetoothSelection(devices, L"aa:bb:cc:dd:ee:ff") == 1);
    assert(nomi::resolveBluetoothSelection(devices, L"FF:FF:FF:FF:FF:FF") == 1);
    assert(nomi::resolveBluetoothSelection(devices, L"") == 1);

    std::vector<nomi::BtDeviceInfo> watchMatch = {
        {L"Generic Audio", L"11:11:11:11:11:11", 0x111111111111ULL},
        {L"Galaxy WATCH 6", L"22:22:22:22:22:22", 0x222222222222ULL},
    };
    assert(nomi::resolveBluetoothSelection(watchMatch, L"") == 1);

    std::vector<nomi::BtDeviceInfo> miMatch = {
        {L"Generic Audio", L"11:11:11:11:11:11", 0x111111111111ULL},
        {L"MI Buds", L"22:22:22:22:22:22", 0x222222222222ULL},
    };
    assert(nomi::resolveBluetoothSelection(miMatch, L"") == 1);

    std::vector<nomi::BtDeviceInfo> noMatch = {
        {L"Desk Headphones", L"11:22:33:44:55:66", 0x112233445566ULL},
        {L"Other Speaker", L"22:33:44:55:66:77", 0x223344556677ULL},
    };
    assert(nomi::resolveBluetoothSelection(noMatch, L"") == 0);
    std::printf("[PASS] resolveBluetoothSelection\n");
}

void testSerializeAndParseRoundTrip() {
    nomi::AppConfig cfg;
    cfg.mode = nomi::ModePref::WifiMic;
    cfg.bufferPreset = nomi::BufferPreset::Stable;
    cfg.outputDeviceId = L"{0.0.0.00000000}.{11111111-2222-3333-4444-555555555555}";
    cfg.loopbackDeviceId = L"{0.0.0.00000000}.{aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee}";
    cfg.usbSerial = L"WATCH_SER_01";
    cfg.btMac = L"AA:BB:CC:DD:EE:FF";
    cfg.wifiManualIp = L"192.168.1.42";
    cfg.wifiUplinkPort = 24567;
    cfg.wifiBindIp = L"192.168.1.10";
    cfg.micGain = 2.5f;
    cfg.speakerGain = 0.6f;
    cfg.noiseSuppression = nomi::NoiseSuppressionMode::LegacyGate;
    cfg.echoInterlock = false;
    cfg.trayNoticeShown = true;
    cfg.flashOnDisconnect = false;
    cfg.muteHotkey = L"Alt+F9";
    cfg.presenceWake = false;
    cfg.doorSentinelSensitivity = nomi::DoorSentinelSensitivity::High;
    cfg.telemetryEnabled = true;
    cfg.telemetryWorkspaceId = L"99e359e4-4724-4360-bb4c-0edc1726944e";
    cfg.telemetryContextId = L"ctx-rolling-001";

    std::wstring ini = nomi::serializeAppConfigIni(cfg);
    assert(ini.rfind(L"[Settings]\r\n", 0) == 0);
    assert(ini.find(L"mode=wifi_mic\r\n") != std::wstring::npos);
    assert(ini.find(L"buffer_preset=stable\r\n") != std::wstring::npos);
    assert(ini.find(L"usb_serial=WATCH_SER_01\r\n") != std::wstring::npos);
    assert(ini.find(L"wifi_uplink_port=24567\r\n") != std::wstring::npos);
    assert(ini.find(L"mic_gain=2.5\r\n") != std::wstring::npos);
    assert(ini.find(L"speaker_gain=0.6\r\n") != std::wstring::npos);
    assert(ini.find(L"noise_suppression=legacy_gate\r\n") != std::wstring::npos);
    assert(ini.find(L"noise_gate=1\r\n") != std::wstring::npos);
    assert(ini.find(L"echo_interlock=0\r\n") != std::wstring::npos);
    assert(ini.find(L"tray_notice_shown=1\r\n") != std::wstring::npos);
    assert(ini.find(L"flash_on_disconnect=0\r\n") != std::wstring::npos);
    assert(ini.find(L"mute_hotkey=Alt+F9\r\n") != std::wstring::npos);
    assert(ini.find(L"presence_wake=0\r\n") != std::wstring::npos);
    assert(ini.find(L"door_sentinel_sensitivity=high\r\n") != std::wstring::npos);
    assert(ini.find(L"telemetry_enabled=1\r\n") != std::wstring::npos);
    assert(ini.find(L"telemetry_workspace_id=99e359e4-4724-4360-bb4c-0edc1726944e\r\n") != std::wstring::npos);
    assert(ini.find(L"telemetry_context_id=ctx-rolling-001\r\n") != std::wstring::npos);

    nomi::AppConfig parsed = nomi::parseAppConfigIni(ini);
    assert(parsed.mode == cfg.mode);
    assert(parsed.bufferPreset == cfg.bufferPreset);
    assert(parsed.outputDeviceId == cfg.outputDeviceId);
    assert(parsed.loopbackDeviceId == cfg.loopbackDeviceId);
    assert(parsed.usbSerial == cfg.usbSerial);
    assert(parsed.btMac == cfg.btMac);
    assert(parsed.wifiManualIp == cfg.wifiManualIp);
    assert(parsed.wifiUplinkPort == cfg.wifiUplinkPort);
    assert(parsed.wifiBindIp == cfg.wifiBindIp);
    assert(std::fabs(parsed.micGain - cfg.micGain) < 0.001f);
    assert(std::fabs(parsed.speakerGain - cfg.speakerGain) < 0.001f);
    assert(parsed.noiseSuppression == cfg.noiseSuppression);
    assert(parsed.echoInterlock == cfg.echoInterlock);
    assert(parsed.trayNoticeShown == cfg.trayNoticeShown);
    assert(parsed.flashOnDisconnect == cfg.flashOnDisconnect);
    assert(parsed.muteHotkey == cfg.muteHotkey);
    assert(parsed.presenceWake == cfg.presenceWake);
    assert(parsed.doorSentinelSensitivity == cfg.doorSentinelSensitivity);
    assert(parsed.telemetryEnabled == cfg.telemetryEnabled);
    assert(parsed.telemetryWorkspaceId == cfg.telemetryWorkspaceId);
    assert(parsed.telemetryContextId == cfg.telemetryContextId);

    // Disabled hotkey round-trip stays empty (does not revert to default)
    nomi::AppConfig disabledCfg;
    disabledCfg.muteHotkey.clear();
    nomi::AppConfig disabledParsed = nomi::parseAppConfigIni(nomi::serializeAppConfigIni(disabledCfg));
    assert(disabledParsed.muteHotkey.empty());

    // Default config round-trip (defaults to Off for lowest latency)
    nomi::AppConfig defCfg;
    assert(defCfg.noiseSuppression == nomi::NoiseSuppressionMode::Off);
    nomi::AppConfig defParsed = nomi::parseAppConfigIni(nomi::serializeAppConfigIni(defCfg));
    assert(defParsed.mode == nomi::ModePref::Auto);
    assert(defParsed.bufferPreset == nomi::BufferPreset::Balanced);
    assert(defParsed.outputDeviceId.empty());
    assert(defParsed.loopbackDeviceId.empty());
    assert(defParsed.usbSerial.empty());
    assert(defParsed.btMac.empty());
    assert(defParsed.wifiManualIp.empty());
    assert(defParsed.wifiUplinkPort == nomi::UDP_UPLINK_PORT);
    assert(defParsed.wifiBindIp.empty());
    assert(std::fabs(defParsed.micGain - 1.0f) < 0.001f);
    assert(std::fabs(defParsed.speakerGain - 1.0f) < 0.001f);
    assert(defParsed.noiseSuppression == nomi::NoiseSuppressionMode::Off);
    assert(defParsed.echoInterlock == true);
    assert(defParsed.trayNoticeShown == false);
    assert(defParsed.flashOnDisconnect == true);
    assert(defParsed.muteHotkey == nomi::kDefaultMuteHotkey);
    assert(defParsed.presenceWake == true);
    assert(defParsed.doorSentinelSensitivity == nomi::DoorSentinelSensitivity::Medium);
    assert(defParsed.telemetryEnabled == false);
    assert(defParsed.telemetryWorkspaceId.empty());
    assert(defParsed.telemetryContextId.empty());

    std::printf("[PASS] serializeAndParseRoundTrip\n");
}

void testParseIniCaseInsensitiveAndComments() {
    std::wstring ini;
    ini.push_back(static_cast<wchar_t>(0xFEFF)); // Leading UTF-16 BOM
    ini += L"mode = usb\n"                       // Before any section: ignored
           L"; leading comment\n"
           L"# hash comment\n"
           L"\n"
           L"[OtherSection]\r\n"
           L"mode = bt\r\n"
           L"noise_gate = 1\r\n"
           L"\r\n"
           L"  [SETTINGS]  \r\n"
           L"  ; inline section comment\r\n"
           L"  # another comment\r\n"
           L"  malformed_line_without_equals\r\n"
           L"  MODE = WiFi\r\n"
           L"  Buffer_Preset = LOW\n"
           L"  OUTPUT_DEVICE_ID = dev=out=1  \r\n"
           L"  Loopback_Device_Id = dev-loop\n"
           L"  USB_SERIAL = WATCH_CASE_02\r\n"
           L"  BT_MAC = 11:22:33:44:55:66\r\n"
           L"  WIFI_MANUAL_IP = 10.0.0.5\n"
           L"  WIFI_UPLINK_PORT = 20000\r\n"
           L"  WIFI_BIND_IP = 10.0.0.1\n"
           L"  MIC_GAIN = 3.2\r\n"
           L"  SPEAKER_GAIN = 1.8\n"
           L"  NOISE_GATE = true\r\n"
           L"  ECHO_INTERLOCK = off\n"
           L"  TRAY_NOTICE_SHOWN = yes\r\n"
           L"  FLASH_ON_DISCONNECT = false\n"
           L"  MUTE_HOTKEY = shift + ctrl + k\r\n"
           L"[TrailingSection]\r\n"
           L"mode = auto\r\n"
           L"noise_gate = 0\r\n";

    nomi::AppConfig cfg = nomi::parseAppConfigIni(ini);
    assert(cfg.mode == nomi::ModePref::Wifi);
    assert(cfg.bufferPreset == nomi::BufferPreset::Low);
    assert(cfg.outputDeviceId == L"dev=out=1");
    assert(cfg.loopbackDeviceId == L"dev-loop");
    assert(cfg.usbSerial == L"WATCH_CASE_02");
    assert(cfg.btMac == L"11:22:33:44:55:66");
    assert(cfg.wifiManualIp == L"10.0.0.5");
    assert(cfg.wifiUplinkPort == 20000);
    assert(cfg.wifiBindIp == L"10.0.0.1");
    assert(std::fabs(cfg.micGain - 3.2f) < 0.001f);
    assert(std::fabs(cfg.speakerGain - 1.8f) < 0.001f);
    assert(cfg.noiseSuppression == nomi::NoiseSuppressionMode::LegacyGate);
    assert(cfg.echoInterlock == false);
    assert(cfg.trayNoticeShown == true);
    assert(cfg.flashOnDisconnect == false);
    assert(cfg.muteHotkey == L"Ctrl+Shift+K");
    std::printf("[PASS] parseIniCaseInsensitiveAndComments\n");
}

void testParseIniMissingKeysAndInvalidFallbacks() {
    // Empty input -> all defaults
    nomi::AppConfig emptyCfg = nomi::parseAppConfigIni(L"");
    assert(emptyCfg.mode == nomi::ModePref::Auto);
    assert(emptyCfg.bufferPreset == nomi::BufferPreset::Balanced);
    assert(emptyCfg.wifiUplinkPort == nomi::UDP_UPLINK_PORT);
    assert(std::fabs(emptyCfg.micGain - 1.0f) < 0.001f);
    assert(std::fabs(emptyCfg.speakerGain - 1.0f) < 0.001f);
    assert(emptyCfg.noiseSuppression == nomi::NoiseSuppressionMode::Off);
    assert(emptyCfg.echoInterlock == true);
    assert(emptyCfg.trayNoticeShown == false);
    assert(emptyCfg.flashOnDisconnect == true);
    assert(emptyCfg.muteHotkey == nomi::kDefaultMuteHotkey);

    // Partial keys + invalid values
    const std::wstring badIni = L"[Settings]\r\n"
                                L"mode=unknown_mode\r\n"
                                L"buffer_preset=invalid\r\n"
                                L"wifi_manual_ip=999.999.999.999\r\n"
                                L"wifi_uplink_port=80\r\n"
                                L"wifi_bind_ip=not-an-ip\r\n"
                                L"mic_gain=99.0\r\n"
                                L"speaker_gain=0.01\r\n"
                                L"noise_gate=maybe\r\n"
                                L"echo_interlock=invalid\r\n"
                                L"mute_hotkey=M\r\n";

    nomi::AppConfig badCfg = nomi::parseAppConfigIni(badIni);
    assert(badCfg.mode == nomi::ModePref::Auto);
    assert(badCfg.bufferPreset == nomi::BufferPreset::Balanced);
    assert(badCfg.wifiManualIp.empty());
    assert(badCfg.wifiUplinkPort == nomi::UDP_UPLINK_PORT);
    assert(badCfg.wifiBindIp.empty());
    assert(std::fabs(badCfg.micGain - nomi::kMicGainMax) < 0.001f);
    assert(std::fabs(badCfg.speakerGain - nomi::kSpkGainMin) < 0.001f);
    assert(badCfg.noiseSuppression == nomi::NoiseSuppressionMode::Off);
    assert(badCfg.echoInterlock == true);
    assert(badCfg.trayNoticeShown == false);
    assert(badCfg.flashOnDisconnect == true);
    assert(badCfg.muteHotkey == nomi::kDefaultMuteHotkey);

    // Non-numeric gains fall back to 1.0f
    const std::wstring nanIni = L"[Settings]\r\n"
                                L"mic_gain=1.5abc\r\n"
                                L"speaker_gain=notanumber\r\n";
    nomi::AppConfig nanCfg = nomi::parseAppConfigIni(nanIni);
    assert(std::fabs(nanCfg.micGain - 1.0f) < 0.001f);
    assert(std::fabs(nanCfg.speakerGain - 1.0f) < 0.001f);

    std::printf("[PASS] parseIniMissingKeysAndInvalidFallbacks\n");
}

void testSerializeSanitizesNewlinesAndClampsGains() {
    nomi::AppConfig cfg;
    cfg.outputDeviceId = L"dev1\r\nnoise_gate=1";
    cfg.loopbackDeviceId = L"loop\ninjected=2";
    cfg.btMac = L"AA:BB\rCC:DD";
    cfg.micGain = 10.0f;
    cfg.speakerGain = -2.0f;
    cfg.noiseSuppression = nomi::NoiseSuppressionMode::Off;

    std::wstring ini = nomi::serializeAppConfigIni(cfg);
    nomi::AppConfig parsed = nomi::parseAppConfigIni(ini);
    assert(parsed.outputDeviceId == L"dev1noise_gate=1");
    assert(parsed.loopbackDeviceId == L"loopinjected=2");
    assert(parsed.btMac == L"AA:BBCC:DD");
    assert(parsed.noiseSuppression == nomi::NoiseSuppressionMode::Off);
    assert(std::fabs(parsed.micGain - nomi::kMicGainMax) < 0.001f);
    assert(std::fabs(parsed.speakerGain - nomi::kSpkGainMin) < 0.001f);
    std::printf("[PASS] serializeSanitizesNewlinesAndClampsGains\n");
}

void testMuteHotkeyParsingAndFormatting() {
    nomi::HotkeyBinding b;

    // Default shortcut
    assert(nomi::parseHotkeyString(L"Ctrl+Shift+M", b));
    assert(!b.isDisabled());
    assert(b.modifiers == (nomi::kHotkeyModCtrl | nomi::kHotkeyModShift));
    assert(b.vk == static_cast<uint32_t>(L'M'));
    assert(nomi::formatHotkeyBinding(b) == L"Ctrl+Shift+M");

    // Case-insensitive and modifier-order normalization
    assert(nomi::parseHotkeyString(L"  shift + alt + control + m ", b));
    assert(b.modifiers == (nomi::kHotkeyModCtrl | nomi::kHotkeyModAlt | nomi::kHotkeyModShift));
    assert(b.vk == static_cast<uint32_t>(L'M'));
    assert(nomi::formatHotkeyBinding(b) == L"Ctrl+Alt+Shift+M");

    assert(nomi::parseHotkeyString(L"super+ctrl+f9", b));
    assert(b.modifiers == (nomi::kHotkeyModCtrl | nomi::kHotkeyModWin));
    assert(b.vk == 0x78u);
    assert(nomi::formatHotkeyBinding(b) == L"Ctrl+Win+F9");

    // Function keys F1-F12 are allowed without modifiers
    assert(nomi::parseHotkeyString(L"f1", b));
    assert(b.modifiers == 0u && b.vk == 0x70u);
    assert(nomi::formatHotkeyBinding(b) == L"F1");
    assert(nomi::parseHotkeyString(L"F12", b));
    assert(b.modifiers == 0u && b.vk == 0x7Bu);
    assert(nomi::formatHotkeyBinding(b) == L"F12");

    // Named keys and aliases
    assert(nomi::parseHotkeyString(L"Alt+Ins", b));
    assert(nomi::formatHotkeyBinding(b) == L"Alt+Insert");

    assert(nomi::parseHotkeyString(L"Ctrl+Shift+Del", b));
    assert(nomi::formatHotkeyBinding(b) == L"Ctrl+Shift+Delete");

    assert(nomi::parseHotkeyString(L"Ctrl+PgUp", b));
    assert(nomi::formatHotkeyBinding(b) == L"Ctrl+PageUp");

    assert(nomi::parseHotkeyString(L"Ctrl+Space", b));
    assert(nomi::formatHotkeyBinding(b) == L"Ctrl+Space");

    assert(nomi::parseHotkeyString(L"Ctrl+Num0", b));
    assert(nomi::formatHotkeyBinding(b) == L"Ctrl+Num0");

    // Empty / whitespace disables hotkey
    assert(nomi::parseHotkeyString(L"", b));
    assert(b.isDisabled());
    assert(b.modifiers == 0u && b.vk == 0u);
    assert(nomi::formatHotkeyBinding(b).empty());
    assert(nomi::parseHotkeyString(L"   \t ", b));
    assert(b.isDisabled());
    assert(nomi::parseHotkeyOrDefault(L"   ").empty());

    // Invalid inputs: bare typing keys, modifiers-only, duplicates, malformed, unknown
    assert(!nomi::parseHotkeyString(L"M", b));
    assert(!nomi::parseHotkeyString(L"5", b));
    assert(!nomi::parseHotkeyString(L"Space", b));
    assert(!nomi::parseHotkeyString(L"Delete", b));
    assert(!nomi::parseHotkeyString(L"Ctrl", b));
    assert(!nomi::parseHotkeyString(L"Ctrl+Shift", b));
    assert(!nomi::parseHotkeyString(L"Ctrl+Ctrl+M", b));
    assert(!nomi::parseHotkeyString(L"Ctrl+A+B", b));
    assert(!nomi::parseHotkeyString(L"Ctrl++M", b));
    assert(!nomi::parseHotkeyString(L"+M", b));
    assert(!nomi::parseHotkeyString(L"Ctrl+", b));
    assert(!nomi::parseHotkeyString(L"F0", b));
    assert(!nomi::parseHotkeyString(L"F13", b));
    assert(!nomi::parseHotkeyString(L"Ctrl+UnknownKey", b));

    // Direct HotkeyBinding validation checks
    assert(nomi::isValidHotkeyBinding({0u, 0u}));
    assert(!nomi::isValidHotkeyBinding({nomi::kHotkeyModCtrl, 0u}));
    assert(!nomi::isValidHotkeyBinding({0u, static_cast<uint32_t>(L'M')}));
    assert(!nomi::isValidHotkeyBinding({0x100u, static_cast<uint32_t>(L'M')}));
    assert(nomi::isValidHotkeyBinding({0u, 0x70u}));

    // Fallback helper
    assert(nomi::parseHotkeyOrDefault(L"invalid") == nomi::kDefaultMuteHotkey);
    assert(nomi::parseHotkeyOrDefault(L"shift+ctrl+m") == L"Ctrl+Shift+M");
    assert(nomi::parseHotkeyOrDefault(L"F8") == L"F8");

    // Custom edit capture classifier (including Win modifier, F1-F12, clear, cancel, pass-through)
    {
        nomi::HotkeyBinding cap;
        assert(nomi::classifyHotkeyCaptureKey(static_cast<uint32_t>(L'M'), nomi::kHotkeyModCtrl | nomi::kHotkeyModWin,
                                              cap) == nomi::HotkeyCaptureAction::Accept);
        assert(cap.modifiers == (nomi::kHotkeyModCtrl | nomi::kHotkeyModWin));
        assert(cap.vk == static_cast<uint32_t>(L'M'));
        assert(nomi::formatHotkeyBinding(cap) == L"Ctrl+Win+M");

        // Bare F9 accepted; bare M rejected with InvalidNeedsModifier
        assert(nomi::classifyHotkeyCaptureKey(0x78u, 0u, cap) == nomi::HotkeyCaptureAction::Accept);
        assert(nomi::formatHotkeyBinding(cap) == L"F9");
        assert(nomi::classifyHotkeyCaptureKey(static_cast<uint32_t>(L'M'), 0u, cap) ==
               nomi::HotkeyCaptureAction::InvalidNeedsModifier);

        // Tab / Shift+Tab / Alt+F4 pass through; bare Enter commits; Esc cancels; bare Backspace/Delete clears
        assert(nomi::classifyHotkeyCaptureKey(0x09u, 0u, cap) == nomi::HotkeyCaptureAction::PassThrough);
        assert(nomi::classifyHotkeyCaptureKey(0x09u, nomi::kHotkeyModShift, cap) ==
               nomi::HotkeyCaptureAction::PassThrough);
        assert(nomi::classifyHotkeyCaptureKey(0x73u, nomi::kHotkeyModAlt, cap) ==
               nomi::HotkeyCaptureAction::PassThrough);
        assert(nomi::classifyHotkeyCaptureKey(0x0Du, 0u, cap) == nomi::HotkeyCaptureAction::Commit);
        assert(nomi::classifyHotkeyCaptureKey(0x0Du, nomi::kHotkeyModCtrl, cap) ==
               nomi::HotkeyCaptureAction::UnsupportedKey);
        assert(nomi::classifyHotkeyCaptureKey(0x0Du, nomi::kHotkeyModAlt, cap) ==
               nomi::HotkeyCaptureAction::UnsupportedKey);
        assert(nomi::classifyHotkeyCaptureKey(0x0Du, nomi::kHotkeyModShift, cap) ==
               nomi::HotkeyCaptureAction::UnsupportedKey);
        assert(nomi::classifyHotkeyCaptureKey(0x0Du, nomi::kHotkeyModWin, cap) ==
               nomi::HotkeyCaptureAction::UnsupportedKey);
        assert(nomi::classifyHotkeyCaptureKey(0x1Bu, 0u, cap) == nomi::HotkeyCaptureAction::Cancel);
        assert(nomi::classifyHotkeyCaptureKey(0x08u, 0u, cap) == nomi::HotkeyCaptureAction::Clear);
        assert(nomi::classifyHotkeyCaptureKey(0x2Eu, 0u, cap) == nomi::HotkeyCaptureAction::Clear);
        // Ctrl+Delete is a valid shortcut, not clear
        assert(nomi::classifyHotkeyCaptureKey(0x2Eu, nomi::kHotkeyModCtrl, cap) == nomi::HotkeyCaptureAction::Accept);
        assert(nomi::formatHotkeyBinding(cap) == L"Ctrl+Delete");

        // Standalone modifiers ignored (including LWin/RWin)
        assert(nomi::classifyHotkeyCaptureKey(0x10u, nomi::kHotkeyModShift, cap) ==
               nomi::HotkeyCaptureAction::IgnoreModifier);
        assert(nomi::classifyHotkeyCaptureKey(0x5Bu, nomi::kHotkeyModWin, cap) ==
               nomi::HotkeyCaptureAction::IgnoreModifier);
        assert(nomi::classifyHotkeyCaptureKey(0x5Cu, nomi::kHotkeyModWin, cap) ==
               nomi::HotkeyCaptureAction::IgnoreModifier);
    }

    // Transactional registration: invalid input and failed registration must preserve active hotkey
    {
        nomi::HotkeyRegistrationState state;
        nomi::HotkeyBinding active{nomi::kHotkeyModCtrl | nomi::kHotkeyModShift, static_cast<uint32_t>(L'M')};
        nomi::HotkeyBinding conflict{nomi::kHotkeyModAlt, static_cast<uint32_t>(L'K')};
        nomi::HotkeyBinding winCombo{nomi::kHotkeyModCtrl | nomi::kHotkeyModWin, static_cast<uint32_t>(L'M')};
        nomi::HotkeyBinding invalidBare{0u, static_cast<uint32_t>(L'M')};

        int regCalls = 0;
        int unregCalls = 0;
        auto regOk = [&](const nomi::HotkeyBinding&) {
            ++regCalls;
            return true;
        };
        auto unreg = [&]() { ++unregCalls; };

        // Initial register succeeds
        assert(nomi::applyHotkeyBindingTransaction(state, active, regOk, unreg) == nomi::HotkeyApplyStatus::Registered);
        assert(state.registered && state.binding == active);
        assert(regCalls == 1 && unregCalls == 0);

        // Invalid binding does NOT unregister existing hotkey
        assert(nomi::applyHotkeyBindingTransaction(state, invalidBare, regOk, unreg) ==
               nomi::HotkeyApplyStatus::InvalidBinding);
        assert(state.registered && state.binding == active);
        assert(regCalls == 1 && unregCalls == 0);

        // Re-applying already active binding is a no-op
        assert(nomi::applyHotkeyBindingTransaction(state, active, regOk, unreg) ==
               nomi::HotkeyApplyStatus::AlreadyActive);
        assert(state.registered && state.binding == active);
        assert(regCalls == 1 && unregCalls == 0);

        // Conflicting new binding fails registration and restores previous active hotkey
        auto regRejectConflict = [&](const nomi::HotkeyBinding& target) {
            ++regCalls;
            return !(target == conflict);
        };
        assert(nomi::applyHotkeyBindingTransaction(state, conflict, regRejectConflict, unreg) ==
               nomi::HotkeyApplyStatus::RegisterFailedRestored);
        assert(state.registered && state.binding == active);
        assert(unregCalls == 1);
        assert(regCalls == 3); // failed conflict + restored active

        // Switching to valid Win combo succeeds
        assert(nomi::applyHotkeyBindingTransaction(state, winCombo, regOk, unreg) ==
               nomi::HotkeyApplyStatus::Registered);
        assert(state.registered && state.binding == winCombo);

        // Disabling unregisters cleanly
        assert(nomi::applyHotkeyBindingTransaction(state, nomi::HotkeyBinding{}, regOk, unreg) ==
               nomi::HotkeyApplyStatus::Disabled);
        assert(!state.registered && !state.suspended && state.binding.isDisabled());
    }

    // Modal capture isolation: suspend on focus, suppress WM_HOTKEY, commit/clear while focused, resume failure cleanup
    {
        nomi::HotkeyRegistrationState state;
        nomi::HotkeyBinding initial{nomi::kHotkeyModCtrl | nomi::kHotkeyModShift, static_cast<uint32_t>(L'M')};
        nomi::HotkeyBinding updated{nomi::kHotkeyModCtrl | nomi::kHotkeyModAlt, static_cast<uint32_t>(L'K')};

        int regCalls = 0;
        int unregCalls = 0;
        auto regOk = [&](const nomi::HotkeyBinding&) {
            ++regCalls;
            return true;
        };
        auto regFail = [&](const nomi::HotkeyBinding&) {
            ++regCalls;
            return false;
        };
        auto unreg = [&]() { ++unregCalls; };

        // Register initial hotkey
        assert(nomi::applyHotkeyBindingTransaction(state, initial, regOk, unreg) ==
               nomi::HotkeyApplyStatus::Registered);
        assert(state.registered && !state.suspended && state.binding == initial);
        assert(nomi::shouldDispatchMuteHotkey(state, /*hotkeyInputFocused=*/false));
        // Queued WM_HOTKEY while edit control is focused must still be suppressed even before suspend runs
        assert(!nomi::shouldDispatchMuteHotkey(state, /*hotkeyInputFocused=*/true));

        // Focus edit control -> suspend unregisters OS hotkey while keeping logical active binding intact
        assert(nomi::suspendHotkeyRegistration(state, unreg));
        assert(state.registered && state.suspended && state.binding == initial);
        assert(unregCalls == 1);
        assert(!nomi::shouldDispatchMuteHotkey(state, /*hotkeyInputFocused=*/false));
        assert(!nomi::shouldDispatchMuteHotkey(state, /*hotkeyInputFocused=*/true));
        // Idempotent second suspend does not double-unregister
        assert(!nomi::suspendHotkeyRegistration(state, unreg));
        assert(unregCalls == 1);

        // Pressing/committing the same active hotkey while suspended returns AlreadyActive with no conflict or OS churn
        assert(nomi::applyHotkeyBindingTransaction(state, initial, regOk, unreg) ==
               nomi::HotkeyApplyStatus::AlreadyActive);
        assert(state.registered && state.suspended && state.binding == initial);
        assert(regCalls == 1 && unregCalls == 1);

        // Committing a new binding while focused skips redundant unregister, validates via registerFn, then re-suspends
        assert(nomi::applyHotkeyBindingTransaction(state, updated, regOk, unreg) ==
               nomi::HotkeyApplyStatus::Registered);
        assert(state.registered && !state.suspended && state.binding == updated);
        assert(regCalls == 2 && unregCalls == 1);
        assert(nomi::suspendHotkeyRegistration(state, unreg));
        assert(state.registered && state.suspended && state.binding == updated);
        assert(unregCalls == 2);

        // Blur edit control -> resume re-registers updated hotkey
        assert(nomi::resumeHotkeyRegistration(state, regOk) == nomi::HotkeyResumeStatus::Resumed);
        assert(state.registered && !state.suspended && state.binding == updated);
        assert(regCalls == 3);
        assert(nomi::shouldDispatchMuteHotkey(state, /*hotkeyInputFocused=*/false));
        // Resuming when not suspended is a no-op
        assert(nomi::resumeHotkeyRegistration(state, regOk) == nomi::HotkeyResumeStatus::NotSuspended);
        assert(regCalls == 3);

        // Clearing while suspended does not double-unregister and leaves state cleanly disabled
        assert(nomi::suspendHotkeyRegistration(state, unreg));
        assert(unregCalls == 3);
        assert(nomi::applyHotkeyBindingTransaction(state, nomi::HotkeyBinding{}, regOk, unreg) ==
               nomi::HotkeyApplyStatus::Disabled);
        assert(!state.registered && !state.suspended && state.binding.isDisabled());
        assert(unregCalls == 3);
        assert(nomi::resumeHotkeyRegistration(state, regOk) == nomi::HotkeyResumeStatus::NotSuspended);

        // Resume failure (hotkey stolen by another app while hkMute was focused) clears state cleanly
        assert(nomi::applyHotkeyBindingTransaction(state, initial, regOk, unreg) ==
               nomi::HotkeyApplyStatus::Registered);
        assert(nomi::suspendHotkeyRegistration(state, unreg));
        assert(nomi::resumeHotkeyRegistration(state, regFail) == nomi::HotkeyResumeStatus::FailedLost);
        assert(!state.registered && !state.suspended && state.binding.isDisabled());
        assert(!nomi::shouldDispatchMuteHotkey(state, /*hotkeyInputFocused=*/false));
    }

    std::printf("[PASS] muteHotkeyParsingAndFormatting\n");
}

void testNoiseSuppressionConfigAndLegacyMigration() {
    // 1. Fresh install / missing keys -> defaults to Off (preserves ultra-low-latency USB default)
    nomi::AppConfig fresh = nomi::parseAppConfigIni(L"[Settings]\r\nmode=usb\r\n");
    assert(fresh.noiseSuppression == nomi::NoiseSuppressionMode::Off);

    // 2. Legacy INI with noise_gate=1 (no noise_suppression) -> migrates to LegacyGate
    nomi::AppConfig legacyOn = nomi::parseAppConfigIni(L"[Settings]\r\nnoise_gate=1\r\n");
    assert(legacyOn.noiseSuppression == nomi::NoiseSuppressionMode::LegacyGate);

    // 3. Legacy INI with noise_gate=0 (no noise_suppression) -> migrates to Off
    nomi::AppConfig legacyOff = nomi::parseAppConfigIni(L"[Settings]\r\nnoise_gate=0\r\n");
    assert(legacyOff.noiseSuppression == nomi::NoiseSuppressionMode::Off);

    // 4. Legacy INI with invalid noise_gate -> falls back to default Off
    nomi::AppConfig legacyBad = nomi::parseAppConfigIni(L"[Settings]\r\nnoise_gate=invalid\r\n");
    assert(legacyBad.noiseSuppression == nomi::NoiseSuppressionMode::Off);

    // 5. Explicit noise_suppression overrides legacy noise_gate
    nomi::AppConfig explicitRnnoise =
        nomi::parseAppConfigIni(L"[Settings]\r\nnoise_suppression=rnnoise\r\nnoise_gate=1\r\n");
    assert(explicitRnnoise.noiseSuppression == nomi::NoiseSuppressionMode::Rnnoise);

    nomi::AppConfig explicitOff = nomi::parseAppConfigIni(L"[Settings]\r\nnoise_suppression=off\r\nnoise_gate=1\r\n");
    assert(explicitOff.noiseSuppression == nomi::NoiseSuppressionMode::Off);

    // 6. Round-trip for all 3 modes
    for (nomi::NoiseSuppressionMode m : {nomi::NoiseSuppressionMode::Off, nomi::NoiseSuppressionMode::LegacyGate,
                                         nomi::NoiseSuppressionMode::Rnnoise}) {
        nomi::AppConfig c;
        c.noiseSuppression = m;
        nomi::AppConfig rt = nomi::parseAppConfigIni(nomi::serializeAppConfigIni(c));
        assert(rt.noiseSuppression == m);
    }

    std::printf("[PASS] noiseSuppressionConfigAndLegacyMigration\n");
}

#ifdef _WIN32
void testWin32SaveAndLoadAppConfig() {
    wchar_t tempDir[MAX_PATH]{};
    DWORD len = GetTempPathW(MAX_PATH, tempDir);
    assert(len > 0 && len < MAX_PATH);

    std::wstring basePath = std::wstring(tempDir) + L"nomi_config_test_" + std::to_wstring(GetCurrentProcessId());
    std::wstring iniPath = basePath + L".ini";
    std::wstring tmpPath = iniPath + L".tmp";

    // Missing file returns defaults
    DeleteFileW(iniPath.c_str());
    nomi::AppConfig missing = nomi::loadAppConfig(iniPath);
    assert(missing.mode == nomi::ModePref::Auto);
    assert(missing.wifiUplinkPort == nomi::UDP_UPLINK_PORT);

    // Save and load round-trip
    nomi::AppConfig cfg;
    cfg.mode = nomi::ModePref::Bluetooth;
    cfg.bufferPreset = nomi::BufferPreset::Low;
    cfg.outputDeviceId = L"{dev-out}";
    cfg.loopbackDeviceId = L"{dev-loop}";
    cfg.btMac = L"AA:BB:CC:DD:EE:FF";
    cfg.wifiManualIp = L"192.168.10.20";
    cfg.wifiUplinkPort = 21000;
    cfg.wifiBindIp = L"192.168.10.1";
    cfg.micGain = 2.2f;
    cfg.speakerGain = 1.4f;
    cfg.noiseSuppression = nomi::NoiseSuppressionMode::LegacyGate;
    cfg.echoInterlock = false;
    cfg.trayNoticeShown = true;
    cfg.flashOnDisconnect = false;
    cfg.telemetryEnabled = true;
    cfg.telemetryWorkspaceId = L"99e359e4-4724-4360-bb4c-0edc1726944e";
    cfg.telemetryContextId = L"ctx-rolling-001";

    nomi::saveAppConfig(iniPath, cfg);
    assert(GetFileAttributesW(tmpPath.c_str()) == INVALID_FILE_ATTRIBUTES);

    nomi::AppConfig loaded = nomi::loadAppConfig(iniPath);
    assert(loaded.mode == cfg.mode);
    assert(loaded.bufferPreset == cfg.bufferPreset);
    assert(loaded.outputDeviceId == cfg.outputDeviceId);
    assert(loaded.loopbackDeviceId == cfg.loopbackDeviceId);
    assert(loaded.btMac == cfg.btMac);
    assert(loaded.wifiManualIp == cfg.wifiManualIp);
    assert(loaded.wifiUplinkPort == cfg.wifiUplinkPort);
    assert(loaded.wifiBindIp == cfg.wifiBindIp);
    assert(std::fabs(loaded.micGain - cfg.micGain) < 0.001f);
    assert(std::fabs(loaded.speakerGain - cfg.speakerGain) < 0.001f);
    assert(loaded.noiseSuppression == cfg.noiseSuppression);
    assert(loaded.echoInterlock == cfg.echoInterlock);
    assert(loaded.trayNoticeShown == cfg.trayNoticeShown);
    assert(loaded.flashOnDisconnect == cfg.flashOnDisconnect);

    // UTF-16LE BOM legacy INI load (including multi-section, duplicate keys, and regional language tag)
    std::wstring utf16Text = L"[Other]\r\nmode=bt\r\nlanguage=en-GB\r\ntelemetry_context_id=wrong_ctx\r\n"
                             L"[sEtTiNgS]\r\n; comment\r\n# hash comment\r\n"
                             L"mode=usb\r\nmic_gain=3.0\r\nlanguage=zh-CN\r\nlanguage=zh-TW\r\n"
                             L"telemetry_context_id=first_ctx\r\ntelemetry_context_id=second_ctx\r\n"
                             L"[Trailing]\r\nlanguage=en-US\r\ntelemetry_context_id=trailing_ctx\r\n";
    HANDLE hFile =
        CreateFileW(iniPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    assert(hFile != INVALID_HANDLE_VALUE);
    unsigned char bom[2] = {0xFF, 0xFE};
    DWORD written = 0;
    assert(WriteFile(hFile, bom, sizeof(bom), &written, nullptr));
    assert(
        WriteFile(hFile, utf16Text.data(), static_cast<DWORD>(utf16Text.size() * sizeof(wchar_t)), &written, nullptr));
    CloseHandle(hFile);

    nomi::AppConfig utf16Loaded = nomi::loadAppConfig(iniPath);
    assert(utf16Loaded.mode == nomi::ModePref::Usb);
    assert(std::fabs(utf16Loaded.micGain - 3.0f) < 0.001f);
    assert(utf16Loaded.language == nomi::AppLanguage::Chinese);
    assert(utf16Loaded.telemetryContextId == L"second_ctx");

    // UTF-8 BOM load
    const std::string utf8BomText = "\xEF\xBB\xBF[Settings]\r\nmode=wifi\r\nnoise_gate=1\r\n";
    hFile = CreateFileW(iniPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    assert(hFile != INVALID_HANDLE_VALUE);
    assert(WriteFile(hFile, utf8BomText.data(), static_cast<DWORD>(utf8BomText.size()), &written, nullptr));
    CloseHandle(hFile);

    nomi::AppConfig utf8BomLoaded = nomi::loadAppConfig(iniPath);
    assert(utf8BomLoaded.mode == nomi::ModePref::Wifi);
    assert(utf8BomLoaded.noiseSuppression == nomi::NoiseSuppressionMode::LegacyGate);

    DeleteFileW(iniPath.c_str());
    DeleteFileW(tmpPath.c_str());
    std::printf("[PASS] win32SaveAndLoadAppConfig\n");
}
#endif

void testWearOsCharacteristicsAndUsbTargetResolution() {
    // Characteristics parsing: exact comma-separated "watch" token, case-insensitive
    assert(nomi::isWearOsCharacteristics("watch"));
    assert(nomi::isWearOsCharacteristics("nosdcard,watch\r\n"));
    assert(nomi::isWearOsCharacteristics("default, WATCH , emulator"));
    assert(!nomi::isWearOsCharacteristics(""));
    assert(!nomi::isWearOsCharacteristics("phone"));
    assert(!nomi::isWearOsCharacteristics("default,nosdcard"));
    assert(!nomi::isWearOsCharacteristics("stopwatch,phone"));
    assert(!nomi::isWearOsCharacteristics("smartwatch_companion"));

    // Model sanitization
    assert(nomi::sanitizeUsbModelName("  Xiaomi Watch 2 Pro\r\n") == "Xiaomi Watch 2 Pro");
    assert(nomi::sanitizeUsbModelName("\r\nPixel Watch\nignored") == "Pixel Watch");
    assert(nomi::sanitizeUsbModelName("   \r\n") == "");

    const std::vector<nomi::UsbDeviceInfo> mixed = {
        {"PHONE_01", "Pixel 9", false},
        {"WATCH_01", "Pixel Watch 3", true},
        {"WATCH_02", "Galaxy Watch 6", true},
    };
    const std::vector<nomi::UsbDeviceInfo> phoneOnly = {
        {"PHONE_01", "Pixel 9", false},
        {"PHONE_02", "Xiaomi 14", false},
    };

    // Auto mode prefers first Wear OS watch even when phone is listed first
    {
        auto res = nomi::resolveUsbTarget(mixed, "");
        assert(res.serial == "WATCH_01");
        assert(!res.matchedSaved);
        assert(res.isWatch);
        assert(!res.savedOffline);

        auto cands = nomi::buildUsbStreamCandidates(mixed, "", "");
        assert(cands.size() == 2u && cands[0] == "WATCH_01" && cands[1] == "WATCH_02");

        // lastGoodSerial promotes matching watch to front
        auto candsPromoted = nomi::buildUsbStreamCandidates(mixed, "", "WATCH_02");
        assert(candsPromoted.size() == 2u && candsPromoted[0] == "WATCH_02" && candsPromoted[1] == "WATCH_01");
    }

    // Auto mode with only non-watch Android phones returns empty target (skips false watchAppMissing / APK sideload)
    {
        auto res = nomi::resolveUsbTarget(phoneOnly, "");
        assert(res.serial.empty());
        assert(!res.matchedSaved);
        assert(!res.isWatch);
        assert(!res.savedOffline);
    }

    // Explicit saved serial overrides Auto (including selecting a second watch or explicitly selecting a phone)
    {
        auto resWatch2 = nomi::resolveUsbTarget(mixed, "WATCH_02");
        assert(resWatch2.serial == "WATCH_02");
        assert(resWatch2.matchedSaved);
        assert(resWatch2.isWatch);
        assert(!resWatch2.savedOffline);

        auto candsWatch2 = nomi::buildUsbStreamCandidates(mixed, "WATCH_02", "WATCH_01");
        assert(candsWatch2.size() == 1u && candsWatch2[0] == "WATCH_02");

        auto resPhone = nomi::resolveUsbTarget(phoneOnly, "PHONE_02");
        assert(resPhone.serial == "PHONE_02");
        assert(resPhone.matchedSaved);
        assert(!resPhone.isWatch);
        assert(!resPhone.savedOffline);

        auto candsPhone = nomi::buildUsbStreamCandidates(phoneOnly, "PHONE_02", "");
        assert(candsPhone.size() == 1u && candsPhone[0] == "PHONE_02");
    }

    assert(nomi::resolveApkInstallTarget(mixed, "").empty());
    assert(nomi::resolveApkInstallTarget(mixed, "OFFLINE_WATCH").empty());
    assert(nomi::resolveApkInstallTarget(mixed, "WATCH_02") == "WATCH_02");
    assert(nomi::resolveApkInstallTarget(phoneOnly, "PHONE_02").empty());
    assert(nomi::resolveApkInstallTarget({mixed[1]}, "") == "WATCH_01");

    // Saved serial offline falls back to Auto Wear OS selection without losing savedOffline signal
    {
        auto res = nomi::resolveUsbTarget(mixed, "OFFLINE_WATCH");
        assert(res.serial == "WATCH_01");
        assert(!res.matchedSaved);
        assert(res.isWatch);
        assert(res.savedOffline);

        auto resNoWatch = nomi::resolveUsbTarget(phoneOnly, "OFFLINE_WATCH");
        assert(resNoWatch.serial.empty());
        assert(!resNoWatch.matchedSaved);
        assert(resNoWatch.savedOffline);

        auto cands = nomi::buildUsbStreamCandidates(mixed, "OFFLINE_WATCH", "WATCH_02");
        assert(cands.size() == 2u && cands[0] == "WATCH_02" && cands[1] == "WATCH_01");
    }

    std::printf("[PASS] wearOsCharacteristicsAndUsbTargetResolution\n");
}

void testNoiseStrengthAndGateThresholdPersistence() {
    // Slider position conversions and clamping
    assert(nomi::rnnoiseStrengthToSliderPos(-0.5f) == nomi::kRnnoiseStrengthSliderMin);
    assert(nomi::rnnoiseStrengthToSliderPos(0.0f) == 0);
    assert(nomi::rnnoiseStrengthToSliderPos(0.65f) == 65);
    assert(nomi::rnnoiseStrengthToSliderPos(1.0f) == 100);
    assert(nomi::rnnoiseStrengthToSliderPos(2.0f) == nomi::kRnnoiseStrengthSliderMax);
    assert(std::fabs(nomi::sliderPosToRnnoiseStrength(-10) - 0.0f) < 1e-6f);
    assert(std::fabs(nomi::sliderPosToRnnoiseStrength(45) - 0.45f) < 1e-6f);
    assert(std::fabs(nomi::sliderPosToRnnoiseStrength(150) - 1.0f) < 1e-6f);

    assert(nomi::legacyGateThresholdToSliderPos(-0.1f) == nomi::kLegacyGateSliderMin);
    assert(nomi::legacyGateThresholdToSliderPos(0.005f) == 5);
    assert(nomi::legacyGateThresholdToSliderPos(0.015f) == 15);
    assert(nomi::legacyGateThresholdToSliderPos(0.042f) == 42);
    assert(nomi::legacyGateThresholdToSliderPos(0.080f) == 80);
    assert(nomi::legacyGateThresholdToSliderPos(0.500f) == nomi::kLegacyGateSliderMax);
    assert(std::fabs(nomi::sliderPosToLegacyGateThreshold(0) - 0.005f) < 1e-6f);
    assert(std::fabs(nomi::sliderPosToLegacyGateThreshold(25) - 0.025f) < 1e-6f);
    assert(std::fabs(nomi::sliderPosToLegacyGateThreshold(999) - 0.080f) < 1e-6f);

    // Defaults round-trip
    nomi::AppConfig defCfg;
    assert(std::fabs(defCfg.rnnoiseStrength - 1.0f) < 1e-6f);
    assert(std::fabs(defCfg.legacyGateThreshold - 0.015f) < 1e-6f);
    std::wstring defIni = nomi::serializeAppConfigIni(defCfg);
    assert(defIni.find(L"rnnoise_strength=1.00\r\n") != std::wstring::npos);
    assert(defIni.find(L"noise_gate_threshold=0.015\r\n") != std::wstring::npos);
    nomi::AppConfig defParsed = nomi::parseAppConfigIni(defIni);
    assert(std::fabs(defParsed.rnnoiseStrength - 1.0f) < 1e-4f);
    assert(std::fabs(defParsed.legacyGateThreshold - 0.015f) < 1e-4f);

    // Custom values round-trip
    nomi::AppConfig customCfg;
    customCfg.noiseSuppression = nomi::NoiseSuppressionMode::Rnnoise;
    customCfg.rnnoiseStrength = 0.65f;
    customCfg.legacyGateThreshold = 0.032f;
    std::wstring customIni = nomi::serializeAppConfigIni(customCfg);
    assert(customIni.find(L"rnnoise_strength=0.65\r\n") != std::wstring::npos);
    assert(customIni.find(L"noise_gate_threshold=0.032\r\n") != std::wstring::npos);
    nomi::AppConfig customParsed = nomi::parseAppConfigIni(customIni);
    assert(std::fabs(customParsed.rnnoiseStrength - 0.65f) < 1e-4f);
    assert(std::fabs(customParsed.legacyGateThreshold - 0.032f) < 1e-4f);

    // Out-of-range and malformed INI values clamp or fall back cleanly
    const std::wstring clampedIni = L"[Settings]\r\n"
                                    L"rnnoise_strength=2.5\r\n"
                                    L"noise_gate_threshold=0.001\r\n";
    nomi::AppConfig clampedParsed = nomi::parseAppConfigIni(clampedIni);
    assert(std::fabs(clampedParsed.rnnoiseStrength - 1.0f) < 1e-4f);
    assert(std::fabs(clampedParsed.legacyGateThreshold - 0.005f) < 1e-4f);

    const std::wstring highGateLowStrIni = L"[Settings]\r\n"
                                           L"rnnoise_strength=-0.3\r\n"
                                           L"noise_gate_threshold=0.500\r\n";
    nomi::AppConfig highLowParsed = nomi::parseAppConfigIni(highGateLowStrIni);
    assert(std::fabs(highLowParsed.rnnoiseStrength - 0.0f) < 1e-4f);
    assert(std::fabs(highLowParsed.legacyGateThreshold - 0.080f) < 1e-4f);

    const std::wstring malformedIni = L"[Settings]\r\n"
                                      L"rnnoise_strength=abc\r\n"
                                      L"noise_gate_threshold=0.02xyz\r\n";
    nomi::AppConfig malformedParsed = nomi::parseAppConfigIni(malformedIni);
    assert(std::fabs(malformedParsed.rnnoiseStrength - 1.0f) < 1e-4f);
    assert(std::fabs(malformedParsed.legacyGateThreshold - 0.015f) < 1e-4f);

    std::printf("[PASS] noiseStrengthAndGateThresholdPersistence\n");
}

void testStitchIdentifierValidationAndIniPreservation() {
    // Valid UUIDs and Stitch resource IDs (narrow and wide), aligned with scripts/push-telemetry-to-stitch.mjs
    assert(nomi::isValidStitchIdentifier("99e359e4-4724-4360-bb4c-0edc1726944e"));
    assert(nomi::isValidStitchIdentifier("ctx-telemetry-2026"));
    assert(nomi::isValidStitchIdentifier("ws_prod.v1-alpha"));
    assert(nomi::isValidStitchIdentifier("ctx..123"));
    assert(nomi::isValidStitchIdentifier("A1b2C3"));
    assert(nomi::isValidStitchIdentifier(std::string(nomi::kMaxStitchIdentifierLen, 'a')));

    assert(nomi::isValidStitchIdentifier(L"99e359e4-4724-4360-bb4c-0edc1726944e"));
    assert(nomi::isValidStitchIdentifier(L"ctx_999.v2"));
    assert(nomi::isValidStitchIdentifier(L"ctx..123"));
    assert(nomi::isValidStitchIdentifier(std::wstring(nomi::kMaxStitchIdentifierLen, L'Z')));

    // Classification distinguishes empty (unconfigured), valid, and configured-but-invalid
    assert(nomi::classifyStitchIdentifier("") == nomi::StitchIdentifierState::Empty);
    assert(nomi::classifyStitchIdentifier("   \t\r\n ") == nomi::StitchIdentifierState::Empty);
    assert(nomi::classifyStitchIdentifier(L"") == nomi::StitchIdentifierState::Empty);
    assert(nomi::classifyStitchIdentifier(L"   \t\r\n ") == nomi::StitchIdentifierState::Empty);

    assert(nomi::classifyStitchIdentifier("  ctx-123  ") == nomi::StitchIdentifierState::Valid);
    assert(nomi::classifyStitchIdentifier(L"  ctx..123  ") == nomi::StitchIdentifierState::Valid);

    assert(nomi::classifyStitchIdentifier("--inert-flag-check") == nomi::StitchIdentifierState::Invalid);
    assert(nomi::classifyStitchIdentifier(L"  --inert-flag-check  ") == nomi::StitchIdentifierState::Invalid);
    assert(nomi::classifyStitchIdentifier(L"..") == nomi::StitchIdentifierState::Invalid);

    // Sanitizer trims valid identifiers and rejects invalid ones
    assert(nomi::sanitizeStitchIdentifier("  ctx-rolling-001\t\r\n") == "ctx-rolling-001");
    assert(nomi::sanitizeStitchIdentifier(L"  99e359e4-4724-4360-bb4c-0edc1726944e \t ") ==
           L"99e359e4-4724-4360-bb4c-0edc1726944e");

    // Reject empty, whitespace-only, leading hyphen, bare dot segments, spaces, control chars,
    // shell metacharacters, slashes, non-ASCII, and >128-char identifiers
    const std::vector<std::string> badNarrow = {
        "",
        "   ",
        "-w",
        "--inert-ws-check",
        "--inert-flag-check",
        ".",
        "..",
        "../escape",
        "abc def",
        "abc\tdef",
        "abc\ndef",
        std::string("abc\x01"
                    "def"),
        "abc&whoami",
        "abc|calc",
        "abc;ls",
        "abc\"def",
        "abc'def",
        "abc/def",
        "abc\\def",
        std::string(nomi::kMaxStitchIdentifierLen + 1u, 'a'),
    };
    for (const auto& bad : badNarrow) {
        assert(!nomi::isValidStitchIdentifier(bad));
        assert(nomi::sanitizeStitchIdentifier(bad).empty());
    }

    const std::vector<std::wstring> badWide = {
        L"",
        L"   ",
        L"-w",
        L"--inert-ws-check",
        L"--inert-flag-check",
        L".",
        L"..",
        L"../escape",
        L"abc def",
        L"abc\ndef",
        L"abc\x01def",
        L"abc&whoami",
        L"abc/def",
        L"Local\\EventName",
        L"ws-\u4e2d\u6587",
        std::wstring(nomi::kMaxStitchIdentifierLen + 1u, L'a'),
    };
    for (const auto& bad : badWide) {
        assert(!nomi::isValidStitchIdentifier(bad));
        assert(nomi::sanitizeStitchIdentifier(bad).empty());
    }

    // parseAppConfigIni preserves configured-but-invalid telemetry IDs instead of erasing them to empty,
    // so downstream upload logic fails closed rather than silently treating them as unconfigured.
    const std::wstring badIni = L"[Settings]\r\n"
                                L"telemetry_workspace_id=--inert-ws-check\r\n"
                                L"telemetry_context_id=--inert-flag-check\r\n";
    const nomi::AppConfig badParsed = nomi::parseAppConfigIni(badIni);
    assert(badParsed.telemetryWorkspaceId == L"--inert-ws-check");
    assert(badParsed.telemetryContextId == L"--inert-flag-check");
    assert(nomi::classifyStitchIdentifier(badParsed.telemetryWorkspaceId) == nomi::StitchIdentifierState::Invalid);
    assert(nomi::classifyStitchIdentifier(badParsed.telemetryContextId) == nomi::StitchIdentifierState::Invalid);

    // serializeAppConfigIni preserves configured-but-invalid IDs across unrelated config saves
    // (still stripping CR/LF via sanitizeIniValue) so saving settings does not silently turn an invalid ID
    // into an unconfigured first-time create on the next upload.
    const std::wstring roundTrippedIni = nomi::serializeAppConfigIni(badParsed);
    assert(roundTrippedIni.find(L"telemetry_workspace_id=--inert-ws-check\r\n") != std::wstring::npos);
    assert(roundTrippedIni.find(L"telemetry_context_id=--inert-flag-check\r\n") != std::wstring::npos);
    const nomi::AppConfig roundTrippedCfg = nomi::parseAppConfigIni(roundTrippedIni);
    assert(roundTrippedCfg.telemetryWorkspaceId == L"--inert-ws-check");
    assert(roundTrippedCfg.telemetryContextId == L"--inert-flag-check");
    assert(nomi::classifyStitchIdentifier(roundTrippedCfg.telemetryContextId) == nomi::StitchIdentifierState::Invalid);

    std::printf("[PASS] stitchIdentifierValidationAndIniPreservation\n");
}

void testHotkeyUiStatusStateMachine() {
    nomi::HotkeyBinding defBinding;
    nomi::HotkeyBinding altBinding;
    assert(nomi::parseHotkeyString(nomi::kDefaultMuteHotkey, defBinding));
    assert(nomi::parseHotkeyString(L"Ctrl+Alt+F9", altBinding));

    nomi::HotkeyUiStatus uiStatus;
    assert(uiStatus.health == nomi::HotkeyHealthStatus::Disabled);
    assert(!uiStatus.hasInlineWarning());

    // 1. Startup registration conflict -> Conflict with failedBinding recorded
    uiStatus = nomi::transitionHotkeyUiStatusAfterApply(uiStatus, nomi::HotkeyApplyStatus::RegisterFailed, defBinding,
                                                        /*isAlreadyRegisteredConflict=*/true);
    assert(uiStatus.health == nomi::HotkeyHealthStatus::Conflict);
    assert(uiStatus.failedBinding == defBinding);
    assert(uiStatus.hasInlineWarning());

    // 2. Invalid binding attempt preserves existing Conflict state
    uiStatus = nomi::transitionHotkeyUiStatusAfterApply(uiStatus, nomi::HotkeyApplyStatus::InvalidBinding,
                                                        nomi::HotkeyBinding{0u, static_cast<uint32_t>(L'M')}, false);
    assert(uiStatus.health == nomi::HotkeyHealthStatus::Conflict);
    assert(uiStatus.failedBinding == defBinding);

    // 3. Successful registration of alternative hotkey -> Active, clears inline warning
    uiStatus =
        nomi::transitionHotkeyUiStatusAfterApply(uiStatus, nomi::HotkeyApplyStatus::Registered, altBinding, false);
    assert(uiStatus.health == nomi::HotkeyHealthStatus::Active);
    assert(uiStatus.failedBinding.isDisabled());
    assert(!uiStatus.hasInlineWarning());

    // 4. Attempting another occupied hotkey that rolls back cleanly -> remains Active without inline warning
    uiStatus = nomi::transitionHotkeyUiStatusAfterApply(uiStatus, nomi::HotkeyApplyStatus::RegisterFailedRestored,
                                                        defBinding, /*isAlreadyRegisteredConflict=*/true);
    assert(uiStatus.health == nomi::HotkeyHealthStatus::Active);
    assert(!uiStatus.hasInlineWarning());

    // 5. Focus-blur resume failure (stolen by another app) -> Conflict with targetBinding
    uiStatus = nomi::transitionHotkeyUiStatusAfterResume(uiStatus, nomi::HotkeyResumeStatus::FailedLost, altBinding,
                                                         /*isAlreadyRegisteredConflict=*/true);
    assert(uiStatus.health == nomi::HotkeyHealthStatus::Conflict);
    assert(uiStatus.failedBinding == altBinding);
    assert(uiStatus.hasInlineWarning());

    // 6. Generic registration failure (non-conflict OS error) -> RegisterFailed
    uiStatus = nomi::transitionHotkeyUiStatusAfterApply(uiStatus, nomi::HotkeyApplyStatus::RegisterFailedLost,
                                                        defBinding, /*isAlreadyRegisteredConflict=*/false);
    assert(uiStatus.health == nomi::HotkeyHealthStatus::RegisterFailed);
    assert(uiStatus.failedBinding == defBinding);
    assert(uiStatus.hasInlineWarning());

    // 7. Clear / disable -> Disabled, clears inline warning
    uiStatus = nomi::transitionHotkeyUiStatusAfterApply(uiStatus, nomi::HotkeyApplyStatus::Disabled,
                                                        nomi::HotkeyBinding{}, false);
    assert(uiStatus.health == nomi::HotkeyHealthStatus::Disabled);
    assert(uiStatus.failedBinding.isDisabled());
    assert(!uiStatus.hasInlineWarning());

    std::printf("[PASS] hotkeyUiStatusStateMachine\n");
}

void testLanguageAndIniInteropContract() {
    // Shared cross-language tag matrix (aligned with scripts/test_watch_completion.py)
    assert(nomi::parseAppLanguage(L"zh-CN") == nomi::AppLanguage::Chinese);
    assert(nomi::parseAppLanguage(L"zh-TW") == nomi::AppLanguage::Chinese);
    assert(nomi::parseAppLanguage(L"zh_HK") == nomi::AppLanguage::Chinese);
    assert(nomi::parseAppLanguage(L"  ZH-hant-tw ") == nomi::AppLanguage::Chinese);
    assert(nomi::parseAppLanguage(L"zh") == nomi::AppLanguage::Chinese);
    assert(nomi::parseAppLanguage(L"chinese") == nomi::AppLanguage::Chinese);
    assert(nomi::parseAppLanguage(L"2") == nomi::AppLanguage::Chinese);

    assert(nomi::parseAppLanguage(L"en-US") == nomi::AppLanguage::English);
    assert(nomi::parseAppLanguage(L"en-GB") == nomi::AppLanguage::English);
    assert(nomi::parseAppLanguage(L"en_AU") == nomi::AppLanguage::English);
    assert(nomi::parseAppLanguage(L" EN_gb ") == nomi::AppLanguage::English);
    assert(nomi::parseAppLanguage(L"en") == nomi::AppLanguage::English);
    assert(nomi::parseAppLanguage(L"english") == nomi::AppLanguage::English);
    assert(nomi::parseAppLanguage(L"1") == nomi::AppLanguage::English);

    assert(nomi::parseAppLanguage(L"0") == nomi::AppLanguage::Auto);
    assert(nomi::parseAppLanguage(L"auto") == nomi::AppLanguage::Auto);
    assert(nomi::parseAppLanguage(L" AUTO ") == nomi::AppLanguage::Auto);
    assert(nomi::parseAppLanguage(L"fr-FR") == nomi::AppLanguage::Auto);
    assert(nomi::parseAppLanguage(L"jp") == nomi::AppLanguage::Auto);
    assert(nomi::parseAppLanguage(L"invalid") == nomi::AppLanguage::Auto);
    assert(nomi::parseAppLanguage(L"") == nomi::AppLanguage::Auto);
    assert(nomi::parseAppLanguage(L"   ") == nomi::AppLanguage::Auto);

    // Shared INI boundary matrix: leading BOM (U+FEFF), preceding [Other], mixed-case [sEtTiNgS],
    // comments, duplicate keys (last value wins), and trailing [Trailing] section.
    std::wstring ini;
    ini.push_back(static_cast<wchar_t>(0xFEFF));
    ini += L"[Other]\r\n"
           L"language=en-GB\r\n"
           L"telemetry_context_id=wrong_ctx\r\n"
           L"; semicolon comment\r\n"
           L"# hash comment\r\n"
           L"  [sEtTiNgS]  \r\n"
           L"; in-section comment\r\n"
           L"# in-section hash comment\r\n"
           L"language=en-US\r\n"
           L"language=zh-TW\r\n"
           L"telemetry_context_id=first_ctx\r\n"
           L"telemetry_context_id=second_ctx\r\n"
           L"[Trailing]\r\n"
           L"language=en_AU\r\n"
           L"telemetry_context_id=trailing_ctx\r\n";

    nomi::AppConfig parsed = nomi::parseAppConfigIni(ini);
    assert(parsed.language == nomi::AppLanguage::Chinese);
    assert(parsed.telemetryContextId == L"second_ctx");

    // Duplicate key overwriting with an English regional variant
    const std::wstring enOverwriteIni = L"[Other]\nlanguage=zh_HK\n"
                                        L"[Settings]\nlanguage=zh-CN\nlanguage=en-GB\n"
                                        L"[Trailing]\nlanguage=zh-TW\n";
    nomi::AppConfig enParsed = nomi::parseAppConfigIni(enOverwriteIni);
    assert(enParsed.language == nomi::AppLanguage::English);

    std::printf("[PASS] languageAndIniInteropContract\n");
}

} // namespace

int main() {
    testContainsInsensitive();
    testMicGainToSliderPos();
    testSpeakerGainToSliderPos();
    testMonitorGainSliderMappingAndIniPersistence();
    testResolveOutputSelection();
    testResolveBluetoothSelection();
    testSerializeAndParseRoundTrip();
    testParseIniCaseInsensitiveAndComments();
    testParseIniMissingKeysAndInvalidFallbacks();
    testSerializeSanitizesNewlinesAndClampsGains();
    testMuteHotkeyParsingAndFormatting();
    testHotkeyUiStatusStateMachine();
    testNoiseSuppressionConfigAndLegacyMigration();
    testNoiseStrengthAndGateThresholdPersistence();
    testStitchIdentifierValidationAndIniPreservation();
    testWearOsCharacteristicsAndUsbTargetResolution();
    testLanguageAndIniInteropContract();
#ifdef _WIN32
    testWin32SaveAndLoadAppConfig();
#endif
    std::printf("ALL CONFIG HELPER TESTS PASSED\n");
    return 0;
}
