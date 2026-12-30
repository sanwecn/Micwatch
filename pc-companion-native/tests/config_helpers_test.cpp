// Portable C++20 unit tests for config.hpp helpers.
// Build & run on Linux:
//   clang++ -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/config_helpers_test.cpp -o /tmp/config_helpers_test && /tmp/config_helpers_test
//   g++ -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/config_helpers_test.cpp -o /tmp/config_helpers_test && /tmp/config_helpers_test

#include "../src/config.hpp"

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
                                L"echo_interlock=invalid\r\n";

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
    testNoiseSuppressionConfigAndLegacyMigration();
#ifdef _WIN32
    testWin32SaveAndLoadAppConfig();
#endif
    std::printf("ALL CONFIG HELPER TESTS PASSED\n");
    return 0;
}
