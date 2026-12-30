// Portable C++20 unit tests for config.hpp helpers.
// Build & run on Linux:
//   clang++ -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/config_helpers_test.cpp -o /tmp/config_helpers_test && /tmp/config_helpers_test
//   g++ -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/config_helpers_test.cpp -o /tmp/config_helpers_test && /tmp/config_helpers_test

#include "../src/config.hpp"
#include "../src/hotkey_policy.hpp"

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
    cfg.btMac = L"AA:BB:CC:DD:EE:FF";
    cfg.wifiManualIp = L"192.168.1.42";
    cfg.wifiUplinkPort = 24567;
    cfg.wifiBindIp = L"192.168.1.10";
    cfg.micGain = 2.5f;
    cfg.speakerGain = 0.6f;
    cfg.noiseSuppression = nomi::NoiseSuppressionMode::LegacyGate;
    cfg.noiseGate = true;
    cfg.echoInterlock = false;
    cfg.trayNoticeShown = true;
    cfg.flashOnDisconnect = false;
    cfg.muteHotkey = L"Alt+F9";
    cfg.muteHotkeyMode = nomi::HotkeyMode::PushToTalk;
    cfg.muteHotkeyChime = false;
    cfg.muteHotkeyToast = false;
    cfg.presenceWake = false;
    cfg.telemetryEnabled = true;
    cfg.telemetryWorkspaceId = L"99e359e4-4724-4360-bb4c-0edc1726944e";
    cfg.telemetryContextId = L"ctx-rolling-001";

    std::wstring ini = nomi::serializeAppConfigIni(cfg);
    assert(ini.rfind(L"[Settings]\r\n", 0) == 0);
    assert(ini.find(L"mode=wifi_mic\r\n") != std::wstring::npos);
    assert(ini.find(L"buffer_preset=stable\r\n") != std::wstring::npos);
    assert(ini.find(L"wifi_uplink_port=24567\r\n") != std::wstring::npos);
    assert(ini.find(L"mic_gain=2.5\r\n") != std::wstring::npos);
    assert(ini.find(L"speaker_gain=0.6\r\n") != std::wstring::npos);
    assert(ini.find(L"noise_suppression=legacy_gate\r\n") != std::wstring::npos);
    assert(ini.find(L"noise_gate=1\r\n") != std::wstring::npos);
    assert(ini.find(L"echo_interlock=0\r\n") != std::wstring::npos);
    assert(ini.find(L"tray_notice_shown=1\r\n") != std::wstring::npos);
    assert(ini.find(L"flash_on_disconnect=0\r\n") != std::wstring::npos);
    assert(ini.find(L"mute_hotkey=Alt+F9\r\n") != std::wstring::npos);
    assert(ini.find(L"mute_hotkey_mode=push_to_talk\r\n") != std::wstring::npos);
    assert(ini.find(L"mute_hotkey_chime=0\r\n") != std::wstring::npos);
    assert(ini.find(L"mute_hotkey_toast=0\r\n") != std::wstring::npos);
    assert(ini.find(L"presence_wake=0\r\n") != std::wstring::npos);
    assert(ini.find(L"telemetry_enabled=1\r\n") != std::wstring::npos);
    assert(ini.find(L"telemetry_workspace_id=99e359e4-4724-4360-bb4c-0edc1726944e\r\n") != std::wstring::npos);
    assert(ini.find(L"telemetry_context_id=ctx-rolling-001\r\n") != std::wstring::npos);

    nomi::AppConfig parsed = nomi::parseAppConfigIni(ini);
    assert(parsed.mode == cfg.mode);
    assert(parsed.bufferPreset == cfg.bufferPreset);
    assert(parsed.outputDeviceId == cfg.outputDeviceId);
    assert(parsed.loopbackDeviceId == cfg.loopbackDeviceId);
    assert(parsed.btMac == cfg.btMac);
    assert(parsed.wifiManualIp == cfg.wifiManualIp);
    assert(parsed.wifiUplinkPort == cfg.wifiUplinkPort);
    assert(parsed.wifiBindIp == cfg.wifiBindIp);
    assert(std::fabs(parsed.micGain - cfg.micGain) < 0.001f);
    assert(std::fabs(parsed.speakerGain - cfg.speakerGain) < 0.001f);
    assert(parsed.noiseSuppression == cfg.noiseSuppression);
    assert(parsed.noiseGate == cfg.noiseGate);
    assert(parsed.echoInterlock == cfg.echoInterlock);
    assert(parsed.trayNoticeShown == cfg.trayNoticeShown);
    assert(parsed.flashOnDisconnect == cfg.flashOnDisconnect);
    assert(parsed.muteHotkey == cfg.muteHotkey);
    assert(parsed.muteHotkeyMode == cfg.muteHotkeyMode);
    assert(parsed.muteHotkeyChime == cfg.muteHotkeyChime);
    assert(parsed.muteHotkeyToast == cfg.muteHotkeyToast);
    assert(parsed.presenceWake == cfg.presenceWake);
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
    assert(defParsed.btMac.empty());
    assert(defParsed.wifiManualIp.empty());
    assert(defParsed.wifiUplinkPort == nomi::UDP_UPLINK_PORT);
    assert(defParsed.wifiBindIp.empty());
    assert(std::fabs(defParsed.micGain - 1.0f) < 0.001f);
    assert(std::fabs(defParsed.speakerGain - 1.0f) < 0.001f);
    assert(defParsed.noiseSuppression == nomi::NoiseSuppressionMode::Off);
    assert(defParsed.noiseGate == false);
    assert(defParsed.echoInterlock == true);
    assert(defParsed.trayNoticeShown == false);
    assert(defParsed.flashOnDisconnect == true);
    assert(defParsed.muteHotkeyMode == nomi::HotkeyMode::Toggle);
    assert(defParsed.muteHotkeyChime == true);
    assert(defParsed.muteHotkeyToast == true);
    assert(defParsed.muteHotkey == nomi::kDefaultMuteHotkey);
    assert(defParsed.presenceWake == true);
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
    assert(cfg.btMac == L"11:22:33:44:55:66");
    assert(cfg.wifiManualIp == L"10.0.0.5");
    assert(cfg.wifiUplinkPort == 20000);
    assert(cfg.wifiBindIp == L"10.0.0.1");
    assert(std::fabs(cfg.micGain - 3.2f) < 0.001f);
    assert(std::fabs(cfg.speakerGain - 1.8f) < 0.001f);
    assert(cfg.noiseGate == true);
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
    assert(emptyCfg.noiseGate == false);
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
    assert(badCfg.noiseGate == false);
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
    cfg.noiseGate = false;

    std::wstring ini = nomi::serializeAppConfigIni(cfg);
    nomi::AppConfig parsed = nomi::parseAppConfigIni(ini);
    assert(parsed.outputDeviceId == L"dev1noise_gate=1");
    assert(parsed.loopbackDeviceId == L"loopinjected=2");
    assert(parsed.btMac == L"AA:BBCC:DD");
    assert(parsed.noiseGate == false);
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
    assert(nomi::isHotkeyExtendedKey(b.vk));

    assert(nomi::parseHotkeyString(L"Ctrl+Shift+Del", b));
    assert(nomi::formatHotkeyBinding(b) == L"Ctrl+Shift+Delete");
    assert(nomi::isHotkeyExtendedKey(b.vk));

    assert(nomi::parseHotkeyString(L"Ctrl+PgUp", b));
    assert(nomi::formatHotkeyBinding(b) == L"Ctrl+PageUp");

    assert(nomi::parseHotkeyString(L"Ctrl+Space", b));
    assert(nomi::formatHotkeyBinding(b) == L"Ctrl+Space");
    assert(!nomi::isHotkeyExtendedKey(b.vk));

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

        // Tab / Shift+Tab / Alt+F4 pass through; Esc cancels; bare Backspace/Delete clears
        assert(nomi::classifyHotkeyCaptureKey(0x09u, 0u, cap) == nomi::HotkeyCaptureAction::PassThrough);
        assert(nomi::classifyHotkeyCaptureKey(0x09u, nomi::kHotkeyModShift, cap) ==
               nomi::HotkeyCaptureAction::PassThrough);
        assert(nomi::classifyHotkeyCaptureKey(0x73u, nomi::kHotkeyModAlt, cap) ==
               nomi::HotkeyCaptureAction::PassThrough);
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
        assert(!state.registered && state.binding.isDisabled());
    }

    std::printf("[PASS] muteHotkeyParsingAndFormatting\n");
}

