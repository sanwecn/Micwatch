package com.nomi.watchmic;

/**
 * JVM unit tests verifying round/square watch layout geometry, chin insets,
 * density-scaled touch thresholds, clamped overlay SP sizing, and bounded
 * BloubCloudRenderer speaking aura extents across 368x448, 384x384, and 450x450 displays.
 */
public class WatchLayoutGeometryTest {

    private static int passed = 0;

    private static void assertTrue(String name, boolean condition) {
        if (!condition) {
            throw new AssertionError("Assertion failed [" + name + "]");
        }
        passed++;
    }

    private static void assertEquals(String name, int expected, int actual) {
        if (expected != actual) {
            throw new AssertionError(name + ": expected " + expected + ", got " + actual);
        }
        passed++;
    }

    private static void assertFloatNear(String name, float expected, float actual, float eps) {
        if (Math.abs(expected - actual) > eps) {
            throw new AssertionError(name + ": expected " + expected + " (+/- " + eps + "), got " + actual);
        }
        passed++;
    }

    public static void main(String[] args) {
        testModePickerSafePaddingSquareAndRound();
        testModePickerChinInsetsAndEdgeDimensions();
        testNomiTouchThresholdsDensityScaling();
        testNomiOverlaySpClamping();
        testNomiBottomTextBaselineSquareRoundAndChin();
        testNomiRoundHudArcRadius();
        testBloubAuraRadiusBoundedAcrossDisplays();
        testBloubAuraEdgeDimensions();
        System.out.println("WatchLayoutGeometryTest: all " + passed + " assertions passed.");
    }

    private static void testModePickerSafePaddingSquareAndRound() {
        // 368x448 square display (xhdpi density=2.0 => base 22, 16, 12)
        int[] sq = WatchLayoutGeometry.computeModePickerSafePadding(368, 448, false, 0, 22, 16, 12);
        assertEquals("square left", 22, sq[0]);
        assertEquals("square top", 16, sq[1]);
        assertEquals("square right", 22, sq[2]);
        assertEquals("square bottom", 12, sq[3]);

        // 384x384 round display: inscribed square safe inset = ceil(384 * 0.1465) = 57px
        int[] r384 = WatchLayoutGeometry.computeModePickerSafePadding(384, 384, true, 0, 22, 16, 12);
        assertEquals("round 384 left", 57, r384[0]);
        assertEquals("round 384 top", 57, r384[1]);
        assertEquals("round 384 right", 57, r384[2]);
        assertEquals("round 384 bottom", 57, r384[3]);

        // Verify all 4 corners of the padded box lie inside the 384px circle (R = 192)
        double halfInner384 = (384 - r384[0] - r384[2]) / 2.0;
        double cornerDist384 = Math.hypot(halfInner384, halfInner384);
        assertTrue("round 384 padded box corners fit inside circle", cornerDist384 <= 192.0);

        // 450x450 round display: inscribed square safe inset = ceil(450 * 0.1465) = 66px
        int[] r450 = WatchLayoutGeometry.computeModePickerSafePadding(450, 450, true, 0, 22, 16, 12);
        assertEquals("round 450 left", 66, r450[0]);
        assertEquals("round 450 top", 66, r450[1]);
        assertEquals("round 450 right", 66, r450[2]);
        assertEquals("round 450 bottom", 66, r450[3]);

        double halfInner450 = (450 - r450[0] - r450[2]) / 2.0;
        double cornerDist450 = Math.hypot(halfInner450, halfInner450);
        assertTrue("round 450 padded box corners fit inside circle", cornerDist450 <= 225.0);
    }

    private static void testModePickerChinInsetsAndEdgeDimensions() {
        // Flat-tire chin inset must be additive with round safe padding
        int[] r384Chin = WatchLayoutGeometry.computeModePickerSafePadding(384, 384, true, 30, 22, 16, 12);
        assertEquals("round 384 chin left unchanged", 57, r384Chin[0]);
        assertEquals("round 384 chin top unchanged", 57, r384Chin[1]);
        assertEquals("round 384 chin bottom additive", 57 + 30, r384Chin[3]);

        // Square with chin inset
        int[] sqChin = WatchLayoutGeometry.computeModePickerSafePadding(368, 448, false, 24, 22, 16, 12);
        assertEquals("square chin bottom additive", 12 + 24, sqChin[3]);

        // Zero / negative dimensions during early layout passes before measurement
        int[] zeroDims = WatchLayoutGeometry.computeModePickerSafePadding(0, 0, true, 0, 22, 16, 12);
        assertEquals("zero dims fallback left", 22, zeroDims[0]);
        assertEquals("zero dims fallback top", 16, zeroDims[1]);
        assertEquals("zero dims fallback bottom", 12, zeroDims[3]);

        int[] negDims = WatchLayoutGeometry.computeModePickerSafePadding(-10, -20, true, -5, -4, -3, -2);
        assertEquals("negative dims clamped left", 0, negDims[0]);
        assertEquals("negative dims clamped top", 0, negDims[1]);
        assertEquals("negative dims clamped bottom", 0, negDims[3]);
    }

