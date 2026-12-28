package com.nomi.watchmic;

import android.content.Context;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.WindowInsets;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

/**
 * Monochrome OLED mode picker adapted for both circular and rectangular Wear OS displays.
 */
public class ModePickerView extends ScrollView {

    public interface OnModeSelectedListener {
        void onModeSelected(Mode mode);
    }

    private static final int FG_PRIMARY = Color.rgb(234, 244, 255);
    private static final int FG_SUB = Color.rgb(138, 152, 168);
    private static final int CARD_BG = Color.rgb(18, 21, 26);
    private static final int CARD_STROKE = Color.rgb(52, 62, 74);
    private static final int CARD_SEL_STROKE = Color.rgb(234, 244, 255);
    private static final float ROUND_INSET_FACTOR = 0.1464f;

    private final LinearLayout container;
    private final View[] cards = new View[4];
    private final Mode[] modes = new Mode[]{Mode.USB, Mode.WIFI, Mode.WIFI_MIC, Mode.BLUETOOTH};
    private int focusedIndex = 1; // Default highlight Wi-Fi necklace mode
    private OnModeSelectedListener listener;

    private boolean isRoundScreen;
    private int bottomWindowInset = 0;

    public ModePickerView(Context context) {
        super(context);
        isRoundScreen = getResources().getConfiguration().isScreenRound();

        setBackgroundColor(Color.BLACK);
        setFillViewport(true);
        setClipToPadding(false);
        setVerticalScrollBarEnabled(false);

        container = new LinearLayout(context);
        container.setOrientation(LinearLayout.VERTICAL);
        container.setGravity(Gravity.CENTER_HORIZONTAL);
        addView(container, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.WRAP_CONTENT));

        applyScreenPadding(0, 0);

        TextView title = new TextView(context);
        title.setText("NOMI 音频模式");
        title.setTextColor(FG_PRIMARY);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setGravity(Gravity.CENTER);
        LinearLayout.LayoutParams titleLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT);
        titleLp.bottomMargin = dp(5f);
        container.addView(title, titleLp);

        cards[0] = buildCard(context, 0, "USB 麦克风", "有线 48kHz · 插线自动连", Mode.USB);
        cards[1] = buildCard(context, 1, "Wi-Fi 项链", "双向听+说 · 硬件回声消除", Mode.WIFI);
        cards[2] = buildCard(context, 2, "Wi-Fi 纯麦", "无外放 · 无线纯收音省电", Mode.WIFI_MIC);
        cards[3] = buildCard(context, 3, "蓝牙纯麦", "无网直连 · 离线省电", Mode.BLUETOOTH);

        int cardMargin = dp(4f);
        for (View c : cards) {
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT);
            lp.bottomMargin = cardMargin;
            container.addView(c, lp);
        }
        updateFocusStyles();
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        requestApplyInsets();
    }

    @Override
    public WindowInsets onApplyWindowInsets(WindowInsets insets) {
        boolean round = insets.isRound() || getResources().getConfiguration().isScreenRound();
        int bottom = insets.getSystemWindowInsetBottom();
        if (round != isRoundScreen || bottom != bottomWindowInset) {
            isRoundScreen = round;
            bottomWindowInset = bottom;
            applyScreenPadding(getWidth(), getHeight());
        }
        return super.onApplyWindowInsets(insets);
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        applyScreenPadding(w, h);
    }

    private void applyScreenPadding(int w, int h) {
        int baseH = dp(11f);
        int baseTop = dp(8f);
        int baseBottom = dp(6f);

        int padH = baseH;
        int padTop = baseTop;
        int padBottom = baseBottom + bottomWindowInset;

        if (isRoundScreen && w > 0 && h > 0) {
            int roundInset = Math.round(ROUND_INSET_FACTOR * Math.min(w, h));
            padH = Math.max(baseH, roundInset);
            padTop = Math.max(baseTop, roundInset);
            padBottom = Math.max(baseBottom, roundInset) + bottomWindowInset;
        }

        if (padH != getPaddingLeft() || padTop != getPaddingTop()
                || padH != getPaddingRight() || padBottom != getPaddingBottom()) {
            setPadding(padH, padTop, padH, padBottom);
        }
    }

    private int dp(float value) {
        return Math.round(TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_DIP, value, getResources().getDisplayMetrics()));
    }

    private float dpF(float value) {
        return TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_DIP, value, getResources().getDisplayMetrics());
    }

    private View buildCard(Context context, final int idx, String mainText, String subText, final Mode mode) {
        LinearLayout box = new LinearLayout(context);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setGravity(Gravity.CENTER_VERTICAL);
        box.setMinimumHeight(dp(44f));
        int padH = dp(9f);
        int padV = dp(4f);
        box.setPadding(padH, padV, padH, padV);
        box.setClickable(true);

        TextView tvMain = new TextView(context);
        tvMain.setText(mainText);
        tvMain.setTextColor(FG_PRIMARY);
        tvMain.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.5f);
        tvMain.setTypeface(Typeface.DEFAULT_BOLD);
        box.addView(tvMain);

        TextView tvSub = new TextView(context);
        tvSub.setText(subText);
        tvSub.setTextColor(FG_SUB);
        tvSub.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
        box.addView(tvSub);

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
            scrollToFocusedCard();
        }
    }

    private void scrollToFocusedCard() {
        final View card = cards[focusedIndex];
        post(new Runnable() {
            @Override
            public void run() {
                int visibleHeight = getHeight() - getPaddingTop() - getPaddingBottom();
                if (visibleHeight <= 0) return;
                int targetY = card.getTop() - (visibleHeight - card.getHeight()) / 2;
                smoothScrollTo(0, Math.max(0, targetY));
            }
        });
    }

    public Mode getFocusedMode() {
        return modes[focusedIndex];
    }

    private void updateFocusStyles() {
        float cornerRadius = dpF(10f);
        int focusedStroke = Math.max(1, dp(1.5f));
        int normalStroke = Math.max(1, dp(0.5f));
        for (int i = 0; i < cards.length; i++) {
            GradientDrawable gd = new GradientDrawable();
            gd.setCornerRadius(cornerRadius);
            gd.setColor(CARD_BG);
            gd.setStroke(i == focusedIndex ? focusedStroke : normalStroke,
                    i == focusedIndex ? CARD_SEL_STROKE : CARD_STROKE);
            cards[i].setBackground(gd);
        }
    }
}
