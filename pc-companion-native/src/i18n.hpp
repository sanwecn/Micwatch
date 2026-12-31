#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace nomi {

enum class AppLanguage : int { Auto = 0, English = 1, Chinese = 2 };

enum class ResolvedLanguage : int { English = 0, Chinese = 1 };

inline constexpr bool isChineseLangId(uint16_t langId) {
    // Windows PRIMARYLANGID(langId) == LANG_CHINESE (0x04)
    return (langId & 0x03FFu) == 0x0004u;
}

inline uint16_t getSystemUiLanguageId() {
#ifdef _WIN32
    return static_cast<uint16_t>(GetUserDefaultUILanguage());
#else
    return 0x0409u; // Default en-US on non-Windows host tests
#endif
}

inline ResolvedLanguage resolveAppLanguage(AppLanguage pref, uint16_t systemLangId = getSystemUiLanguageId()) {
    switch (pref) {
    case AppLanguage::English:
        return ResolvedLanguage::English;
    case AppLanguage::Chinese:
        return ResolvedLanguage::Chinese;
    case AppLanguage::Auto:
    default:
        return isChineseLangId(systemLangId) ? ResolvedLanguage::Chinese : ResolvedLanguage::English;
    }
}

namespace detail {

inline std::atomic<int>& activeLanguageStorage() {
    static std::atomic<int> lang{static_cast<int>(resolveAppLanguage(AppLanguage::Auto))};
    return lang;
}

} // namespace detail

inline ResolvedLanguage getActiveLanguage() {
    int val = detail::activeLanguageStorage().load(std::memory_order_acquire);
    return (val == static_cast<int>(ResolvedLanguage::Chinese)) ? ResolvedLanguage::Chinese : ResolvedLanguage::English;
}

inline void setActiveLanguage(ResolvedLanguage lang) {
    detail::activeLanguageStorage().store(static_cast<int>(lang), std::memory_order_release);
}

inline ResolvedLanguage setAppLanguagePref(AppLanguage pref, uint16_t systemLangId = getSystemUiLanguageId()) {
    ResolvedLanguage resolved = resolveAppLanguage(pref, systemLangId);
    setActiveLanguage(resolved);
    return resolved;
}

enum class StrId : size_t {
    // Language selector
    LblLanguage = 0,
    LangAuto,
    LangEnglish,
    LangChinese,
    TrayMenuLanguage,

    // Status & transport labels
    StatusDisconnected,
    StatusPaused,
    StatusWaitingForWatch,
    DetailPaused,
    StatusWatchConnected,
    StatusUsbWired,
    StatusWifiDuplex,
    StatusWifiMicOnly,
    StatusBluetoothMic,
    StatusWifiDuplexConnected,
    StatusWifiMicConnected,
    StatusWifiUnpaired,
    StatusWaitingPairing,
    StatusMutedBadge,

    // Setup logic / disconnected detail
    OutputPausedPlaceholder,
    DetailUsbDockNoAdb,
    DetailNoAdbPlatformTools,
    DetailStartingAdbService,
    DetailUsbIdentifiedPrefix,
    DetailUsbIdentifiedWaitingSuffix,
    DetailUsbIdentifiedAutoSuffix,
    DetailUsbWatchInstallingPrefix,
    DetailUsbWatchInstallingSuffix,
    DetailUsbIdentifiedWatchMissingSuffix,
    DetailUsbIdentifiedWatchMissingAutoSuffix,
    DetailWaitingUsbDock,
    DetailSearchingWifi,
    DetailSearchingWifiMicOnly,
    DetailWaitingBtSpp,
    DetailBtNoPairedWatch,
    DetailUsbDockNoAdbWifiHint,
    DetailAutoListening,
    DetailPreparingUsbBridge,
    DetailUsbWatchDetectedWaiting,
    DetailUsbWatchInstalling,
    DetailUsbWatchDetectedMissing,
    DetailUsbWatchDetectedMissingAuto,
    DetailWifiUnpairedHint,
    DetailDirectWatchPrefix,
    DetailDirectWatchMicOnlyPrefix,
    DetailDynamicPortPrefix,
    DetailWaitingBtWatch,
    DetailUsbWatchDetectedAuto,
    DetailWaitingPairingCodePrefix,

    // USB & Wi-Fi transport diagnostics
    DiagUsbUnauthorized,
    DiagUsbDisconnectedReconnecting,
    DiagUsbResettingChannel,
    DiagUsbErrorReplug,
    DiagUsbDockNotReady,
    DiagUsbUnresponsive,
    DiagWifiSocketFailed,
    DiagWifiBindIpInvalidPrefix,
    DiagWifiPortBindFailed,

    // Tray tooltip & balloons
    TrayTipDisconnected,
    TrayTipPaused,
    TrayTipConnectedFallback,
    TrayTipMutedSuffix,
    TrayTipLowBatteryFmt,
    TrayTipBatteryFmt,
    TrayTipBatteryUnknown,
    TrayNoticeMinimizedTitle,
    TrayNoticeMinimizedBody,
    TrayLowBatteryTitle,
    TrayLowBatteryBodyFmt,
    TrayDisconnectTitle,
    TrayDisconnectBodyDefault,
    TrayDisconnectBodyTransportSuffix,
    TrayMenuOpen,
    TrayMenuConnect,
    TrayMenuDisconnect,
    TrayMenuMute,
    TrayMenuUnmute,
    TrayMenuExportDiag,
    TrayMenuPushTelemetry,
    TrayTelemetryUploadedTitle,
    TrayTelemetryHintTitle,
    TrayTelemetryUpdatedBody,
    TrayTelemetryCreatedBody,
    TrayTelemetryCliMissingBody,
    TrayTelemetryUnauthenticatedBody,
    TrayTelemetryMissingWorkspaceBody,
    TrayTelemetryUploadFailedBody,
    TrayMenuExit,

