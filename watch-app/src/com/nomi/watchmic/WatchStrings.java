package com.nomi.watchmic;

import java.util.Locale;

/**
 * Pure-Java dual-language (English / Simplified Chinese) localization helper for Wear OS.
 * Supports automatic OS locale detection (Simplified Chinese for Chinese locales, English
 * otherwise) and manual override (Auto / English / Chinese) persisted in SharedPreferences.
 *
 * Intentionally avoids android.* imports so both Phase 1 (service/policy) and Phase 2 (UI)
 * JVM unit test suites compile cleanly without extra Android stubs.
 */
public final class WatchStrings {

    public static final String PREFS_NAME = "nomi_watch_prefs";
    public static final String PREF_LANGUAGE = "language";
    public static final String PREF_SENSORS_PAUSED = "sensors_paused";

    public enum LangPref {
        AUTO("auto"),
        EN("en"),
        ZH("zh");

        public final String id;

        LangPref(String id) {
            this.id = id;
        }

        public LangPref next() {
            LangPref[] all = values();
            return all[(ordinal() + 1) % all.length];
        }

        public static LangPref fromId(String id) {
            if (id != null) {
                String trimmed = id.trim().toLowerCase(Locale.US);
                if ("en".equals(trimmed) || "en-us".equals(trimmed) || "english".equals(trimmed)) {
                    return EN;
                }
                if ("zh".equals(trimmed) || "zh-cn".equals(trimmed) || "zh-hans".equals(trimmed)) {
                    return ZH;
                }
            }
            return AUTO;
        }
    }

    public enum Lang {
        EN,
        ZH
    }

    private static volatile LangPref currentPref = LangPref.AUTO;
    private static volatile Lang activeLang = resolveLanguage(LangPref.AUTO, Locale.getDefault());

    private WatchStrings() {}

    public static boolean isChineseLocale(Locale locale) {
        if (locale == null) {
            return false;
        }
        String lang = locale.getLanguage();
        return "zh".equalsIgnoreCase(lang);
    }

    public static Lang resolveLanguage(LangPref pref, Locale locale) {
        if (pref == LangPref.EN) {
            return Lang.EN;
        }
        if (pref == LangPref.ZH) {
            return Lang.ZH;
        }
        return isChineseLocale(locale) ? Lang.ZH : Lang.EN;
    }

    public static LangPref getLanguagePref() {
        return currentPref;
    }

    public static Lang getActiveLang() {
        return activeLang;
    }

    public static boolean isZh() {
        return activeLang == Lang.ZH;
    }

    public static boolean isZh(Lang lang) {
        return lang == Lang.ZH;
    }

    public static void setLanguagePref(LangPref pref) {
        setLanguagePref(pref, Locale.getDefault());
    }

    public static void setLanguagePref(LangPref pref, Locale locale) {
        LangPref safe = (pref != null) ? pref : LangPref.AUTO;
        currentPref = safe;
        activeLang = resolveLanguage(safe, locale);
    }

    public static void applyStoredPref(String storedId) {
        setLanguagePref(LangPref.fromId(storedId));
    }

    public static void setActiveLangForTest(Lang lang) {
        if (lang == Lang.ZH) {
            currentPref = LangPref.ZH;
            activeLang = Lang.ZH;
        } else {
            currentPref = LangPref.EN;
            activeLang = Lang.EN;
        }
    }

    // ==================== App / Notification ====================

    public static String appName() {
        return appName(activeLang);
    }

    public static String appName(Lang lang) {
        return isZh(lang) ? "NOMI 麦克风" : "NOMI Mic";
    }

    public static String notifChannelName() {
        return notifChannelName(activeLang);
    }

    public static String notifChannelName(Lang lang) {
        return isZh(lang) ? "NOMI 音频通道" : "NOMI Audio";
    }

    public static String notifLiveSuffix(Lang lang) {
        return isZh(lang) ? " · 采集中" : " · Live";
    }

    public static String notifMutedSuffix(Lang lang) {
        return isZh(lang) ? " · 已静音" : " · Muted";
    }

    public static String notifMutedParen(Lang lang) {
        return isZh(lang) ? " (已静音)" : " (Muted)";
    }

    public static String notifSensorsActiveSuffix(Lang lang) {
        return isZh(lang) ? " · 传感器" : " · Sensors";
    }

    public static String notifWifiMicOnlyParen(Lang lang) {
        return isZh(lang) ? " (纯麦)" : " (Mic Only)";
    }

