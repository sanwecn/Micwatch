package com.nomi.watchmic;

/**
 * Unit tests for contextual gesture hint copy, single-tap/onboarding timing,
 * long-press ring/label thresholds, fade visibility, and mute banner copy.
 */
public class GestureHintLogicTest {
    public static void main(String[] args) {
        TestSupport.resetPassed();
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        testModeAdaptiveGestureHintCopy();
        testMuteBannerCopy();
        testEnglishGestureHintAndMuteBannerCopy();
        testSingleTapHintTiming();
        testOnboardingHintAfterWaveHello();
        testLongPressRingAndLabelThresholds();
        testFadeVisibilityReturnsToZero();
        testWifiDuplexDowngradedPredicateBoundaries();
        testWifiDuplexTransitionBannerResolution();
        System.out.println("GestureHintLogicTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static void testEnglishGestureHintAndMuteBannerCopy() {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.EN);
        try {
            TestSupport.assertEquals("EN Wi-Fi duplex hint",
                    "2x tap mute · Hold exit · Crown vol",
                    NomiFaceView.getGestureHintText(Mode.WIFI, true));
            TestSupport.assertEquals("EN USB gain hint",
                    "2x tap mute · Hold exit · Crown gain",
                    NomiFaceView.getGestureHintText(Mode.USB));
            TestSupport.assertEquals("EN muted banner", "Muted", NomiFaceView.getMuteBannerText(true));
            TestSupport.assertEquals("EN unmuted banner", "Unmuted", NomiFaceView.getMuteBannerText(false));
        } finally {
            WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        }
    }

    private static void testModeAdaptiveGestureHintCopy() {
        TestSupport.assertEquals("Wi-Fi duplex mode adapts crown label to volume",
                "双击静音 · 长按退出 · 表冠调音量",
                NomiFaceView.getGestureHintText(Mode.WIFI));
        TestSupport.assertEquals("Wi-Fi mode with active duplex adapts crown label to volume",
                "双击静音 · 长按退出 · 表冠调音量",
                NomiFaceView.getGestureHintText(Mode.WIFI, true));
        TestSupport.assertEquals("Wi-Fi mode with inactive duplex adapts crown label to gain",
                "双击静音 · 长按退出 · 表冠调增益",
                NomiFaceView.getGestureHintText(Mode.WIFI, false));
        TestSupport.assertEquals("USB mode adapts crown label to gain",
                "双击静音 · 长按退出 · 表冠调增益",
                NomiFaceView.getGestureHintText(Mode.USB));
        TestSupport.assertEquals("Wi-Fi mic-only mode adapts crown label to gain",
                "双击静音 · 长按退出 · 表冠调增益",
                NomiFaceView.getGestureHintText(Mode.WIFI_MIC));
        TestSupport.assertEquals("Wi-Fi mic-only mode ignores duplex flag for hint",
                "双击静音 · 长按退出 · 表冠调增益",
                NomiFaceView.getGestureHintText(Mode.WIFI_MIC, true));
        TestSupport.assertEquals("Bluetooth mode adapts crown label to gain",
                "双击静音 · 长按退出 · 表冠调增益",
                NomiFaceView.getGestureHintText(Mode.BLUETOOTH));
    }

    private static void testMuteBannerCopy() {
        TestSupport.assertEquals("Muted banner text", "已静音", NomiFaceView.getMuteBannerText(true));
        TestSupport.assertEquals("Unmuted banner text", "已取消静音", NomiFaceView.getMuteBannerText(false));
    }

    private static void testSingleTapHintTiming() {
        long tapUp = 1000L;
        // Within 340ms double-tap window: must not trigger yet
        TestSupport.assertEquals("within window (0ms)", false,
                NomiFaceView.shouldTriggerSingleTapHint(true, false, tapUp, tapUp));
        TestSupport.assertEquals("at boundary (340ms)", false,
                NomiFaceView.shouldTriggerSingleTapHint(true, false, tapUp, tapUp + 340L));
        // Past 340ms while second finger is down: must not trigger
        TestSupport.assertEquals("past window but pointer down", false,
                NomiFaceView.shouldTriggerSingleTapHint(true, true, tapUp, tapUp + 360L));
        // Past 340ms with no second tap: triggers 2.6s hint
        TestSupport.assertEquals("past window (341ms) triggers", true,
                NomiFaceView.shouldTriggerSingleTapHint(true, false, tapUp, tapUp + 341L));
        // Suppressed by double tap (singleTapPending == false)
        TestSupport.assertEquals("suppressed after double tap", false,
                NomiFaceView.shouldTriggerSingleTapHint(false, false, tapUp, tapUp + 500L));
    }

    private static void testOnboardingHintAfterWaveHello() {
        long waveEnd = 5000L;
        TestSupport.assertEquals("does not fire before wave-hello ends", false,
                NomiFaceView.shouldTriggerOnboardingHint(4000L, true, 4900L, waveEnd, 0.5f));
        TestSupport.assertEquals("does not fire while waveBlend still fading", false,
                NomiFaceView.shouldTriggerOnboardingHint(4000L, true, 5100L, waveEnd, 0.15f));
        TestSupport.assertEquals("does not fire when disconnected", false,
                NomiFaceView.shouldTriggerOnboardingHint(4000L, false, 5200L, waveEnd, 0.0f));
        TestSupport.assertEquals("does not fire when already consumed", false,
                NomiFaceView.shouldTriggerOnboardingHint(0L, true, 5200L, waveEnd, 0.0f));
        TestSupport.assertEquals("fires once connected and wave-hello finished", true,
                NomiFaceView.shouldTriggerOnboardingHint(4000L, true, 5200L, waveEnd, 0.02f));
    }

    private static void testLongPressRingAndLabelThresholds() {
        long down = 2000L;
        TestSupport.assertFloatNear("not holding", -1f,
                NomiFaceView.computeLongPressProgress(false, false, down, down + 400L), 1e-5f);
        TestSupport.assertFloatNear("already triggered", -1f,
                NomiFaceView.computeLongPressProgress(true, true, down, down + 400L), 1e-5f);
        TestSupport.assertFloatNear("at 180ms threshold (not yet shown)", -1f,
                NomiFaceView.computeLongPressProgress(true, false, down, down + 180L), 1e-5f);
        TestSupport.assertFloatNear("mid-hold 450ms -> 0.5 progress", 0.5f,
                NomiFaceView.computeLongPressProgress(true, false, down, down + 450L), 1e-3f);
        TestSupport.assertFloatNear("full hold 720ms -> 1.0 progress", 1.0f,
                NomiFaceView.computeLongPressProgress(true, false, down, down + 720L), 1e-5f);
        TestSupport.assertFloatNear("past 720ms clamps to 1.0", 1.0f,
                NomiFaceView.computeLongPressProgress(true, false, down, down + 900L), 1e-5f);
    }

    private static void testFadeVisibilityReturnsToZero() {
        long start = 1000L;
        long expire = start + NomiFaceView.SINGLE_TAP_HINT_DURATION_MS; // 3600ms
        TestSupport.assertFloatNear("fade in start", 0f,
                NomiFaceView.computeFadeVisibility(start, start, expire, 220f, 450f), 1e-5f);
        TestSupport.assertFloatNear("fade in halfway", 0.5f,
                NomiFaceView.computeFadeVisibility(start + 110L, start, expire, 220f, 450f), 1e-3f);
        TestSupport.assertFloatNear("steady plateau", 1.0f,
                NomiFaceView.computeFadeVisibility(start + 1000L, start, expire, 220f, 450f), 1e-5f);
        TestSupport.assertFloatNear("fade out halfway", 0.5f,
                NomiFaceView.computeFadeVisibility(expire - 225L, start, expire, 220f, 450f), 1e-3f);
        TestSupport.assertFloatNear("at expiry returns to 0 (pure black)", 0f,
                NomiFaceView.computeFadeVisibility(expire, start, expire, 220f, 450f), 1e-5f);
        TestSupport.assertFloatNear("past expiry stays 0", 0f,
                NomiFaceView.computeFadeVisibility(expire + 500L, start, expire, 220f, 450f), 1e-5f);
    }

    private static void testWifiDuplexDowngradedPredicateBoundaries() {
        // Only Mode.WIFI && connected && !wifiDuplexActive returns true
        TestSupport.assertEquals("WIFI connected downgraded -> true", true,
                NomiFaceView.isEffectiveWifiDuplexDowngraded(Mode.WIFI, true, false));
        TestSupport.assertEquals("WIFI connected duplex active -> false", false,
                NomiFaceView.isEffectiveWifiDuplexDowngraded(Mode.WIFI, true, true));
        TestSupport.assertEquals("WIFI disconnected downgraded -> false", false,
                NomiFaceView.isEffectiveWifiDuplexDowngraded(Mode.WIFI, false, false));
        TestSupport.assertEquals("WIFI disconnected duplex active -> false", false,
                NomiFaceView.isEffectiveWifiDuplexDowngraded(Mode.WIFI, false, true));

        for (Mode nonWifi : new Mode[]{Mode.NONE, Mode.USB, Mode.WIFI_MIC, Mode.BLUETOOTH, null}) {
            TestSupport.assertEquals("non-WIFI connected !duplex -> false (" + nonWifi + ")", false,
                    NomiFaceView.isEffectiveWifiDuplexDowngraded(nonWifi, true, false));
            TestSupport.assertEquals("non-WIFI connected duplex -> false (" + nonWifi + ")", false,
                    NomiFaceView.isEffectiveWifiDuplexDowngraded(nonWifi, true, true));
            TestSupport.assertEquals("non-WIFI disconnected !duplex -> false (" + nonWifi + ")", false,
                    NomiFaceView.isEffectiveWifiDuplexDowngraded(nonWifi, false, false));
        }
    }

    private static void testWifiDuplexTransitionBannerResolution() {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        try {
            TestSupport.assertEquals("ZH WIFI true->false shows downgraded banner",
                    WatchStrings.wifiDuplexDowngradedBanner(WatchStrings.Lang.ZH),
                    NomiFaceView.resolveWifiDuplexTransitionBanner(Mode.WIFI, true, false, true));
            TestSupport.assertEquals("ZH WIFI false->true connected shows restored banner",
                    WatchStrings.wifiDuplexRestoredBanner(WatchStrings.Lang.ZH),
                    NomiFaceView.resolveWifiDuplexTransitionBanner(Mode.WIFI, false, true, true));
            TestSupport.assertEquals("WIFI false->true disconnected suppresses restored banner",
                    null,
                    NomiFaceView.resolveWifiDuplexTransitionBanner(Mode.WIFI, false, true, false));
            TestSupport.assertEquals("WIFI duplicate false->false suppresses banner",
                    null,
                    NomiFaceView.resolveWifiDuplexTransitionBanner(Mode.WIFI, false, false, true));
            TestSupport.assertEquals("WIFI duplicate true->true suppresses banner",
                    null,
                    NomiFaceView.resolveWifiDuplexTransitionBanner(Mode.WIFI, true, true, true));
            TestSupport.assertEquals("WIFI_MIC transition suppresses banner",
                    null,
                    NomiFaceView.resolveWifiDuplexTransitionBanner(Mode.WIFI_MIC, true, false, true));
            TestSupport.assertEquals("USB transition suppresses banner",
                    null,
                    NomiFaceView.resolveWifiDuplexTransitionBanner(Mode.USB, false, true, true));

            WatchStrings.setActiveLangForTest(WatchStrings.Lang.EN);
            TestSupport.assertEquals("EN WIFI true->false shows downgraded banner",
                    WatchStrings.wifiDuplexDowngradedBanner(WatchStrings.Lang.EN),
                    NomiFaceView.resolveWifiDuplexTransitionBanner(Mode.WIFI, true, false, true));
            TestSupport.assertEquals("EN WIFI false->true connected shows restored banner",
                    WatchStrings.wifiDuplexRestoredBanner(WatchStrings.Lang.EN),
                    NomiFaceView.resolveWifiDuplexTransitionBanner(Mode.WIFI, false, true, true));
        } finally {
            WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        }
    }
}