    // Diagnostics export
    DiagReportTitle,
    DiagCopiedAndSavedPrefix,
    DiagCopiedOnly,
    DiagSavedOnlyPrefix,
    DiagExportFailed,
    DiagDevicePausedNone,
    DiagDeviceUnknown,
    DiagDeviceSystemDefault,

    // Header & meters
    MeterWatchMic,
    MeterSpeakerOut,

    // Setup banner
    BannerTitle,
    BannerPendingCountFmt,
    BannerExpand,
    BannerCollapse,
    BannerRecheck,
    BannerVbCableTitle,
    BannerVbCableMissing,
    BannerVbCableRequired,
    BannerVbCableDesc,
    BannerVbCableBtn,
    BannerVbVirtualMicTitle,
    BannerVbInputDisabled,
    BannerVbInputDisabledDesc,
    BannerVbInputMuted,
    BannerVbInputMutedDesc,
    BannerVbOutputDisabled,
    BannerVbOutputDisabledDesc,
    BannerVbOutputMuted,
    BannerVbOutputMutedDesc,
    BannerVbNotDefaultMic,
    BannerVbNotDefaultMicDesc,
    BannerVbRepairBtn,
    BannerVbRepairBtnRepairing,
    BannerSoundSettingsBtn,
    BannerAdbTitle,
    BannerAdbMissing,
    BannerAdbUsbOnly,
    BannerAdbDescDock,
    BannerAdbDescNoDock,
    BannerAdbBtn,
    BannerWifiBtn,
    BannerWatchAppTitle,
    BannerWatchAppMissing,
    BannerWatchAppInstalling,
    BannerWatchAppUsbOneClick,
    BannerWatchAppDesc,
    BannerWatchAppDescInstalling,
    BannerWatchAppBtn,
    BannerWatchAppBtnInstalling,
    BannerWatchAppBtnRetry,
    BannerBtPairingTitle,
    BannerBtPairingMissing,
    BannerBtPairingDesc,
    BannerBtSettingsBtn,
    FileDialogApkTitle,
    FileDialogApkFilterLabel,
    FileDialogAllFilesFilterLabel,

    // Mode section
    ModeSectionTitle,
    ModeAuto,
    ModeUsb,
    ModeWifi,
    ModeWifiMic,
    ModeBt,

    // USB section
    LblUsbDevice,
    ComboUsbAuto,
    ComboUsbSavedOfflinePrefix,
    UsbDeviceWatchTag,

    // Bluetooth section
    LblBtDevice,
    BtDeviceFallbackName,
    BtNoPairedDevices,

    // Wi-Fi section
    LblWifiIp,
    CueWifiIp,
    LblWifiPort,
    BtnWifiApply,
    LblWifiBind,
    ComboWifiBindAuto,
    ComboWifiBindSavedPrefix,
    LblWifiPair,
    WifiPairUnpaired,
    WifiPairCodePrefix,
    WifiPairPairedPending,
    WifiPairPairedIdPrefix,
    WifiPairPairedPendingSuffix,
    WifiPairPairedEncrypted,
    BtnWifiRotateKey,
    BtnWifiConfirmRotate,
    BtnWifiUnpair,
    BtnWifiConfirmUnpair,
    BtnWifiMismatchUsb,
    CueWifiPairCode,
    BtnWifiPairRefresh,
    BtnWifiPairConfirm,
    WifiMismatchBannerText,

    // Audio section
    AudioSectionTitle,
    LblOutputDevice,
    LblLoopbackSource,
    LblMonitorOutput,
    LblBufferPreset,
    BufferPresetLow,
    BufferPresetBalanced,
    BufferPresetStable,
    LblNoiseSuppression,
    NoiseSuppOff,
    NoiseSuppRnnoise,
    NoiseSuppLegacyGate,
    LblMicGain,
    LblSpeakerVol,
    ChkEchoInterlock,
    ChkAutostart,
    ChkLocalMonitor,
    ChkPresenceWake,
    ChkTelemetry,
    LblMuteHotkey,
    CueMuteHotkey,
    BtnMuteHotkeyApply,
    BtnMuteHotkeyClear,

    // Bottom action buttons
    BtnConnect,
    BtnDisconnect,
    BtnMuteMic,
    BtnUnmuteMic,
    BtnRefreshDevices,
    BtnExportDiag,
    BtnHideToTray,

    // Validation & action hints
    HintInvalidIpv4,
    HintInvalidPort,
    HintPairCodeGenFailed,
    HintEnter6Digits,
    HintPairDeriveFailed,
    HintWifiAppliedPrefix,
    HintWifiAppliedPortPrefix,
    HintWifiAppliedSimple,
    HintConfirmRotateUsb,
    HintConfirmRotateNoUsb,
    HintRotatedUsbSynced,
    HintRotatedNeedSync,
    HintConfirmUnpairUsb,
    HintConfirmUnpairNoUsb,
    HintUnpairedCleared,
    HintSwitchedToAutoSync,
    HintHotkeyDisabled,
    HintHotkeyNeedModifier,
    HintHotkeyEnabledPrefix,
    HintHotkeyConflictPrefix,
    HintHotkeyConflictSuffix,
    HintHotkeyRegFailedSuffix,
    HintHotkeyPendingApply,
    HintVbRepairRepairedPrefix,
    HintVbRepairRepairedSuffix,
    HintVbRepairAlreadyHealthy,
    HintVbRepairFailedPrefix,

