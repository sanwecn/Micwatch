package com.nomi.watchmic;

import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Canvas;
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
        testNomiOverlayFittedTextCacheParityAndSteadyStateCounts();
        testNomiFittedTextCacheInvalidationAndEdgeCases();
        testNomiRenderFrameOverlayBaselineAndSizeParity();
        testWifiDuplexDowngradedBadgeGeometryAndPriority();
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

    private static final class CountingPaint extends Paint {
        int measureTextCalls = 0;
        int fontMetricsCalls = 0;

        @Override
        public float measureText(String text, int start, int end) {
            measureTextCalls++;
            return super.measureText(text, start, end);
        }

        @Override
        public float getFontMetrics(FontMetrics metrics) {
            fontMetricsCalls++;
            return super.getFontMetrics(metrics);
        }

        void resetCounts() {
            measureTextCalls = 0;
            fontMetricsCalls = 0;
        }
    }

    private static final class RecordingCanvas extends Canvas {
        String lastText;
        float lastTextY;
        float lastTextSize;
        int textDrawCount;

        @Override
        public void drawText(String text, float x, float y, Paint paint) {
            super.drawText(text, x, y, paint);
            this.lastText = text;
            this.lastTextY = y;
            this.lastTextSize = (paint != null) ? paint.getTextSize() : 0f;
            this.textDrawCount++;
        }

        void resetRecording() {
            ops.clear();
            lastText = null;
            lastTextY = 0f;
            lastTextSize = 0f;
            textDrawCount = 0;
        }
    }

    private static void testNomiOverlayFittedTextCacheParityAndSteadyStateCounts() {
        int[][] displays = new int[][]{
                {368, 448, 0}, // 368x448 square
                {384, 384, 1}, // 384x384 round
                {280, 280, 1}  // 280x280 small round
        };
        float density = 2.0f;
        float minReadablePx = 8f * density;
        float edgeMarginPx = 6f * density;
        float hintSpPx = NomiFaceView.computeClampedSpPx(
                10f, density, density, NomiFaceView.MAX_OVERLAY_FONT_SCALE);
        float gestureSpPx = NomiFaceView.computeClampedSpPx(
                9f, density, density, NomiFaceView.MAX_OVERLAY_FONT_SCALE);

        CountingPaint paint = new CountingPaint();
        Paint refPaint = new Paint();
        Paint.FontMetrics scratchFm = new Paint.FontMetrics();
        Paint.FontMetrics refFm = new Paint.FontMetrics();

        for (int[] d : displays) {
            int w = d[0];
            int h = d[1];
            boolean round = (d[2] != 0);
            String dispTag = w + "x" + h + (round ? " round" : " square");

            for (WatchStrings.Lang lang : new WatchStrings.Lang[]{WatchStrings.Lang.ZH, WatchStrings.Lang.EN}) {
                String tag = dispTag + " " + lang.name();

                // 1. Status banner pill: fitSingleLineText with baseline metrics
                String bannerLabel = WatchStrings.muteBanner(true, lang);
                float bannerSize = Math.min(hintSpPx, h * 0.075f);
                float bannerPillH = Math.max(32f, bannerSize * 2.1f);
                float bannerBottomY = NomiFaceView.computeBottomTextBaselineY(w, h, round, 0, 32f, bannerSize);
                float bannerCy = Math.max(h * 0.72f, bannerBottomY - bannerPillH * 0.32f);
                float bannerAvailW = NomiFaceView.computeSafeLineWidthPx(
                        w, h, round, bannerCy - bannerPillH * 0.5f, bannerCy + bannerPillH * 0.5f, 0f, edgeMarginPx);
                float bannerInnerW = Math.max(0f, Math.min(w * 0.76f, bannerAvailW) - bannerPillH * 0.9f);
                float bannerMinSize = Math.min(bannerSize, minReadablePx);

                NomiFaceView.FittedText refBanner = NomiFaceView.fitSingleLineText(
                        refPaint, bannerLabel, bannerSize, bannerMinSize, bannerInnerW, null);
                refPaint.setTextSize(refBanner.fittedSizePx);
                refPaint.getFontMetrics(refFm);
                float refBannerBaselineOffset = -(refFm.ascent + refFm.descent) * 0.5f;

                NomiFaceView.FittedText bannerCache = new NomiFaceView.FittedText();
                paint.resetCounts();
                NomiFaceView.FittedText firstBanner = NomiFaceView.fitSingleLineText(
                        paint, bannerLabel, bannerSize, bannerMinSize, bannerInnerW, scratchFm, 1, bannerCache);
                TestSupport.assertTrue(tag + " banner frame 1 measures text", paint.measureTextCalls > 0);
                TestSupport.assertEquals(tag + " banner frame 1 calls getFontMetrics once", 1L, paint.fontMetricsCalls);
                TestSupport.assertEquals(tag + " banner fitted text parity", refBanner.fittedText, firstBanner.fittedText);
                TestSupport.assertFloatNear(tag + " banner size parity", refBanner.fittedSizePx, firstBanner.fittedSizePx, 0.01f);
                TestSupport.assertFloatNear(tag + " banner width parity", refBanner.fittedWidthPx, firstBanner.fittedWidthPx, 0.01f);
                TestSupport.assertFloatNear(tag + " banner baseline offset parity",
                        refBannerBaselineOffset, firstBanner.baselineCenterOffsetPx, 0.01f);

                paint.resetCounts();
                String firstBannerRef = firstBanner.fittedText;
                for (int frame = 2; frame <= 100; frame++) {
                    NomiFaceView.FittedText steady = NomiFaceView.fitSingleLineText(
                            paint, bannerLabel, bannerSize, bannerMinSize, bannerInnerW, scratchFm, 1, bannerCache);
                    TestSupport.assertSame(tag + " banner steady reuses FittedText", firstBanner, steady);
                    TestSupport.assertSame(tag + " banner steady reuses fittedText", firstBannerRef, steady.fittedText);
                }
                TestSupport.assertEquals(tag + " banner frames 2..100 measureText == 0", 0L, paint.measureTextCalls);
                TestSupport.assertEquals(tag + " banner frames 2..100 getFontMetrics == 0", 0L, paint.fontMetricsCalls);

                // 2. Bottom gesture hint: fitScaledSingleLineText (no min floor, no ellipsis, no baseline metrics)
                String hintText = WatchStrings.gestureHintVolume(lang);
                float gSize = Math.min(gestureSpPx, h * 0.068f);
                float maxHintW = round ? (w * 0.72f) : (w * 0.90f);

                refPaint.setTextSize(gSize);
                float refMeasuredW = refPaint.measureText(hintText);
                float refHintSize = gSize;
                if (refMeasuredW > maxHintW && refMeasuredW > 0f) {
                    refHintSize *= (maxHintW / refMeasuredW);
                }
                refPaint.setTextSize(refHintSize);
                float refHintW = refPaint.measureText(hintText);

                NomiFaceView.FittedText hintCache = new NomiFaceView.FittedText();
                paint.resetCounts();
                NomiFaceView.FittedText firstHint = NomiFaceView.fitScaledSingleLineText(
                        paint, hintText, gSize, maxHintW, null, 1, hintCache);
                TestSupport.assertTrue(tag + " hint frame 1 measures text", paint.measureTextCalls >= 1);
                TestSupport.assertEquals(tag + " hint frame 1 skips getFontMetrics when scratchMetrics is null",
                        0L, paint.fontMetricsCalls);
                TestSupport.assertEquals(tag + " hint never truncates with ellipsis", hintText, firstHint.fittedText);
                TestSupport.assertFloatNear(tag + " hint size parity", refHintSize, firstHint.fittedSizePx, 0.01f);
                TestSupport.assertFloatNear(tag + " hint width parity", refHintW, firstHint.fittedWidthPx, 0.01f);

                paint.resetCounts();
                for (int frame = 2; frame <= 100; frame++) {
                    NomiFaceView.FittedText steady = NomiFaceView.fitScaledSingleLineText(
                            paint, hintText, gSize, maxHintW, null, 1, hintCache);
                    TestSupport.assertSame(tag + " hint steady reuses FittedText", firstHint, steady);
                }
                TestSupport.assertEquals(tag + " hint frames 2..100 measureText == 0", 0L, paint.measureTextCalls);
                TestSupport.assertEquals(tag + " hint frames 2..100 getFontMetrics == 0", 0L, paint.fontMetricsCalls);

                // 3. Echo-suppression pill: fitScaledSingleLineText with baseline metrics
                String echoText = WatchStrings.echoSuppressedLabel(lang);
                float badgeSize = Math.min(gestureSpPx, h * 0.068f);
                float maxEchoW = round ? (w * 0.64f) : (w * 0.78f);

                refPaint.setTextSize(badgeSize);
                float refEchoW = refPaint.measureText(echoText);
                float refEchoSize = badgeSize;
                if (refEchoW > maxEchoW && refEchoW > 0f) {
                    refEchoSize *= (maxEchoW / refEchoW);
                    refPaint.setTextSize(refEchoSize);
                    refEchoW = refPaint.measureText(echoText);
                }
                refPaint.getFontMetrics(refFm);
                float refEchoBaselineOffset = -(refFm.ascent + refFm.descent) * 0.5f;

                NomiFaceView.FittedText echoCache = new NomiFaceView.FittedText();
                paint.resetCounts();
                NomiFaceView.FittedText firstEcho = NomiFaceView.fitScaledSingleLineText(
                        paint, echoText, badgeSize, maxEchoW, scratchFm, 1, echoCache);
                TestSupport.assertTrue(tag + " echo frame 1 measures text", paint.measureTextCalls >= 1);
                TestSupport.assertEquals(tag + " echo frame 1 calls getFontMetrics once", 1L, paint.fontMetricsCalls);
                TestSupport.assertEquals(tag + " echo never truncates with ellipsis", echoText, firstEcho.fittedText);
                TestSupport.assertFloatNear(tag + " echo size parity", refEchoSize, firstEcho.fittedSizePx, 0.01f);
                TestSupport.assertFloatNear(tag + " echo width parity", refEchoW, firstEcho.fittedWidthPx, 0.01f);
                TestSupport.assertFloatNear(tag + " echo baseline offset parity",
                        refEchoBaselineOffset, firstEcho.baselineCenterOffsetPx, 0.01f);

                paint.resetCounts();
                for (int frame = 2; frame <= 100; frame++) {
                    NomiFaceView.FittedText steady = NomiFaceView.fitScaledSingleLineText(
                            paint, echoText, badgeSize, maxEchoW, scratchFm, 1, echoCache);
                    TestSupport.assertSame(tag + " echo steady reuses FittedText", firstEcho, steady);
                }
                TestSupport.assertEquals(tag + " echo frames 2..100 measureText == 0", 0L, paint.measureTextCalls);
                TestSupport.assertEquals(tag + " echo frames 2..100 getFontMetrics == 0", 0L, paint.fontMetricsCalls);
            }
        }
    }

    private static void testNomiFittedTextCacheInvalidationAndEdgeCases() {
        CountingPaint paint = new CountingPaint();
        Paint.FontMetrics fm = new Paint.FontMetrics();
        NomiFaceView.FittedText cache = new NomiFaceView.FittedText();

        // 1. Edge cases: null, empty string, maxWidthPx <= 0f (must not divide by zero)
        NomiFaceView.FittedText nullRes = NomiFaceView.fitScaledSingleLineText(paint, null, 18f, 200f, fm, 1, cache);
        TestSupport.assertEquals("null text returns empty string", "", nullRes.fittedText);
        TestSupport.assertFloatNear("null text width is 0", 0f, nullRes.fittedWidthPx, 0.001f);
        TestSupport.assertFloatNear("null text baseline offset is 0", 0f, nullRes.baselineCenterOffsetPx, 0.001f);

        NomiFaceView.FittedText emptyRes = NomiFaceView.fitScaledSingleLineText(paint, "", 18f, 200f, fm, 1, cache);
        TestSupport.assertEquals("empty text returns empty string", "", emptyRes.fittedText);
        TestSupport.assertFloatNear("empty text width is 0", 0f, emptyRes.fittedWidthPx, 0.001f);
        TestSupport.assertFloatNear("empty text baseline offset is 0", 0f, emptyRes.baselineCenterOffsetPx, 0.001f);

        NomiFaceView.FittedText zeroWRes = NomiFaceView.fitScaledSingleLineText(paint, "Echo Guard", 18f, 0f, fm, 1, cache);
        TestSupport.assertEquals("zero maxWidth returns empty string", "", zeroWRes.fittedText);
        TestSupport.assertFloatNear("zero maxWidth width is 0", 0f, zeroWRes.fittedWidthPx, 0.001f);
        TestSupport.assertFloatNear("zero maxWidth baseline offset is 0", 0f, zeroWRes.baselineCenterOffsetPx, 0.001f);

        NomiFaceView.FittedText negWRes = NomiFaceView.fitScaledSingleLineText(paint, "Echo Guard", 18f, -50f, fm, 1, cache);
        TestSupport.assertEquals("negative maxWidth returns empty string", "", negWRes.fittedText);
        TestSupport.assertFloatNear("negative maxWidth width is 0", 0f, negWRes.fittedWidthPx, 0.001f);
        TestSupport.assertFloatNear("negative maxWidth baseline offset is 0", 0f, negWRes.baselineCenterOffsetPx, 0.001f);

        // 2. Small-screen proportional scaling has no minOverlayTextSizePx floor and no ellipsis
        NomiFaceView.FittedText tinyScaled = NomiFaceView.fitScaledSingleLineText(
                paint, "2x tap mute · Hold exit · Crown vol", 18f, 120f, fm, 1, cache);
        TestSupport.assertEquals("proportional scaling preserves full text",
                "2x tap mute · Hold exit · Crown vol", tinyScaled.fittedText);
        TestSupport.assertTrue("proportional scaling can shrink below 16px floor (got " + tinyScaled.fittedSizePx + ")",
                tinyScaled.fittedSizePx < 16f && tinyScaled.fittedSizePx > 0f);
        TestSupport.assertTrue("proportional scaled width fits maxWidthPx", tinyScaled.fittedWidthPx <= 120.01f);

        // 3. Cache invalidation on text change, maxWidth change, metricsVersion bump, and baseline upgrade
        NomiFaceView.FittedText invCache = new NomiFaceView.FittedText();
        paint.resetCounts();
        NomiFaceView.fitScaledSingleLineText(paint, "Echo Guard", 18f, 200f, null, 1, invCache);
        TestSupport.assertTrue("initial miss measures", paint.measureTextCalls > 0);
        TestSupport.assertEquals("initial without fm skips getFontMetrics", 0L, paint.fontMetricsCalls);

        // Upgrade same entry to request baseline metrics -> must recompute once, then hit cache
        paint.resetCounts();
        NomiFaceView.fitScaledSingleLineText(paint, "Echo Guard", 18f, 200f, fm, 1, invCache);
        TestSupport.assertEquals("baseline upgrade calls getFontMetrics once", 1L, paint.fontMetricsCalls);
        paint.resetCounts();
        NomiFaceView.fitScaledSingleLineText(paint, "Echo Guard", 18f, 200f, fm, 1, invCache);
        TestSupport.assertEquals("post-upgrade cache hit measureText == 0", 0L, paint.measureTextCalls);
        TestSupport.assertEquals("post-upgrade cache hit getFontMetrics == 0", 0L, paint.fontMetricsCalls);

        // Text change -> invalidates
        paint.resetCounts();
        NomiFaceView.fitScaledSingleLineText(paint, "防回声静音", 18f, 200f, fm, 1, invCache);
        TestSupport.assertTrue("text change invalidates cache", paint.measureTextCalls > 0 && paint.fontMetricsCalls == 1);

        // Screen/maxWidth change -> invalidates
        paint.resetCounts();
        NomiFaceView.fitScaledSingleLineText(paint, "防回声静音", 18f, 140f, fm, 1, invCache);
        TestSupport.assertTrue("maxWidth change invalidates cache", paint.measureTextCalls > 0 && paint.fontMetricsCalls == 1);

        // overlayMetricsVersion increment -> invalidates
        paint.resetCounts();
        NomiFaceView.fitScaledSingleLineText(paint, "防回声静音", 18f, 140f, fm, 2, invCache);
        TestSupport.assertTrue("metricsVersion bump invalidates fitScaledSingleLineText cache",
                paint.measureTextCalls > 0 && paint.fontMetricsCalls == 1);

        // Same metricsVersion invalidation for fitSingleLineText
        NomiFaceView.FittedText bannerInvCache = new NomiFaceView.FittedText();
        NomiFaceView.fitSingleLineText(paint, "已静音", 20f, 16f, 220f, fm, 1, bannerInvCache);
        paint.resetCounts();
        NomiFaceView.fitSingleLineText(paint, "已静音", 20f, 16f, 220f, fm, 2, bannerInvCache);
        TestSupport.assertTrue("metricsVersion bump invalidates fitSingleLineText cache",
                paint.measureTextCalls > 0 && paint.fontMetricsCalls == 1);

        // 4. NomiFaceView.onConfigurationChanged increments overlayMetricsVersion
        Context ctx = new Context();
        NomiFaceView view = new NomiFaceView(ctx);
        int v1 = view.getOverlayMetricsVersion();
        Configuration cfg = new Configuration();
        cfg.screenRound = true;
        view.onConfigurationChanged(cfg);
        int v2 = view.getOverlayMetricsVersion();
        TestSupport.assertTrue("onConfigurationChanged increments overlayMetricsVersion (" + v1 + " -> " + v2 + ")",
                v2 > v1);
    }

    private static void testNomiRenderFrameOverlayBaselineAndSizeParity() {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        try {
            Context ctx = new Context();
            NomiFaceView view = new NomiFaceView(ctx);
            RecordingCanvas canvas = new RecordingCanvas();

            // 1. Status banner pill rendered across two consecutive frames
            String bannerText = WatchStrings.muteBanner(true, WatchStrings.Lang.ZH);
            view.setMode(Mode.WIFI);
            view.setConnected(true);
            view.showStatusBanner(bannerText);

            canvas.resetRecording();
            view.renderFrame(canvas, 368, 448);
            TestSupport.assertEquals("renderFrame banner draws expected text", bannerText, canvas.lastText);
            float bannerY1 = canvas.lastTextY;
            float bannerSize1 = canvas.lastTextSize;

            canvas.resetRecording();
            view.renderFrame(canvas, 368, 448);
            TestSupport.assertEquals("renderFrame banner frame 2 draws identical text", bannerText, canvas.lastText);
            TestSupport.assertFloatNear("renderFrame banner frame 2 preserves baseline Y", bannerY1, canvas.lastTextY, 0.01f);
            TestSupport.assertFloatNear("renderFrame banner frame 2 preserves textSize", bannerSize1, canvas.lastTextSize, 0.01f);

            // 2. Configuration change to round 280x280 updates overlay sizing cleanly
            Configuration roundCfg = new Configuration();
            roundCfg.screenRound = true;
            view.onConfigurationChanged(roundCfg);
            canvas.resetRecording();
            view.renderFrame(canvas, 280, 280);
            TestSupport.assertEquals("renderFrame round 280x280 banner draws text", bannerText, canvas.lastText);
            TestSupport.assertTrue("renderFrame round 280x280 banner baseline inside screen",
                    canvas.lastTextY > 0f && canvas.lastTextY < 280f);
            TestSupport.assertTrue("renderFrame round 280x280 banner size valid", canvas.lastTextSize > 0f);
        } finally {
            WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO);
        }
    }

    private static void testWifiDuplexDowngradedBadgeGeometryAndPriority() {
        Paint paint = new Paint();
        Paint.FontMetrics fm = new Paint.FontMetrics();
        NomiFaceView.FittedText cache = new NomiFaceView.FittedText();
        float density = 2.0f;
        float squareMarginPx = 16f * density;
        float edgeMarginPx = 6f * density;
        float gestureSp135 = NomiFaceView.computeClampedSpPx(
                9f, density, density * 1.35f, NomiFaceView.MAX_OVERLAY_FONT_SCALE);

        // 1. Single-line non-overflow across square & minimum round displays (with and without chin) in ZH and EN
        int[][] displays = new int[][]{
                {368, 448, 0, 0},
                {280, 280, 1, 0},
                {280, 280, 1, 24},
                {384, 384, 1, 0},
                {384, 384, 1, 30},
                {450, 450, 1, 0}
        };
        for (int[] disp : displays) {
            int w = disp[0];
            int h = disp[1];
            boolean round = disp[2] == 1;
            int chin = disp[3];
            float badgeSize = Math.min(gestureSp135, h * 0.068f);
            float maxPillW = NomiFaceView.computeBottomPillMaxWidthPx(
                    w, h, round, chin, squareMarginPx, edgeMarginPx, badgeSize);
            float maxTextW = NomiFaceView.computeBottomPillMaxTextWidthPx(
                    w, h, round, chin, squareMarginPx, edgeMarginPx, badgeSize);
            TestSupport.assertTrue("downgrade badge maxPillW positive on " + w + "x" + h, maxPillW > 0f);
            TestSupport.assertTrue("downgrade badge maxTextW positive on " + w + "x" + h, maxTextW > 0f);

            for (WatchStrings.Lang lang : new WatchStrings.Lang[]{WatchStrings.Lang.ZH, WatchStrings.Lang.EN}) {
                String label = WatchStrings.wifiDuplexDowngradedBadgeLabel(lang);
                NomiFaceView.FittedText fitted = NomiFaceView.fitScaledSingleLineText(
                        paint, label, badgeSize, maxTextW, fm, 1, cache);
                TestSupport.assertEquals("downgrade badge preserves full text without ellipsis", label, fitted.fittedText);
                TestSupport.assertTrue("downgrade badge text fits maxTextW (" + fitted.fittedWidthPx + " <= " + maxTextW + ")",
                        fitted.fittedWidthPx <= maxTextW + 0.01f);
                float pillH = Math.max(26f, fitted.fittedSizePx * 1.95f);
                float pillW = Math.min(maxPillW, Math.max(Math.min(maxPillW, pillH * 2.2f), fitted.fittedWidthPx + pillH * 0.9f));
                TestSupport.assertTrue("downgrade badge pill fits safe chord width (" + pillW + " <= " + maxPillW + ")",
                        pillW <= maxPillW + 0.01f);
            }
        }

        // 2. Render priority & mutual exclusion across NOMI and BLOUB_CLOUD skins
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        try {
            NomiFaceView view = new NomiFaceView(new Context());
            RecordingCanvas canvas = new RecordingCanvas();
            view.setMode(Mode.WIFI);
            view.setConnected(true);
            view.setWifiDuplexActive(false);
            TestSupport.setField(view, "connectBlend", 1.0f);

            // Persistent badge renders in NOMI and BLOUB_CLOUD skins
            view.setSkin(Skin.NOMI);
            canvas.resetRecording();
            view.renderFrame(canvas, 368, 448);
            TestSupport.assertEquals("NOMI skin renders downgrade badge", "纯麦降级", canvas.lastText);

            view.setSkin(Skin.BLOUB_CLOUD);
            canvas.resetRecording();
            view.renderFrame(canvas, 368, 448);
            TestSupport.assertEquals("BLOUB_CLOUD skin renders downgrade badge", "纯麦降级", canvas.lastText);

            // Transient HUD overrides downgrade badge; once expired, downgrade badge reappears
            view.showCrownHud(WatchStrings.crownGainHud(12, WatchStrings.Lang.ZH), 0.5f);
            canvas.resetRecording();
            view.renderFrame(canvas, 368, 448);
            TestSupport.assertEquals("Crown HUD overrides downgrade badge", "增益 12x", canvas.lastText);

            TestSupport.setField(view, "hudExpireTime", 0L);
            canvas.resetRecording();
            view.renderFrame(canvas, 368, 448);
            TestSupport.assertEquals("Downgrade badge restores after HUD expires", "纯麦降级", canvas.lastText);

            // Restoring duplex clears the persistent downgrade badge
            view.setWifiDuplexActive(true);
            canvas.resetRecording();
            view.renderFrame(canvas, 368, 448);
            TestSupport.assertEquals("Restoring duplex removes downgrade badge", null, canvas.lastText);
        } finally {
            WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO);
        }
    }
}
