package com.nomi.watchmic;

/**
 * Pure-Java geometry helpers shared by ModePickerView, NomiFaceView, and BloubCloudRenderer
 * for round/square Wear OS displays, flat-tire chin insets, density-scaled touch slop,
 * clamped SP overlay text, and bounded Bloub cloud aura extents.
 *
 * Kept free of Android framework dependencies so watch-app/test.sh and watch-app/test.ps1
 * can execute WatchLayoutGeometryTest directly on a standard JVM without android.jar.
 */
final class WatchLayoutGeometry {

    // Wear OS inscribed-square safe inset factor: (1 - sqrt(2)/2) / 2 ~= 0.14645
    static final float ROUND_INSET_FACTOR = 0.1465f;

    // NomiFaceView overlay constants
    static final float MAX_OVERLAY_FONT_SCALE = 1.35f;
    static final float ROUND_BOTTOM_INSET_FACTOR = 0.15f;

    // BloubCloudRenderer bounded aura geometry constants
    static final float DEFAULT_BASE_RADIUS_FRACTION = 0.340f;
    static final float CLOUD_MAX_EXTENT = 1.095f;
    static final float PEAK_WIDTH_FACTOR = 1.22f;
    static final float PEAK_BODY_SCALE = 1.076f; // 1.0 + 0.012 breathe + 0.064 peak voice
    static final float PEAK_RING_EXPAND = 1.107f; // 1.042 + 0.055 + 0.010
    static final float MAX_BODY_OFFSET_FRAC = 0.09f;
    static final float MAX_OLED_DRIFT_X_PX = 9.0f;
    static final float MAX_OLED_DRIFT_Y_PX = 11.0f;
    static final float CENTER_Y_SHIFT_FRAC = 0.015f; // cy = 0.485 * h => 0.015 * h above center
    static final float AURA_STROKE_PAD_PX = 5.0f;
    static final float ROUND_BEZEL_MARGIN_PX = 4.0f;

    private WatchLayoutGeometry() {
    }

    static int[] computeModePickerSafePadding(
            int widthPx,
            int heightPx,
            boolean isRound,
            int bottomChinPx,
            int baseHorizPx,
            int baseTopPx,
            int baseBottomPx) {
        int safeHoriz = Math.max(0, baseHorizPx);
        int safeTop = Math.max(0, baseTopPx);
        int safeBottom = Math.max(0, baseBottomPx);
        int safeChin = Math.max(0, bottomChinPx);

        int roundSafe = 0;
        if (isRound && widthPx > 0 && heightPx > 0) {
            int minDim = Math.min(widthPx, heightPx);
            roundSafe = (int) Math.ceil(minDim * ROUND_INSET_FACTOR);
        }

        int left = Math.max(safeHoriz, roundSafe);
        int right = Math.max(safeHoriz, roundSafe);
        int top = Math.max(safeTop, roundSafe);
        int bottom = Math.max(safeBottom, roundSafe) + safeChin;
        return new int[]{left, top, right, bottom};
    }

    static float computeDragCancelSlopPx(int scaledTouchSlopPx, float density) {
        float safeDensity = Math.max(0.5f, density);
        float minWatchSlop = 16f * safeDensity;
        return Math.max(scaledTouchSlopPx, minWatchSlop);
    }

    static float computeDoubleTapSlopPx(int scaledDoubleTapSlopPx, float density) {
        float safeDensity = Math.max(0.5f, density);
        if (scaledDoubleTapSlopPx > 0) {
            return scaledDoubleTapSlopPx;
        }
        return 45f * safeDensity;
    }

    static float clampScaledSpPx(float rawSpPx, float baseSp, float density, float maxFontScale) {
        float safeDensity = Math.max(0.5f, density);
        float minPx = baseSp * safeDensity * 0.85f;
        float maxPx = baseSp * safeDensity * Math.max(1.0f, maxFontScale);
        if (rawSpPx <= 0f) {
            return baseSp * safeDensity;
        }
        return Math.max(minPx, Math.min(maxPx, rawSpPx));
    }