    // Plain diagnostic errors & status footer
    ErrWasapiOpenFail,
    ErrWasapiRenderErr,
    ErrWasapiLoopbackOpenFail,
    ErrWasapiLoopbackErr,
    ErrUdpBindFail,
    ErrUdpSocketFail,
    ErrUdpBindIpInvalid,
    ErrGenericAudioOrNet,
    ErrWatchApkMissing,
    ErrWatchApkNoAdb,
    ErrWatchApkNoDevice,
    ErrWatchApkDisconnected,
    ErrWatchApkInstallFail,
    ErrWatchApkGrantFail,
    ErrWatchApkStartFail,
    ErrWatchApkVerifyFail,
    FooterWifiInitFailed,
    FooterMonitorSuppressed,
    FooterOutputPaused,
    FooterNoVbCablePhysical,
    FooterVbMissingDriver,
    FooterVbInputDisabled,
    FooterVbInputMutedOrLow,
    FooterVbOutputDisabledOrMissing,
    FooterVbOutputMutedOrLow,
    FooterVbNotDefaultMic,
    FooterVirtualMicReady,

    // Watch Lab (Hardware sensors, Acoustic EQ, Desk Alerts)
    TrayMenuLab,
    TrayLabDoorSentinel,
    TrayLabDoorActionNotify,
    TrayLabDoorActionMedia,
    TrayLabDoorActionBossKey,
    TrayLabDoorSensLow,
    TrayLabDoorSensMed,
    TrayLabDoorSensHigh,
    TrayLabDoorDryRun,
    TrayLabRoomEqEnabled,
    TrayLabRoomEqCalibrate,
    TrayLabTestDeskAlert,
    BalloonDoorTitle,
    BalloonDoorBodyFmt,
    BalloonDoorDryRunTitle,
    BalloonDoorDryRunBodyFmt,
    BalloonRoomEqTitle,
    BalloonRoomEqOk,
    BalloonRoomEqStart,
    BtnRoomEqCalibrate,
    BtnRoomEqCancel,
    BtnRoomEqResetFlat,
    RoomEqBandLow,
    RoomEqBandLowMid,
    RoomEqBandPresence,
    RoomEqBandAir,
    RoomEqStatusIdleFlat,
    RoomEqStatusActive,
    RoomEqStatusCalibrating,
    RoomEqStatusCalibratingDetail,
    RoomEqStatusCalibrated,
    RoomEqStatusResetFlat,
    RoomEqHintUsbRequired,
    RoomEqErrWatchMuted,
    RoomEqErrWatchSpeakerMuted,
    RoomEqErrTimeout,
    RoomEqErrLowSnr,
    RoomEqErrCanceled,
    RoomEqErrSendFailed,
    RoomEqErrAlreadyRunning,
    WatchAlertTestOk,
    WatchAlertEqCalibrated,
    WatchAlertEqFailed,
    WatchAlertDoorPrefix,

    // Hardware Sensor Telemetry Strip
    SensorLblLight,
    SensorLblBaro,
    SensorLblRoomEq,
    SensorWaiting,
    SensorUnsupported,
    SensorPausedOnWatch,
    HeaderBattSlotFmt,
    HeaderDropSlotFmt,

    Count
};

struct StrEntry {
    const wchar_t* en;
    const wchar_t* zh;
};

