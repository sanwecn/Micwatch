package com.nomi.watchmic;

import android.content.Context;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

/**
 * Monochrome OLED mode picker tailored for 368x448 square watch display.
 */
public class ModePickerView extends LinearLayout {

    public interface OnModeSelectedListener {
        void onModeSelected(Mode mode);
    }

    public interface OnSkinChangedListener {
        void onSkinChanged(Skin skin);
    }

    private static final int FG_PRIMARY = Color.rgb(234, 244, 255);
    private static final int FG_SUB = Color.rgb(138, 152, 168);
    private static final int CARD_BG = Color.rgb(18, 21, 26);
    private static final int CARD_STROKE = Color.rgb(52, 62, 74);
    private static final int CARD_SEL_STROKE = Color.rgb(234, 244, 255);
    private static final int BLOUB_BLUE = Color.rgb(31, 135, 252);
    private static final int BLOUB_CHIP_BG = Color.rgb(16, 36, 62);

    private final View[] cards = new View[4];
    private final Mode[] modes = new Mode[]{Mode.USB, Mode.WIFI, Mode.WIFI_MIC, Mode.BLUETOOTH};
    private int focusedIndex = 2; // Default highlight Wi-Fi necklace mode (0 = skin chip, 1..4 = mode cards)
    private Skin currentSkin = Skin.NOMI;
    private TextView skinChipView;
    private OnModeSelectedListener listener;
    private OnSkinChangedListener skinListener;

    public ModePickerView(Context context) {
        super(context);
        setOrientation(VERTICAL);
        setBackgroundColor(Color.BLACK);
        setGravity(Gravity.CENTER_HORIZONTAL);
        setPadding(22, 10, 22, 8);

        LinearLayout headerRow = new LinearLayout(context);
        headerRow.setOrientation(HORIZONTAL);
        headerRow.setGravity(Gravity.CENTER_VERTICAL);
        LayoutParams headerLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        headerLp.bottomMargin = 6;

        TextView title = new TextView(context);
        title.setText("音频模式");
        title.setTextColor(FG_PRIMARY);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
        LayoutParams titleLp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f);
        headerRow.addView(title, titleLp);

        int minTouchPx = dp(48);
        int chipPadH = dp(12);
        int chipPadV = dp(8);
        skinChipView = new TextView(context);
        skinChipView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f);
        skinChipView.setTypeface(Typeface.DEFAULT_BOLD);
        skinChipView.setGravity(Gravity.CENTER);
        skinChipView.setSingleLine(true);
        skinChipView.setMinHeight(minTouchPx);
        skinChipView.setMinWidth(minTouchPx);
        skinChipView.setPadding(chipPadH, chipPadV, chipPadH, chipPadV);
        skinChipView.setClickable(true);
        skinChipView.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                focusedIndex = 0;
                toggleSkin();
                updateFocusStyles();
            }
        });
        headerRow.addView(skinChipView, new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT));
        addView(headerRow, headerLp);
        updateSkinChipStyle();

        cards[0] = buildCard(context, 0, "USB 麦克风", "有线 48kHz · 插线自动连", Mode.USB);
        cards[1] = buildCard(context, 1, "Wi-Fi 项链", "双向听+说 · 硬件回声消除", Mode.WIFI);
        cards[2] = buildCard(context, 2, "Wi-Fi 纯麦", "无外放 · 无线纯收音省电", Mode.WIFI_MIC);
        cards[3] = buildCard(context, 3, "蓝牙纯麦", "无网直连 · 离线省电", Mode.BLUETOOTH);

        for (int i = 0; i < cards.length; i++) {
            LayoutParams lp = new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f);
            lp.bottomMargin = (i < cards.length - 1) ? 6 : 0;
            addView(cards[i], lp);
        }
        updateFocusStyles();
    }

    private int dp(int value) {
        return Math.round(TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_DIP, value, getResources().getDisplayMetrics()));
    }

    private View buildCard(Context context, final int idx, String mainText, String subText, final Mode mode) {
        LinearLayout box = new LinearLayout(context);
        box.setOrientation(VERTICAL);
        box.setGravity(Gravity.CENTER_VERTICAL);
        box.setPadding(18, 4, 18, 4);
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
                focusedIndex = idx + 1;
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

    public void setOnSkinChangedListener(OnSkinChangedListener listener) {
        this.skinListener = listener;
    }

    public void setSkin(Skin skin) {
        this.currentSkin = (skin != null) ? skin : Skin.NOMI;
        updateSkinChipStyle();
    }

    private void toggleSkin() {
        currentSkin = currentSkin.next();
        updateSkinChipStyle();
        if (skinListener != null) {
            skinListener.onSkinChanged(currentSkin);
        }
    }

    private void updateSkinChipStyle() {
        if (skinChipView == null) return;
        boolean isCloud = currentSkin == Skin.BLOUB_CLOUD;
        boolean isFocused = focusedIndex == 0;
        skinChipView.setText("⇄ " + currentSkin.label);
        skinChipView.setTextColor(isCloud ? Color.WHITE : FG_PRIMARY);
        GradientDrawable gd = new GradientDrawable();
        gd.setCornerRadius(999f);
        gd.setColor(isCloud ? BLOUB_CHIP_BG : CARD_BG);
        gd.setStroke(isFocused ? 3 : 2, isFocused ? CARD_SEL_STROKE : (isCloud ? BLOUB_BLUE : CARD_STROKE));
        skinChipView.setBackground(gd);
    }

    public void moveFocus(int delta) {
        if (delta == 0) return;
        int next = focusedIndex + (delta > 0 ? 1 : -1);
        if (next < 0) next = 0;
        if (next > cards.length) next = cards.length;
        if (next != focusedIndex) {
            focusedIndex = next;
            updateFocusStyles();
        }
    }

    public int getFocusedIndex() {
        return focusedIndex;
    }

    public Mode getFocusedMode() {
        int cardIdx = focusedIndex - 1;
        if (cardIdx < 0 || cardIdx >= modes.length) {
            return null;
        }
        return modes[cardIdx];
    }

    public void activateFocusedItem() {
        if (focusedIndex == 0) {
            toggleSkin();
        } else {
            int cardIdx = focusedIndex - 1;
            if (cardIdx >= 0 && cardIdx < modes.length && listener != null) {
                listener.onModeSelected(modes[cardIdx]);
            }
        }
    }

    private void updateFocusStyles() {
        updateSkinChipStyle();
        for (int i = 0; i < cards.length; i++) {
            boolean selected = (i + 1) == focusedIndex;
            GradientDrawable gd = new GradientDrawable();
            gd.setCornerRadius(20f);
            gd.setColor(CARD_BG);
            gd.setStroke(selected ? 3 : 1, selected ? CARD_SEL_STROKE : CARD_STROKE);
            cards[i].setBackground(gd);
        }
    }
}