void testNoiseSuppressionConfigAndLegacyMigration() {
    // 1. Fresh install / missing keys -> defaults to Off (preserves ultra-low-latency USB default)
    nomi::AppConfig fresh = nomi::parseAppConfigIni(L"[Settings]\r\nmode=usb\r\n");
    assert(fresh.noiseSuppression == nomi::NoiseSuppressionMode::Off);
    assert(fresh.noiseGate == false);

    // 2. Legacy INI with noise_gate=1 (no noise_suppression) -> migrates to LegacyGate
    nomi::AppConfig legacyOn = nomi::parseAppConfigIni(L"[Settings]\r\nnoise_gate=1\r\n");
    assert(legacyOn.noiseSuppression == nomi::NoiseSuppressionMode::LegacyGate);
    assert(legacyOn.noiseGate == true);

    // 3. Legacy INI with noise_gate=0 (no noise_suppression) -> migrates to Off
    nomi::AppConfig legacyOff = nomi::parseAppConfigIni(L"[Settings]\r\nnoise_gate=0\r\n");
    assert(legacyOff.noiseSuppression == nomi::NoiseSuppressionMode::Off);
    assert(legacyOff.noiseGate == false);

    // 4. Legacy INI with invalid noise_gate -> falls back to default Off
    nomi::AppConfig legacyBad = nomi::parseAppConfigIni(L"[Settings]\r\nnoise_gate=invalid\r\n");
    assert(legacyBad.noiseSuppression == nomi::NoiseSuppressionMode::Off);
    assert(legacyBad.noiseGate == false);

    // 5. Explicit noise_suppression overrides legacy noise_gate
    nomi::AppConfig explicitRnnoise =
        nomi::parseAppConfigIni(L"[Settings]\r\nnoise_suppression=rnnoise\r\nnoise_gate=1\r\n");
    assert(explicitRnnoise.noiseSuppression == nomi::NoiseSuppressionMode::Rnnoise);
    assert(explicitRnnoise.noiseGate == false);

    nomi::AppConfig explicitOff = nomi::parseAppConfigIni(L"[Settings]\r\nnoise_suppression=off\r\nnoise_gate=1\r\n");
    assert(explicitOff.noiseSuppression == nomi::NoiseSuppressionMode::Off);
    assert(explicitOff.noiseGate == false);

    // 6. Round-trip for all 3 modes
    for (nomi::NoiseSuppressionMode m : {nomi::NoiseSuppressionMode::Off, nomi::NoiseSuppressionMode::LegacyGate,
                                         nomi::NoiseSuppressionMode::Rnnoise}) {
        nomi::AppConfig c;
        c.noiseSuppression = m;
        nomi::AppConfig rt = nomi::parseAppConfigIni(nomi::serializeAppConfigIni(c));
        assert(rt.noiseSuppression == m);
        assert(rt.noiseGate == (m == nomi::NoiseSuppressionMode::LegacyGate));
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
    cfg.noiseGate = true;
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
    assert(loaded.noiseGate == cfg.noiseGate);
    assert(loaded.echoInterlock == cfg.echoInterlock);
    assert(loaded.trayNoticeShown == cfg.trayNoticeShown);
    assert(loaded.flashOnDisconnect == cfg.flashOnDisconnect);

    // UTF-16LE BOM legacy INI load
    std::wstring utf16Text = L"[Settings]\r\nmode=usb\r\nmic_gain=3.0\r\n";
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

    // UTF-8 BOM load
    const std::string utf8BomText = "\xEF\xBB\xBF[Settings]\r\nmode=wifi\r\nnoise_gate=1\r\n";
    hFile = CreateFileW(iniPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    assert(hFile != INVALID_HANDLE_VALUE);
    assert(WriteFile(hFile, utf8BomText.data(), static_cast<DWORD>(utf8BomText.size()), &written, nullptr));
    CloseHandle(hFile);

    nomi::AppConfig utf8BomLoaded = nomi::loadAppConfig(iniPath);
    assert(utf8BomLoaded.mode == nomi::ModePref::Wifi);
    assert(utf8BomLoaded.noiseGate == true);

    DeleteFileW(iniPath.c_str());
    DeleteFileW(tmpPath.c_str());
    std::printf("[PASS] win32SaveAndLoadAppConfig\n");
}
#endif

void testHotkeyModeConfigAndHoldController() {
    // 1. HotkeyMode serialization & parsing (including aliases and invalid fallback)
    assert(nomi::hotkeyModeToString(nomi::HotkeyMode::Toggle) == L"toggle");
    assert(nomi::hotkeyModeToString(nomi::HotkeyMode::PushToTalk) == L"push_to_talk");
    assert(nomi::hotkeyModeToString(nomi::HotkeyMode::PushToMute) == L"push_to_mute");

    assert(nomi::parseHotkeyMode(L"toggle") == nomi::HotkeyMode::Toggle);
    assert(nomi::parseHotkeyMode(L"PUSH_TO_TALK") == nomi::HotkeyMode::PushToTalk);
    assert(nomi::parseHotkeyMode(L"ptt") == nomi::HotkeyMode::PushToTalk);
    assert(nomi::parseHotkeyMode(L"push-to-talk") == nomi::HotkeyMode::PushToTalk);
    assert(nomi::parseHotkeyMode(L"push_to_mute") == nomi::HotkeyMode::PushToMute);
    assert(nomi::parseHotkeyMode(L"PTM") == nomi::HotkeyMode::PushToMute);
    assert(nomi::parseHotkeyMode(L"unknown_mode") == nomi::HotkeyMode::Toggle);

    // 2. INI default fallback when keys are missing or invalid
    {
        const std::wstring legacyIni = L"[Settings]\r\nmode=usb\r\n";
        nomi::AppConfig parsed = nomi::parseAppConfigIni(legacyIni);
        assert(parsed.muteHotkeyMode == nomi::HotkeyMode::Toggle);
        assert(parsed.muteHotkeyChime == true);
        assert(parsed.muteHotkeyToast == true);
    }
    {
        const std::wstring badIni =
            L"[Settings]\r\nmute_hotkey_mode=bogus\r\nmute_hotkey_chime=maybe\r\nmute_hotkey_toast=nope\r\n";
        nomi::AppConfig parsed = nomi::parseAppConfigIni(badIni);
        assert(parsed.muteHotkeyMode == nomi::HotkeyMode::Toggle);
        assert(parsed.muteHotkeyChime == true);
        assert(parsed.muteHotkeyToast == true);
    }
    {
        const std::wstring ptmIni =
            L"[Settings]\r\nmute_hotkey_mode=push_to_mute\r\nmute_hotkey_chime=0\r\nmute_hotkey_toast=1\r\n";
        nomi::AppConfig parsed = nomi::parseAppConfigIni(ptmIni);
        assert(parsed.muteHotkeyMode == nomi::HotkeyMode::PushToMute);
        assert(parsed.muteHotkeyChime == false);
        assert(parsed.muteHotkeyToast == true);
    }

    // 3. HotkeyHoldController: Toggle mode
    {
        nomi::HotkeyHoldController ctl;
        auto a1 = ctl.onHotkeyPressed(nomi::HotkeyMode::Toggle, 'M', true, false);
        assert(a1.hasTargetMute && a1.targetMuted == true);
        assert(!a1.startHoldTimer && !a1.stopHoldTimer);
        assert(a1.playChime && a1.allowTrayToast);
        assert(!ctl.isHolding());

        auto a2 = ctl.onHotkeyPressed(nomi::HotkeyMode::Toggle, 'M', true, true);
        assert(a2.hasTargetMute && a2.targetMuted == false);
        assert(a2.playChime && a2.allowTrayToast);

        // Disconnected press does nothing
        auto a3 = ctl.onHotkeyPressed(nomi::HotkeyMode::Toggle, 'M', false, false);
        assert(!a3.hasTargetMute && !a3.startHoldTimer && !a3.playChime && !a3.allowTrayToast);
    }

    // 4. HotkeyHoldController: PushToTalk press -> hold -> release
    {
        nomi::HotkeyHoldController ctl;
        auto press = ctl.onHotkeyPressed(nomi::HotkeyMode::PushToTalk, 'M', true, true);
        assert(press.hasTargetMute && press.targetMuted == false);
        assert(press.startHoldTimer && !press.stopHoldTimer);
        assert(press.playChime && !press.allowTrayToast);
        assert(ctl.isHolding() && ctl.heldVk() == 'M');

        // Duplicate press while held is a no-op
        auto dup = ctl.onHotkeyPressed(nomi::HotkeyMode::PushToTalk, 'M', true, false);
        assert(!dup.hasTargetMute && !dup.startHoldTimer && !dup.playChime);
        assert(ctl.isHolding());

        // Poll while key is still held
        auto hold = ctl.onPollTick(true, true);
        assert(!hold.hasTargetMute && !hold.stopHoldTimer);
        assert(ctl.isHolding());

        // Poll when key is released -> restores resting muted state, stops timer, suppresses tray toast
        auto rel = ctl.onPollTick(false, true);
        assert(rel.hasTargetMute && rel.targetMuted == true);
        assert(rel.stopHoldTimer && !rel.startHoldTimer);
        assert(rel.playChime && !rel.allowTrayToast);
        assert(!ctl.isHolding() && ctl.heldVk() == 0u);
    }

    // 5. HotkeyHoldController: PushToMute press -> hold -> release
    {
        nomi::HotkeyHoldController ctl;
        auto press = ctl.onHotkeyPressed(nomi::HotkeyMode::PushToMute, 'M', true, false);
        assert(press.hasTargetMute && press.targetMuted == true);
        assert(press.startHoldTimer && !press.stopHoldTimer);
        assert(press.playChime && !press.allowTrayToast);
        assert(ctl.isHolding());

        auto rel = ctl.onPollTick(false, true);
        assert(rel.hasTargetMute && rel.targetMuted == false);
        assert(rel.stopHoldTimer && rel.playChime && !rel.allowTrayToast);
        assert(!ctl.isHolding());
    }

    // 6. Edge cases: disconnect, mode change, binding change, and shutdown while holding
    {
        nomi::HotkeyHoldController ctl;
        ctl.onHotkeyPressed(nomi::HotkeyMode::PushToTalk, 'M', true, true);
        assert(ctl.isHolding());
        auto disc = ctl.onDisconnected();
        assert(disc.stopHoldTimer && !disc.hasTargetMute);
        assert(!ctl.isHolding());

        ctl.onHotkeyPressed(nomi::HotkeyMode::PushToTalk, 'M', true, true);
        auto modeChg = ctl.onModeChanged(nomi::HotkeyMode::Toggle, true);
        assert(modeChg.stopHoldTimer && modeChg.hasTargetMute && modeChg.targetMuted == true);
        assert(!ctl.isHolding());

        ctl.onHotkeyPressed(nomi::HotkeyMode::PushToMute, 'M', true, false);
        auto bindChg = ctl.onBindingChanged(true);
        assert(bindChg.stopHoldTimer && bindChg.hasTargetMute && bindChg.targetMuted == false);
        assert(!ctl.isHolding());

        ctl.onHotkeyPressed(nomi::HotkeyMode::PushToMute, 'M', true, false);
        auto shut = ctl.onShutdown();
        assert(shut.stopHoldTimer && !shut.hasTargetMute);
        assert(!ctl.isHolding());
    }

    // 7. In-memory WAV chime synthesis
    {
        auto mutedWav = nomi::buildMuteChimeWav(true);
        auto unmutedWav = nomi::buildMuteChimeWav(false);
        assert(mutedWav.size() > 44u);
        assert(mutedWav.size() == unmutedWav.size());
        assert(mutedWav[0] == 'R' && mutedWav[1] == 'I' && mutedWav[2] == 'F' && mutedWav[3] == 'F');
        assert(mutedWav[8] == 'W' && mutedWav[9] == 'A' && mutedWav[10] == 'V' && mutedWav[11] == 'E');
        assert(mutedWav != unmutedWav);
    }

    std::printf("[PASS] hotkeyModeConfigAndHoldController\n");
}

} // namespace

int main() {
    testContainsInsensitive();
    testMicGainToSliderPos();
    testSpeakerGainToSliderPos();
    testResolveOutputSelection();
    testResolveBluetoothSelection();
    testSerializeAndParseRoundTrip();
    testParseIniCaseInsensitiveAndComments();
    testParseIniMissingKeysAndInvalidFallbacks();
    testSerializeSanitizesNewlinesAndClampsGains();
    testMuteHotkeyParsingAndFormatting();
    testNoiseSuppressionConfigAndLegacyMigration();
    testHotkeyModeConfigAndHoldController();
#ifdef _WIN32
    testWin32SaveAndLoadAppConfig();
#endif
    std::printf("ALL CONFIG HELPER TESTS PASSED\n");
    return 0;
}
