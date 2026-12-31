package com.nomi.watchmic;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.TextView;

/**
 * Lightweight pure-black OLED calibrating overlay for Wear OS.
 * Renders a crisp circular progress ring around the inner bezel, an acoustic wave badge,
 * localized status copy, and a single-tap Stop pill button (>= 48dp touch target) within
 * round-screen safe insets.
 */
public final class CalibrationOverlayView extends WatchOverlayView {

    public interface Listener {
        void onStopCalibration();
    }

    private static final int RING_TRACK = 0xFF1E2023;
    private static final int RING_ACCENT = 0xFF38BDF8;
    private static final int WAVE_BADGE_BG = 0x2238BDF8;
    private static final int STOP_FILL = 0x1AFF919E;
    private static final int STOP_STROKE = 0x80FF919E;
    private static final int STOP_TEXT = 0xFFFF919E;

    private final Paint ringTrackPaint;
    private final Paint ringProgressPaint;
    private final RectF ringRect = new RectF();
    private final float ringStrokePx;
    private final float ringInsetPx;

    private final TextView titleView;
    private final TextView sublabelView;
    private final TextView stopButton;

    private float progress01 = 0f;
    private Listener listener;

    public CalibrationOverlayView(Context context) {
        super(context, 14f, 12f, 12f);
        setClickable(true);
        setFocusable(true);
        setWillNotDraw(false);

        ringStrokePx = Math.max(2f, dpF(3f));
        ringInsetPx = dpF(5f) + ringStrokePx * 0.5f;

        ringTrackPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        ringTrackPaint.setStyle(Paint.Style.STROKE);
        ringTrackPaint.setStrokeWidth(ringStrokePx);
        ringTrackPaint.setColor(RING_TRACK);

        ringProgressPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        ringProgressPaint.setStyle(Paint.Style.STROKE);
        ringProgressPaint.setStrokeWidth(ringStrokePx);
        ringProgressPaint.setStrokeCap(Paint.Cap.ROUND);
        ringProgressPaint.setColor(RING_ACCENT);

        contentContainer.setGravity(Gravity.CENTER);

        WaveIconView waveIcon = new WaveIconView(context);
        int iconSize = dp(32f);
        LayoutParams iconLp = new LayoutParams(iconSize, iconSize);
        iconLp.bottomMargin = dp(6f);
        contentContainer.addView(waveIcon, iconLp);

        titleView = new TextView(context);
        titleView.setText(WatchStrings.calibratingEqTitle());
        titleView.setTextColor(FG_PRIMARY);
        titleView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f);
        titleView.setTypeface(Typeface.DEFAULT_BOLD);
        titleView.setGravity(Gravity.CENTER);
        titleView.setSingleLine(true);
        titleView.setEllipsize(TextUtils.TruncateAt.END);
        LayoutParams titleLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        titleLp.bottomMargin = dp(2f);
        contentContainer.addView(titleView, titleLp);

        sublabelView = new TextView(context);
        sublabelView.setText(WatchStrings.calibratingEqSublabel());
        sublabelView.setTextColor(FG_SUB);
        sublabelView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f);
        sublabelView.setGravity(Gravity.CENTER);
        sublabelView.setSingleLine(true);
        sublabelView.setEllipsize(TextUtils.TruncateAt.END);
        LayoutParams subLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        subLp.bottomMargin = dp(8f);
        contentContainer.addView(sublabelView, subLp);

        stopButton = new TextView(context);
        stopButton.setText(WatchStrings.calibratingEqStop());
        stopButton.setTextColor(STOP_TEXT);
        stopButton.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f);
        stopButton.setTypeface(Typeface.DEFAULT_BOLD);
        stopButton.setGravity(Gravity.CENTER);
        stopButton.setSingleLine(true);
        stopButton.setEllipsize(TextUtils.TruncateAt.END);
        int stopMinH = dp(MIN_TOUCH_TARGET_DP);
        stopButton.setMinWidth(dp(96f));
        stopButton.setMinHeight(stopMinH);
        stopButton.setMinimumHeight(stopMinH);
        stopButton.setPadding(dp(22f), dp(8f), dp(22f), dp(8f));
        stopButton.setClickable(true);
        applyRoundedBackground(stopButton, 24f, STOP_FILL, Math.max(1, dp(1f)), STOP_STROKE);
        stopButton.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                triggerStop();
            }
        });
        LayoutParams stopLp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        contentContainer.addView(stopButton, stopLp);
    }

    public void setListener(Listener listener) {
        this.listener = listener;
    }

    public void show(float initialProgress01) {
        refreshLanguage();
        this.progress01 = Math.max(0f, Math.min(1f, initialProgress01));
        invalidate();
    }

    public void setProgress(float progress01) {
        float clamped = Math.max(0f, Math.min(1f, progress01));
        if (Math.abs(clamped - this.progress01) >= 0.01f) {
            this.progress01 = clamped;
            invalidate();
        }
    }

    public void refreshLanguage() {
        setTextIfChanged(titleView, WatchStrings.calibratingEqTitle());
        setTextIfChanged(sublabelView, WatchStrings.calibratingEqSublabel());
        setTextIfChanged(stopButton, WatchStrings.calibratingEqStop());
    }

    public void triggerStop() {
        if (listener != null) {
            listener.onStopCalibration();
        }
    }

    @Override
    protected void dispatchDraw(Canvas canvas) {
        super.dispatchDraw(canvas);
        int w = getWidth();
        int h = getHeight();
        if (w <= 0 || h <= 0) return;

        float dim = Math.min(w, h);
        float cx = w * 0.5f;
        float cy = h * 0.5f;
        float radius = Math.max(1f, dim * 0.5f - ringInsetPx);
        ringRect.set(cx - radius, cy - radius, cx + radius, cy + radius);

        canvas.drawOval(ringRect, ringTrackPaint);
        float sweepDeg = Math.max(24f, progress01 * 360f);
        canvas.drawArc(ringRect, -90f, sweepDeg, false, ringProgressPaint);
    }

    private final class WaveIconView extends View {
        private final Paint bgPaint;
        private final Paint barPaint;
        private final float[] barHeights = {0.28f, 0.56f, 0.85f, 0.56f, 0.28f};

        WaveIconView(Context context) {
            super(context);
            bgPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
            bgPaint.setStyle(Paint.Style.FILL);
            bgPaint.setColor(WAVE_BADGE_BG);

            barPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
            barPaint.setStyle(Paint.Style.STROKE);
            barPaint.setStrokeCap(Paint.Cap.ROUND);
            barPaint.setColor(RING_ACCENT);
        }

        @Override
        protected void onDraw(Canvas canvas) {
            int w = getWidth();
            int h = getHeight();
            if (w <= 0 || h <= 0) return;
            float cx = w * 0.5f;
            float cy = h * 0.5f;
            float r = Math.min(w, h) * 0.5f;
            canvas.drawCircle(cx, cy, r, bgPaint);

            float strokeW = Math.max(1.5f, r * 0.14f);
            barPaint.setStrokeWidth(strokeW);
            float spacing = r * 0.26f;
            float maxHalf = r * 0.52f;
            for (int i = 0; i < barHeights.length; i++) {
                float x = cx + (i - 2) * spacing;
                float halfLen = maxHalf * barHeights[i];
                canvas.drawLine(x, cy - halfLen, x, cy + halfLen, barPaint);
            }
        }
    }
}
