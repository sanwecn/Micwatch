package com.nomi.watchmic;

/**
 * Unit tests for contextual gesture hint copy, single-tap/onboarding timing,
 * long-press ring/label thresholds, fade visibility, and mute banner copy.
 */
public class GestureHintLogicTest {
    private static int passed = 0;

    private static void assertEquals(String name, String expected, String actual) {
        if (!expected.equals(actual)) {
            throw new AssertionError(name + ": expected '" + expected + "', got '" + actual + "'");
        }
        passed++;
    }

    private static void assertEquals(String name, boolean expected, boolean actual) {
        if (expected != actual) {
            throw new AssertionError(name + ": expected " + expected + ", got " + actual);
        }
        passed++;
    }

    private static void assertNear(String name, float expected, float actual, float eps) {
        if (Math.abs(expected - actual) > eps) {
            throw new AssertionError(name + ": expected " + expected + " +/- " + eps + ", got " + actual);
        }
        passed++;
    }

    public static void main(String[] args) {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        testModeAdaptiveGestureHintCopy();
        testMuteBannerCopy();
        testEnglishGestureHintAndMuteBannerCopy();
        testSingleTapHintTiming();
        testOnboardingHintAfterWaveHello();
        testLongPressRingAndLabelThresholds();
        testFadeVisibilityReturnsToZero();
        System.out.println("GestureHintLogicTest: all " + passed + " assertions passed.");
    }