inline constexpr StrEntry kStrTable[static_cast<size_t>(StrId::Count)] = {
    // Language selector
    {L"Language:", L"语言:"},
    {L"Auto (System)", L"自动 (跟随系统)"},
    {L"English", L"English"},
    {L"简体中文", L"简体中文"},
    {L"Language / 语言", L"语言 / Language"},

    // Status & transport labels
    {L"Disconnected", L"未连接"},
    {L"Paused", L"已暂停"},
    {L"Waiting for watch...", L"等待手表连接..."},
    {L"Disconnected. Click Connect to resume.", L"已手动断开，点击「连接」恢复"},
    {L"Watch connected", L"已连接手表"},
    {L"USB Wired", L"USB 有线"},
    {L"Wi-Fi Duplex", L"Wi-Fi 双工"},
    {L"Wi-Fi Mic", L"Wi-Fi 纯麦"},
    {L"Bluetooth Mic", L"蓝牙纯麦"},
    {L"Two-way audio connected", L"双向音频已连接"},
    {L"Mic-only connected", L"仅麦克风已连接"},
    {L"Wi-Fi Unpaired", L"Wi-Fi 未配对"},
    {L"Waiting to Pair", L"等待手表配对"},
    {L"  [Muted]", L"  [已静音]"},

    // Setup logic / disconnected detail
    {L"(VB-Cable not installed; output safely paused)", L"(未安装 VB-Cable，输出已安全暂停)"},
    {L"USB dock detected, but adb.exe was not found", L"检测到 USB 底座，但未找到 adb.exe"},
    {L"adb.exe not found; USB mode requires Android Platform-Tools",
     L"未找到 adb.exe，USB 模式需要 Android Platform-Tools"},
    {L"Starting ADB service (127.0.0.1:5037)...", L"正在拉起 ADB 服务 (127.0.0.1:5037)..."},
    {L"USB detected (", L"已识别 USB ("},
    {L"), waiting for watch USB mode...", L")，等待手表进入 USB 模式..."},
    {L") · Listening USB / Wi-Fi...", L") · 监听 USB / Wi-Fi..."},
    {L"Installing app on USB watch (", L"正在为 USB 手表 ("},
    {L")...", L") 安装应用..."},
    {L"), watch app not found; click Install above", L")，未检测到手表应用，请点击上方安装"},
    {L"), watch app not found · Listening Wi-Fi...", L")，未检测到手表应用 · 监听 Wi-Fi..."},
    {L"Waiting for USB dock...", L"等待 USB 底座连接..."},
    {L"Searching LAN for watch Wi-Fi...", L"局域网搜索手表 Wi-Fi..."},
    {L"Searching LAN for watch Wi-Fi (Mic only)...", L"局域网搜索手表 Wi-Fi (无外放)..."},
    {L"Waiting for Bluetooth SPP...", L"等待蓝牙 SPP 连接..."},
    {L"No paired Bluetooth watch; pair in Windows Bluetooth Settings first",
     L"未检测到已配对蓝牙手表，请先在 Windows 蓝牙设置中配对"},
    {L"USB dock detected, but adb.exe not found (try Wi-Fi)", L"检测到 USB 底座，但未找到 adb.exe (可改用 Wi-Fi)"},
    {L"Auto listening on USB / Wi-Fi...", L"自动监听 USB 底座 / Wi-Fi..."},
    {L"Preparing USB bridge...", L"正在准备 USB 连接服务..."},
    {L"USB watch detected; waiting for USB mode...", L"已检测到 USB 手表，等待进入 USB 模式..."},
    {L"Installing app on USB watch...", L"正在向 USB 手表安装应用..."},
    {L"USB watch detected; watch app not installed", L"已检测到 USB 手表，尚未安装手表应用"},
    {L"USB watch detected; watch app not installed · Listening Wi-Fi...",
     L"已检测到 USB 手表，尚未安装手表应用 · 监听 Wi-Fi..."},
    {L"Enter 6-digit code (or plug USB to auto-pair)", L"请输入 6 位配对码（或插 USB 自动配对）"},
    {L"Connecting to watch ", L"直连手表 "},
    {L"Connecting to watch (Mic only) ", L"直连手表(无外放) "},
    {L" (Dynamic port ", L" (动态端口 "},
    {L"Waiting for Bluetooth watch...", L"等待蓝牙手表连接..."},
    {L"USB watch detected · Listening USB / Wi-Fi...", L"已检测到 USB 手表 · 监听 USB / Wi-Fi..."},
    {L"Waiting for watch to enter code: ", L"正在等待手表输入配对码: "},

    // USB & Wi-Fi transport diagnostics
    {L"USB unauthorized; allow USB debugging on watch", L"USB 设备未授权，请在手表上允许 USB 调试"},
    {L"USB disconnected; reconnecting...", L"USB 连接已断开，正在自动重连..."},
    {L"Resetting USB connection channel...", L"正在重置 USB 连接通道..."},
    {L"Watch USB error; re-dock or re-enable USB debugging", L"手表 USB 连接异常，请重插底座或在手表重新开启 USB 调试"},
    {L"USB dock detected but not ready; reconnecting...", L"检测到 USB 底座但未就绪，正在自动重连..."},
    {L"Watch USB unresponsive; re-dock or re-enable USB debugging",
     L"手表 USB 无响应，请重插底座或在手表重新开启 USB 调试"},
    {L"Failed to create Wi-Fi socket; check network or firewall", L"Wi-Fi 网络通道创建失败，请检查网络或防火墙设置"},
    {L"Invalid Wi-Fi bind adapter IP: ", L"Wi-Fi 绑定网卡 IP 无效: "},
    {L"Wi-Fi port bind failed; change port, adapter, or firewall",
     L"Wi-Fi 端口绑定失败，请更换端口、切换绑定网卡或检查防火墙"},

    // Tray tooltip & balloons
    {L"Micwatch · Disconnected", L"Micwatch · 未连接"},
    {L"Micwatch · Paused", L"Micwatch · 已暂停"},
    {L"Connected", L"已连接"},
    {L" [Muted]", L" [已静音]"},
    {L" · Low Battery %d%%", L" · 低电量 %d%%"},
    {L" · Battery %d%%", L" · 电量 %d%%"},
    {L" · Battery --", L" · 电量 --"},
    {L"Micwatch Minimized to Tray", L"Micwatch 已最小化到托盘"},
    {L"Still running in background. Click the tray icon to reopen, or right-click to exit.",
     L"应用仍在后台运行。单击托盘图标可重新打开窗口，右键托盘图标可选择退出。"},
    {L"Micwatch · Low Watch Battery", L"Micwatch · 手表电量低"},
    {L"Watch battery is at %d%%. Charge soon to avoid mic interruption.",
     L"手表电量仅剩 %d%%，请及时充电以免麦克风中断。"},
    {L"Micwatch · Disconnected", L"Micwatch · 连接已断开"},
    {L"Watch microphone disconnected unexpectedly. Waiting to reconnect.",
     L"手表麦克风连接意外中断，正在等待重新连接。"},
    {L" disconnected unexpectedly. Waiting to reconnect.", L" 连接意外中断，正在等待重新连接。"},
    {L"Open Micwatch", L"打开 Micwatch"},
    {L"Connect", L"连接手表"},
    {L"Disconnect", L"断开连接"},
    {L"Mute Mic", L"静音麦克风"},
    {L"Unmute", L"取消静音"},
    {L"Export Diagnostics", L"导出诊断报告"},
    {L"Push Telemetry to Loop Now", L"立即推送遥测到 Loop"},
    {L"Micwatch Telemetry Uploaded", L"Micwatch 遥测已上传"},
    {L"Micwatch Telemetry Notice", L"Micwatch 遥测提示"},
    {L"Updated Stitch Loop telemetry snapshot.", L"已刷新 Stitch Loop 遥测快照"},
    {L"Created and uploaded Stitch Loop telemetry snapshot.", L"已创建并上传 Stitch Loop 遥测快照"},
    {L"Local Stitch CLI was not found. Telemetry snapshot saved locally.",
     L"未检测到本地 Stitch CLI，遥测快照已保存在本地"},
    {L"Stitch CLI is not signed in (run \"stitch login\" first). Snapshot saved locally.",
     L"Stitch CLI 尚未登录（请先运行 stitch login），快照已保存在本地"},
    {L"No telemetry_workspace_id configured in config.ini. Snapshot saved locally.",
     L"未在 config.ini 中配置 telemetry_workspace_id，快照已保存在本地"},
    {L"Stitch Loop upload failed. Snapshot saved locally.", L"Stitch Loop 上传失败，快照已保存在本地"},
    {L"Exit", L"退出"},

    // Diagnostics export
    {L"Micwatch Diagnostics", L"Micwatch 诊断报告"},
    {L"Diagnostic report copied to clipboard and saved to:\n", L"诊断报告已复制到剪贴板，并已保存至:\n"},
    {L"Diagnostic report copied to clipboard.", L"诊断报告已复制到剪贴板。"},
    {L"Diagnostic report saved to:\n", L"诊断报告已保存至:\n"},
    {L"Failed to export diagnostic report. Check permissions and retry.", L"导出诊断报告失败，请检查权限或重试。"},
    {L"(Paused / None)", L"(已暂停 / 无)"},
    {L"(Unknown Device)", L"(未知设备)"},
    {L"(System Default)", L"(系统默认)"},

    // Header & meters
    {L"Watch", L"手表麦"},
    {L"Spk", L"外放流"},

    // Setup banner
    {L"Setup Checklist", L"环境准备"},
    {L"  (%d remaining)", L"  (%d 项待完成)"},
    {L"Expand", L"展开"},
    {L"Collapse", L"收起"},
    {L"Recheck", L"重新检测"},
    {L"VB-Cable Virtual Audio · ", L"VB-Cable 虚拟声卡 · "},
    {L"Not Installed", L"未安装"},
    {L" (Required)", L" (必需)"},
    {L"Prevents watch mic from feeding into PC speakers", L"避免手表音频直通电脑扬声器产生啸叫"},
    {L"Get VB-Cable", L"下载 VB-Cable"},
    {L"VB-Cable Virtual Mic · ", L"VB-Cable 虚拟麦 · "},
    {L"CABLE Input Disabled", L"CABLE Input 已禁用"},
    {L"Enable CABLE Input in Windows Sound Settings -> Playback",
     L"请在 Windows 声音设置 -> 播放中重新启用 CABLE Input"},
    {L"CABLE Input Muted / Low Vol", L"CABLE Input 静音/音量过低"},
    {L"Muted or near 0% volume; click Quick Fix to restore 100%", L"当前静音或音量接近 0%，点击一键修复恢复至 100%"},
    {L"CABLE Output Disabled / Missing", L"CABLE Output 已禁用或缺失"},
    {L"Enable CABLE Output in Windows Sound Settings -> Recording",
     L"请在 Windows 声音设置 -> 录制中启用 CABLE Output"},
    {L"CABLE Output Muted / Low Vol", L"CABLE Output 静音/音量过低"},
    {L"Capture endpoint muted or near 0%; click Quick Fix for 100%",
     L"录音端点静音或音量接近 0%，点击一键修复恢复至 100%"},
    {L"CABLE Output Not Default", L"CABLE Output 非默认麦克风"},
    {L"Select CABLE Output in Sound Settings, or inside your call app",
     L"可在声音设置中设为默认麦克风，或在通话软件内直接选择"},
    {L"Quick Fix", L"一键修复"},
    {L"Repairing...", L"修复中..."},
    {L"Sound Settings", L"声音设置"},
    {L"Android ADB Tools · ", L"Android ADB 工具 · "},
    {L"Not Found", L"未找到"},
    {L" (USB Only)", L" (仅 USB)"},
    {L"USB dock detected; install Platform-Tools for direct link", L"检测到 USB 底座，安装 Platform-Tools 后即可直连"},
    {L"USB mode needs Platform-Tools, or switch to Wi-Fi", L"USB 模式需要 Platform-Tools，或直接改用 Wi-Fi"},
    {L"Get ADB", L"获取 ADB"},
    {L"Use Wi-Fi", L"改用 Wi-Fi"},
    {L"Watch App · ", L"手表端应用 · "},
    {L"Not Installed", L"未安装"},
    {L"Installing", L"安装中"},
    {L" (USB 1-Click)", L" (USB 一键)"},
    {L"Installs NomiWatchMic.apk, grants mic permission & launches", L"自动安装 NomiWatchMic.apk、授权录音并启动"},
    {L"Installing APK, granting mic permission & launching watch app...",
     L"正在安装 APK、授予录音权限并启动手表应用..."},
    {L"Install App", L"安装手表端"},
    {L"Installing...", L"安装中..."},
    {L"Retry Install", L"重试安装"},
    {L"Bluetooth Pairing · ", L"蓝牙配对 · "},
    {L"No Paired Device", L"未配对设备"},
    {L"Pair your watch in Windows Bluetooth Settings, then click Recheck",
     L"请先在 Windows 蓝牙设置中配对手表，完成后点击「重新检测」"},
    {L"Bluetooth Settings", L"蓝牙设置"},
    {L"Select Watch NomiWatchMic.apk", L"选择手表端 NomiWatchMic.apk"},
    {L"Android APK (*.apk)", L"Android APK (*.apk)"},
    {L"All Files (*.*)", L"所有文件 (*.*)"},

    // Mode section
    {L"Connection Mode", L"连接模式"},
    {L"Auto", L"自动"},
    {L"USB Wired", L"USB 有线"},
    {L"Wi-Fi Duplex", L"Wi-Fi 双工"},
    {L"Wi-Fi Mic", L"Wi-Fi 纯麦"},
    {L"Bluetooth", L"蓝牙纯麦"},

    // USB section
    {L"USB Watch:", L"USB 手表设备:"},
    {L"Auto (Wear OS Watch)", L"自动 (Wear OS 手表)"},
    {L"Saved (Offline)  [", L"已保存 (离线)  ["},
    {L"Watch", L"手表"},

    // Bluetooth section
    {L"Bluetooth Watch:", L"蓝牙手表设备:"},
    {L"Bluetooth Device", L"蓝牙设备"},
    {L"(No paired Bluetooth devices found)", L"(未检测到已配对蓝牙设备)"},

    // Wi-Fi section
    {L"Watch Wi-Fi IP:", L"手表 Wi-Fi IP:"},
    {L"Leave blank for auto-discovery", L"留空自动搜索"},
    {L"Port:", L"端口:"},
    {L"Apply", L"应用"},
    {L"Bind Adapter:", L"绑定网卡:"},
    {L"Auto (All Adapters · 0.0.0.0)", L"自动 (全部网卡 · 0.0.0.0)"},
    {L"Saved Adapter  [", L"已保存网卡  ["},
    {L"Wi-Fi Key:", L"Wi-Fi 加密:"},
    {L"Unpaired", L"未配对"},
    {L"Code: ", L"配对码: "},
    {L"Paired · Sync Pending", L"已配对 · 待同步"},
    {L"Paired (", L"已配对 ("},
    {L") · Sync Pending", L") · 待同步"},
    {L"Paired (Encrypted)", L"已配对 (加密)"},
    {L"Rotate Key", L"轮换密钥"},
    {L"Confirm", L"确认轮换"},
    {L"Unpair", L"取消配对"},
    {L"Confirm", L"确认取消"},
    {L"Auto USB Sync", L"切到自动同步"},
    {L"6-digit code", L"6位数字配对码"},
    {L"Refresh", L"刷新"},
    {L"Pair", L"配对"},
    {L"Watch key mismatch; re-pair or plug USB to sync", L"检测到手表密钥不匹配，请重新配对或插 USB 同步"},

    // Audio section
    {L"Audio Settings", L"音频设置"},
    {L"Virtual Mic:", L"虚拟麦输出:"},
    {L"PC Loopback:", L"电脑内录源:"},
    {L"Monitor Out:", L"监听播放设备:"},
    {L"Buffer:", L"缓冲预设:"},
    {L"Low Latency (USB 10ms / Wireless 25ms)", L"低延迟 Low (USB 10ms / 无线 25ms)"},
    {L"Balanced (USB 14ms / Wireless 45ms · Default)", L"均衡 Balanced (USB 14ms / 无线 45ms · 默认)"},
    {L"Stable (USB 24ms / Wireless 100ms)", L"稳定 Stable (USB 24ms / 无线 100ms)"},
    {L"Noise Supp:", L"语音降噪:"},
    {L"Off (Raw Voice · Lowest Latency · Default)", L"关闭 (原始人声 · 最低延迟 · 默认)"},
    {L"AI Denoise (RNNoise · +10ms)", L"AI 降噪 (RNNoise · +10ms)"},
    {L"Noise Gate (Legacy · 0ms)", L"底噪门限 (传统 · 0ms)"},
    {L"Mic Gain:", L"软件麦增益:"},
    {L"Watch Volume:", L"手表外放音量:"},
    {L"Echo Interlock (Wi-Fi)", L"防回声互锁 (Wi-Fi)"},
    {L"Start Minimized", L"开机自启(静默托盘)"},
    {L"Speaker Monitor (Local Test)", L"扬声器监听 (本机试音)"},
    {L"Light Presence Wake", L"光感人来唤醒桌面"},
    {L"Loop Telemetry (30m)", L"遥测上传 Loop (30分)"},
    {L"Mute Hotkey:", L"静音快捷键:"},
    {L"Press shortcut...", L"按下快捷键..."},
    {L"Apply", L"应用"},
    {L"Clear", L"清除"},

    // Bottom action buttons
    {L"Connect", L"连接"},
    {L"Disconnect", L"断开"},
    {L"Mute Mic", L"静音麦克风"},
    {L"Unmute", L"取消静音"},
    {L"Refresh", L"刷新设备"},
    {L"Export Diag", L"导出诊断"},
    {L"Hide to Tray", L"隐藏到托盘"},

    // Validation & action hints
    {L"Hint: Invalid IPv4 address. Enter e.g. 192.168.1.50 or leave blank.",
     L"提示: 无效 IPv4 地址，请输入如 192.168.1.50 或留空自动搜索"},
    {L"Hint: Invalid port. Enter 1024-65535 (default 19679).", L"提示: 端口无效，请输入 1024-65535（默认 19679）"},
    {L"Hint: Failed to generate pairing code. Retry or enter 6 digits manually.",
     L"提示: 随机配对码生成失败，请重试或手动输入 6 位数字"},
    {L"Hint: Enter a 6-digit numeric pairing code (0-9).", L"提示: 请输入 6 位数字配对码（0-9）"},
    {L"Hint: Failed to derive Wi-Fi pairing key. Please retry.", L"提示: Wi-Fi 配对码派生失败，请重试"},
    {L"Applied Wi-Fi settings (", L"已应用 Wi-Fi 配置 ("},
    {L"Applied Wi-Fi settings (Port ", L"已应用 Wi-Fi 配置 (端口 "},
    {L"Applied Wi-Fi settings", L"已应用 Wi-Fi 配置"},
    {L"Click again to rotate Wi-Fi key (USB connected; will auto-sync)",
     L"再次点击确认轮换 Wi-Fi 密钥（USB 已连接，将自动同步至手表）"},
    {L"USB not connected: re-pair or plug USB after rotating. Click again to confirm.",
     L"USB 未连接：轮换后需重新配对或插 USB 同步，再次点击确认"},
    {L"Wi-Fi key rotated and auto-synced to watch via USB", L"已轮换 Wi-Fi 密钥并通过 USB 自动同步至手表"},
    {L"New Wi-Fi key generated; sync via pairing code or USB", L"已生成新 Wi-Fi 密钥，请通过配对码或插 USB 同步至手表"},
    {L"Click again to unpair Wi-Fi (USB connected; can re-pair on reconnect)",
     L"再次点击确认取消 Wi-Fi 配对（USB 已连接，重连后可重新配对）"},
    {L"USB not connected: unpairing clears local key. Click again to confirm.",
     L"USB 未连接：取消配对将清除本地密钥，再次点击确认"},
    {L"Wi-Fi unpaired and key cleared. Enter code or plug USB to re-pair.",
     L"已取消 Wi-Fi 配对并清除密钥，可输入配对码或插 USB 重新配对"},
    {L"Switched to Auto mode. Re-sync Wi-Fi key via pairing code or USB.",
     L"已切换至自动模式，可通过配对码或插 USB 重新同步 Wi-Fi 密钥"},
    {L"Global mute hotkey disabled", L"已禁用全局静音快捷键"},
    {L"Hint: Hotkey needs a modifier (Ctrl/Alt/Shift/Win) or F1-F12.",
     L"提示: 快捷键需包含修饰键（Ctrl/Alt/Shift/Win），或使用 F1-F12"},
    {L"Global mute hotkey enabled (", L"已启用全局静音快捷键 ("},
    {L"Hint: Global hotkey ", L"提示: 全局快捷键 "},
    {L" is in use by another app; choose another or clear.", L" 已被其他程序占用，请更换或清除"},
    {L" failed to register; choose another or clear.", L" 注册失败，请更换或清除"},
    {L"Press Enter or click Apply to save mute hotkey.", L"按 Enter 或点击「应用」保存静音快捷键"},
    {L"VB-Cable repaired (", L"VB-Cable 已修复 ("},
    {L" endpoint(s) restored)", L" 个端点已恢复)"},
    {L"VB-Cable endpoints are already healthy.", L"VB-Cable 端点状态正常，无需修复"},
    {L"VB-Cable repair failed (hr=", L"VB-Cable 修复失败 (hr="},

    // Plain diagnostic errors & status footer
    {L"Failed to open audio output. Check virtual mic device or click Refresh.",
     L"音频输出设备打开失败，请检查虚拟麦输出设备或点击「刷新设备」"},
    {L"Audio output interrupted; attempting to reconnect output device.", L"音频输出中断，正在尝试重新连接输出设备"},
    {L"Failed to open PC loopback device. Reselect playback device or click Refresh.",
     L"电脑内录设备打开失败，请重新选择播放设备或点击「刷新设备」"},
    {L"PC loopback interrupted; attempting to reconnect playback device.", L"电脑内录中断，正在尝试重新连接播放设备"},
    {L"Wi-Fi port in use or bind failed. Change port, adapter, or check firewall.",
     L"Wi-Fi 端口占用或绑定失败，请更换端口、切换绑定网卡或检查防火墙"},
    {L"Failed to create Wi-Fi socket. Check network or firewall settings.",
     L"Wi-Fi 网络通道创建失败，请检查网络或防火墙设置"},
    {L"Selected Wi-Fi bind adapter is invalid. Choose another or set to Auto.",
     L"所选 Wi-Fi 绑定网卡无效，请重新选择网卡或设为自动选择"},
    {L"Audio or network error occurred. Click Export Diag for details.",
     L"音频或网络发生异常，请点击「导出诊断」查看详情"},
    {L"Valid APK file not found", L"未找到有效的 APK 文件"},
    {L"adb.exe not found; install Platform-Tools first", L"未找到 adb.exe，请先安装 Platform-Tools"},
    {L"No online USB watch detected; check connection and retry", L"未检测到在线 USB 手表，请检查连接后重试"},
    {L"Watch USB disconnected; reconnect and retry", L"手表 USB 已断开，请重新连接后重试"},
    {L"APK installation failed; please retry", L"APK 安装失败，请重试"},
    {L"Failed to grant mic permission; please retry", L"麦克风权限授予失败，请重试"},
    {L"Failed to launch watch app; please open it on watch", L"启动手表应用失败，请在手表手动打开"},
    {L"Watch app not detected after install; please retry", L"安装后未检测到手表应用，请重试"},
    {L"Wi-Fi initialization failed. Check adapter, port, or firewall settings.",
     L"Wi-Fi 连接初始化失败，请检查网卡、端口或防火墙设置"},
    {L"Hint: Monitor device matches virtual mic output; local monitor paused.",
     L"提示: 监听设备与虚拟麦输出相同，已暂停本机监听"},
    {L"Speaker output paused to prevent feedback. Complete setup below first.",
     L"已暂停扬声器输出以防止啸叫，请先完成下方环境准备"},
    {L"Hint: VB-Cable not installed; manually outputting to physical device.",
     L"提示: 未安装 VB-Cable，当前已手动输出到物理设备"},
    {L"Hint: No available VB-Cable virtual audio device detected.", L"提示: 未检测到可用的 VB-Cable 虚拟声卡"},
    {L"Warning: CABLE Input is disabled. Enable it in Sound Settings.",
     L"警告: CABLE Input 已被禁用，请在声音设置中重新启用"},
    {L"Warning: CABLE Input is muted or too quiet. Click Quick Fix below.",
     L"警告: CABLE Input 已静音或音量过低，请点击下方「一键修复」"},
    {L"Warning: CABLE Output recording device is disabled or missing. Enable in Sound Settings.",
     L"警告: CABLE Output 录音设备已禁用或缺失，请在声音设置中启用"},
    {L"Warning: CABLE Output recording device is muted or too quiet. Click Quick Fix below.",
     L"警告: CABLE Output 录音设备已静音或音量过低，请点击下方「一键修复」"},
    {L"Virtual mic ready; select CABLE Output in Sound Settings or your call app",
     L"虚拟麦已就绪，请在声音设置设为默认或在通话软件内选择 CABLE Output"},
    {L"Virtual microphone ready", L"虚拟麦克风已就绪"},

    // Watch Lab
    {L"Watch Lab (Sensors & Alerts)", L"手表实验室 (传感器与桌搭)"},
    {L"Barometer Door Sentinel", L"气压计推门哨兵"},
    {L"  Door Action: Notify Only", L"  推门动作: 仅通知"},
    {L"  Door Action: Media Play/Pause", L"  推门动作: 暂停/恢复媒体"},
    {L"  Door Action: Boss Key (Win+D)", L"  推门动作: 一键老板键 (Win+D)"},
    {L"  Sensitivity: Low (5.0 Pa)", L"  灵敏度: 低 (5.0 Pa)"},
    {L"  Sensitivity: Medium (3.2 Pa)", L"  灵敏度: 中 (3.2 Pa)"},
    {L"  Sensitivity: High (2.0 Pa)", L"  灵敏度: 高 (2.0 Pa)"},
    {L"Test Door Sentinel (Dry Run)", L"测试推门哨兵 (模拟演练)"},
    {L"Room Auto-EQ Filter", L"桌面声学自校准 EQ"},
    {L"Calibrate Room EQ (0.6s Sweep)...", L"一键声学扫频校准 EQ (0.6秒)..."},
    {L"Send Test Desk Alert to Watch", L"发送测试桌搭提醒到手表"},
    {L"Door Sentinel Triggered", L"推门哨兵触发"},
    {L"Barometric pressure pulse detected (%ls)", L"检测到房间气压突变 (%ls)"},
    {L"Door Sentinel (Dry Run)", L"推门哨兵 (模拟演练)"},
    {L"Simulated pressure pulse (%ls) — system action suppressed", L"模拟气压脉冲 (%ls) — 已抑制系统按键动作"},
    {L"Room Auto-EQ Calibration", L"桌面声学 EQ 校准"},
    {L"Room acoustics calibrated and applied.", L"桌面声学已校准并应用"},
    {L"Playing 0.6s sweep on watch · Call mic paused", L"手表播放 0.6s 扫频 · 通话麦已暂停"},
    {L"Calibrate", L"校准"},
    {L"Cancel", L"取消"},
    {L"Reset Flat", L"恢复平坦"},
    {L"Low", L"低频"},
    {L"Low-Mid", L"中低"},
    {L"Presence", L"人声"},
    {L"Air", L"高频"},
    {L"Flat (0.0 dB)", L"平坦 (0.0 dB)"},
    {L"Room EQ active", L"声学 EQ 已启用"},
    {L"Calibrating room acoustics...", L"正在校准桌面声学..."},
    {L"Playing 0.6s sweep on watch · Call mic paused", L"手表播放 0.6s 扫频 · 通话麦已暂停"},
    {L"Room acoustics calibrated", L"桌面声学已校准"},
    {L"Room EQ reset to flat", L"声学 EQ 已恢复平坦"},
    {L"USB 48 kHz required to calibrate", L"需连接 USB 48 kHz 才能校准"},
    {L"Unmute watch microphone to calibrate", L"请先取消手表静音后再校准"},
    {L"Raise watch media volume to calibrate", L"请调高手表媒体音量后再校准"},
    {L"Calibration timed out — keep watch close and retry", L"校准超时，请将手表靠近桌面后重试"},
    {L"Room too noisy or sweep too quiet — retry", L"环境噪音过大或音量偏低，请重试"},
    {L"Calibration canceled", L"已取消声学校准"},
    {L"Could not reach watch — check USB and retry", L"无法发送到手表，请检查 USB 后重试"},
    {L"Calibration already in progress", L"校准正在进行中"},
    {L"Micwatch OK", L"Micwatch 正常"},
    {L"EQ Calibrated", L"EQ 校准完成"},
    {L"EQ Cal Failed", L"EQ 校准失败"},
    {L"DOOR", L"推门"},

    // Hardware Sensor Telemetry Strip
    {L"Light Sensor", L"环境光感"},
    {L"Barometer", L"气压 ΔP"},
    {L"Room Auto-EQ", L"声学 EQ"},
    {L"Waiting...", L"等待信号..."},
    {L"Unsupported", L"不支持"},
    {L"Paused on watch", L"手表已暂停"},
    {L"Batt %d%%", L"电量 %d%%"},
    {L"Drop %u", L"丢帧 %u"},
};

inline const wchar_t* tr(StrId id, ResolvedLanguage lang = getActiveLanguage()) {
    const size_t idx = static_cast<size_t>(id);
    if (idx >= static_cast<size_t>(StrId::Count)) {
        return L"";
    }
    return (lang == ResolvedLanguage::Chinese) ? kStrTable[idx].zh : kStrTable[idx].en;
}

inline std::string trUtf8(StrId id, ResolvedLanguage lang = getActiveLanguage()) {
    const wchar_t* wstr = tr(id, lang);
    if (!wstr || !*wstr) {
        return {};
    }
#ifdef _WIN32
    const int srcLen = static_cast<int>(std::char_traits<wchar_t>::length(wstr));
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wstr, srcLen, nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, srcLen, out.data(), needed, nullptr, nullptr);
    return out;
#else
    std::string out;
    for (const wchar_t* p = wstr; *p != L'\0'; ++p) {
        const uint32_t cp = static_cast<uint32_t>(*p);
        if (cp < 0x80u) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800u) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp < 0x10000u) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0x10FFFFu) {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }
    return out;
#endif
}

} // namespace nomi