    public static String notifActionMute(boolean isMuted) {
        return notifActionMute(isMuted, activeLang);
    }

    public static String notifActionMute(boolean isMuted, Lang lang) {
        if (isZh(lang)) {
            return isMuted ? "取消静音" : "静音";
        }
        return isMuted ? "Unmute" : "Mute";
    }

    public static String notifActionStop() {
        return notifActionStop(activeLang);
    }

    public static String notifActionStop(Lang lang) {
        return isZh(lang) ? "停止" : "Stop";
    }

    // ==================== Mode & Skin ====================

    public static String modeLabel(Mode mode) {
        return modeLabel(mode, activeLang);
    }

    public static String modeLabel(Mode mode, Lang lang) {
        Mode safe = (mode != null) ? mode : Mode.NONE;
        return isZh(lang) ? safe.label : safe.labelEn;
    }

    public static String modeWaitingLabel(Mode mode) {
        return modeWaitingLabel(mode, activeLang);
    }

    public static String modeWaitingLabel(Mode mode, Lang lang) {
        Mode safe = (mode != null) ? mode : Mode.NONE;
        return isZh(lang) ? safe.waitingLabel : safe.waitingLabelEn;
    }

    public static String modeSubtitle(Mode mode) {
        return modeSubtitle(mode, activeLang);
    }

    public static String modeSubtitle(Mode mode, Lang lang) {
        if (mode == null) return "";
        switch (mode) {
            case USB:
                return isZh(lang) ? "有线 48kHz · 插线自动连" : "Wired 48kHz · Auto-connect";
            case WIFI:
                return isZh(lang) ? "双向听+说 · 防回声互锁" : "2-way talk · Echo interlock";
            case WIFI_MIC:
                return isZh(lang) ? "无外放 · 无线纯收音省电" : "Mic only · Battery saver";
            case BLUETOOTH:
                return isZh(lang) ? "无网直连 · 离线省电" : "Offline direct · Low power";
            default:
                return "";
        }
    }

    public static String skinLabel(Skin skin) {
        return skinLabel(skin, activeLang);
    }

    public static String skinLabel(Skin skin, Lang lang) {
        if (skin == Skin.BLOUB_CLOUD) {
            return isZh(lang) ? "Bloub 云朵" : "Bloub Cloud";
        }
        return "NOMI";
    }

    // ==================== ModePickerView ====================

    public static String pickerTitle() {
        return pickerTitle(activeLang);
    }

    public static String pickerTitle(Lang lang) {
        return isZh(lang) ? "音频模式" : "Audio Mode";
    }

    public static String badgeNeedsPair() {
        return badgeNeedsPair(activeLang);
    }

    public static String badgeNeedsPair(Lang lang) {
        return isZh(lang) ? "需配对" : "Pair";
    }

    public static String keepScreenOnLabel(boolean keepScreenOn, boolean usbDocked) {
        return keepScreenOnLabel(keepScreenOn, usbDocked, activeLang);
    }

    public static String keepScreenOnLabel(boolean keepScreenOn, boolean usbDocked, Lang lang) {
        if (keepScreenOn) {
            return isZh(lang) ? "常亮: 开" : "Screen On: On";
        }
        if (usbDocked) {
            return isZh(lang) ? "常亮: 关 · USB 常亮" : "Screen On: Off · USB On";
        }
        return isZh(lang) ? "常亮: 关" : "Screen On: Off";
    }

    public static String sensorsChipLabel(boolean paused) {
        return sensorsChipLabel(paused, activeLang);
    }

    public static String sensorsChipLabel(boolean paused, Lang lang) {
        if (paused) {
            return isZh(lang) ? "传感器: 已暂停" : "Sensors: Paused";
        }
        return isZh(lang) ? "传感器: 开" : "Sensors: On";
    }

    public static String wifiUnpairConfirm(int remainSec) {
        return wifiUnpairConfirm(remainSec, activeLang);
    }

    public static String wifiUnpairConfirm(int remainSec, Lang lang) {
        return isZh(lang)
                ? ("再次点击确认取消 (" + remainSec + "s)")
                : ("Tap again to unpair (" + remainSec + "s)");
    }

    public static String shortKeyId(String keyIdHex) {
        if (keyIdHex == null) {
            return "";
        }
        return keyIdHex.length() > 8 ? keyIdHex.substring(0, 8) : keyIdHex;
    }

