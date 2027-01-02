package com.nomi.watchmic;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Canvas;
import android.graphics.Typeface;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.widget.LinearLayout;
import android.widget.TextView;

/** Short, dismissible alert. The bridge and the face's window flags stay untouched. */
public final class StrongAlertActivity extends Activity {
    static final String EXTRA_KIND = "com.nomi.watchmic.extra.ALERT_KIND";
    static final String EXTRA_SKIN = "com.nomi.watchmic.extra.SKIN";
    static final int DETAIL_MAX_LINES = 2;
    static final int DETAIL_MAX_LINES_WITH_DIAG = 1;
    static final int DIAGNOSTIC_MAX_LINES = 2;
    static final int DIAGNOSTIC_TEXT_SIZE_SP = 11;
    // A fresh activity may be created for every alert. Keep the shuffle across windows.
    private static final StrongAlertRenderer.Shuffle EFFECTS = new StrongAlertRenderer.Shuffle();

    private final Handler handler = new Handler(Looper.getMainLooper());
    private final StrongAlertSound sound = new StrongAlertSound();
    private LinearLayout panel;
    private Skin skin;
    private StrongAlertRenderer.Effect effect;
    private View animation;
    private LinearLayout captionBox;
    private TextView detail;
    private TextView diagnostic;
    private String alertTitle = "";
    private String baseCaption = "";
    private long startedAt;

    @Override
    @SuppressWarnings("deprecation") // API 26 predates manifest turnScreenOn/showWhenLocked.
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (Build.VERSION.SDK_INT < 27) {
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_TURN_SCREEN_ON
                    | WindowManager.LayoutParams.FLAG_SHOW_WHEN_LOCKED);
        }
        panel = new LinearLayout(this);
        panel.setKeepScreenOn(true);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setOnClickListener(v -> {
            if (WatchPolicy.isStrongAlertStopAllowed(SystemClock.elapsedRealtime() - startedAt)) {
                dismiss();
            }
        });

        // Let the face reach the edges. Only the caption needs a text-safe inset.
        boolean round = getResources().getConfiguration().isScreenRound();
        animation = new View(this) {
            private final StrongAlertRenderer renderer = new StrongAlertRenderer();

            @Override
            protected void onDraw(Canvas canvas) {
                long elapsed = SystemClock.elapsedRealtime() - startedAt;
                renderer.draw(canvas, getWidth(), getHeight(), skin, effect,
                        Math.min(elapsed, WatchPolicy.STRONG_ALERT_DURATION_MS), WatchPolicy.STRONG_ALERT_PHASE_MS);
                if (!isFinishing() && elapsed < WatchPolicy.STRONG_ALERT_DURATION_MS) {
                    postInvalidateDelayed(16L);
                }
            }
        };
        panel.addView(animation, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));

        float density = getResources().getDisplayMetrics().density;
        captionBox = new LinearLayout(this);
        captionBox.setOrientation(LinearLayout.VERTICAL);
        captionBox.setGravity(Gravity.CENTER_HORIZONTAL);

        detail = new TextView(this);
        detail.setTextColor(0xfff6fbff);
        detail.setTextSize(14);
        detail.setTypeface(Typeface.DEFAULT_BOLD);
        detail.setGravity(Gravity.CENTER);
        detail.setIncludeFontPadding(false);
        detail.setMaxLines(DETAIL_MAX_LINES);
        detail.setEllipsize(TextUtils.TruncateAt.END);
        captionBox.addView(detail, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));

        diagnostic = new TextView(this);
        diagnostic.setTextColor(0xffffd54f);
        diagnostic.setTextSize(DIAGNOSTIC_TEXT_SIZE_SP);
        diagnostic.setGravity(Gravity.CENTER);
        diagnostic.setIncludeFontPadding(false);
        diagnostic.setMaxLines(DIAGNOSTIC_MAX_LINES);
        diagnostic.setEllipsize(TextUtils.TruncateAt.END);
        diagnostic.setVisibility(View.GONE);
        LinearLayout.LayoutParams diagLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        diagLp.topMargin = Math.round(2f * density);
        captionBox.addView(diagnostic, diagLp);

        int gap = Math.round(6f * density);
        panel.setOnApplyWindowInsetsListener((v, insets) -> {
            android.util.DisplayMetrics screen = getResources().getDisplayMetrics();
            int[] pad = WatchOverlayView.computeSafePadding(
                    screen.widthPixels, screen.heightPixels, round, insets.getSystemWindowInsetBottom(), gap, 0, gap);
            captionBox.setPadding(pad[0], 0, pad[2], pad[3]);
            return insets;
        });
        panel.addView(captionBox, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        setContentView(panel);
        showAlert(getIntent());
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        showAlert(intent);
    }

    private void showAlert(Intent intent) {
        handler.removeCallbacksAndMessages(null);
        int kind = intent.getIntExtra(EXTRA_KIND, Protocol.DESK_ALERT_STRONG);
        skin = Skin.fromId(intent.getStringExtra(EXTRA_SKIN));
        effect = skin == Skin.BLOUB_CLOUD ? EFFECTS.next() : StrongAlertRenderer.Effect.BOUNCE;
        String title = WatchStrings.deskAlertNotifTitle(kind);
        String text = intent.getStringExtra(Intent.EXTRA_TEXT);
        String caption = TextUtils.isEmpty(text) ? title : text;
        alertTitle = title;
        baseCaption = caption;
        detail.setMaxLines(DETAIL_MAX_LINES);
        detail.setText(caption);
        diagnostic.setText("");
        diagnostic.setVisibility(View.GONE);
        // Keep the action discoverable to screen readers without a visible button.
        panel.setContentDescription((title.equals(caption) ? title : title + " " + caption)
                + " " + WatchStrings.strongAlertStopButton());
        detail.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        diagnostic.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        panel.setEnabled(false);
        startedAt = SystemClock.elapsedRealtime();
        animation.invalidate();
        handler.postDelayed(() -> panel.setEnabled(true), WatchPolicy.STRONG_ALERT_TOUCH_GUARD_MS);
        handler.postDelayed(this::dismiss, WatchPolicy.STRONG_ALERT_DURATION_MS);
        sound.play(this, this::onPlaybackStatus);
    }

    private void onPlaybackStatus(StrongAlertSound.PlaybackStatus status) {
        if (isFinishing() || detail == null || diagnostic == null) {
            return;
        }
        String hint = StrongAlertSound.diagnosticHint(status, WatchStrings.getActiveLang());
        if (hint.isEmpty()) {
            return;
        }
        detail.setMaxLines(DETAIL_MAX_LINES_WITH_DIAG);
        diagnostic.setText(hint);
        diagnostic.setVisibility(View.VISIBLE);
        String baseDesc = alertTitle.equals(baseCaption) ? alertTitle : alertTitle + " " + baseCaption;
        panel.setContentDescription(baseDesc + " " + hint + " " + WatchStrings.strongAlertStopButton());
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