    private static void testNomiTouchThresholdsDensityScaling() {
        // Typical Android ViewConfiguration: touchSlop = 8dp, doubleTapSlop = 100dp
        float dragMdpi = WatchLayoutGeometry.computeDragCancelSlopPx(8, 1.0f);
        float dragXhdpi = WatchLayoutGeometry.computeDragCancelSlopPx(16, 2.0f);
        float dragXxhdpi = WatchLayoutGeometry.computeDragCancelSlopPx(24, 3.0f);
        assertTrue("drag slop scales monotonically mdpi < xhdpi", dragMdpi < dragXhdpi);
        assertTrue("drag slop scales monotonically xhdpi < xxhdpi", dragXhdpi < dragXxhdpi);
        assertFloatNear("xhdpi drag slop is 2x mdpi", dragMdpi * 2f, dragXhdpi, 0.01f);

        // Respects larger ViewConfiguration scaledTouchSlop if device defines one
        float largeVcSlop = WatchLayoutGeometry.computeDragCancelSlopPx(44, 2.0f);
        assertFloatNear("respects larger ViewConfiguration slop", 44f, largeVcSlop, 0.01f);

        float dtMdpi = WatchLayoutGeometry.computeDoubleTapSlopPx(100, 1.0f);
        float dtXhdpi = WatchLayoutGeometry.computeDoubleTapSlopPx(200, 2.0f);
        float dtXxhdpi = WatchLayoutGeometry.computeDoubleTapSlopPx(300, 3.0f);
        assertFloatNear("mdpi double-tap slop", 100f, dtMdpi, 0.01f);
        assertFloatNear("xhdpi double-tap slop", 200f, dtXhdpi, 0.01f);
        assertFloatNear("xxhdpi double-tap slop", 300f, dtXxhdpi, 0.01f);

        // Fallback if ViewConfiguration returns 0
        float dtFallback = WatchLayoutGeometry.computeDoubleTapSlopPx(0, 2.0f);
        assertFloatNear("fallback double-tap slop at 2x", 90f, dtFallback, 0.01f);
    }

    private static void testNomiOverlaySpClamping() {
        float density = 2.0f;
        float normal = WatchLayoutGeometry.computeClampedSpPx(10f, density, density * 1.0f, WatchLayoutGeometry.MAX_OVERLAY_FONT_SCALE);
        float scaled12 = WatchLayoutGeometry.computeClampedSpPx(10f, density, density * 1.2f, WatchLayoutGeometry.MAX_OVERLAY_FONT_SCALE);
        float extreme25 = WatchLayoutGeometry.computeClampedSpPx(10f, density, density * 2.5f, WatchLayoutGeometry.MAX_OVERLAY_FONT_SCALE);
        float tiny05 = WatchLayoutGeometry.computeClampedSpPx(10f, density, density * 0.5f, WatchLayoutGeometry.MAX_OVERLAY_FONT_SCALE);

        assertFloatNear("normal 1.0x sp", 20f, normal, 0.01f);
        assertFloatNear("moderate 1.2x sp preserved", 24f, scaled12, 0.01f);
        assertFloatNear("extreme 2.5x sp clamped to 1.35x", 27f, extreme25, 0.01f);
        assertFloatNear("tiny 0.5x sp clamped to 0.85x floor", 17f, tiny05, 0.01f);
    }

