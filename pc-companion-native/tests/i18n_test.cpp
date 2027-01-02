// Portable C++20 unit tests for dual-language i18n catalog, locale resolution,
// INI language persistence, and English/Chinese output formatting.

#include "../src/alert_policy.hpp"
#include "../src/config.hpp"
#include "../src/i18n.hpp"
#include "../src/setup_logic.hpp"
#include "../src/ui_layout.hpp"
#include "../src/win32_text_file_utils.hpp"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

namespace {

bool containsCjk(const std::wstring& s) {
    for (wchar_t ch : s) {
        const uint32_t cp = static_cast<uint32_t>(ch);
        if ((cp >= 0x4E00u && cp <= 0x9FFFu) || (cp >= 0x3000u && cp <= 0x303Fu) || (cp >= 0xFF00u && cp <= 0xFFEFu)) {
            return true;
        }
    }
    return false;
}

void testLocaleResolution() {
    // Chinese LANGIDs resolve to Chinese when Auto
    assert(nomi::isChineseLangId(0x0804u)); // zh-CN
    assert(nomi::isChineseLangId(0x0404u)); // zh-TW
    assert(nomi::isChineseLangId(0x1004u)); // zh-SG
    assert(nomi::isChineseLangId(0x0C04u)); // zh-HK
    assert(nomi::isChineseLangId(0x0004u)); // zh-Hans

    assert(nomi::resolveAppLanguage(nomi::AppLanguage::Auto, 0x0804u) == nomi::ResolvedLanguage::Chinese);
    assert(nomi::resolveAppLanguage(nomi::AppLanguage::Auto, 0x0404u) == nomi::ResolvedLanguage::Chinese);

    // Non-Chinese LANGIDs resolve to English when Auto
    assert(!nomi::isChineseLangId(0x0409u)); // en-US
    assert(!nomi::isChineseLangId(0x0809u)); // en-GB
    assert(!nomi::isChineseLangId(0x0411u)); // ja-JP
    assert(!nomi::isChineseLangId(0x0407u)); // de-DE
    assert(!nomi::isChineseLangId(0x0000u));

    assert(nomi::resolveAppLanguage(nomi::AppLanguage::Auto, 0x0409u) == nomi::ResolvedLanguage::English);
    assert(nomi::resolveAppLanguage(nomi::AppLanguage::Auto, 0x0411u) == nomi::ResolvedLanguage::English);
    assert(nomi::resolveAppLanguage(nomi::AppLanguage::Auto, 0x0407u) == nomi::ResolvedLanguage::English);

    // Manual overrides always win regardless of system LANGID
    assert(nomi::resolveAppLanguage(nomi::AppLanguage::English, 0x0804u) == nomi::ResolvedLanguage::English);
    assert(nomi::resolveAppLanguage(nomi::AppLanguage::Chinese, 0x0409u) == nomi::ResolvedLanguage::Chinese);

    // setAppLanguagePref updates active language atomically
    assert(nomi::setAppLanguagePref(nomi::AppLanguage::Auto, 0x0409u) == nomi::ResolvedLanguage::English);
    assert(nomi::getActiveLanguage() == nomi::ResolvedLanguage::English);
    assert(nomi::setAppLanguagePref(nomi::AppLanguage::Auto, 0x0804u) == nomi::ResolvedLanguage::Chinese);
    assert(nomi::getActiveLanguage() == nomi::ResolvedLanguage::Chinese);
    assert(nomi::setAppLanguagePref(nomi::AppLanguage::English, 0x0804u) == nomi::ResolvedLanguage::English);
    assert(nomi::getActiveLanguage() == nomi::ResolvedLanguage::English);

    std::printf("[PASS] locale resolution (auto, en, zh)\n");
}

void testIniLanguagePersistence() {
    // Default config has language=auto
    nomi::AppConfig defCfg;
    assert(defCfg.language == nomi::AppLanguage::Auto);
    std::wstring defIni = nomi::serializeAppConfigIni(defCfg);
    assert(defIni.find(L"language=auto\r\n") != std::wstring::npos);
    assert(nomi::parseAppConfigIni(defIni).language == nomi::AppLanguage::Auto);

    // Legacy INI without language key defaults cleanly to Auto
    const std::wstring legacyIni = L"[Settings]\r\nmode=wifi\r\nmic_gain=1.5\r\n";
    nomi::AppConfig legacyParsed = nomi::parseAppConfigIni(legacyIni);
    assert(legacyParsed.language == nomi::AppLanguage::Auto);
    assert(legacyParsed.mode == nomi::ModePref::Wifi);

    // Explicit English round-trip
    nomi::AppConfig enCfg;
    enCfg.language = nomi::AppLanguage::English;
    std::wstring enIni = nomi::serializeAppConfigIni(enCfg);
    assert(enIni.find(L"language=en\r\n") != std::wstring::npos);
    assert(nomi::parseAppConfigIni(enIni).language == nomi::AppLanguage::English);

    // Explicit Chinese round-trip
    nomi::AppConfig zhCfg;
    zhCfg.language = nomi::AppLanguage::Chinese;
    std::wstring zhIni = nomi::serializeAppConfigIni(zhCfg);
    assert(zhIni.find(L"language=zh\r\n") != std::wstring::npos);
    assert(nomi::parseAppConfigIni(zhIni).language == nomi::AppLanguage::Chinese);

    // Flexible parsing & invalid fallback
    assert(nomi::parseAppLanguage(L"EN") == nomi::AppLanguage::English);
    assert(nomi::parseAppLanguage(L"en-US") == nomi::AppLanguage::English);
    assert(nomi::parseAppLanguage(L"zh-CN") == nomi::AppLanguage::Chinese);
    assert(nomi::parseAppLanguage(L"AUTO") == nomi::AppLanguage::Auto);
    assert(nomi::parseAppLanguage(L"fr-FR") == nomi::AppLanguage::Auto);

    std::printf("[PASS] INI language round-trip and backward compatibility\n");
}

void testCatalogCompletenessAndNoCjkInEnglish() {
    for (size_t i = 0; i < static_cast<size_t>(nomi::StrId::Count); ++i) {
        const auto id = static_cast<nomi::StrId>(i);
        const std::wstring en = nomi::tr(id, nomi::ResolvedLanguage::English);
        const std::wstring zh = nomi::tr(id, nomi::ResolvedLanguage::Chinese);
        assert(!en.empty());
        assert(!zh.empty());
        // LangChinese ("简体中文") and TrayMenuLanguage ("Language / 语言") intentionally display the native Chinese name
        if (id != nomi::StrId::LangChinese && id != nomi::StrId::TrayMenuLanguage) {
            if (containsCjk(en)) {
                std::fprintf(stderr, "Unexpected CJK in English string at StrId=%zu\n", i);
                assert(false);
            }
        }
    }
    std::printf("[PASS] string catalog completeness and zero CJK in English\n");
}

void testFixedCopyAndNewStrIds() {
    // Requirement 1: Wi-Fi Duplex Chinese translation must be "Wi-Fi 双工" (never "Wi-Fi 项链")
    assert(std::wstring(nomi::tr(nomi::StrId::StatusWifiDuplex, nomi::ResolvedLanguage::Chinese)) == L"Wi-Fi 双工");
    assert(std::wstring(nomi::tr(nomi::StrId::ModeWifi, nomi::ResolvedLanguage::Chinese)) == L"Wi-Fi 双工");
    assert(std::wstring(nomi::tr(nomi::StrId::StatusWifiDuplex, nomi::ResolvedLanguage::English)) == L"Wi-Fi Duplex");
    assert(std::wstring(nomi::tr(nomi::StrId::ModeWifi, nomi::ResolvedLanguage::English)) == L"Wi-Fi Duplex");

    // Requirement 2: Formal Door Sentinel Chinese copy without informal slang
    const std::wstring doorSentinelZh = nomi::tr(nomi::StrId::TrayLabDoorSentinel, nomi::ResolvedLanguage::Chinese);
    assert(doorSentinelZh == L"气压计推门哨兵");
    assert(doorSentinelZh.find(L"社死") == std::wstring::npos);

    // Requirement 3: New diagnostics device names and watch desk alert StrIds in EN and ZH
    assert(std::wstring(nomi::tr(nomi::StrId::DiagDevicePausedNone, nomi::ResolvedLanguage::English)) ==
           L"(Paused / None)");
    assert(std::wstring(nomi::tr(nomi::StrId::DiagDevicePausedNone, nomi::ResolvedLanguage::Chinese)) ==
           L"(已暂停 / 无)");
    assert(std::wstring(nomi::tr(nomi::StrId::DiagDeviceUnknown, nomi::ResolvedLanguage::English)) ==
           L"(Unknown Device)");
    assert(std::wstring(nomi::tr(nomi::StrId::DiagDeviceUnknown, nomi::ResolvedLanguage::Chinese)) == L"(未知设备)");
    assert(std::wstring(nomi::tr(nomi::StrId::DiagDeviceSystemDefault, nomi::ResolvedLanguage::English)) ==
           L"(System Default)");
    assert(std::wstring(nomi::tr(nomi::StrId::DiagDeviceSystemDefault, nomi::ResolvedLanguage::Chinese)) ==
           L"(系统默认)");

    assert(nomi::trUtf8(nomi::StrId::WatchAlertTestOk, nomi::ResolvedLanguage::English) == "Micwatch OK");
    assert(nomi::trUtf8(nomi::StrId::WatchAlertTestOk, nomi::ResolvedLanguage::Chinese) == "Micwatch 正常");
    assert(nomi::trUtf8(nomi::StrId::WatchAlertEqCalibrated, nomi::ResolvedLanguage::English) == "EQ Calibrated");
    assert(nomi::trUtf8(nomi::StrId::WatchAlertEqCalibrated, nomi::ResolvedLanguage::Chinese) == "EQ 校准完成");
    assert(nomi::trUtf8(nomi::StrId::WatchAlertEqFailed, nomi::ResolvedLanguage::English) == "EQ Cal Failed");
    assert(nomi::trUtf8(nomi::StrId::WatchAlertEqFailed, nomi::ResolvedLanguage::Chinese) == "EQ 校准失败");
    assert(nomi::trUtf8(nomi::StrId::WatchAlertDoorPrefix, nomi::ResolvedLanguage::English) == "DOOR");
    assert(nomi::trUtf8(nomi::StrId::WatchAlertDoorPrefix, nomi::ResolvedLanguage::Chinese) == "推门");

    // Independent monitor volume label in EN and ZH
    assert(std::wstring(nomi::tr(nomi::StrId::LblMonitorVol, nomi::ResolvedLanguage::English)) == L"Monitor Vol:");
    assert(std::wstring(nomi::tr(nomi::StrId::LblMonitorVol, nomi::ResolvedLanguage::Chinese)) == L"监听音量:");

    // Autostart copy accurately reflects Windows startup behavior in EN and failure hint exists in both languages
    const std::wstring autostartEn = nomi::tr(nomi::StrId::ChkAutostart, nomi::ResolvedLanguage::English);
    const std::wstring autostartZh = nomi::tr(nomi::StrId::ChkAutostart, nomi::ResolvedLanguage::Chinese);
    assert(autostartEn == L"Start with Windows (Minimized)");
    assert(autostartEn.find(L"Windows") != std::wstring::npos);
    assert(autostartZh == L"开机自启(静默托盘)");
    const std::wstring autostartFailEn =
        nomi::tr(nomi::StrId::HintAutostartUpdateFailed, nomi::ResolvedLanguage::English);
    const std::wstring autostartFailZh =
        nomi::tr(nomi::StrId::HintAutostartUpdateFailed, nomi::ResolvedLanguage::Chinese);
    assert(!autostartFailEn.empty() && !containsCjk(autostartFailEn));
    assert(!autostartFailZh.empty() && containsCjk(autostartFailZh));

    // Destructive Wi-Fi unpair vs single-click pairing cancel must be distinct in both EN and ZH
    const std::wstring unpairZh = nomi::tr(nomi::StrId::BtnWifiUnpair, nomi::ResolvedLanguage::Chinese);
    const std::wstring confirmUnpairZh = nomi::tr(nomi::StrId::BtnWifiConfirmUnpair, nomi::ResolvedLanguage::Chinese);
    const std::wstring pairCancelZh = nomi::tr(nomi::StrId::BtnWifiPairCancel, nomi::ResolvedLanguage::Chinese);
    assert(unpairZh == L"解除配对");
    assert(confirmUnpairZh == L"确认解除");
    assert(pairCancelZh == L"取消配对");
    assert(unpairZh != pairCancelZh);
    assert(std::wstring(nomi::tr(nomi::StrId::BtnWifiUnpair, nomi::ResolvedLanguage::English)) !=
           std::wstring(nomi::tr(nomi::StrId::BtnWifiPairCancel, nomi::ResolvedLanguage::English)));

    // Transport diagnostic StrIds update dynamically when active language changes
    const nomi::ResolvedLanguage prevLang = nomi::getActiveLanguage();
    const nomi::StrId kDiagIds[] = {
        nomi::StrId::DiagUsbUnauthorized,     nomi::StrId::DiagUsbDisconnectedReconnecting,
        nomi::StrId::DiagUsbResettingChannel, nomi::StrId::DiagUsbErrorReplug,
        nomi::StrId::DiagUsbDockNotReady,     nomi::StrId::DiagUsbUnresponsive,
        nomi::StrId::DiagWifiSocketFailed,    nomi::StrId::DiagWifiBindIpInvalidPrefix,
        nomi::StrId::DiagWifiPortBindFailed,
    };
    for (nomi::StrId diagId : kDiagIds) {
        nomi::setActiveLanguage(nomi::ResolvedLanguage::English);
        const std::wstring enDiag = nomi::tr(diagId);
        assert(!enDiag.empty() && !containsCjk(enDiag));

        nomi::setActiveLanguage(nomi::ResolvedLanguage::Chinese);
        const std::wstring zhDiag = nomi::tr(diagId);
        assert(!zhDiag.empty() && containsCjk(zhDiag));
        assert(enDiag != zhDiag);
    }
    nomi::setActiveLanguage(prevLang);

    std::printf("[PASS] fixed translations, formal Door Sentinel copy, and new EN/ZH StrIds\n");
}

void testDualLanguageFormatters() {
    // Connect / Disconnect toggle & paused strings (EN vs ZH)
    assert(std::wstring(nomi::tr(nomi::StrId::BtnConnect, nomi::ResolvedLanguage::English)) == L"Connect");
    assert(std::wstring(nomi::tr(nomi::StrId::BtnDisconnect, nomi::ResolvedLanguage::English)) == L"Disconnect");
    assert(std::wstring(nomi::tr(nomi::StrId::BtnConnect, nomi::ResolvedLanguage::Chinese)) == L"连接");
    assert(std::wstring(nomi::tr(nomi::StrId::BtnDisconnect, nomi::ResolvedLanguage::Chinese)) == L"断开");
    assert(std::wstring(nomi::tr(nomi::StrId::TrayMenuConnect, nomi::ResolvedLanguage::English)) == L"Connect");
    assert(std::wstring(nomi::tr(nomi::StrId::TrayMenuDisconnect, nomi::ResolvedLanguage::English)) == L"Disconnect");
    assert(std::wstring(nomi::tr(nomi::StrId::TrayMenuConnect, nomi::ResolvedLanguage::Chinese)) == L"连接手表");
    assert(std::wstring(nomi::tr(nomi::StrId::TrayMenuDisconnect, nomi::ResolvedLanguage::Chinese)) == L"断开连接");

    nomi::EngineStatus pausedSt;
    pausedSt.paused = true;
    assert(nomi::formatTrayTooltip(pausedSt, 127, nomi::ResolvedLanguage::English) == L"Micwatch · Paused");
    assert(nomi::formatTrayTooltip(pausedSt, 127, nomi::ResolvedLanguage::Chinese) == L"Micwatch · 已暂停");

    nomi::StatusCopyInput pausedIn;
    pausedIn.paused = true;
    nomi::EngineStatus enPausedSt;
    nomi::populatePlainStatusCopy(pausedIn, enPausedSt, nomi::ResolvedLanguage::English);
    assert(enPausedSt.transport == L"Paused");
    assert(!containsCjk(enPausedSt.transport) && !containsCjk(enPausedSt.detail));

    nomi::EngineStatus zhPausedSt;
    nomi::populatePlainStatusCopy(pausedIn, zhPausedSt, nomi::ResolvedLanguage::Chinese);
    assert(zhPausedSt.transport == L"已暂停");
    assert(containsCjk(zhPausedSt.detail));

    // formatTrayTooltip EN vs ZH
    nomi::EngineStatus st;
    st.connected = false;
    assert(nomi::formatTrayTooltip(st, 127, nomi::ResolvedLanguage::English) == L"Micwatch · Disconnected");
    assert(nomi::formatTrayTooltip(st, 127, nomi::ResolvedLanguage::Chinese) == L"Micwatch · 未连接");

    st.connected = true;
    st.transport = L"USB Wired";
    st.muted = true;
    st.battery = 12;
    const std::wstring enTip = nomi::formatTrayTooltip(st, 127, nomi::ResolvedLanguage::English);
    assert(!containsCjk(enTip));
    assert(enTip.find(L"[Muted]") != std::wstring::npos);
    assert(enTip.find(L"Low Battery 12%") != std::wstring::npos);

    st.transport = L"USB 有线";
    const std::wstring zhTip = nomi::formatTrayTooltip(st, 127, nomi::ResolvedLanguage::Chinese);
    assert(zhTip.find(L"[已静音]") != std::wstring::npos);
    assert(zhTip.find(L"低电量 12%") != std::wstring::npos);

    // populatePlainStatusCopy EN vs ZH
    nomi::StatusCopyInput in;
    in.usbConnected = true;
    nomi::EngineStatus enStatus;
    nomi::populatePlainStatusCopy(in, enStatus, nomi::ResolvedLanguage::English);
    assert(enStatus.transport == L"USB Wired");
    assert(enStatus.detail == L"Watch connected");
    assert(!containsCjk(enStatus.transport) && !containsCjk(enStatus.detail));

    nomi::EngineStatus zhStatus;
    nomi::populatePlainStatusCopy(in, zhStatus, nomi::ResolvedLanguage::Chinese);
    assert(zhStatus.transport == L"USB 有线");
    assert(zhStatus.detail == L"已连接手表");

    // Watch app missing / installing dual-language status copy
    for (nomi::ModePref m : {nomi::ModePref::Usb, nomi::ModePref::Auto}) {
        nomi::StatusCopyInput appIn;
        appIn.mode = m;
        appIn.adbReachable = true;
        appIn.hasUsbDevice = true;
        appIn.firstUsbSerial = L"WATCH01";
        appIn.watchAppMissing = true;
        nomi::EngineStatus enMissingSt;
        nomi::populatePlainStatusCopy(appIn, enMissingSt, nomi::ResolvedLanguage::English);
        assert(!containsCjk(enMissingSt.detail));
        assert(enMissingSt.detail.find(L"watch app not installed") != std::wstring::npos);

        appIn.watchAppInstalling = true;
        nomi::EngineStatus enInstallSt;
        nomi::populatePlainStatusCopy(appIn, enInstallSt, nomi::ResolvedLanguage::English);
        assert(!containsCjk(enInstallSt.detail));
        assert(enInstallSt.detail.find(L"Installing app on USB watch") != std::wstring::npos);
    }

    // Noise suppression strength & gate threshold localized labels
    assert(std::wstring(nomi::tr(nomi::StrId::LblNoiseStrength, nomi::ResolvedLanguage::English)) == L"Strength:");
    assert(std::wstring(nomi::tr(nomi::StrId::LblNoiseStrength, nomi::ResolvedLanguage::Chinese)) == L"降噪强度:");
    assert(std::wstring(nomi::tr(nomi::StrId::LblGateThreshold, nomi::ResolvedLanguage::English)) == L"Threshold:");
    assert(std::wstring(nomi::tr(nomi::StrId::LblGateThreshold, nomi::ResolvedLanguage::Chinese)) == L"门限阈值:");
    assert(std::wstring(nomi::noiseLevelLabel(nomi::NoiseSuppressionMode::Rnnoise, nomi::ResolvedLanguage::English)) ==
           L"Strength:");
    assert(std::wstring(nomi::noiseLevelLabel(nomi::NoiseSuppressionMode::LegacyGate,
                                              nomi::ResolvedLanguage::Chinese)) == L"门限阈值:");

    // loopDeviceLabel, outputPausedPlaceholder, formatWifiPairStatusLabel, WifiKeyConfirmState, resolveStatusFooter
    assert(std::wstring(nomi::loopDeviceLabel(true, nomi::ResolvedLanguage::English)) == L"PC Loopback:");
    assert(std::wstring(nomi::loopDeviceLabel(false, nomi::ResolvedLanguage::English)) == L"Monitor Out:");
    assert(std::wstring(nomi::loopDeviceLabel(true, nomi::ResolvedLanguage::Chinese)) == L"电脑内录源:");
    assert(!containsCjk(nomi::outputPausedPlaceholder(nomi::ResolvedLanguage::English)));
    assert(nomi::formatWifiPairStatusLabel(false, L"", L"", false, nomi::ResolvedLanguage::English) == L"Unpaired");
    assert(nomi::formatWifiPairStatusLabel(true, L"ABCDEF123456", L"", false, nomi::ResolvedLanguage::English) ==
           L"Paired (ABCDEF12)");

    nomi::WifiKeyConfirmState confirm;
    assert(confirm.buttonLabel(nomi::WifiKeyConfirmAction::RotateKey, 1000, nomi::ResolvedLanguage::English) ==
           L"Rotate Key");
    assert(confirm.buttonLabel(nomi::WifiKeyConfirmAction::Unpair, 1000, nomi::ResolvedLanguage::English) == L"Unpair");

    nomi::EngineStatus readySt;
    readySt.vbcableFound = true;
    const auto enFooter = nomi::resolveStatusFooter(readySt, L"", false, nomi::ResolvedLanguage::English);
    const auto zhFooter = nomi::resolveStatusFooter(readySt, L"", false, nomi::ResolvedLanguage::Chinese);
    assert(enFooter.text == L"Virtual microphone ready");
    assert(zhFooter.text == L"虚拟麦克风已就绪");

    assert(nomi::formatTrayMuteMenuLabel(false, L"Ctrl+Shift+M", nomi::ResolvedLanguage::English) ==
           L"Mute Mic\tCtrl+Shift+M");
    assert(nomi::formatTrayMuteMenuLabel(true, L"Ctrl+Win+M", nomi::ResolvedLanguage::Chinese) ==
           L"取消静音\tCtrl+Win+M");

    // USB device picker localized labels
    assert(std::wstring(nomi::tr(nomi::StrId::LblUsbDevice, nomi::ResolvedLanguage::English)) == L"USB Watch:");
    assert(std::wstring(nomi::tr(nomi::StrId::LblUsbDevice, nomi::ResolvedLanguage::Chinese)) == L"USB 手表设备:");
    assert(std::wstring(nomi::tr(nomi::StrId::ComboUsbAuto, nomi::ResolvedLanguage::English)) ==
           L"Auto (Wear OS Watch)");
    assert(std::wstring(nomi::tr(nomi::StrId::ComboUsbAuto, nomi::ResolvedLanguage::Chinese)) ==
           L"自动 (Wear OS 手表)");
    assert(!containsCjk(nomi::tr(nomi::StrId::ComboUsbSavedOfflinePrefix, nomi::ResolvedLanguage::English)));
    assert(std::wstring(nomi::tr(nomi::StrId::UsbDeviceWatchTag, nomi::ResolvedLanguage::English)) == L"Watch");
    assert(std::wstring(nomi::tr(nomi::StrId::UsbDeviceWatchTag, nomi::ResolvedLanguage::Chinese)) == L"手表");

    // Hotkey dirty hint & VB-Cable repair feedback strings (EN vs ZH)
    const nomi::StrId feedbackIds[] = {
        nomi::StrId::BannerVbRepairBtnRepairing,  nomi::StrId::HintHotkeyPendingApply,
        nomi::StrId::HotkeyInlineConflictPrefix,  nomi::StrId::HotkeyInlineConflictSuffix,
        nomi::StrId::HotkeyInlineRegFailedPrefix, nomi::StrId::HotkeyInlineRegFailedSuffix,
        nomi::StrId::HintVbRepairRepairedPrefix,  nomi::StrId::HintVbRepairRepairedSuffix,
        nomi::StrId::HintVbRepairAlreadyHealthy,  nomi::StrId::HintVbRepairFailedPrefix,
        nomi::StrId::HintVbRepairErrAccessDenied, nomi::StrId::HintVbRepairErrDeviceMissing,
        nomi::StrId::HintVbRepairErrDeviceBusy,   nomi::StrId::HintVbRepairErrGeneric,
    };
    for (nomi::StrId id : feedbackIds) {
        const std::wstring enStr = nomi::tr(id, nomi::ResolvedLanguage::English);
        const std::wstring zhStr = nomi::tr(id, nomi::ResolvedLanguage::Chinese);
        assert(!enStr.empty() && !containsCjk(enStr));
        assert(!zhStr.empty() && containsCjk(zhStr));
    }
    // Developer telemetry upload status messages must be CJK-free in English and localized in Chinese
    for (nomi::StrId id :
         {nomi::StrId::TrayTelemetryUpdatedBody, nomi::StrId::TrayTelemetryCreatedBody,
          nomi::StrId::TrayTelemetryCliMissingBody, nomi::StrId::TrayTelemetryUnauthenticatedBody,
          nomi::StrId::TrayTelemetryMissingWorkspaceBody, nomi::StrId::TrayTelemetryInvalidWorkspaceBody,
          nomi::StrId::TrayTelemetryInvalidContextBody, nomi::StrId::TrayTelemetryUploadFailedBody}) {
        const std::wstring enMsg = nomi::tr(id, nomi::ResolvedLanguage::English);
        const std::wstring zhMsg = nomi::tr(id, nomi::ResolvedLanguage::Chinese);
        assert(!enMsg.empty() && !containsCjk(enMsg));
        assert(!zhMsg.empty() && containsCjk(zhMsg));
    }
    assert(std::wstring(nomi::tr(nomi::StrId::TrayTelemetryMissingWorkspaceBody, nomi::ResolvedLanguage::English))
               .find(L"telemetry_workspace_id") != std::wstring::npos);
    assert(std::wstring(nomi::tr(nomi::StrId::TrayTelemetryInvalidWorkspaceBody, nomi::ResolvedLanguage::English))
               .find(L"telemetry_workspace_id") != std::wstring::npos);
    assert(std::wstring(nomi::tr(nomi::StrId::TrayTelemetryInvalidContextBody, nomi::ResolvedLanguage::English))
               .find(L"telemetry_context_id") != std::wstring::npos);

    // Bluetooth pairing banner and unpaired status copy in EN and ZH
    for (nomi::StrId id :
         {nomi::StrId::DetailBtNoDevices, nomi::StrId::BannerBtPairingTitle, nomi::StrId::BannerBtPairingMissing,
          nomi::StrId::BannerBtPairingDesc, nomi::StrId::BannerBtSettingsBtn}) {
        const std::wstring enStr = nomi::tr(id, nomi::ResolvedLanguage::English);
        const std::wstring zhStr = nomi::tr(id, nomi::ResolvedLanguage::Chinese);
        assert(!enStr.empty() && !containsCjk(enStr));
        assert(!zhStr.empty() && containsCjk(zhStr));
    }
    {
        nomi::StatusCopyInput btIn;
        btIn.mode = nomi::ModePref::Bluetooth;
        btIn.hasPairedBtDevice = false;
        nomi::EngineStatus enBtSt;
        nomi::populatePlainStatusCopy(btIn, enBtSt, nomi::ResolvedLanguage::English);
        assert(!containsCjk(enBtSt.detail));
        assert(enBtSt.detail == nomi::tr(nomi::StrId::DetailBtNoDevices, nomi::ResolvedLanguage::English));
        assert(enBtSt.diagnosticDetail == L"bt-list-empty");

        nomi::EngineStatus zhBtSt;
        nomi::populatePlainStatusCopy(btIn, zhBtSt, nomi::ResolvedLanguage::Chinese);
        assert(containsCjk(zhBtSt.detail));
        assert(zhBtSt.detail == nomi::tr(nomi::StrId::DetailBtNoDevices, nomi::ResolvedLanguage::Chinese));
        assert(zhBtSt.diagnosticDetail == L"bt-list-empty");
    }

    // Virtual mic route mismatch warning & dismissible default-mic hint strings in EN and ZH
    for (nomi::StrId id :
         {nomi::StrId::BannerVbNotRouted, nomi::StrId::BannerVbNotRoutedDesc, nomi::StrId::BannerVbUseCableBtn,
          nomi::StrId::BannerDismissDefaultMicBtn, nomi::StrId::FooterOutputNotVbCable}) {
        const std::wstring enStr = nomi::tr(id, nomi::ResolvedLanguage::English);
        const std::wstring zhStr = nomi::tr(id, nomi::ResolvedLanguage::Chinese);
        assert(!enStr.empty() && !containsCjk(enStr));
        assert(!zhStr.empty() && containsCjk(zhStr));
    }
    {
        nomi::EngineStatus misroutedSt;
        misroutedSt.vbcableFound = true;
        misroutedSt.outputIsVbCable = false;
        misroutedSt.vbCableHealth.probed = true;
        misroutedSt.vbCableHealth.status = nomi::VbCableHealthStatus::Healthy;
        const auto enWarn = nomi::resolveStatusFooter(misroutedSt, L"", false, nomi::ResolvedLanguage::English);
        const auto zhWarn = nomi::resolveStatusFooter(misroutedSt, L"", false, nomi::ResolvedLanguage::Chinese);
        assert(enWarn.tone == nomi::StatusFooterTone::Warning);
        assert(zhWarn.tone == nomi::StatusFooterTone::Warning);
        assert(!containsCjk(enWarn.text) && enWarn.text.find(L"CABLE Input") != std::wstring::npos);
        assert(containsCjk(zhWarn.text) && zhWarn.text.find(L"CABLE Input") != std::wstring::npos);
        assert(enWarn.text != nomi::tr(nomi::StrId::FooterVirtualMicReady, nomi::ResolvedLanguage::English));
        assert(zhWarn.text != nomi::tr(nomi::StrId::FooterVirtualMicReady, nomi::ResolvedLanguage::Chinese));
    }

    // Auto mode scope, Wi-Fi Duplex local monitor pause, and monitor open failure copy (EN vs ZH)
    assert(std::wstring(nomi::tr(nomi::StrId::ModeAuto, nomi::ResolvedLanguage::English)) == L"Auto (USB/Wi-Fi)");
    assert(std::wstring(nomi::tr(nomi::StrId::ModeAuto, nomi::ResolvedLanguage::Chinese)) == L"自动 (USB/Wi-Fi)");
    for (nomi::StrId id :
         {nomi::StrId::DetailAutoListening, nomi::StrId::StatusWifiDuplexMonitorPaused,
          nomi::StrId::StatusWifiDuplexWatchSpeakerPaused, nomi::StrId::FooterMonitorPausesWatchSpeaker,
          nomi::StrId::FooterWatchSpeakerPaused, nomi::StrId::ErrWasapiMonitorOpenFail}) {
        const std::wstring enStr = nomi::tr(id, nomi::ResolvedLanguage::English);
        const std::wstring zhStr = nomi::tr(id, nomi::ResolvedLanguage::Chinese);
        assert(!enStr.empty() && !containsCjk(enStr));
        assert(!zhStr.empty() && containsCjk(zhStr));
    }
    assert(
        std::wstring(nomi::tr(nomi::StrId::DetailAutoListening, nomi::ResolvedLanguage::English)).find(L"Bluetooth") !=
        std::wstring::npos);
    assert(
        std::wstring(nomi::tr(nomi::StrId::DetailAutoListening, nomi::ResolvedLanguage::Chinese)).find(L"蓝牙纯麦") !=
        std::wstring::npos);
    {
        nomi::StatusCopyInput monIn;
        monIn.wifiConnected = true;
        monIn.wifiDuplexActive = true;
        monIn.localMonitorActive = true;
        monIn.localMonitorPlaying = true;
        nomi::EngineStatus enMonSt;
        nomi::populatePlainStatusCopy(monIn, enMonSt, nomi::ResolvedLanguage::English);
        assert(!containsCjk(enMonSt.detail));
        assert(enMonSt.detail == nomi::tr(nomi::StrId::StatusWifiDuplexMonitorPaused, nomi::ResolvedLanguage::English));

        nomi::EngineStatus zhMonSt;
        nomi::populatePlainStatusCopy(monIn, zhMonSt, nomi::ResolvedLanguage::Chinese);
        assert(containsCjk(zhMonSt.detail));
        assert(zhMonSt.detail == nomi::tr(nomi::StrId::StatusWifiDuplexMonitorPaused, nomi::ResolvedLanguage::Chinese));

        monIn.localMonitorPlaying = false;
        monIn.localMonitorSuppressed = true;
        nomi::EngineStatus enSupSt;
        nomi::populatePlainStatusCopy(monIn, enSupSt, nomi::ResolvedLanguage::English);
        assert(!containsCjk(enSupSt.detail));
        assert(enSupSt.detail ==
               nomi::tr(nomi::StrId::StatusWifiDuplexWatchSpeakerPaused, nomi::ResolvedLanguage::English));

        nomi::EngineStatus zhSupSt;
        nomi::populatePlainStatusCopy(monIn, zhSupSt, nomi::ResolvedLanguage::Chinese);
        assert(containsCjk(zhSupSt.detail));
        assert(zhSupSt.detail ==
               nomi::tr(nomi::StrId::StatusWifiDuplexWatchSpeakerPaused, nomi::ResolvedLanguage::Chinese));
    }

    // Shared dual-view state derivation & collapse monitor notification strings (EN vs ZH)
    for (nomi::StrId id : {nomi::StrId::TrayTipEchoBlockedSuffix, nomi::StrId::TrayMonitorAutoOffTitle,
                           nomi::StrId::TrayMonitorAutoOffBody, nomi::StrId::TrayMenuPauseSearch,
                           nomi::StrId::BtnPauseSearch, nomi::StrId::TrayLabRoomEqSuffixBusy,
                           nomi::StrId::TrayLabRoomEqSuffixUsbRequired, nomi::StrId::TrayLabRoomEqSuffixWatchMuted}) {
        const std::wstring enStr = nomi::tr(id, nomi::ResolvedLanguage::English);
        const std::wstring zhStr = nomi::tr(id, nomi::ResolvedLanguage::Chinese);
        assert(!enStr.empty() && !containsCjk(enStr));
        assert(!zhStr.empty() && containsCjk(zhStr));
    }
    assert(std::wstring(nomi::tr(nomi::mainWindowConnectButtonStrId(false, false), nomi::ResolvedLanguage::English)) ==
           L"Pause");
    assert(std::wstring(nomi::tr(nomi::mainWindowConnectButtonStrId(false, false), nomi::ResolvedLanguage::Chinese)) ==
           L"暂停搜索");
    assert(std::wstring(nomi::tr(nomi::trayConnectMenuStrId(false, false), nomi::ResolvedLanguage::English)) ==
           L"Pause Search");
    assert(std::wstring(nomi::tr(nomi::trayConnectMenuStrId(false, false), nomi::ResolvedLanguage::Chinese)) ==
           L"暂停搜索");

    std::printf("[PASS] dual-language English and Chinese formatters\n");
}

void testPortableUtf8RoundTrip() {
    // Empty strings
    assert(nomi::utf8ToWide("").empty());
    assert(nomi::wideToUtf8(L"").empty());

    // ASCII
    const std::string asciiUtf8 = "Micwatch 123";
    const std::wstring asciiWide = L"Micwatch 123";
    assert(nomi::utf8ToWide(asciiUtf8) == asciiWide);
    assert(nomi::wideToUtf8(asciiWide) == asciiUtf8);

    // 2-byte UTF-8
    const std::string twoByteUtf8 = "caf\xC3\xA9 \xC2\xB7 ok";
    const std::wstring twoByteWide = L"caf\u00E9 \u00B7 ok";
    assert(nomi::utf8ToWide(twoByteUtf8) == twoByteWide);
    assert(nomi::wideToUtf8(twoByteWide) == twoByteUtf8);

    // 3-byte CJK
    const std::string cjkUtf8 = "Wi-Fi \xE5\x8F\x8C\xE5\xB7\xA5 \xE6\x89\x8B\xE8\xA1\xA8";
    const std::wstring cjkWide = L"Wi-Fi 双工 手表";
    assert(nomi::utf8ToWide(cjkUtf8) == cjkWide);
    assert(nomi::wideToUtf8(cjkWide) == cjkUtf8);

    // 4-byte supplementary plane codepoints (including U+10FFFF upper bound)
    const std::string fourByteUtf8 = "Mic \xF0\x9F\x8E\xA4 OK";
    const std::wstring fourByteWide = L"Mic \U0001F3A4 OK";
    assert(nomi::utf8ToWide(fourByteUtf8) == fourByteWide);
    assert(nomi::wideToUtf8(fourByteWide) == fourByteUtf8);

    const std::string maxCpUtf8 = "\xF4\x8F\xBF\xBF";
    const std::wstring maxCpWide = L"\U0010FFFF";
    assert(nomi::utf8ToWide(maxCpUtf8) == maxCpWide);
    assert(nomi::wideToUtf8(maxCpWide) == maxCpUtf8);

#ifndef _WIN32
    // Invalid UTF-8 bytes fall back to '?' without skipping trailing valid ASCII
    assert(nomi::utf8ToWide(std::string("A\x80", 2) + "B") == L"A?B");
    assert(nomi::utf8ToWide("A\xE4\xB8") == L"A??");
    assert(nomi::utf8ToWide("\xFF") == L"?");
    assert(nomi::utf8ToWide("\xC0\x80") == L"??");
    assert(nomi::utf8ToWide("\xE0\x80\x80") == L"???");
    assert(nomi::utf8ToWide("\xED\xA0\x80") == L"???");
    assert(nomi::utf8ToWide("\xF0\x80\x80\x80") == L"????");
    assert(nomi::wideToUtf8(std::wstring(1, static_cast<wchar_t>(0xD800))) == "?");
    assert(nomi::utf8ToWide("\xF4\x90\x80\x80") == L"????");
#endif

    std::printf("[PASS] portable UTF-8 round-trip and invalid-byte fallback\n");
}

} // namespace

int main() {
    testLocaleResolution();
    testIniLanguagePersistence();
    testCatalogCompletenessAndNoCjkInEnglish();
    testFixedCopyAndNewStrIds();
    testDualLanguageFormatters();
    testPortableUtf8RoundTrip();
    std::printf("ALL I18N TESTS PASSED\n");
    return 0;
}
