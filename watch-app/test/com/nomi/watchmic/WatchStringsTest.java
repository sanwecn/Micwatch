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
            testDualLanguageStringsAndZeroCjkInEnglish();
            testPlainLanguageStringsAndSectionHeaders();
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
                WatchStrings.pickerSectionModes(en),
                WatchStrings.pickerSectionSettings(en),
                WatchStrings.badgeNeedsPair(en),
                WatchStrings.keepScreenOnLabel(true, false, en),
                WatchStrings.keepScreenOnLabel(false, true, en),
                WatchStrings.keepScreenOnLabel(false, false, en),
                WatchStrings.wifiUnpairConfirm(3, en),
                WatchStrings.wifiKeyPaired("AABBCCDD", en),
                WatchStrings.wifiUnpairedHint(en),
                WatchStrings.langChipLabel(WatchStrings.LangPref.AUTO, en),
                WatchStrings.langChipLabel(WatchStrings.LangPref.EN, en),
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
        };
        for (String s : enSamples) {
            TestSupport.assertTrue("EN sample non-empty and zero CJK: " + s, s != null && !s.isEmpty() && !containsCjk(s));
        }
    }

    private static void testPlainLanguageStringsAndSectionHeaders() {
        WatchStrings.Lang en = WatchStrings.Lang.EN;
        WatchStrings.Lang zh = WatchStrings.Lang.ZH;

        TestSupport.assertEquals("EN modes section header", "MODES", WatchStrings.pickerSectionModes(en));
        TestSupport.assertEquals("ZH modes section header", "模式", WatchStrings.pickerSectionModes(zh));
        TestSupport.assertEquals("EN settings section header", "SETTINGS", WatchStrings.pickerSectionSettings(en));
        TestSupport.assertEquals("ZH settings section header", "设置", WatchStrings.pickerSectionSettings(zh));

        TestSupport.assertEquals("EN WIFI subtitle plain language", "2-way talk · No echo", WatchStrings.modeSubtitle(Mode.WIFI, en));
        TestSupport.assertEquals("ZH WIFI subtitle plain language", "双向听+说 · 防回声", WatchStrings.modeSubtitle(Mode.WIFI, zh));
        TestSupport.assertTrue("EN WIFI subtitle omits Echo interlock",
                !WatchStrings.modeSubtitle(Mode.WIFI, en).contains("Echo interlock"));

        String enPaired = WatchStrings.wifiKeyPaired("AABBCCDD", en);
        String zhPaired = WatchStrings.wifiKeyPaired("AABBCCDD", zh);
        TestSupport.assertTrue("EN paired picker label omits raw 8-hex key ID", !enPaired.contains("AABBCCDD"));
        TestSupport.assertTrue("ZH paired picker label omits raw 8-hex key ID", !zhPaired.contains("AABBCCDD"));
        TestSupport.assertEquals("EN paired picker label", "Wi-Fi Paired · Unpair", enPaired);
        TestSupport.assertEquals("ZH paired picker label", "Wi-Fi 已配对 · 取消配对", zhPaired);

        TestSupport.assertEquals("EN unpaired picker label", "Pair Wi-Fi · Code or USB", WatchStrings.wifiUnpairedHint(en));
        TestSupport.assertEquals("ZH unpaired picker label", "配对 Wi-Fi · 配对码或 USB", WatchStrings.wifiUnpairedHint(zh));

        TestSupport.assertTrue("EN pairing busy hint avoids cryptographic jargon",
                !WatchStrings.pairingHintDeriving(en).contains("Deriving encryption key"));
        TestSupport.assertTrue("ZH pairing busy hint avoids cryptographic jargon",
                !WatchStrings.pairingHintDeriving(zh).contains("派生加密密钥"));

        TestSupport.assertTrue("EN audio error title avoids Audio Init Failed",
                !WatchStrings.errorTitle(BridgeError.AUDIO_INIT_FAILED, en).contains("Audio Init Failed"));
        TestSupport.assertTrue("EN network error message avoids port init failed",
                !WatchStrings.errorMessage(BridgeError.NETWORK_BIND_FAILED, en).contains("port init failed"));
    }
}