    private static void testEnglishGestureHintAndMuteBannerCopy() {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.EN);
        try {
            assertEquals("EN Wi-Fi duplex hint",
                    "2x tap mute · Hold exit · Crown vol",
                    NomiFaceView.getGestureHintText(Mode.WIFI, true));
            assertEquals("EN USB gain hint",
                    "2x tap mute · Hold exit · Crown gain",
                    NomiFaceView.getGestureHintText(Mode.USB));
            assertEquals("EN muted banner", "Muted", NomiFaceView.getMuteBannerText(true));
            assertEquals("EN unmuted banner", "Unmuted", NomiFaceView.getMuteBannerText(false));
        } finally {
            WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        }
    }

    private static void testModeAdaptiveGestureHintCopy() {
        assertEquals("Wi-Fi duplex mode adapts crown label to volume",
                "双击静音 · 长按退出 · 表冠调音量",
                NomiFaceView.getGestureHintText(Mode.WIFI));
        assertEquals("Wi-Fi mode with active duplex adapts crown label to volume",
                "双击静音 · 长按退出 · 表冠调音量",
                NomiFaceView.getGestureHintText(Mode.WIFI, true));
        assertEquals("Wi-Fi mode with inactive duplex adapts crown label to gain",
                "双击静音 · 长按退出 · 表冠调增益",
                NomiFaceView.getGestureHintText(Mode.WIFI, false));
        assertEquals("USB mode adapts crown label to gain",
                "双击静音 · 长按退出 · 表冠调增益",
                NomiFaceView.getGestureHintText(Mode.USB));
        assertEquals("Wi-Fi mic-only mode adapts crown label to gain",
                "双击静音 · 长按退出 · 表冠调增益",
                NomiFaceView.getGestureHintText(Mode.WIFI_MIC));
        assertEquals("Wi-Fi mic-only mode ignores duplex flag for hint",
                "双击静音 · 长按退出 · 表冠调增益",
                NomiFaceView.getGestureHintText(Mode.WIFI_MIC, true));
        assertEquals("Bluetooth mode adapts crown label to gain",
                "双击静音 · 长按退出 · 表冠调增益",
                NomiFaceView.getGestureHintText(Mode.BLUETOOTH));
    }

    private static void testMuteBannerCopy() {
        assertEquals("Muted banner text", "已静音", NomiFaceView.getMuteBannerText(true));
        assertEquals("Unmuted banner text", "已取消静音", NomiFaceView.getMuteBannerText(false));
    }

    private static void testSingleTapHintTiming() {
        long tapUp = 1000L;
        // Within 340ms double-tap window: must not trigger yet
        assertEquals("within window (0ms)", false,
                NomiFaceView.shouldTriggerSingleTapHint(true, false, tapUp, tapUp));
        assertEquals("at boundary (340ms)", false,
                NomiFaceView.shouldTriggerSingleTapHint(true, false, tapUp, tapUp + 340L));
        // Past 340ms while second finger is down: must not trigger
        assertEquals("past window but pointer down", false,
                NomiFaceView.shouldTriggerSingleTapHint(true, true, tapUp, tapUp + 360L));
        // Past 340ms with no second tap: triggers 2.6s hint
        assertEquals("past window (341ms) triggers", true,
                NomiFaceView.shouldTriggerSingleTapHint(true, false, tapUp, tapUp + 341L));
        // Suppressed by double tap (singleTapPending == false)
        assertEquals("suppressed after double tap", false,
                NomiFaceView.shouldTriggerSingleTapHint(false, false, tapUp, tapUp + 500L));
    }

    private static void testOnboardingHintAfterWaveHello() {
        long waveEnd = 5000L;
        assertEquals("does not fire before wave-hello ends", false,
                NomiFaceView.shouldTriggerOnboardingHint(4000L, true, 4900L, waveEnd, 0.5f));
        assertEquals("does not fire while waveBlend still fading", false,
                NomiFaceView.shouldTriggerOnboardingHint(4000L, true, 5100L, waveEnd, 0.15f));
        assertEquals("does not fire when disconnected", false,
                NomiFaceView.shouldTriggerOnboardingHint(4000L, false, 5200L, waveEnd, 0.0f));
        assertEquals("does not fire when already consumed", false,
                NomiFaceView.shouldTriggerOnboardingHint(0L, true, 5200L, waveEnd, 0.0f));
        assertEquals("fires once connected and wave-hello finished", true,
                NomiFaceView.shouldTriggerOnboardingHint(4000L, true, 5200L, waveEnd, 0.02f));
    }

    private static void testLongPressRingAndLabelThresholds() {
        long down = 2000L;
        assertNear("not holding", -1f,
                NomiFaceView.computeLongPressProgress(false, false, down, down + 400L), 1e-5f);
        assertNear("already triggered", -1f,
                NomiFaceView.computeLongPressProgress(true, true, down, down + 400L), 1e-5f);
        assertNear("at 180ms threshold (not yet shown)", -1f,
                NomiFaceView.computeLongPressProgress(true, false, down, down + 180L), 1e-5f);
        assertNear("mid-hold 450ms -> 0.5 progress", 0.5f,
                NomiFaceView.computeLongPressProgress(true, false, down, down + 450L), 1e-3f);
        assertNear("full hold 720ms -> 1.0 progress", 1.0f,
                NomiFaceView.computeLongPressProgress(true, false, down, down + 720L), 1e-5f);
        assertNear("past 720ms clamps to 1.0", 1.0f,
                NomiFaceView.computeLongPressProgress(true, false, down, down + 900L), 1e-5f);
    }

    private static void testFadeVisibilityReturnsToZero() {
        long start = 1000L;
        long expire = start + NomiFaceView.SINGLE_TAP_HINT_DURATION_MS; // 3600ms
        assertNear("fade in start", 0f,
                NomiFaceView.computeFadeVisibility(start, start, expire, 220f, 450f), 1e-5f);
        assertNear("fade in halfway", 0.5f,
                NomiFaceView.computeFadeVisibility(start + 110L, start, expire, 220f, 450f), 1e-3f);
        assertNear("steady plateau", 1.0f,
                NomiFaceView.computeFadeVisibility(start + 1000L, start, expire, 220f, 450f), 1e-5f);
        assertNear("fade out halfway", 0.5f,
                NomiFaceView.computeFadeVisibility(expire - 225L, start, expire, 220f, 450f), 1e-3f);
        assertNear("at expiry returns to 0 (pure black)", 0f,
                NomiFaceView.computeFadeVisibility(expire, start, expire, 220f, 450f), 1e-5f);
        assertNear("past expiry stays 0", 0f,
                NomiFaceView.computeFadeVisibility(expire + 500L, start, expire, 220f, 450f), 1e-5f);
    }
}
