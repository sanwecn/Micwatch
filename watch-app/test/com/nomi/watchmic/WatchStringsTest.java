package com.nomi.watchmic;

import java.util.Locale;

/**
 * Unit tests for WatchStrings locale resolution, preference persistence parsing,
 * language cycling, and English/Chinese string completeness.
 */
public class WatchStringsTest {
    private static int passed = 0;

    private static void assertTrue(String name, boolean cond) {
        if (!cond) {
            throw new AssertionError("FAILED: " + name);
        }
        passed++;
    }

    private static void assertEquals(String name, Object expected, Object actual) {
        if (expected == null ? actual != null : !expected.equals(actual)) {
            throw new AssertionError(name + ": expected [" + expected + "], got [" + actual + "]");
        }
        passed++;
    }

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
        try {
            testPrefParsingAndCycle();
            testLocaleResolution();
            testDualLanguageStringsAndZeroCjkInEnglish();
            System.out.println("WatchStringsTest: all " + passed + " assertions passed.");
        } finally {
            WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO);
        }
    }

    private static void testPrefParsingAndCycle() {
        assertEquals("null -> AUTO", WatchStrings.LangPref.AUTO, WatchStrings.LangPref.fromId(null));
        assertEquals("empty -> AUTO", WatchStrings.LangPref.AUTO, WatchStrings.LangPref.fromId(""));
        assertEquals("unknown -> AUTO", WatchStrings.LangPref.AUTO, WatchStrings.LangPref.fromId("fr"));
        assertEquals("auto -> AUTO", WatchStrings.LangPref.AUTO, WatchStrings.LangPref.fromId("auto"));
        assertEquals("en -> EN", WatchStrings.LangPref.EN, WatchStrings.LangPref.fromId("en"));
        assertEquals("EN-US -> EN", WatchStrings.LangPref.EN, WatchStrings.LangPref.fromId("EN-US"));
        assertEquals("zh -> ZH", WatchStrings.LangPref.ZH, WatchStrings.LangPref.fromId("zh"));
        assertEquals("zh-CN -> ZH", WatchStrings.LangPref.ZH, WatchStrings.LangPref.fromId("zh-CN"));

        assertEquals("AUTO.next -> EN", WatchStrings.LangPref.EN, WatchStrings.LangPref.AUTO.next());
        assertEquals("EN.next -> ZH", WatchStrings.LangPref.ZH, WatchStrings.LangPref.EN.next());
        assertEquals("ZH.next -> AUTO", WatchStrings.LangPref.AUTO, WatchStrings.LangPref.ZH.next());
    }

    private static void testLocaleResolution() {
        // Auto mode follows OS locale: Chinese -> ZH, all others -> EN
        assertEquals("AUTO + US -> EN", WatchStrings.Lang.EN,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.AUTO, Locale.US));
        assertEquals("AUTO + UK -> EN", WatchStrings.Lang.EN,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.AUTO, Locale.UK));
        assertEquals("AUTO + JAPAN -> EN", WatchStrings.Lang.EN,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.AUTO, Locale.JAPAN));
        assertEquals("AUTO + GERMANY -> EN", WatchStrings.Lang.EN,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.AUTO, Locale.GERMANY));
        assertEquals("AUTO + null -> EN", WatchStrings.Lang.EN,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.AUTO, null));
        assertEquals("AUTO + SIMPLIFIED_CHINESE -> ZH", WatchStrings.Lang.ZH,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.AUTO, Locale.SIMPLIFIED_CHINESE));
        assertEquals("AUTO + TRADITIONAL_CHINESE -> ZH", WatchStrings.Lang.ZH,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.AUTO, Locale.TRADITIONAL_CHINESE));
        assertEquals("AUTO + zh_SG -> ZH", WatchStrings.Lang.ZH,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.AUTO, new Locale("zh", "SG")));

        // Manual overrides ignore OS locale
        assertEquals("EN + CHINA -> EN", WatchStrings.Lang.EN,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.EN, Locale.CHINA));
        assertEquals("ZH + US -> ZH", WatchStrings.Lang.ZH,
                WatchStrings.resolveLanguage(WatchStrings.LangPref.ZH, Locale.US));

        // setLanguagePref(pref, locale) updates active state
        WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO, Locale.SIMPLIFIED_CHINESE);
        assertEquals("activeLang follows ZH locale", WatchStrings.Lang.ZH, WatchStrings.getActiveLang());
        assertEquals("auto ZH chip label", "语言: 自动 (中文)",
                WatchStrings.langChipLabel(WatchStrings.LangPref.AUTO));

        WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO, Locale.US);
        assertEquals("activeLang follows EN locale", WatchStrings.Lang.EN, WatchStrings.getActiveLang());
        assertEquals("auto EN chip label", "Lang: Auto (EN)",
                WatchStrings.langChipLabel(WatchStrings.LangPref.AUTO));
    }

    private static void testDualLanguageStringsAndZeroCjkInEnglish() {
        WatchStrings.Lang en = WatchStrings.Lang.EN;
        WatchStrings.Lang zh = WatchStrings.Lang.ZH;

        // App & Notification
        assertEquals("EN appName", "NOMI Mic", WatchStrings.appName(en));
        assertEquals("ZH appName", "NOMI 麦克风", WatchStrings.appName(zh));
        assertTrue("EN notifChannel has no CJK", !containsCjk(WatchStrings.notifChannelName(en)));
        assertTrue("EN mute action has no CJK", !containsCjk(WatchStrings.notifActionMute(false, en)));
        assertTrue("EN unmute action has no CJK", !containsCjk(WatchStrings.notifActionMute(true, en)));
        assertTrue("EN stop action has no CJK", !containsCjk(WatchStrings.notifActionStop(en)));

        // Modes & Skins
        for (Mode mode : Mode.values()) {
            String enLabel = mode.getLabel(en);
            String zhLabel = mode.getLabel(zh);
            assertTrue("EN mode label non-empty for " + mode, !enLabel.isEmpty() && !containsCjk(enLabel));
            assertTrue("ZH mode label non-empty for " + mode, !zhLabel.isEmpty());
            assertTrue("EN mode waiting has no CJK for " + mode, !containsCjk(mode.getWaitingLabel(en)));
            if (mode != Mode.NONE) {
                assertTrue("EN mode subtitle non-empty for " + mode,
                        !WatchStrings.modeSubtitle(mode, en).isEmpty()
                                && !containsCjk(WatchStrings.modeSubtitle(mode, en)));
            }
        }
        for (Skin skin : Skin.values()) {
            assertTrue("EN skin label has no CJK", !containsCjk(skin.getLabel(en)));
            assertTrue("ZH skin label non-empty", !skin.getLabel(zh).isEmpty());
        }

        // BridgeErrors
        for (BridgeError err : BridgeError.values()) {
            assertTrue("EN error title has no CJK for " + err,
                    !err.getTitle(en).isEmpty() && !containsCjk(err.getTitle(en)));
            assertTrue("EN error message has no CJK for " + err,
                    !err.getMessage(en).isEmpty() && !containsCjk(err.getMessage(en)));
            String enAction = err.getPrimaryActionLabel(en);
            String zhAction = err.getPrimaryActionLabel(zh);
            assertEquals("action nullness matches for " + err, enAction == null, zhAction == null);
            if (enAction != null) {
                assertTrue("EN error action has no CJK for " + err, !containsCjk(enAction));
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
            assertTrue("EN sample non-empty and zero CJK: " + s, s != null && !s.isEmpty() && !containsCjk(s));
        }
    }
}
