package com.nomi.watchmic;

import android.content.Context;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Build;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

/**
 * Monochrome OLED mode picker tailored for 368x448 square watch display.
 */
public class ModePickerView extends LinearLayout {

    public interface OnModeSelectedListener {
        void onModeSelected(Mode mode);
    }

    private static final int FG_PRIMARY = Color.rgb(234, 244, 255);
    private static final int FG_SUB = Color.rgb(138, 152, 168);
    private static final int CARD_BG = Color.rgb(18, 21, 26);
    private static final int CARD_STROKE = Color.rgb(52, 62, 74);
    private static final int CARD_SEL_STROKE = Color.rgb(234, 244, 255);

    private final View[] cards = new View[4];
    private final Mode[] modes = new Mode[]{Mode.USB, Mode.WIFI, Mode.WIFI_MIC, Mode.BLUETOOTH};
    private int focusedIndex = 1; // Default highlight Wi-Fi necklace mode
    private OnModeSelectedListener listener;

    public ModePickerView(Context context) {
        super(context);
        setOrientation(VERTICAL);
        setBackgroundColor(Color.BLACK);
        setGravity(Gravity.CENTER_HORIZONTAL);
        setPadding(22, 16, 22, 12);

        TextView title = new TextView(context);
        title.setText("NOMI 音频模式");
        title.setTextColor(FG_PRIMARY);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setGravity(Gravity.CENTER);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            title.setAccessibilityHeading(true);
        }
        LayoutParams titleLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        titleLp.bottomMargin = 10;
        addView(title, titleLp);

        cards[0] = buildCard(context, 0, "USB 麦克风", "有线 48kHz · 插线自动连", Mode.USB);
        cards[1] = buildCard(context, 1, "Wi-Fi 项链", "双向听+说 · 硬件回声消除", Mode.WIFI);
        cards[2] = buildCard(context, 2, "Wi-Fi 纯麦", "无外放 · 无线纯收音省电", Mode.WIFI_MIC);
        cards[3] = buildCard(context, 3, "蓝牙纯麦", "无网直连 · 离线省电", Mode.BLUETOOTH);

        for (View c : cards) {
            LayoutParams lp = new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f);
            lp.bottomMargin = 8;
            addView(c, lp);
        }
        updateFocusStyles();
    }

    private View buildCard(Context context, final int idx, String mainText, String subText, final Mode mode) {
        LinearLayout box = new LinearLayout(context);
        box.setOrientation(VERTICAL);
        box.setGravity(Gravity.CENTER_VERTICAL);
        box.setPadding(18, 6, 18, 6);
        box.setClickable(true);
        box.setFocusable(true);
        box.setContentDescription(mainText + "，" + subText);

        TextView tvMain = new TextView(context);
        tvMain.setText(mainText);
        tvMain.setTextColor(FG_PRIMARY);
        tvMain.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.5f);
        tvMain.setTypeface(Typeface.DEFAULT_BOLD);
        tvMain.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        box.addView(tvMain);

        TextView tvSub = new TextView(context);
        tvSub.setText(subText);
        tvSub.setTextColor(FG_SUB);
        tvSub.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
        tvSub.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        box.addView(tvSub);

        box.setAccessibilityDelegate(new View.AccessibilityDelegate() {
            @Override
            public void onInitializeAccessibilityNodeInfo(View host, AccessibilityNodeInfo info) {
                super.onInitializeAccessibilityNodeInfo(host, info);
                info.setClassName(Button.class.getName());
                info.setSelected(host.isSelected());
            }
        });

        box.setOnFocusChangeListener(new OnFocusChangeListener() {
            @Override
            public void onFocusChange(View v, boolean hasFocus) {
                if (hasFocus && focusedIndex != idx) {
                    focusedIndex = idx;
                    updateFocusStyles();
                }
            }
        });

        box.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                focusedIndex = idx;
                updateFocusStyles();
                if (listener != null) {
                    listener.onModeSelected(mode);
                }
            }
        });
        return box;
    }

    public void setOnModeSelectedListener(OnModeSelectedListener listener) {
        this.listener = listener;
    }

    public void moveFocus(int delta) {
        int next = focusedIndex + (delta > 0 ? 1 : -1);
        if (next < 0) next = 0;
        if (next >= cards.length) next = cards.length - 1;
        if (next != focusedIndex) {
            focusedIndex = next;
            updateFocusStyles();
            cards[focusedIndex].requestFocus();
            cards[focusedIndex].sendAccessibilityEvent(AccessibilityEvent.TYPE_VIEW_FOCUSED);
        }
    }

    public Mode getFocusedMode() {
        return modes[focusedIndex];
    }

    private void updateFocusStyles() {
        for (int i = 0; i < cards.length; i++) {
            boolean isFocused = (i == focusedIndex);
            GradientDrawable gd = new GradientDrawable();
            gd.setCornerRadius(20f);
            gd.setColor(CARD_BG);
            gd.setStroke(isFocused ? 3 : 1, isFocused ? CARD_SEL_STROKE : CARD_STROKE);
            cards[i].setBackground(gd);
            cards[i].setSelected(isFocused);
        }
    }
}
