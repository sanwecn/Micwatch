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
import android.view.Gravity;
import android.view.WindowManager;
import android.widget.LinearLayout;
import android.widget.TextView;

/** Short, dismissible alert. The bridge and the face's window flags stay untouched. */
public final class DoorAlertActivity extends Activity {
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final DoorAlertSound sound = new DoorAlertSound();
    private LinearLayout panel;
    private TextView detail;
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
        panel.setGravity(Gravity.CENTER);
        panel.setOnClickListener(v -> dismiss());
        boolean zh = WatchStrings.isZh();
        TextView title = addLine(zh ? "推门提醒" : "Door alert", 26);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        detail = addLine("", 15);
        TextView hint = addLine(zh ? "轻触停止" : "Tap to stop", 12);
        hint.setPadding(0, Math.round(12 * getResources().getDisplayMetrics().density), 0, 0);
        setContentView(panel);
        showAlert(getIntent());
    }

    private TextView addLine(String text, int sp) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTextColor(0xff211300);
        view.setTextSize(sp);
        view.setGravity(Gravity.CENTER);
        view.setSingleLine();
        view.setEllipsize(TextUtils.TruncateAt.END);
        panel.addView(view);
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
