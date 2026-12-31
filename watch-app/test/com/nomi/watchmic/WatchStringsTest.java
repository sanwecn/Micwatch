package com.nomi.watchmic;

import java.util.Locale;

/**
 * Unit tests for WatchStrings locale resolution, preference persistence parsing,
 * language cycling, and English/Chinese string completeness.
 */
public class WatchStringsTest {
    private static boolean containsCjk(String s) {
        if (s == null) return false;
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c >= '\u4E00' && c <= '\u9FFF') {
                return true;
            }
        }
        return false;
    }

    public static void main(String[] args) {
        TestSupport.resetPassed();
        try {
            testPrefParsingAndCycle();
            testLocaleResolution();
            testShortKeyId();
            testDualLanguageStringsAndZeroCjkInEnglish();
            System.out.println("WatchStringsTest: all " + TestSupport.passedCount() + " assertions passed.");
        } finally {
            WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO);
        }
    }

    private static void testPrefParsingAndCycle() {
        TestSupport.assertEquals("null -> AUTO", WatchStrings.LangPref.AUTO, WatchStrings.LangPref.fromId(null));
        TestSupport.assertEquals("empty -> AUTO", WatchStrings.LangPref.AUTO, WatchStrings.LangPref.fromId(""));
        TestSupport.assertEquals("unknown -> AUTO", WatchStrings.LangPref.AUTO, WatchStrings.LangPref.fromId("fr"));
        TestSupport.assertEquals("auto -> AUTO", WatchStrings.LangPref.AUTO, WatchStrings.LangPref.fromId("auto"));
        TestSupport.assertEquals("en -> EN", WatchStrings.LangPref.EN, WatchStrings.LangPref.fromId("en"));
        TestSupport.assertEquals("EN-US -> EN", WatchStrings.LangPref.EN, WatchStrings.LangPref.fromId("EN-US"));
        TestSupport.assertEquals("zh -> ZH", WatchStrings.LangPref.ZH, WatchStrings.LangPref.fromId("zh"));
        TestSupport.assertEquals("zh-CN -> ZH", WatchStrings.LangPref.ZH, WatchStrings.LangPref.fromId("zh-CN"));

        TestSupport.assertEquals("AUTO.next -> EN", WatchStrings.LangPref.EN, WatchStrings.LangPref.AUTO.next());
        TestSupport.assertEquals("EN.next -> ZH", WatchStrings.LangPref.ZH, WatchStrings.LangPref.EN.next());
        TestSupport.assertEquals("ZH.next -> AUTO", WatchStrings.LangPref.AUTO, WatchStrings.LangPref.ZH.next());
    }

    private static void testLocaleResolution() {
        // Auto mode follows OS locale: Chinese -> ZH, all others -> EN
        TestSupport.assertEquals("AUTO + US -> EN", WatchStrings.Lang.EN,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.AUTO, Locale.US));
        TestSupport.assertEquals("AUTO + UK -> EN", WatchStrings.Lang.EN,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.AUTO, Locale.UK));
        TestSupport.assertEquals("AUTO + JAPAN -> EN", WatchStrings.Lang.EN,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.AUTO, Locale.JAPAN));
        TestSupport.assertEquals("AUTO + GERMANY -> EN", WatchStrings.Lang.EN,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.AUTO, Locale.GERMANY));
        TestSupport.assertEquals("AUTO + null -> EN", WatchStrings.Lang.EN,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.AUTO, null));
        TestSupport.assertEquals("AUTO + SIMPLIFIED_CHINESE -> ZH", WatchStrings.Lang.ZH,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.AUTO, Locale.SIMPLIFIED_CHINESE));
        TestSupport.assertEquals("AUTO + TRADITIONAL_CHINESE -> ZH", WatchStrings.Lang.ZH,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.AUTO, Locale.TRADITIONAL_CHINESE));
        TestSupport.assertEquals("AUTO + zh_SG -> ZH", WatchStrings.Lang.ZH,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.AUTO, new Locale("zh", "SG")));

        // Manual overrides ignore OS locale
        TestSupport.assertEquals("EN + CHINA -> EN", WatchStrings.Lang.EN,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.EN, Locale.CHINA));
        TestSupport.assertEquals("ZH + US -> ZH", WatchStrings.Lang.ZH,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.ZH, Locale.US));

        // setLanguagePref(pref, locale) updates active state
        WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO, Locale.SIMPLIFIED_CHINESE);
        TestSupport.assertEquals("activeLang follows ZH locale", WatchStrings.Lang.ZH, WatchStrings.getActiveLang());
        TestSupport.assertEquals("auto ZH chip label", "语言: 自动 (中文)",
                WatchStrings.langChipLabel(WatchStrings.LangPref.AUTO));

        WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO, Locale.US);
        TestSupport.assertEquals("activeLang follows EN locale", WatchStrings.Lang.EN, WatchStrings.getActiveLang());
        TestSupport.assertEquals("auto EN chip label", "Lang: Auto (EN)",
                WatchStrings.langChipLabel(WatchStrings.LangPref.AUTO));
    }

    private static void testShortKeyId() {
        TestSupport.assertEquals("null -> empty", "", WatchStrings.shortKeyId(null));
        TestSupport.assertEquals("empty -> empty", "", WatchStrings.shortKeyId(""));
        TestSupport.assertEquals("short -> unchanged", "AB12", WatchStrings.shortKeyId("AB12"));
        TestSupport.assertEquals("exact 8 chars -> unchanged", "630DCD29", WatchStrings.shortKeyId("630DCD29"));
        TestSupport.assertEquals("longer than 8 chars -> truncated to 8", "630DCD29",
                WatchStrings.shortKeyId("630DCD29AABBCCDD"));
    }

    private static void testDualLanguageStringsAndZeroCjkInEnglish() {
        WatchStrings.Lang en = WatchStrings.Lang.EN;
        WatchStrings.Lang zh = WatchStrings.Lang.ZH;

        // App & Notification
        TestSupport.assertEquals("EN appName", "NOMI Mic", WatchStrings.appName(en));
        TestSupport.assertEquals("ZH appName", "NOMI 麦克风", WatchStrings.appName(zh));
        TestSupport.assertTrue("EN notifChannel has no CJK", !containsCjk(WatchStrings.notifChannelName(en)));
        TestSupport.assertTrue("EN mute action has no CJK", !containsCjk(WatchStrings.notifActionMute(false, en)));
        TestSupport.assertTrue("EN unmute action has no CJK", !containsCjk(WatchStrings.notifActionMute(true, en)));
        TestSupport.assertTrue("EN stop action has no CJK", !containsCjk(WatchStrings.notifActionStop(en)));

        // Modes & Skins
        for (Mode mode : Mode.values()) {
            String enLabel = mode.getLabel(en);
            String zhLabel = mode.getLabel(zh);
            TestSupport.assertTrue("EN mode label non-empty for " + mode, !enLabel.isEmpty() && !containsCjk(enLabel));
            TestSupport.assertTrue("ZH mode label non-empty for " + mode, !zhLabel.isEmpty());
            TestSupport.assertTrue("EN mode waiting has no CJK for " + mode, !containsCjk(mode.getWaitingLabel(en)));
            if (mode != Mode.NONE) {
                TestSupport.assertTrue("EN mode subtitle non-empty for " + mode,
                        !WatchStrings.modeSubtitle(mode, en).isEmpty()
                                && !containsCjk(WatchStrings.modeSubtitle(mode, en)));
            }
        }
        for (Skin skin : Skin.values()) {
            TestSupport.assertTrue("EN skin label has no CJK", !containsCjk(skin.getLabel(en)));
            TestSupport.assertTrue("ZH skin label non-empty", !skin.getLabel(zh).isEmpty());
        }

        // BridgeErrors
        for (BridgeError err : BridgeError.values()) {
            TestSupport.assertTrue("EN error title has no CJK for " + err,
                    !err.getTitle(en).isEmpty() && !containsCjk(err.getTitle(en)));
            TestSupport.assertTrue("EN error message has no CJK for " + err,
                    !err.getMessage(en).isEmpty() && !containsCjk(err.getMessage(en)));
            String enAction = err.getPrimaryActionLabel(en);
            String zhAction = err.getPrimaryActionLabel(zh);
            TestSupport.assertEquals("action nullness matches for " + err, enAction == null, zhAction == null);
            if (enAction != null) {
                TestSupport.assertTrue("EN error action has no CJK for " + err, !containsCjk(enAction));
            }
        }

        // Picker, Face, Pairing, HUD
        String[] enSamples = new String[]{
                WatchStrings.pickerTitle(en),
                WatchStrings.badgeNeedsPair(en),
                WatchStrings.keepScreenOnLabel(true, false, en),
                WatchStrings.keepScreenOnLabel(false, true, en),
                WatchStrings.keepScreenOnLabel(false, false, en),
                WatchStrings.wifiUnpairConfirm(3, en),
                WatchStrings.wifiKeyPaired("AABBCCDD", en),
                WatchStrings.wifiUnpairedHint(en),
                WatchStrings.langChipLabel(WatchStrings.LangPref.AUTO, en),
                WatchStrings.langChipLabel(WatchStrings.LangPref.EN, en),
                WatchStrings.sensorsChipLabel(false, en),
                WatchStrings.sensorsChipLabel(true, en),
                WatchStrings.notifSensorsActiveSuffix(en),
                WatchStrings.pickerFooter(en),
                WatchStrings.gestureHintVolume(en),
                WatchStrings.gestureHintGain(en),
                WatchStrings.muteBanner(true, en),
                WatchStrings.muteBanner(false, en),
                WatchStrings.longPressExit(en),
                WatchStrings.crownVolumeHud(75, en),
                WatchStrings.crownGainHud(24, en),
                WatchStrings.keySyncedBanner("12345678", en),
                WatchStrings.keyMismatchBanner(en),
                WatchStrings.pairingTitle(en),
                WatchStrings.pairingHintDefault(en),
                WatchStrings.pairingHintDeriving(en),
                WatchStrings.pairingErrSixDigits(en),
                WatchStrings.pairingErrServiceNotReady(en),
                WatchStrings.pairingErrInvalidCode(en),
                WatchStrings.pairingErrCanceled(en),
                WatchStrings.pairingBtnUsb(en),
                WatchStrings.pairingBtnBack(en),
                WatchStrings.recoveryBackBtn(en),
                WatchStrings.calibratingEqTitle(en),
                WatchStrings.calibratingEqSublabel(en),
                WatchStrings.calibratingEqStop(en),
                WatchStrings.deskAlertDefaultLabel(Protocol.DESK_ALERT_ERROR, en),
                WatchStrings.deskAlertDefaultLabel(Protocol.DESK_ALERT_DOOR, en),
                WatchStrings.deskAlertDefaultLabel(Protocol.DESK_ALERT_INFO, en),
                WatchStrings.doorAlertTitle(en),
                WatchStrings.doorAlertTapToStop(en),
                WatchStrings.micPermissionRetryMessage(en),
                WatchStrings.micPermissionRetryAction(en),
                WatchStrings.manualAppSettingsGuide(en),
                WatchStrings.manualBluetoothSettingsGuide(en),
                WatchStrings.wifiKeyMismatchMessage("630DCD29", en),
                WatchStrings.wifiKeyMismatchMessage("", en),
        };
        for (String s : enSamples) {
            TestSupport.assertTrue("EN sample non-empty and zero CJK: " + s, s != null && !s.isEmpty() && !containsCjk(s));
        }

        String[] zhSamples = new String[]{
                WatchStrings.calibratingEqTitle(zh),
                WatchStrings.calibratingEqSublabel(zh),
                WatchStrings.calibratingEqStop(zh),
                WatchStrings.deskAlertDefaultLabel(Protocol.DESK_ALERT_ERROR, zh),
                WatchStrings.deskAlertDefaultLabel(Protocol.DESK_ALERT_DOOR, zh),
                WatchStrings.deskAlertDefaultLabel(Protocol.DESK_ALERT_INFO, zh),
                WatchStrings.doorAlertTitle(zh),
                WatchStrings.doorAlertTapToStop(zh),
                WatchStrings.micPermissionRetryMessage(zh),
                WatchStrings.micPermissionRetryAction(zh),
                WatchStrings.manualAppSettingsGuide(zh),
                WatchStrings.manualBluetoothSettingsGuide(zh),
                WatchStrings.wifiKeyMismatchMessage("630DCD29", zh),
                WatchStrings.wifiKeyMismatchMessage("", zh),
        };
        for (String s : zhSamples) {
            TestSupport.assertTrue("ZH sample non-empty: " + s, s != null && !s.isEmpty());
        }

        // Plain-language copy checks while retaining verifiable short pairing IDs for watch/PC comparison
        TestSupport.assertTrue("EN WIFI subtitle removes Echo interlock",
                !WatchStrings.modeSubtitle(Mode.WIFI, en).contains("Echo interlock"));
        TestSupport.assertTrue("ZH WIFI subtitle removes 防回声互锁",
                !WatchStrings.modeSubtitle(Mode.WIFI, zh).contains("互锁"));
        TestSupport.assertTrue("ZH wifiKeyPaired retains verifiable short pairing ID",
                WatchStrings.wifiKeyPaired("630DCD29", zh).contains("630DCD29"));
        TestSupport.assertTrue("EN wifiKeyPaired retains verifiable short pairing ID",
                WatchStrings.wifiKeyPaired("630DCD29", en).contains("630DCD29"));
        TestSupport.assertTrue("ZH wifiKeyMismatchMessage retains verifiable short pairing ID",
                WatchStrings.wifiKeyMismatchMessage("630DCD29AABBCCDD", zh).contains("630DCD29"));
        TestSupport.assertTrue("EN wifiKeyMismatchMessage retains verifiable short pairing ID",
                WatchStrings.wifiKeyMismatchMessage("630DCD29AABBCCDD", en).contains("630DCD29"));
        TestSupport.assertTrue("ZH WIFI_KEY_MISMATCH message avoids asserting PC pairing changed as certainty",
                !WatchStrings.errorMessage(BridgeError.WIFI_KEY_MISMATCH, zh).contains("已变更"));
        TestSupport.assertTrue("EN WIFI_KEY_MISMATCH message avoids asserting PC pairing changed as certainty",
                !WatchStrings.errorMessage(BridgeError.WIFI_KEY_MISMATCH, en).contains("PC pairing changed"));
        TestSupport.assertTrue("ZH keySyncedBanner stays concise on home face",
                !WatchStrings.keySyncedBanner("12345678", zh).contains("12345678"));
        TestSupport.assertTrue("EN keySyncedBanner stays concise on home face",
                !WatchStrings.keySyncedBanner("12345678", en).contains("12345678"));
        TestSupport.assertTrue("ZH pairingHintDeriving removes 派生",
                !WatchStrings.pairingHintDeriving(zh).contains("派生"));
        TestSupport.assertTrue("EN pairingHintDeriving removes Deriving encryption key",
                !WatchStrings.pairingHintDeriving(en).contains("Deriving encryption key"));
        TestSupport.assertTrue("ZH calibratingEqSublabel removes 0.6s 扫频",
                !WatchStrings.calibratingEqSublabel(zh).contains("0.6s 扫频"));
        TestSupport.assertTrue("EN calibratingEqSublabel removes 0.6s sweep",
                !WatchStrings.calibratingEqSublabel(en).contains("0.6s sweep"));
        TestSupport.assertTrue("ZH deskAlertDefaultLabel(ERROR) is localized, not raw English ERROR",
                !WatchStrings.deskAlertDefaultLabel(Protocol.DESK_ALERT_ERROR, zh).equals("ERROR"));
        TestSupport.assertTrue("ZH deskAlertDefaultLabel(DOOR) is localized, not raw English DOOR",
                !WatchStrings.deskAlertDefaultLabel(Protocol.DESK_ALERT_DOOR, zh).equals("DOOR"));
        TestSupport.assertTrue("ZH deskAlertDefaultLabel(INFO) is localized, not raw English ALERT",
                !WatchStrings.deskAlertDefaultLabel(Protocol.DESK_ALERT_INFO, zh).equals("ALERT"));
    }
}
