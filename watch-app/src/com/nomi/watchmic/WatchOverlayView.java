package com.nomi.watchmic;

import android.content.Context;
import android.graphics.Color;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.util.DisplayMetrics;
import android.view.Gravity;
import android.view.View;
import android.view.WindowInsets;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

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

    protected final LinearLayout headerContainer;
    protected final ScrollView scrollView;
    protected final LinearLayout contentContainer;

    private final float baseHorizDp;
    private final float baseTopDp;
    private final float baseBottomDp;
    private final float density;
    protected final int focusStrokeSelectedPx;
    protected final int focusStrokeNormalPx;
    private boolean isScreenRound;
    private int bottomChinInsetPx = 0;
    private View pendingScrollTarget;
    private final Runnable scrollToTargetRunnable = new Runnable() {
        @Override
        public void run() {
            View target = pendingScrollTarget;
            pendingScrollTarget = null;
            if (scrollView == null || target == null) return;
            int viewportHeight = scrollView.getHeight()
                    - scrollView.getPaddingTop()
                    - scrollView.getPaddingBottom();
            if (viewportHeight <= 0) return;
            int itemCenter = (target.getTop() + target.getBottom()) / 2;
            int targetScrollY = Math.max(0, itemCenter - viewportHeight / 2);
            scrollView.smoothScrollTo(0, targetScrollY);
        }
    };

    WatchOverlayView(Context context, float baseHorizDp, float baseTopDp, float baseBottomDp) {
        this(context, baseHorizDp, baseTopDp, baseBottomDp, false);
    }

    WatchOverlayView(
            Context context,
            float baseHorizDp,
            float baseTopDp,
            float baseBottomDp,
            boolean withPinnedHeader) {
        super(context);
        this.baseHorizDp = baseHorizDp;
        this.baseTopDp = baseTopDp;
        this.baseBottomDp = baseBottomDp;

        DisplayMetrics dm = getResources().getDisplayMetrics();
        this.density = dm.density;
        this.focusStrokeSelectedPx = Math.max(2, dp(1.5f));
        this.focusStrokeNormalPx = Math.max(1, dp(0.75f));

        setOrientation(VERTICAL);
        setBackgroundColor(Color.BLACK);
        setGravity(Gravity.CENTER_HORIZONTAL);

        isScreenRound = context.getResources().getConfiguration().isScreenRound();

        if (withPinnedHeader) {
            headerContainer = new LinearLayout(context);
            headerContainer.setOrientation(VERTICAL);
            headerContainer.setGravity(Gravity.CENTER_HORIZONTAL);
            addView(headerContainer, new LayoutParams(
                    LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        } else {
            headerContainer = null;
        }

        scrollView = new ScrollView(context);
        scrollView.setClipToPadding(false);
        scrollView.setFillViewport(true);
        scrollView.setVerticalScrollBarEnabled(false);

        contentContainer = new LinearLayout(context);
        contentContainer.setOrientation(VERTICAL);
        contentContainer.setGravity(Gravity.CENTER_HORIZONTAL);

        scrollView.addView(contentContainer, new ScrollView.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        if (withPinnedHeader) {
            addView(scrollView, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f));
        } else {
            addView(scrollView, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));
        }

        updateSafePadding(dm.widthPixels, dm.heightPixels);
    }

    protected float dpF(float dp) {
        return dp * density;
    }

    protected int dp(float dp) {
        return Math.round(dp * density);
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
        if (headerContainer != null) {
            headerContainer.setPadding(pad[0], pad[1], pad[2], 0);
            scrollView.setPadding(pad[0], 0, pad[2], pad[3]);
        } else {
            scrollView.setPadding(pad[0], pad[1], pad[2], pad[3]);
        }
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

    @Override
    protected void onDetachedFromWindow() {
        pendingScrollTarget = null;
        if (scrollView != null) {
            scrollView.removeCallbacks(scrollToTargetRunnable);
        }
        super.onDetachedFromWindow();
    }

    protected void scrollTargetIntoView(final View target) {
        if (scrollView == null || target == null) return;
        pendingScrollTarget = target;
        scrollView.removeCallbacks(scrollToTargetRunnable);
        scrollView.post(scrollToTargetRunnable);
    }

    protected void applyRoundedBackground(
            View target, float cornerRadiusDp, int fillColor, int strokeWidthPx, int strokeColor) {
        if (target == null) return;
        Drawable existing = target.getBackground();
        GradientDrawable gd;
        boolean attached;
        if (existing instanceof GradientDrawable) {
            gd = (GradientDrawable) existing;
            attached = true;
        } else {
            gd = new GradientDrawable();
            gd.setCornerRadius(dpF(cornerRadiusDp));
            attached = false;
        }
        gd.setColor(fillColor);
        gd.setStroke(strokeWidthPx, strokeColor);
        if (!attached) {
            target.setBackground(gd);
        }
    }

    protected void applyFocusBackground(View target, float cornerRadiusDp, boolean selected) {
        applyRoundedBackground(
                target,
                cornerRadiusDp,
                CARD_BG,
                selected ? focusStrokeSelectedPx : focusStrokeNormalPx,
                selected ? CARD_SEL_STROKE : CARD_STROKE);
    }

    protected static void setTextIfChanged(TextView tv, CharSequence text) {
        if (tv == null) return;
        CharSequence current = tv.getText();
        String curStr = current != null ? current.toString() : null;
        String newStr = text != null ? text.toString() : null;
        if (curStr == null ? newStr == null : curStr.equals(newStr)) {
            return;
        }
        tv.setText(text);
    }
}
