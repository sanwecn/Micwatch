package com.nomi.watchmic;

import android.content.Context;
import android.graphics.Paint;
import android.text.TextUtils;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

/**
 * JVM unit tests verifying round/square watch layout geometry, chin insets,
 * density-scaled touch thresholds, clamped overlay SP sizing, and bounded
 * BloubCloudRenderer speaking aura extents across 368x448, 384x384, and 450x450 displays.
 */
public class WatchLayoutGeometryTest {

    public static void main(String[] args) {
        TestSupport.resetPassed();
        testModePickerSafePaddingSquareAndRound();
        testModePickerChinInsetsAndEdgeDimensions();
        testNomiTouchThresholdsDensityScaling();
        testNomiOverlaySpClamping();
        testNomiBottomTextBaselineSquareRoundAndChin();
        testNomiSingleLineFittingOnSquareAndRound();
        testNomiRoundHudArcRadius();
        testRecoveryOverlayActionButtons();
        testBloubAuraRadiusBoundedAcrossDisplays();
        testBloubAuraEdgeDimensions();
        System.out.println("WatchLayoutGeometryTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static void testModePickerSafePaddingSquareAndRound() {
        // 368x448 square display (xhdpi density=2.0 => base 22, 16, 12)
        int[] sq = ModePickerView.computeSafePadding(368, 448, false, 0, 22, 16, 12);
        TestSupport.assertEquals("square left", 22, sq[0]);
        TestSupport.assertEquals("square top", 16, sq[1]);
        TestSupport.assertEquals("square right", 22, sq[2]);
        TestSupport.assertEquals("square bottom", 12, sq[3]);

        // 384x384 round display: inscribed square safe inset = ceil(384 * 0.1465) = 57px
        int[] r384 = ModePickerView.computeSafePadding(384, 384, true, 0, 22, 16, 12);
        TestSupport.assertEquals("round 384 left", 57, r384[0]);
        TestSupport.assertEquals("round 384 top", 57, r384[1]);
        TestSupport.assertEquals("round 384 right", 57, r384[2]);
        TestSupport.assertEquals("round 384 bottom", 57, r384[3]);

        // Verify all 4 corners of the padded box lie inside the 384px circle (R = 192)
        double halfInner384 = (384 - r384[0] - r384[2]) / 2.0;
        double cornerDist384 = Math.hypot(halfInner384, halfInner384);
        TestSupport.assertTrue("round 384 padded box corners fit inside circle", cornerDist384 <= 192.0);

        // 450x450 round display: inscribed square safe inset = ceil(450 * 0.1465) = 66px
        int[] r450 = ModePickerView.computeSafePadding(450, 450, true, 0, 22, 16, 12);
        TestSupport.assertEquals("round 450 left", 66, r450[0]);
        TestSupport.assertEquals("round 450 top", 66, r450[1]);
        TestSupport.assertEquals("round 450 right", 66, r450[2]);
        TestSupport.assertEquals("round 450 bottom", 66, r450[3]);

        double halfInner450 = (450 - r450[0] - r450[2]) / 2.0;
        double cornerDist450 = Math.hypot(halfInner450, halfInner450);
        TestSupport.assertTrue("round 450 padded box corners fit inside circle", cornerDist450 <= 225.0);
    }

    private static void testModePickerChinInsetsAndEdgeDimensions() {
        // Flat-tire chin inset must be additive with round safe padding
        int[] r384Chin = ModePickerView.computeSafePadding(384, 384, true, 30, 22, 16, 12);
        TestSupport.assertEquals("round 384 chin left unchanged", 57, r384Chin[0]);
        TestSupport.assertEquals("round 384 chin top unchanged", 57, r384Chin[1]);
        TestSupport.assertEquals("round 384 chin bottom additive", 57 + 30, r384Chin[3]);

        // Square with chin inset
        int[] sqChin = ModePickerView.computeSafePadding(368, 448, false, 24, 22, 16, 12);
        TestSupport.assertEquals("square chin bottom additive", 12 + 24, sqChin[3]);

        // Zero / negative dimensions during early layout passes before measurement
        int[] zeroDims = ModePickerView.computeSafePadding(0, 0, true, 0, 22, 16, 12);
        TestSupport.assertEquals("zero dims fallback left", 22, zeroDims[0]);
        TestSupport.assertEquals("zero dims fallback top", 16, zeroDims[1]);
        TestSupport.assertEquals("zero dims fallback bottom", 12, zeroDims[3]);

        int[] negDims = ModePickerView.computeSafePadding(-10, -20, true, -5, -4, -3, -2);
        TestSupport.assertEquals("negative dims clamped left", 0, negDims[0]);
        TestSupport.assertEquals("negative dims clamped top", 0, negDims[1]);
        TestSupport.assertEquals("negative dims clamped bottom", 0, negDims[3]);
    }

    private static void testNomiTouchThresholdsDensityScaling() {
        // Typical Android ViewConfiguration: touchSlop = 8dp, doubleTapSlop = 100dp
        float dragMdpi = NomiFaceView.computeDragCancelSlopPx(8, 1.0f);
        float dragXhdpi = NomiFaceView.computeDragCancelSlopPx(16, 2.0f);
        float dragXxhdpi = NomiFaceView.computeDragCancelSlopPx(24, 3.0f);
        TestSupport.assertTrue("drag slop scales monotonically mdpi < xhdpi", dragMdpi < dragXhdpi);
        TestSupport.assertTrue("drag slop scales monotonically xhdpi < xxhdpi", dragXhdpi < dragXxhdpi);
        TestSupport.assertFloatNear("xhdpi drag slop is 2x mdpi", dragMdpi * 2f, dragXhdpi, 0.01f);

        // Respects larger ViewConfiguration scaledTouchSlop if device defines one
        float largeVcSlop = NomiFaceView.computeDragCancelSlopPx(44, 2.0f);
        TestSupport.assertFloatNear("respects larger ViewConfiguration slop", 44f, largeVcSlop, 0.01f);

        float dtMdpi = NomiFaceView.computeDoubleTapSlopPx(100, 1.0f);
        float dtXhdpi = NomiFaceView.computeDoubleTapSlopPx(200, 2.0f);
        float dtXxhdpi = NomiFaceView.computeDoubleTapSlopPx(300, 3.0f);
        TestSupport.assertFloatNear("mdpi double-tap slop", 100f, dtMdpi, 0.01f);
        TestSupport.assertFloatNear("xhdpi double-tap slop", 200f, dtXhdpi, 0.01f);
        TestSupport.assertFloatNear("xxhdpi double-tap slop", 300f, dtXxhdpi, 0.01f);

        // Fallback if ViewConfiguration returns 0
        float dtFallback = NomiFaceView.computeDoubleTapSlopPx(0, 2.0f);
        TestSupport.assertFloatNear("fallback double-tap slop at 2x", 90f, dtFallback, 0.01f);
    }

    private static void testNomiOverlaySpClamping() {
        float density = 2.0f;
        float normal = NomiFaceView.computeClampedSpPx(10f, density, density * 1.0f, NomiFaceView.MAX_OVERLAY_FONT_SCALE);
        float scaled12 = NomiFaceView.computeClampedSpPx(10f, density, density * 1.2f, NomiFaceView.MAX_OVERLAY_FONT_SCALE);
        float extreme25 = NomiFaceView.computeClampedSpPx(10f, density, density * 2.5f, NomiFaceView.MAX_OVERLAY_FONT_SCALE);
        float tiny05 = NomiFaceView.computeClampedSpPx(10f, density, density * 0.5f, NomiFaceView.MAX_OVERLAY_FONT_SCALE);

        TestSupport.assertFloatNear("normal 1.0x sp", 20f, normal, 0.01f);
        TestSupport.assertFloatNear("moderate 1.2x sp preserved", 24f, scaled12, 0.01f);
        TestSupport.assertFloatNear("extreme 2.5x sp clamped to 1.35x", 27f, extreme25, 0.01f);
        TestSupport.assertFloatNear("tiny 0.5x sp clamped to 0.85x floor", 17f, tiny05, 0.01f);
    }

    private static void testNomiBottomTextBaselineSquareRoundAndChin() {
        // Square 368x448 with 32px (16dp @ 2x) bottom margin
        float sqY = NomiFaceView.computeBottomTextBaselineY(368, 448, false, 0, 32f, 20f);
        TestSupport.assertFloatNear("square 368x448 baseline", 416f, sqY, 0.01f);

        // Round 384x384: inset by 15% = 57.6px => baseline ~326.4px
        float r384Y = NomiFaceView.computeBottomTextBaselineY(384, 384, true, 0, 32f, 20f);
        TestSupport.assertTrue("round 384 baseline higher than square-style 352", r384Y < 384f - 32f);
        TestSupport.assertFloatNear("round 384 baseline at 85% height", 384f * 0.85f, r384Y, 0.5f);

        // Verify circular chord width at round 384 baseline is wide enough for labels (> 250px)
        double dy384 = r384Y - 192.0;
        double chord384 = 2.0 * Math.sqrt(192.0 * 192.0 - dy384 * dy384);
        TestSupport.assertTrue("round 384 chord width >= 250px", chord384 >= 250.0);

        // Round 450x450: inset by 15% = 67.5px => baseline ~382.5px
        float r450Y = NomiFaceView.computeBottomTextBaselineY(450, 450, true, 0, 32f, 20f);
        TestSupport.assertFloatNear("round 450 baseline at 85% height", 450f * 0.85f, r450Y, 0.5f);

        // Round 384x384 with 30px flat-tire chin: additive with round inset
        float r384ChinY = NomiFaceView.computeBottomTextBaselineY(384, 384, true, 30, 32f, 20f);
        TestSupport.assertFloatNear("round 384 with 30px chin shifts up by 30px", r384Y - 30f, r384ChinY, 0.5f);
        TestSupport.assertTrue("round 384 with chin stays below eyes (>= 0.68h)", r384ChinY >= 384f * 0.68f);

        // Zero / negative dimensions guard
        TestSupport.assertFloatNear("zero dims baseline", 0f,
                NomiFaceView.computeBottomTextBaselineY(0, 0, true, 20, 32f, 20f), 0.001f);
        TestSupport.assertFloatNear("negative dims baseline", 0f,
                NomiFaceView.computeBottomTextBaselineY(-100, 384, true, 20, 32f, 20f), 0.001f);
    }

    private static void testNomiSingleLineFittingOnSquareAndRound() {
        Paint paint = new Paint();
        float density = 2.0f;
        float minReadablePx = 8f * density; // 16px
        float edgeMarginPx = 6f * density;  // 12px

        // 1. Primary 368x448 square Mi Watch status pill: 64-byte ZH/EN desk alerts & keyMismatchBanner
        int sqW = 368;
        int sqH = 448;
        String[] longLabels = new String[]{
                "会议室 A 有人敲门，请尽快到前台签收快递并确认回执单",
                "Meeting starting in 5 mins in Conference Room B - please join now",
                WatchStrings.keyMismatchBanner(WatchStrings.Lang.ZH),
                WatchStrings.keyMismatchBanner(WatchStrings.Lang.EN)
        };
        float bannerSize135 = NomiFaceView.computeClampedSpPx(
                10f, density, density * 1.35f, NomiFaceView.MAX_OVERLAY_FONT_SCALE);
        float bannerTextSize = Math.min(bannerSize135, sqH * 0.075f);
        float pillH = Math.max(32f, bannerTextSize * 2.1f);
        float safeBottomY = NomiFaceView.computeBottomTextBaselineY(sqW, sqH, false, 0, 32f, bannerTextSize);
        float pillCy = Math.max(sqH * 0.72f, safeBottomY - pillH * 0.32f);
        float sqAvailW = NomiFaceView.computeSafeLineWidthPx(
                sqW, sqH, false, pillCy - pillH * 0.5f, pillCy + pillH * 0.5f, 0f, edgeMarginPx);
        TestSupport.assertFloatNear("368x448 square available line width", 344f, sqAvailW, 0.01f);
        float maxPillW = Math.min(sqW * 0.76f, sqAvailW);
        float innerMaxW = Math.max(0f, maxPillW - pillH * 0.9f);

        NomiFaceView.FittedText cache = new NomiFaceView.FittedText();
        for (String label : longLabels) {
            NomiFaceView.FittedText fitted = NomiFaceView.fitSingleLineText(
                    paint, label, bannerTextSize, Math.min(bannerTextSize, minReadablePx), innerMaxW, cache);
            TestSupport.assertTrue("368x448 pill label fits inner width (" + fitted.fittedWidthPx + " <= " + innerMaxW + ")",
                    fitted.fittedWidthPx <= innerMaxW + 0.01f);
            TestSupport.assertTrue("368x448 fitted font size >= readable floor",
                    fitted.fittedSizePx >= Math.min(bannerTextSize, minReadablePx) - 0.01f);
            if (!fitted.fittedText.equals(label)) {
                TestSupport.assertTrue("truncated pill text ends with ellipsis",
                        fitted.fittedText.endsWith("\u2026"));
            }
        }

        // 2. Cache hit returns identical FittedText instance and fittedText reference (zero allocations)
        NomiFaceView.FittedText first = NomiFaceView.fitSingleLineText(
                paint, longLabels[0], 27f, 16f, innerMaxW, cache);
        String firstFittedRef = first.fittedText;
        NomiFaceView.FittedText second = NomiFaceView.fitSingleLineText(
                paint, longLabels[0], 27f, 16f, innerMaxW, cache);
        TestSupport.assertTrue("cache hit reuses FittedText instance", first == second);
        TestSupport.assertTrue("cache hit reuses fittedText reference", firstFittedRef == second.fittedText);

        // 3. 368x448 square disconnected waitingText + IP at 1.35x font scale stay within screen width
        float driftOffset = NomiFaceView.MAX_WAITING_DRIFT_OFFSET_PX;
        float waitSize135 = NomiFaceView.computeClampedSpPx(
                10f, density, density * 1.35f, NomiFaceView.MAX_OVERLAY_FONT_SCALE);
        float ipSize135 = NomiFaceView.computeClampedSpPx(
                9f, density, density * 1.35f, NomiFaceView.MAX_OVERLAY_FONT_SCALE);
        float bottomY = NomiFaceView.computeBottomTextBaselineY(sqW, sqH, false, 0, 32f, ipSize135);
        float topY = bottomY - ipSize135 * 1.28f;
        float availWaitW = NomiFaceView.computeSafeLineWidthPx(
                sqW, sqH, false, topY - waitSize135 * 0.85f, topY + waitSize135 * 0.25f, driftOffset, edgeMarginPx);
        for (Mode m : new Mode[]{Mode.USB, Mode.WIFI, Mode.WIFI_MIC, Mode.BLUETOOTH}) {
            for (WatchStrings.Lang lang : new WatchStrings.Lang[]{WatchStrings.Lang.ZH, WatchStrings.Lang.EN}) {
                String waiting = m.getWaitingLabel(lang);
                NomiFaceView.FittedText fitted = NomiFaceView.fitSingleLineText(
                        paint, waiting, waitSize135, Math.min(waitSize135, minReadablePx), availWaitW, cache);
                TestSupport.assertTrue("368x448 waiting label fits (" + waiting + ")",
                        fitted.fittedWidthPx <= availWaitW + 0.01f);
            }
        }
        float availIpW = NomiFaceView.computeSafeLineWidthPx(
                sqW, sqH, false, bottomY - ipSize135 * 0.85f, bottomY + ipSize135 * 0.25f, driftOffset, edgeMarginPx);
        NomiFaceView.FittedText fittedIp = NomiFaceView.fitSingleLineText(
                paint, "192.168.100.254", ipSize135, Math.min(ipSize135, minReadablePx), availIpW, cache);
        TestSupport.assertTrue("368x448 IPv4 fits safely", fittedIp.fittedWidthPx <= availIpW + 0.01f);

        // 4. Existing round-screen chord compatibility remains intact
        float roundChordW = NomiFaceView.computeSafeLineWidthPx(384, 384, true, 260f, 300f, 0f, edgeMarginPx);
        TestSupport.assertTrue("round 384 chord width stays positive and strictly narrower than square",
                roundChordW > 180f && roundChordW < 384f - edgeMarginPx * 2f);
    }

    private static void testRecoveryOverlayActionButtons() {
        Context ctx = new Context(); // 368x448 square, density 2.0f -> 40dp = 80px
        RecoveryOverlayView recovery = new RecoveryOverlayView(ctx);
        recovery.showError(BridgeError.MIC_PERMISSION_DENIED, true);
        ScrollView scroll = (ScrollView) recovery.getChildAt(0);
        LinearLayout container = (LinearLayout) scroll.getChildAt(0);
        // Children: 0=badge, 1=title, 2=message, 3=spacer, 4=primaryButton, 5=backButton
        TextView primaryBtn = (TextView) container.getChildAt(4);
        TextView backBtn = (TextView) container.getChildAt(5);
        TestSupport.assertTrue("RecoveryOverlay primaryButton minHeight >= 40dp (80px at 2.0x)",
                primaryBtn.getMinHeight() >= 80 && primaryBtn.getMinimumHeight() >= 80);
        TestSupport.assertTrue("RecoveryOverlay backButton minHeight >= 40dp (80px at 2.0x)",
                backBtn.getMinHeight() >= 80 && backBtn.getMinimumHeight() >= 80);
        TestSupport.assertEquals("RecoveryOverlay primaryButton enables END ellipsize",
                TextUtils.TruncateAt.END, primaryBtn.getEllipsize());
        TestSupport.assertEquals("RecoveryOverlay backButton enables END ellipsize",
                TextUtils.TruncateAt.END, backBtn.getEllipsize());
    }

    private static void testNomiRoundHudArcRadius() {
        float r384 = NomiFaceView.computeRoundHudArcRadius(384, 384, 20f, 5f);
        TestSupport.assertFloatNear("round 384 HUD arc radius", 172f, r384, 0.01f);
        TestSupport.assertTrue("round 384 HUD arc + stroke inside bezel", r384 + 5f < 192f);

        float r450 = NomiFaceView.computeRoundHudArcRadius(450, 450, 20f, 5f);
        TestSupport.assertFloatNear("round 450 HUD arc radius", 205f, r450, 0.01f);
        TestSupport.assertTrue("round 450 HUD arc + stroke inside bezel", r450 + 5f < 225f);

        TestSupport.assertFloatNear("zero dims HUD arc radius", 0f,
                NomiFaceView.computeRoundHudArcRadius(0, 0, 20f, 5f), 0.001f);
    }

    private static void testBloubAuraRadiusBoundedAcrossDisplays() {
        // 368x448 square display: generous radius (>= 112px, NOT over-shrunk ~19%) AND peak aura <= 184px
        float baseSq = BloubCloudRenderer.computeBaseRadius(368, 448, false);
        float extentSq = BloubCloudRenderer.computePeakAuraExtentPx(baseSq, 448, false);
        TestSupport.assertTrue("square 368x448 baseR >= 112px (was " + baseSq + ")", baseSq >= 112f);
        TestSupport.assertTrue("square 368x448 peak aura <= 184px (was " + extentSq + ")", extentSq <= 184f + 0.01f);

        // 384x384 round display
        float baseR384 = BloubCloudRenderer.computeBaseRadius(384, 384, true);
        float extentR384 = BloubCloudRenderer.computePeakAuraExtentPx(baseR384, 384, true);
        TestSupport.assertTrue("round 384x384 baseR > 100px (was " + baseR384 + ")", baseR384 > 100f);
        TestSupport.assertTrue("round 384x384 peak aura strictly inside 192px bezel (was " + extentR384 + ")",
                extentR384 <= 192f - BloubCloudRenderer.ROUND_BEZEL_MARGIN_PX + 0.01f);

        // 450x450 round display
        float baseR450 = BloubCloudRenderer.computeBaseRadius(450, 450, true);
        float extentR450 = BloubCloudRenderer.computePeakAuraExtentPx(baseR450, 450, true);
        TestSupport.assertTrue("round 450x450 baseR > round 384x384 baseR", baseR450 > baseR384);
        TestSupport.assertTrue("round 450x450 peak aura strictly inside 225px bezel (was " + extentR450 + ")",
                extentR450 <= 225f - BloubCloudRenderer.ROUND_BEZEL_MARGIN_PX + 0.01f);

        // Same dimensions: round radius must be tighter than square due to circular bezel + radial drift
        float baseSq384 = BloubCloudRenderer.computeBaseRadius(384, 384, false);
        TestSupport.assertTrue("round 384 baseR < square 384 baseR", baseR384 < baseSq384);
    }

    private static void testBloubAuraEdgeDimensions() {
        TestSupport.assertFloatNear("zero dims baseR", 0f, BloubCloudRenderer.computeBaseRadius(0, 0, true), 0.001f);
        TestSupport.assertFloatNear("negative dims baseR", 0f, BloubCloudRenderer.computeBaseRadius(-100, 384, false), 0.001f);
        TestSupport.assertFloatNear("tiny dims baseR", 0f, BloubCloudRenderer.computeBaseRadius(10, 10, true), 0.001f);
        TestSupport.assertFloatNear("zero baseR extent", 0f, BloubCloudRenderer.computePeakAuraExtentPx(0f, 384, true), 0.001f);
    }
}
