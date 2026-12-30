package com.nomi.watchmic;

import android.content.Context;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.util.DisplayMetrics;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.WindowInsets;
import android.widget.LinearLayout;
import android.widget.ScrollView;

/**
 * Shared Wear OS monochrome OLED overlay base class handling root container setup,
 * density conversion, round/chin WindowInsets safe padding, crown viewport-centering scroll,
 * and standard focused border styling.
 */
abstract class WatchOverlayView extends LinearLayout {

    static final int FG_PRIMARY = 0xFFEAF4FF;
    static final int FG_SUB = 0xFF8A98A8;
    static final int WARN_AMBER = 0xFFF0B050;
    static final int CARD_BG = 0xFF12151A;
    static final int CARD_STROKE = 0xFF343E4A;
    static final int CARD_SEL_STROKE = 0xFFEAF4FF;

    // Wear OS inscribed-square safe inset factor: (1 - sqrt(2)/2) / 2 ~= 0.14645
    static final float ROUND_INSET_FACTOR = 0.1465f;

    protected final ScrollView scrollView;
    protected final LinearLayout contentContainer;

    private final float baseHorizDp;
    private final float baseTopDp;
    private final float baseBottomDp;
    private boolean isScreenRound;
    private int bottomChinInsetPx = 0;

    WatchOverlayView(Context context, float baseHorizDp, float baseTopDp, float baseBottomDp) {
        super(context);
        this.baseHorizDp = baseHorizDp;
        this.baseTopDp = baseTopDp;
        this.baseBottomDp = baseBottomDp;

        setOrientation(VERTICAL);
        setBackgroundColor(Color.BLACK);
        setGravity(Gravity.CENTER_HORIZONTAL);

        isScreenRound = context.getResources().getConfiguration().isScreenRound();

        scrollView = new ScrollView(context);
        scrollView.setClipToPadding(false);
        scrollView.setFillViewport(true);
        scrollView.setVerticalScrollBarEnabled(false);

        contentContainer = new LinearLayout(context);
        contentContainer.setOrientation(VERTICAL);
        contentContainer.setGravity(Gravity.CENTER_HORIZONTAL);

        scrollView.addView(contentContainer, new ScrollView.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        addView(scrollView, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        DisplayMetrics dm = getResources().getDisplayMetrics();
        updateSafePadding(dm.widthPixels, dm.heightPixels);
    }

    protected float dpF(float dp) {
        return TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_DIP, dp, getResources().getDisplayMetrics());
    }

    protected int dp(float dp) {
        return Math.round(dpF(dp));
    }

    static int[] computeSafePadding(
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

    protected void updateSafePadding(int widthPx, int heightPx) {
        if (scrollView == null) return;
        int[] pad = computeSafePadding(
                widthPx,
                heightPx,
                isScreenRound,
                bottomChinInsetPx,
                dp(baseHorizDp),
                dp(baseTopDp),
                dp(baseBottomDp));
        scrollView.setPadding(pad[0], pad[1], pad[2], pad[3]);
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        requestApplyInsets();
    }

    @Override
    public WindowInsets onApplyWindowInsets(WindowInsets insets) {
        if (insets != null) {
            boolean roundChanged = insets.isRound() && !isScreenRound;
            if (roundChanged) {
                isScreenRound = true;
            }
            int chin = Math.max(0, insets.getSystemWindowInsetBottom());
            if (chin != bottomChinInsetPx || roundChanged) {
                bottomChinInsetPx = chin;
                int w = getWidth();
                int h = getHeight();
                if (w <= 0 || h <= 0) {
                    DisplayMetrics dm = getResources().getDisplayMetrics();
                    w = dm.widthPixels;
                    h = dm.heightPixels;
                }
                updateSafePadding(w, h);
            }
        }
        return super.onApplyWindowInsets(insets);
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        if (w > 0 && h > 0) {
            updateSafePadding(w, h);
        }
    }

    protected void scrollTargetIntoView(final View target) {
        if (scrollView == null || target == null) return;
        scrollView.post(new Runnable() {
            @Override
            public void run() {
                int viewportHeight = scrollView.getHeight()
                        - scrollView.getPaddingTop()
                        - scrollView.getPaddingBottom();
                if (viewportHeight <= 0) return;
                int itemCenter = (target.getTop() + target.getBottom()) / 2;
                int targetScrollY = Math.max(0, itemCenter - viewportHeight / 2);
                scrollView.smoothScrollTo(0, targetScrollY);
            }
        });
    }

    protected void applyFocusBackground(View target, float cornerRadiusDp, boolean selected) {
        if (target == null) return;
        GradientDrawable gd = new GradientDrawable();
        gd.setCornerRadius(dpF(cornerRadiusDp));
        gd.setColor(CARD_BG);
        int strokeWidthPx = selected ? Math.max(2, dp(1.5f)) : Math.max(1, dp(0.75f));
        gd.setStroke(strokeWidthPx, selected ? CARD_SEL_STROKE : CARD_STROKE);
        target.setBackground(gd);
    }
}