    public static String wifiKeyPaired(String keyIdShort) {
        return wifiKeyPaired(keyIdShort, activeLang);
    }

    public static String wifiKeyPaired(String keyIdShort, Lang lang) {
        String suffix = (keyIdShort == null || keyIdShort.isEmpty()) ? "" : (" " + keyIdShort);
        return isZh(lang)
                ? ("Wi-Fi 密钥" + suffix + " · 取消配对")
                : ("Wi-Fi Key" + suffix + " · Unpair");
    }

    public static String wifiUnpairedHint() {
        return wifiUnpairedHint(activeLang);
    }

    public static String wifiUnpairedHint(Lang lang) {
        return isZh(lang)
                ? "Wi-Fi 未配对 · 插 USB 自动配对"
                : "Wi-Fi Unpaired · Plug USB";
    }

    public static String langChipLabel(LangPref pref) {
        return langChipLabel(pref, activeLang);
    }

    public static String langChipLabel(LangPref pref, Lang resolved) {
        LangPref safe = (pref != null) ? pref : LangPref.AUTO;
        if (safe == LangPref.EN) {
            return "Lang: English";
        }
        if (safe == LangPref.ZH) {
            return "语言: 中文";
        }
        return isZh(resolved) ? "语言: 自动 (中文)" : "Lang: Auto (EN)";
    }

    public static String pickerFooter() {
        return pickerFooter(activeLang);
    }

    public static String pickerFooter(Lang lang) {
        return isZh(lang)
                ? "双击/侧键静音 · 长按退出 · 表冠调节"
                : "2x tap/btn mute · Hold exit · Crown";
    }

    // ==================== NomiFaceView & MainActivity ====================

    public static String gestureHintVolume() {
        return gestureHintVolume(activeLang);
    }

    public static String gestureHintVolume(Lang lang) {
        return isZh(lang)
                ? "双击静音 · 长按退出 · 表冠调音量"
                : "2x tap mute · Hold exit · Crown vol";
    }

    public static String gestureHintGain() {
        return gestureHintGain(activeLang);
    }

    public static String gestureHintGain(Lang lang) {
        return isZh(lang)
                ? "双击静音 · 长按退出 · 表冠调增益"
                : "2x tap mute · Hold exit · Crown gain";
    }

    public static String muteBanner(boolean muted) {
        return muteBanner(muted, activeLang);
    }

    public static String muteBanner(boolean muted, Lang lang) {
        if (isZh(lang)) {
            return muted ? "已静音" : "已取消静音";
        }
        return muted ? "Muted" : "Unmuted";
    }

    public static String echoSuppressedLabel() {
        return echoSuppressedLabel(activeLang);
    }

    public static String echoSuppressedLabel(Lang lang) {
        return isZh(lang) ? "防回声静音" : "Echo Guard";
    }

    public static String longPressExit() {
        return longPressExit(activeLang);
    }

    public static String longPressExit(Lang lang) {
        return isZh(lang) ? "长按退出" : "Hold to exit";
    }

    public static String crownVolumeHud(int pct) {
        return crownVolumeHud(pct, activeLang);
    }

    public static String crownVolumeHud(int pct, Lang lang) {
        return isZh(lang) ? ("音量 " + pct + "%") : ("Vol " + pct + "%");
    }

    public static String crownGainHud(int gain) {
        return crownGainHud(gain, activeLang);
    }

    public static String crownGainHud(int gain, Lang lang) {
        return isZh(lang) ? ("增益 " + gain + "x") : ("Gain " + gain + "x");
    }

    public static String keySyncedBanner(String shortId) {
        return keySyncedBanner(shortId, activeLang);
    }

    public static String keySyncedBanner(String shortId, Lang lang) {
        boolean hasId = shortId != null && !shortId.isEmpty();
        if (isZh(lang)) {
            return hasId ? ("密钥已同步 " + shortId) : "密钥已同步";
        }
        return hasId ? ("Key synced " + shortId) : "Key synced";
    }

    public static String keyMismatchBanner() {
        return keyMismatchBanner(activeLang);
    }

    public static String keyMismatchBanner(Lang lang) {
        return isZh(lang) ? "密钥可能不匹配 · 请重新配对" : "Key mismatch · Re-pair";
    }

    public static String wifiDuplexDowngradedBanner() {
        return wifiDuplexDowngradedBanner(activeLang);
    }

    public static String wifiDuplexDowngradedBanner(Lang lang) {
        return isZh(lang) ? "外放已降级 · PC端切双工" : "Speaker off · PC mic-only";
    }

