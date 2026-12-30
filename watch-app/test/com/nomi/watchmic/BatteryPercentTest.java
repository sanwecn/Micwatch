package com.nomi.watchmic;

import android.content.Intent;
import android.os.BatteryManager;

/**
 * Unit tests for AudioBridgeService battery percentage parsing and clamping.
 */
public class BatteryPercentTest {
    public static void main(String[] args) {
        TestSupport.resetPassed();
        testNormalLevels();
        testNullIntentPreservesFallback();
        testMissingExtrasPreserveFallback();
        testNegativeLevelsPreserveFallback();
        testZeroAndNegativeScalePreserveFallback();
        testOutOfRangeClamping();
        System.out.println("BatteryPercentTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static void testNormalLevels() {
        TestSupport.assertEquals("0/100", 0, AudioBridgeService.parseBatteryPercent(0, 100, 100));
        TestSupport.assertEquals("50/100", 50, AudioBridgeService.parseBatteryPercent(50, 100, 100));
        TestSupport.assertEquals("100/100", 100, AudioBridgeService.parseBatteryPercent(100, 100, 80));
        TestSupport.assertEquals("non-100 scale 42/200", 21, AudioBridgeService.parseBatteryPercent(42, 200, 100));
        TestSupport.assertEquals("non-100 scale 3/4", 75, AudioBridgeService.parseBatteryPercent(3, 4, 100));

        Intent bi = new Intent(Intent.ACTION_BATTERY_CHANGED)
                .putExtra(BatteryManager.EXTRA_LEVEL, 73)
                .putExtra(BatteryManager.EXTRA_SCALE, 100);
        TestSupport.assertEquals("intent 73/100", 73, AudioBridgeService.parseBatteryPercent(bi, 100));

        Intent scaled = new Intent(Intent.ACTION_BATTERY_CHANGED)
                .putExtra(BatteryManager.EXTRA_LEVEL, 150)
                .putExtra(BatteryManager.EXTRA_SCALE, 200);
        TestSupport.assertEquals("intent 150/200", 75, AudioBridgeService.parseBatteryPercent(scaled, 100));
    }

    private static void testNullIntentPreservesFallback() {
        TestSupport.assertEquals("null intent initial fallback 100",
                100, AudioBridgeService.parseBatteryPercent((Intent) null, 100));
        TestSupport.assertEquals("null intent last valid fallback 64",
                64, AudioBridgeService.parseBatteryPercent((Intent) null, 64));
    }

    private static void testMissingExtrasPreserveFallback() {
        Intent empty = new Intent(Intent.ACTION_BATTERY_CHANGED);
        TestSupport.assertEquals("missing extras initial fallback",
                100, AudioBridgeService.parseBatteryPercent(empty, 100));
        TestSupport.assertEquals("missing extras last valid fallback",
                47, AudioBridgeService.parseBatteryPercent(empty, 47));

        Intent levelOnly = new Intent(Intent.ACTION_BATTERY_CHANGED)
                .putExtra(BatteryManager.EXTRA_LEVEL, 82);
        TestSupport.assertEquals("missing scale defaults to 100",
                82, AudioBridgeService.parseBatteryPercent(levelOnly, 100));
    }

    private static void testNegativeLevelsPreserveFallback() {
        TestSupport.assertEquals("negative level -1", 100, AudioBridgeService.parseBatteryPercent(-1, 100, 100));
        TestSupport.assertEquals("negative level -50 preserves last valid",
                55, AudioBridgeService.parseBatteryPercent(-50, 100, 55));

        Intent neg = new Intent(Intent.ACTION_BATTERY_CHANGED)
                .putExtra(BatteryManager.EXTRA_LEVEL, -1)
                .putExtra(BatteryManager.EXTRA_SCALE, 100);
        TestSupport.assertEquals("intent negative level", 55, AudioBridgeService.parseBatteryPercent(neg, 55));
    }

    private static void testZeroAndNegativeScalePreserveFallback() {
        TestSupport.assertEquals("zero scale", 100, AudioBridgeService.parseBatteryPercent(50, 0, 100));
        TestSupport.assertEquals("zero scale preserves last valid",
                62, AudioBridgeService.parseBatteryPercent(50, 0, 62));
        TestSupport.assertEquals("negative scale", 62, AudioBridgeService.parseBatteryPercent(50, -10, 62));

        Intent zeroScale = new Intent(Intent.ACTION_BATTERY_CHANGED)
                .putExtra(BatteryManager.EXTRA_LEVEL, 50)
                .putExtra(BatteryManager.EXTRA_SCALE, 0);
        TestSupport.assertEquals("intent zero scale", 62, AudioBridgeService.parseBatteryPercent(zeroScale, 62));
    }

    private static void testOutOfRangeClamping() {
        TestSupport.assertEquals("150/100 clamps to 100",
                100, AudioBridgeService.parseBatteryPercent(150, 100, 50));
        TestSupport.assertEquals("Integer.MAX_VALUE/1 clamps to 100 without overflow",
                100, AudioBridgeService.parseBatteryPercent(Integer.MAX_VALUE, 1, 50));

        Intent over = new Intent(Intent.ACTION_BATTERY_CHANGED)
                .putExtra(BatteryManager.EXTRA_LEVEL, 120)
                .putExtra(BatteryManager.EXTRA_SCALE, 100);
        TestSupport.assertEquals("intent 120/100 clamps to 100",
                100, AudioBridgeService.parseBatteryPercent(over, 50));
    }
}
