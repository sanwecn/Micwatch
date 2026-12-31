package com.nomi.watchmic;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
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
public final class DoorAlertActivity extends Activity {
    private static final float GUARDED_BUTTON_ALPHA = 0.45f;

    private final Handler handler = new Handler(Looper.getMainLooper());
    private final DoorAlertSound sound = new DoorAlertSound();
    private LinearLayout panel;
    private TextView detail;
    private TextView audioStatusView;
    private TextView stopButton;
    private long startedAt;

    @Override
    @SuppressWarnings("deprecation") // API 26 predates manifest turnScreenOn/showWhenLocked.
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (Build.VERSION.SDK_INT < 27) {
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_TURN_SCREEN_ON
                    | WindowManager.LayoutParams.FLAG_SHOW_WHEN_LOCKED);
        }
        float density = getResources().getDisplayMetrics().density;
        int padH = Math.round(16 * density);
        int padTop = Math.round(20 * density);
        int padBottom = Math.round(18 * density);

        panel = new LinearLayout(this);
        panel.setKeepScreenOn(true);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setGravity(Gravity.CENTER_HORIZONTAL);
        panel.setPadding(padH, padTop, padH, padBottom);

        LinearLayout centerBox = new LinearLayout(this);
        centerBox.setOrientation(LinearLayout.VERTICAL);
        centerBox.setGravity(Gravity.CENTER);
        LinearLayout.LayoutParams centerLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1.0f);
        panel.addView(centerBox, centerLp);

        TextView title = addLine(centerBox, WatchStrings.doorAlertTitle(), 24);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        detail = addLine(centerBox, "", 15);
        detail.setPadding(0, Math.round(4 * density), 0, 0);

        audioStatusView = addLine(panel, "", 11);
        audioStatusView.setVisibility(View.GONE);
        audioStatusView.setPadding(0, 0, 0, Math.round(6 * density));

        stopButton = new TextView(this);
        stopButton.setText(WatchStrings.doorAlertStopButton());
        stopButton.setTextColor(0xffffe681);
        stopButton.setTextSize(14);
        stopButton.setTypeface(Typeface.DEFAULT_BOLD);
        stopButton.setGravity(Gravity.CENTER);
        stopButton.setSingleLine();
        stopButton.setEllipsize(TextUtils.TruncateAt.END);
        int btnPadH = Math.round(22 * density);
        int btnPadV = Math.round(10 * density);
        stopButton.setPadding(btnPadH, btnPadV, btnPadH, btnPadV);
        GradientDrawable btnBg = new GradientDrawable();
        btnBg.setColor(0xff211300);
        btnBg.setCornerRadius(20 * density);
        stopButton.setBackground(btnBg);
        stopButton.setOnClickListener(v -> {
            long elapsed = SystemClock.elapsedRealtime() - startedAt;
            if (!WatchPolicy.isDoorAlertStopAllowed(elapsed)) {
                return;
            }
            dismiss();
        });
        LinearLayout.LayoutParams btnLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        btnLp.gravity = Gravity.CENTER_HORIZONTAL;
        panel.addView(stopButton, btnLp);

        setContentView(panel);
        showAlert(getIntent());
    }

    private TextView addLine(LinearLayout parent, String text, int sp) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTextColor(0xff211300);
        view.setTextSize(sp);
        view.setGravity(Gravity.CENTER);
        view.setSingleLine();
        view.setEllipsize(TextUtils.TruncateAt.END);
        parent.addView(view);
        return view;
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        showAlert(intent);
    }

    private void showAlert(Intent intent) {
        handler.removeCallbacksAndMessages(null);
        String text = (intent != null) ? intent.getStringExtra(Intent.EXTRA_TEXT) : null;
        detail.setText(text != null ? text : "");
        audioStatusView.setText("");
        audioStatusView.setVisibility(View.GONE);
        setStopButtonGuarded(true);
        startedAt = SystemClock.elapsedRealtime();
        handler.postDelayed(() -> setStopButtonGuarded(false), WatchPolicy.DOOR_TOUCH_GUARD_MS);
        pulse();
        sound.play(this, this::updateAudioStatus);
    }

    private void setStopButtonGuarded(boolean guarded) {
        if (stopButton == null) return;
        stopButton.setEnabled(!guarded);
        stopButton.setAlpha(guarded ? GUARDED_BUTTON_ALPHA : 1.0f);
    }

    private void updateAudioStatus(DoorAlertSound.AudioStatus status) {
        if (audioStatusView == null || status == null) return;
        if (status == DoorAlertSound.AudioStatus.CUSTOM_AUDIO) {
            audioStatusView.setText("");
            audioStatusView.setVisibility(View.GONE);
        } else if (status == DoorAlertSound.AudioStatus.SYSTEM_FALLBACK) {
            audioStatusView.setText(WatchStrings.doorAlertAudioSystemFallback());
            audioStatusView.setVisibility(View.VISIBLE);
        } else if (status == DoorAlertSound.AudioStatus.TONE_FALLBACK) {
            audioStatusView.setText(WatchStrings.doorAlertAudioToneFallback());
            audioStatusView.setVisibility(View.VISIBLE);
        } else {
            audioStatusView.setText(WatchStrings.doorAlertAudioSilent());
            audioStatusView.setVisibility(View.VISIBLE);
        }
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