    public static String wifiDuplexRestoredBanner() {
        return wifiDuplexRestoredBanner(activeLang);
    }

    public static String wifiDuplexRestoredBanner(Lang lang) {
        return isZh(lang) ? "外放已恢复" : "Speaker restored";
    }

    public static String wifiDuplexDowngradedBadgeLabel() {
        return wifiDuplexDowngradedBadgeLabel(activeLang);
    }

    public static String wifiDuplexDowngradedBadgeLabel(Lang lang) {
        return isZh(lang) ? "纯麦降级" : "Mic Only";
    }

    // ==================== WifiPairingView ====================

    public static String pairingTitle() {
        return pairingTitle(activeLang);
    }

    public static String pairingTitle(Lang lang) {
        return isZh(lang) ? "Wi-Fi 配对码" : "Wi-Fi Pair Code";
    }

    public static String pairingHintDefault() {
        return pairingHintDefault(activeLang);
    }

    public static String pairingHintDefault(Lang lang) {
        return isZh(lang) ? "输入电脑端 6 位配对码" : "Enter 6-digit PC code";
    }

    public static String pairingHintDeriving() {
        return pairingHintDeriving(activeLang);
    }

    public static String pairingHintDeriving(Lang lang) {
        return isZh(lang) ? "正在派生加密密钥..." : "Deriving encryption key...";
    }

    public static String pairingHintVerifying() {
        return pairingHintVerifying(activeLang);
    }

    public static String pairingHintVerifying(Lang lang) {
        return isZh(lang) ? "正在验证配对..." : "Verifying pairing...";
    }

    public static String pairingErrSixDigits() {
        return pairingErrSixDigits(activeLang);
    }

    public static String pairingErrSixDigits(Lang lang) {
        return isZh(lang) ? "请输入 6 位配对码" : "Enter 6-digit code";
    }

    public static String pairingErrServiceNotReady() {
        return pairingErrServiceNotReady(activeLang);
    }

    public static String pairingErrServiceNotReady(Lang lang) {
        return isZh(lang) ? "服务未就绪，请重试" : "Service not ready, retry";
    }

    public static String pairingErrInvalidCode() {
        return pairingErrInvalidCode(activeLang);
    }

    public static String pairingErrInvalidCode(Lang lang) {
        return isZh(lang) ? "配对码无效，请重试" : "Invalid code, retry";
    }

    public static String pairingErrKeyMismatch() {
        return pairingErrKeyMismatch(activeLang);
    }

    public static String pairingErrKeyMismatch(Lang lang) {
        return isZh(lang) ? "配对码不匹配，请重输" : "Code mismatch, retry";
    }

    public static String pairingErrTimeout() {
        return pairingErrTimeout(activeLang);
    }

    public static String pairingErrTimeout(Lang lang) {
        return isZh(lang) ? "连接超时，请检查电脑端" : "Timed out, check PC";
    }

    public static String pairingErrCanceled() {
        return pairingErrCanceled(activeLang);
    }

    public static String pairingErrCanceled(Lang lang) {
        return isZh(lang) ? "配对已取消，请重试" : "Pairing canceled, retry";
    }

    public static String pairingError(WifiPairingError error) {
        return pairingError(error, activeLang);
    }

    public static String pairingError(WifiPairingError error, Lang lang) {
        if (error == null) {
            return pairingErrSixDigits(lang);
        }
        switch (error) {
            case SERVICE_NOT_READY:
                return pairingErrServiceNotReady(lang);
            case INVALID_CODE:
                return pairingErrInvalidCode(lang);
            case KEY_MISMATCH:
                return pairingErrKeyMismatch(lang);
            case TIMEOUT:
                return pairingErrTimeout(lang);
            case CANCELED:
                return pairingErrCanceled(lang);
            case SIX_DIGITS:
            default:
                return pairingErrSixDigits(lang);
        }
    }

    public static String pairingBtnUsb() {
        return pairingBtnUsb(activeLang);
    }

    public static String pairingBtnUsb(Lang lang) {
        return isZh(lang) ? "USB 有线" : "USB Wired";
    }

    public static String pairingBtnBack() {
        return pairingBtnBack(activeLang);
    }

    public static String pairingBtnBack(Lang lang) {
        return isZh(lang) ? "返回" : "Back";
    }

    // ==================== CalibrationOverlayView ====================

