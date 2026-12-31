package com.nomi.watchmic;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Typeface;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.text.TextUtils;
import android.util.DisplayMetrics;
import android.view.Gravity;
import android.view.WindowManager;
import android.widget.LinearLayout;
import android.widget.TextView;

/** Short, dismissible alert. The bridge and the face's window flags stay untouched. */
public final class DoorAlertActivity extends Activity {
    static final int DETAIL_MAX_LINES = 2;

    private final Handler handler = new Handler(Looper.getMainLooper());
    private final DoorAlertSound sound = new DoorAlertSound();
    private LinearLayout panel;
    private TextView detail;
    private boolean isScreenRound;
    private int bottomChinInsetPx = 0;
    private float density = 1f;
    private long startedAt;

    @Override
    @SuppressWarnings("deprecation") // API 26 predates manifest turnScreenOn/showWhenLocked.
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (Build.VERSION.SDK_INT < 27) {
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_TURN_SCREEN_ON
                    | WindowManager.LayoutParams.FLAG_SHOW_WHEN_LOCKED);
        }
        DisplayMetrics dm = getResources().getDisplayMetrics();
        density = Math.max(0.5f, dm.density);
        isScreenRound = getResources().getConfiguration().isScreenRound();

        panel = new LinearLayout(this);
        panel.setKeepScreenOn(true);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setGravity(Gravity.CENTER);
        panel.setOnClickListener(v -> dismiss());
        applyPanelSafePadding(dm.widthPixels, dm.heightPixels);
        panel.setOnApplyWindowInsetsListener((v, insets) -> {
            if (insets != null) {
                boolean roundChanged = insets.isRound() && !isScreenRound;
                if (roundChanged) {
                    isScreenRound = true;
                }
                int chin = Math.max(0, insets.getSystemWindowInsetBottom());
                if (chin != bottomChinInsetPx || roundChanged) {
                    bottomChinInsetPx = chin;
                    int w = v.getWidth();
                    int h = v.getHeight();
                    if (w <= 0 || h <= 0) {
                        DisplayMetrics m = getResources().getDisplayMetrics();
                        w = m.widthPixels;
                        h = m.heightPixels;
                    }
                    applyPanelSafePadding(w, h);
                }
            }
            return insets;
        });
        panel.addOnLayoutChangeListener((v, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) -> {
            int w = right - left;
            int h = bottom - top;
            int oldW = oldRight - oldLeft;
            int oldH = oldBottom - oldTop;
            if (w > 0 && h > 0 && (w != oldW || h != oldH)) {
                applyPanelSafePadding(w, h);
            }
        });

        boolean zh = WatchStrings.isZh();
        int lineHorizPad = Math.round(4f * density);
        TextView title = addLine(zh ? "推门提醒" : "Door alert", 26, 1, lineHorizPad);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        detail = addLine("", 15, DETAIL_MAX_LINES, lineHorizPad);
        detail.setPadding(lineHorizPad, Math.round(4f * density), lineHorizPad, 0);
        TextView hint = addLine(zh ? "轻触停止" : "Tap to stop", 12, 1, lineHorizPad);
        hint.setPadding(lineHorizPad, Math.round(12f * density), lineHorizPad, 0);
        setContentView(panel);
        panel.requestApplyInsets();
        showAlert(getIntent());
    }

    private void applyPanelSafePadding(int widthPx, int heightPx) {
        int basePx = Math.round(WatchPolicy.DOOR_ALERT_BASE_PADDING_DP * density);
        WatchOverlayView.applySafePadding(
                panel, widthPx, heightPx, isScreenRound, bottomChinInsetPx, basePx, basePx, basePx);
    }

    private TextView addLine(String text, int sp, int maxLines, int horizPadPx) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTextColor(0xff211300);
        view.setTextSize(sp);
        view.setGravity(Gravity.CENTER);
        if (maxLines <= 1) {
            view.setSingleLine(true);
        } else {
            view.setSingleLine(false);
            view.setMaxLines(maxLines);
        }
        view.setEllipsize(TextUtils.TruncateAt.END);
        view.setPadding(horizPadPx, 0, horizPadPx, 0);
        panel.addView(view, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT));
        return view;
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        showAlert(intent);
    }

    private void showAlert(Intent intent) {
        handler.removeCallbacksAndMessages(null);
        detail.setText(intent.getStringExtra(Intent.EXTRA_TEXT));
        startedAt = SystemClock.elapsedRealtime();
        pulse();
        sound.play(this);
    }

    private void pulse() {
        long elapsed = SystemClock.elapsedRealtime() - startedAt;
        int color = WatchPolicy.doorAlertColor(elapsed);
        if (color == 0) {
            dismiss();
            return;
        }
        panel.setBackgroundColor(color);
        handler.postDelayed(this::pulse, WatchPolicy.DOOR_PHASE_MS - elapsed % WatchPolicy.DOOR_PHASE_MS);
    }

    private void dismiss() {
        handler.removeCallbacksAndMessages(null);
        sound.stop();
        if (!isFinishing()) finish();
    }

    @Override
    protected void onStop() {
        dismiss();
        super.onStop();
    }
}
