package com.nomi.watchmic;

import android.content.Context;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.util.DisplayMetrics;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.WindowInsets;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

/**
 * Monochrome OLED mode picker adapted for both round and square Wear OS displays.
 */
public class ModePickerView extends LinearLayout {

    public interface OnModeSelectedListener {
        void onModeSelected(Mode mode);
    }

    public interface OnSkinChangedListener {
        void onSkinChanged(Skin skin);
    }

    private static final int FG_PRIMARY = 0xFFEAF4FF;
    private static final int FG_SUB = 0xFF8A98A8;
    private static final int CARD_BG = 0xFF12151A;
    private static final int CARD_STROKE = 0xFF343E4A;
    private static final int CARD_SEL_STROKE = 0xFFEAF4FF;
    private static final int BLOUB_BLUE = 0xFF1F87FC;
    private static final int BLOUB_CHIP_BG = 0xFF10243E;

    // Wear OS inscribed-square safe inset factor: (1 - sqrt(2)/2) / 2 ~= 0.14645
    static final float ROUND_INSET_FACTOR = 0.1465f;

    private final View[] cards = new View[4];
    private final Mode[] modes = new Mode[]{Mode.USB, Mode.WIFI, Mode.WIFI_MIC, Mode.BLUETOOTH};
    private final ScrollView scrollView;
    private final LinearLayout contentContainer;
    private int focusedIndex = 1; // Default highlight Wi-Fi necklace mode
    private Skin currentSkin = Skin.NOMI;
    private TextView skinChipView;
    private OnModeSelectedListener listener;
    private OnSkinChangedListener skinListener;
    private boolean isScreenRound;
    private int bottomChinInsetPx = 0;

    public ModePickerView(Context context) {
        super(context);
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

        LinearLayout headerRow = new LinearLayout(context);
        headerRow.setOrientation(HORIZONTAL);
        headerRow.setGravity(Gravity.CENTER_VERTICAL);
        LayoutParams headerLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        headerLp.bottomMargin = dp(6f);

        TextView title = new TextView(context);
        title.setText("音频模式");
        title.setTextColor(FG_PRIMARY);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
        LayoutParams titleLp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f);
        headerRow.addView(title, titleLp);

        skinChipView = new TextView(context);
        skinChipView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f);
        skinChipView.setTypeface(Typeface.DEFAULT_BOLD);
        skinChipView.setGravity(Gravity.CENTER);
        skinChipView.setPadding(dp(8f), dp(3f), dp(8f), dp(3f));
        skinChipView.setClickable(true);
        skinChipView.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                currentSkin = currentSkin.next();
                updateSkinChipStyle();
                if (skinListener != null) {
                    skinListener.onSkinChanged(currentSkin);
                }
            }
        });
        headerRow.addView(skinChipView, new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT));
        contentContainer.addView(headerRow, headerLp);
        updateSkinChipStyle();

        cards[0] = buildCard(context, 0, "USB 麦克风", "有线 48kHz · 插线自动连", Mode.USB);
        cards[1] = buildCard(context, 1, "Wi-Fi 项链", "双向听+说 · 硬件回声消除", Mode.WIFI);
        cards[2] = buildCard(context, 2, "Wi-Fi 纯麦", "无外放 · 无线纯收音省电", Mode.WIFI_MIC);
        cards[3] = buildCard(context, 3, "蓝牙纯麦", "无网直连 · 离线省电", Mode.BLUETOOTH);

        int cardBottomMargin = dp(5f);
        for (int i = 0; i < cards.length; i++) {
            LayoutParams lp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
            if (i < cards.length - 1) {
                lp.bottomMargin = cardBottomMargin;
            }
            contentContainer.addView(cards[i], lp);
        }

        scrollView.addView(contentContainer, new ScrollView.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        addView(scrollView, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        DisplayMetrics dm = getResources().getDisplayMetrics();
        updateSafePadding(dm.widthPixels, dm.heightPixels);
        updateFocusStyles();
    }

    private float dpF(float dp) {
        return TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_DIP, dp, getResources().getDisplayMetrics());
    }

    private int dp(float dp) {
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

    private void updateSafePadding(int widthPx, int heightPx) {
        if (scrollView == null) return;
        int[] pad = computeSafePadding(
                widthPx,
                heightPx,
                isScreenRound,
                bottomChinInsetPx,
                dp(11f),
                dp(8f),
                dp(6f));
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

    private View buildCard(Context context, final int idx, String mainText, String subText, final Mode mode) {
        LinearLayout box = new LinearLayout(context);
        box.setOrientation(VERTICAL);
        box.setGravity(Gravity.CENTER_VERTICAL);
        box.setPadding(dp(10f), dp(5f), dp(10f), dp(5f));
        box.setMinimumHeight(dp(40f));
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

    public void setOnSkinChangedListener(OnSkinChangedListener listener) {
        this.skinListener = listener;
    }

    public void setSkin(Skin skin) {
        this.currentSkin = (skin != null) ? skin : Skin.NOMI;
        updateSkinChipStyle();
    }

    private void updateSkinChipStyle() {
        if (skinChipView == null) return;
        boolean isCloud = currentSkin == Skin.BLOUB_CLOUD;
        skinChipView.setText(isCloud ? "● 云朵皮肤" : "● NOMI皮肤");
        skinChipView.setTextColor(isCloud ? Color.WHITE : FG_PRIMARY);
        GradientDrawable gd = new GradientDrawable();
        gd.setCornerRadius(dpF(99f));
        gd.setColor(isCloud ? BLOUB_CHIP_BG : CARD_BG);
        gd.setStroke(Math.max(1, dp(1f)), isCloud ? BLOUB_BLUE : CARD_STROKE);
        skinChipView.setBackground(gd);
    }

    public void moveFocus(int delta) {
        int next = focusedIndex + (delta > 0 ? 1 : -1);
        if (next < 0) next = 0;
        if (next >= cards.length) next = cards.length - 1;
        if (next != focusedIndex) {
            focusedIndex = next;
            updateFocusStyles();
        }
        scrollFocusedCardIntoView();
    }

    private void scrollFocusedCardIntoView() {
        if (scrollView == null || focusedIndex < 0 || focusedIndex >= cards.length) return;
        final View target = cards[focusedIndex];
        if (target == null) return;
        scrollView.post(new Runnable() {
            @Override
            public void run() {
                int viewportHeight = scrollView.getHeight()
                        - scrollView.getPaddingTop()
                        - scrollView.getPaddingBottom();
                if (viewportHeight <= 0) return;
                int cardCenter = (target.getTop() + target.getBottom()) / 2;
                int targetScrollY = Math.max(0, cardCenter - viewportHeight / 2);
                scrollView.smoothScrollTo(0, targetScrollY);
            }
        });
    }

    public Mode getFocusedMode() {
        return modes[focusedIndex];
    }

    private void updateFocusStyles() {
        float cornerRadiusPx = dpF(10f);
        int selectedStrokePx = Math.max(2, dp(1.5f));
        int normalStrokePx = Math.max(1, dp(0.75f));
        for (int i = 0; i < cards.length; i++) {
            GradientDrawable gd = new GradientDrawable();
            gd.setCornerRadius(cornerRadiusPx);
            gd.setColor(CARD_BG);
            gd.setStroke(i == focusedIndex ? selectedStrokePx : normalStrokePx,
                    i == focusedIndex ? CARD_SEL_STROKE : CARD_STROKE);
            cards[i].setBackground(gd);
        }
    }
}