    public static String calibratingEqTitle() {
        return calibratingEqTitle(activeLang);
    }

    public static String calibratingEqTitle(Lang lang) {
        return isZh(lang) ? "正在校准 EQ" : "Calibrating EQ";
    }

    public static String calibratingEqSublabel() {
        return calibratingEqSublabel(activeLang);
    }

    public static String calibratingEqSublabel(Lang lang) {
        return isZh(lang) ? "正在播放 0.6s 扫频" : "Playing 0.6s sweep";
    }

    public static String calibratingEqStop() {
        return calibratingEqStop(activeLang);
    }

    public static String calibratingEqStop(Lang lang) {
        return isZh(lang) ? "停止" : "Stop";
    }

    // ==================== RecoveryOverlayView & BridgeError ====================

    public static String recoveryBackBtn() {
        return recoveryBackBtn(activeLang);
    }

    public static String recoveryBackBtn(Lang lang) {
        return isZh(lang) ? "返回模式" : "Back to Modes";
    }

    public static String micPermissionRetryMessage() {
        return micPermissionRetryMessage(activeLang);
    }

    public static String micPermissionRetryMessage(Lang lang) {
        return isZh(lang)
                ? "需要麦克风权限才能传输语音，点击下方按钮重新授权"
                : "Mic permission is required to stream audio. Tap below to grant.";
    }

    public static String micPermissionRetryAction() {
        return micPermissionRetryAction(activeLang);
    }

    public static String micPermissionRetryAction(Lang lang) {
        return isZh(lang) ? "重新授权" : "Grant Permission";
    }

    public static String manualAppSettingsGuide() {
        return manualAppSettingsGuide(activeLang);
    }

    public static String manualAppSettingsGuide(Lang lang) {
        return isZh(lang)
                ? "无法自动打开设置，请手动前往手表「设置 → 应用 → NOMI 麦克风 → 权限」开启"
                : "Could not open settings. Open Watch Settings > Apps > NOMI Mic > Permissions.";
    }

    public static String manualBluetoothSettingsGuide() {
        return manualBluetoothSettingsGuide(activeLang);
    }

    public static String manualBluetoothSettingsGuide(Lang lang) {
        return isZh(lang)
                ? "无法自动开启蓝牙，请下拉快捷面板或前往「设置 → 连接 → 蓝牙」手动开启"
                : "Could not open Bluetooth prompt. Turn on Bluetooth in Quick Settings or Watch Settings.";
    }

    public static String wifiKeyMismatchTitle() {
        return wifiKeyMismatchTitle(activeLang);
    }

    public static String wifiKeyMismatchTitle(Lang lang) {
        return isZh(lang) ? "Wi-Fi 配对校验未通过" : "Wi-Fi Pairing Check Failed";
    }

    public static String wifiKeyMismatchMessage(String keyIdShort) {
        return wifiKeyMismatchMessage(keyIdShort, activeLang);
    }

    public static String wifiKeyMismatchMessage(String keyIdShort, Lang lang) {
        String shortId = shortKeyId(keyIdShort);
        if (!shortId.isEmpty()) {
            return isZh(lang)
                    ? ("配对校验未通过（当前标识 " + shortId + "），可核对电脑端标识或重新配对")
                    : ("Pairing check failed (ID " + shortId + "). Compare with PC or re-pair.");
        }
        return isZh(lang)
                ? "配对校验未通过，可核对电脑端配对标识或重新配对"
                : "Pairing check failed. Compare with PC ID or re-pair.";
    }

    public static String wifiKeyMismatchAction() {
        return wifiKeyMismatchAction(activeLang);
    }

    public static String wifiKeyMismatchAction(Lang lang) {
        return isZh(lang) ? "重新配对" : "Re-pair";
    }

    public static String errorTitle(BridgeError error) {
        return errorTitle(error, activeLang);
    }

    public static String errorTitle(BridgeError error, Lang lang) {
        if (error == null) return "";
        switch (error) {
            case MIC_PERMISSION_DENIED:
                return isZh(lang) ? "需要麦克风权限" : "Mic Permission Needed";
            case BLUETOOTH_UNAVAILABLE:
                return isZh(lang) ? "蓝牙不可用" : "Bluetooth Unavailable";
            case BLUETOOTH_DISABLED:
                return isZh(lang) ? "蓝牙未开启" : "Bluetooth Off";
            case AUDIO_INIT_FAILED:
                return isZh(lang) ? "音频初始化失败" : "Audio Init Failed";
            case NETWORK_BIND_FAILED:
                return isZh(lang) ? "网络端口占用" : "Network Port Busy";
            default:
                return "";
        }
    }