    private static void testNomiBottomTextBaselineSquareRoundAndChin() {
        // Square 368x448 with 32px (16dp @ 2x) bottom margin
        float sqY = WatchLayoutGeometry.computeBottomTextBaselineY(368, 448, false, 0, 32f, 20f);
        assertFloatNear("square 368x448 baseline", 416f, sqY, 0.01f);

        // Round 384x384: inset by 15% = 57.6px => baseline ~326.4px
        float r384Y = WatchLayoutGeometry.computeBottomTextBaselineY(384, 384, true, 0, 32f, 20f);
        assertTrue("round 384 baseline higher than square-style 352", r384Y < 384f - 32f);
        assertFloatNear("round 384 baseline at 85% height", 384f * 0.85f, r384Y, 0.5f);

        // Verify circular chord width at round 384 baseline is wide enough for labels (> 250px)
        double dy384 = r384Y - 192.0;
        double chord384 = 2.0 * Math.sqrt(192.0 * 192.0 - dy384 * dy384);
        assertTrue("round 384 chord width >= 250px", chord384 >= 250.0);

        // Round 450x450: inset by 15% = 67.5px => baseline ~382.5px
        float r450Y = WatchLayoutGeometry.computeBottomTextBaselineY(450, 450, true, 0, 32f, 20f);
        assertFloatNear("round 450 baseline at 85% height", 450f * 0.85f, r450Y, 0.5f);

        // Round 384x384 with 30px flat-tire chin: additive with round inset
        float r384ChinY = WatchLayoutGeometry.computeBottomTextBaselineY(384, 384, true, 30, 32f, 20f);
        assertFloatNear("round 384 with 30px chin shifts up by 30px", r384Y - 30f, r384ChinY, 0.5f);
        assertTrue("round 384 with chin stays below eyes (>= 0.68h)", r384ChinY >= 384f * 0.68f);

        // Zero / negative dimensions guard
        assertFloatNear("zero dims baseline", 0f,
                WatchLayoutGeometry.computeBottomTextBaselineY(0, 0, true, 20, 32f, 20f), 0.001f);
        assertFloatNear("negative dims baseline", 0f,
                WatchLayoutGeometry.computeBottomTextBaselineY(-100, 384, true, 20, 32f, 20f), 0.001f);
    }

    private static void testNomiRoundHudArcRadius() {
        float r384 = WatchLayoutGeometry.computeRoundHudArcRadius(384, 384, 20f, 5f);
        assertFloatNear("round 384 HUD arc radius", 172f, r384, 0.01f);
        assertTrue("round 384 HUD arc + stroke inside bezel", r384 + 5f < 192f);

        float r450 = WatchLayoutGeometry.computeRoundHudArcRadius(450, 450, 20f, 5f);
        assertFloatNear("round 450 HUD arc radius", 205f, r450, 0.01f);
        assertTrue("round 450 HUD arc + stroke inside bezel", r450 + 5f < 225f);

        assertFloatNear("zero dims HUD arc radius", 0f,
                WatchLayoutGeometry.computeRoundHudArcRadius(0, 0, 20f, 5f), 0.001f);
    }

    private static void testBloubAuraRadiusBoundedAcrossDisplays() {
        // 368x448 square display (previously clipped past 184px!)
        float baseSq = WatchLayoutGeometry.computeBloubBaseRadius(368, 448, false);
        float extentSq = WatchLayoutGeometry.computeBloubPeakAuraExtentPx(baseSq, 448, false);
        assertTrue("square 368x448 baseR > 80px", baseSq > 80f);
        assertTrue("square 368x448 peak aura <= 184px (was " + extentSq + ")", extentSq <= 184f + 0.01f);

        // 384x384 round display
        float baseR384 = WatchLayoutGeometry.computeBloubBaseRadius(384, 384, true);
        float extentR384 = WatchLayoutGeometry.computeBloubPeakAuraExtentPx(baseR384, 384, true);
        assertTrue("round 384x384 baseR > 80px", baseR384 > 80f);
        assertTrue("round 384x384 peak aura strictly inside 192px bezel (was " + extentR384 + ")",
                extentR384 <= 192f - WatchLayoutGeometry.ROUND_BEZEL_MARGIN_PX + 0.01f);

        // 450x450 round display
        float baseR450 = WatchLayoutGeometry.computeBloubBaseRadius(450, 450, true);
        float extentR450 = WatchLayoutGeometry.computeBloubPeakAuraExtentPx(baseR450, 450, true);
        assertTrue("round 450x450 baseR > round 384x384 baseR", baseR450 > baseR384);
        assertTrue("round 450x450 peak aura strictly inside 225px bezel (was " + extentR450 + ")",
                extentR450 <= 225f - WatchLayoutGeometry.ROUND_BEZEL_MARGIN_PX + 0.01f);

        // Same dimensions: round radius must be tighter than square due to circular bezel + radial drift
        float baseSq384 = WatchLayoutGeometry.computeBloubBaseRadius(384, 384, false);
        assertTrue("round 384 baseR < square 384 baseR", baseR384 < baseSq384);
    }

    private static void testBloubAuraEdgeDimensions() {
        assertFloatNear("zero dims baseR", 0f, WatchLayoutGeometry.computeBloubBaseRadius(0, 0, true), 0.001f);
        assertFloatNear("negative dims baseR", 0f, WatchLayoutGeometry.computeBloubBaseRadius(-100, 384, false), 0.001f);
        assertFloatNear("tiny dims baseR", 0f, WatchLayoutGeometry.computeBloubBaseRadius(10, 10, true), 0.001f);
        assertFloatNear("zero baseR extent", 0f, WatchLayoutGeometry.computeBloubPeakAuraExtentPx(0f, 384, true), 0.001f);
    }
}