    static float computeClampedSpPx(float baseSp, float density, float scaledDensity, float maxFontScale) {
        float safeDensity = Math.max(0.5f, density);
        float rawSpPx = (scaledDensity > 0f) ? (baseSp * scaledDensity) : (baseSp * safeDensity);
        return clampScaledSpPx(rawSpPx, baseSp, safeDensity, maxFontScale);
    }

    static float computeBottomTextBaselineY(
            int w,
            int h,
            boolean isRound,
            int bottomChinPx,
            float squareBottomMarginPx,
            float textSizePx) {
        if (w <= 0 || h <= 0) return 0f;
        int chin = Math.max(0, bottomChinPx);
        float baseMargin = Math.max(0f, squareBottomMarginPx);
        float margin;
        if (isRound) {
            float roundSafe = Math.min(w, h) * ROUND_BOTTOM_INSET_FACTOR;
            margin = Math.max(baseMargin, roundSafe) + chin;
        } else {
            margin = baseMargin + chin;
        }
        float baseline = h - margin;
        float minBaseline = Math.max(textSizePx, h * 0.68f);
        return Math.max(minBaseline, Math.min(h - 2f, baseline));
    }

    static float computeRoundHudArcRadius(int w, int h, float arcInsetPx, float strokeWidthPx) {
        if (w <= 0 || h <= 0) return 0f;
        float inset = Math.max(Math.max(0f, arcInsetPx), Math.max(0f, strokeWidthPx) * 2f);
        return Math.max(0f, Math.min(w, h) * 0.5f - inset);
    }

    static float computeBloubBaseRadius(int w, int h, boolean isRound) {
        if (w <= 0 || h <= 0) return 0f;
        float peakPerBaseR = CLOUD_MAX_EXTENT * PEAK_BODY_SCALE * PEAK_WIDTH_FACTOR * PEAK_RING_EXPAND
                + MAX_BODY_OFFSET_FRAC;
        float avail;
        if (isRound) {
            float maxShiftY = MAX_OLED_DRIFT_Y_PX + h * CENTER_Y_SHIFT_FRAC;
            float radialDrift = (float) Math.hypot(MAX_OLED_DRIFT_X_PX, maxShiftY);
            avail = Math.min(w, h) * 0.5f - radialDrift - AURA_STROKE_PAD_PX - ROUND_BEZEL_MARGIN_PX;
        } else {
            float availX = w * 0.5f - MAX_OLED_DRIFT_X_PX - AURA_STROKE_PAD_PX;
            float availY = h * 0.5f - (MAX_OLED_DRIFT_Y_PX + h * CENTER_Y_SHIFT_FRAC) - AURA_STROKE_PAD_PX;
            avail = Math.min(availX, availY);
        }
        if (avail <= 0f) return 0f;
        float desired = Math.min(w, h) * DEFAULT_BASE_RADIUS_FRACTION;
        float bounded = avail / peakPerBaseR;
        return Math.min(desired, bounded);
    }

    static float computeBloubPeakAuraExtentPx(float baseR, int h, boolean isRound) {
        if (baseR <= 0f || h <= 0) return 0f;
        float peakPerBaseR = CLOUD_MAX_EXTENT * PEAK_BODY_SCALE * PEAK_WIDTH_FACTOR * PEAK_RING_EXPAND
                + MAX_BODY_OFFSET_FRAC;
        if (isRound) {
            float maxShiftY = MAX_OLED_DRIFT_Y_PX + h * CENTER_Y_SHIFT_FRAC;
            float radialDrift = (float) Math.hypot(MAX_OLED_DRIFT_X_PX, maxShiftY);
            return baseR * peakPerBaseR + radialDrift + AURA_STROKE_PAD_PX;
        }
        return baseR * peakPerBaseR + MAX_OLED_DRIFT_X_PX + AURA_STROKE_PAD_PX;
    }
}