    public static String errorMessage(BridgeError error) {
        return errorMessage(error, activeLang);
    }

    public static String errorMessage(BridgeError error, Lang lang) {
        if (error == null) return "";
        switch (error) {
            case MIC_PERMISSION_DENIED:
                return isZh(lang)
                        ? "请前往应用设置开启麦克风权限，返回后将自动继续"
                        : "Enable mic permission in app settings; resumes on return";
            case BLUETOOTH_UNAVAILABLE:
                return isZh(lang)
                        ? "当前设备不支持蓝牙或蓝牙适配器异常"
                        : "Bluetooth is not supported or adapter error";
            case BLUETOOTH_DISABLED:
                return isZh(lang)
                        ? "开启蓝牙后将自动进入等待连接状态"
                        : "Turn on Bluetooth to wait for connection";
            case AUDIO_INIT_FAILED:
                return isZh(lang)
                        ? "麦克风或扬声器暂时不可用，请重试"
                        : "Mic or speaker unavailable, please retry";
            case NETWORK_BIND_FAILED:
                return isZh(lang)
                        ? "Wi-Fi 音频端口初始化失败，请重试"
                        : "Wi-Fi audio port init failed, please retry";
            default:
                return "";
        }
    }

    public static String errorAction(BridgeError error) {
        return errorAction(error, activeLang);
    }

    public static String errorAction(BridgeError error, Lang lang) {
        if (error == null) return null;
        switch (error) {
            case MIC_PERMISSION_DENIED:
                return isZh(lang) ? "打开设置" : "Open Settings";
            case BLUETOOTH_UNAVAILABLE:
                return null;
            case BLUETOOTH_DISABLED:
                return isZh(lang) ? "开启蓝牙" : "Turn On BT";
            case AUDIO_INIT_FAILED:
            case NETWORK_BIND_FAILED:
                return isZh(lang) ? "重试" : "Retry";
            default:
                return null;
        }
    }

    // ==================== Desk & Door Alerts ====================

    public static String alertNotifChannelName() {
        return alertNotifChannelName(activeLang);
    }

    public static String alertNotifChannelName(Lang lang) {
        return isZh(lang) ? "NOMI 提醒告警" : "NOMI Alerts";
    }

    public static String deskAlertNotifTitle(int kind) {
        return deskAlertNotifTitle(kind, activeLang);
    }

    public static String deskAlertNotifTitle(int kind, Lang lang) {
        if (kind == Protocol.DESK_ALERT_DOOR) {
            return doorAlertTitle(lang);
        }
        if (kind == Protocol.DESK_ALERT_SUCCESS) {
            return isZh(lang) ? "任务完成" : "Task Complete";
        }
        if (kind == Protocol.DESK_ALERT_ERROR) {
            return isZh(lang) ? "异常提醒" : "Error Alert";
        }
        return isZh(lang) ? "提醒" : "Alert";
    }

    public static String doorAlertTitle() {
        return doorAlertTitle(activeLang);
    }

    public static String doorAlertTitle(Lang lang) {
        return isZh(lang) ? "推门提醒" : "Door alert";
    }

    public static String strongAlertStopButton() {
        return strongAlertStopButton(activeLang);
    }

    public static String strongAlertStopButton(Lang lang) {
        return isZh(lang) ? "停止提醒" : "Stop alert";
    }

    public static String strongAlertDiagMediaMuted() {
        return strongAlertDiagMediaMuted(activeLang);
    }

    public static String strongAlertDiagMediaMuted(Lang lang) {
        return isZh(lang) ? "媒体音量为 0" : "Media volume is 0";
    }

    public static String strongAlertDiagDecodeFallback() {
        return strongAlertDiagDecodeFallback(activeLang);
    }

    public static String strongAlertDiagDecodeFallback(Lang lang) {
        return isZh(lang) ? "音频无法解码，已回退默认音" : "Decode failed; using default";
    }

    public static String strongAlertDiagDecodeFallbackBeep() {
        return strongAlertDiagDecodeFallbackBeep(activeLang);
    }

    public static String strongAlertDiagDecodeFallbackBeep(Lang lang) {
        return isZh(lang) ? "音频无法解码，已回退蜂鸣音" : "Decode failed; using beep";
    }
}
