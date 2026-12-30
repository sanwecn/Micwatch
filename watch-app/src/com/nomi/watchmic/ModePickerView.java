package com.nomi.watchmic;

import android.content.Context;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

/**
 * Monochrome OLED mode picker adapted for both square (368x448) and round Wear OS displays.
 * Unified crown focus indexing:
 *   0 = skin switcher chip
 *   1..4 = mode cards (USB, WIFI, WIFI_MIC, BLUETOOTH)
 *   5 = keep-screen-on preference toggle
 */
public class ModePickerView extends WatchOverlayView {

    public interface OnModeSelectedListener {
        void onModeSelected(Mode mode);
    }

    public interface OnSkinChangedListener {
        void onSkinChanged(Skin skin);
    }

    public interface OnKeepScreenOnChangedListener {
        void onKeepScreenOnChanged(boolean keepScreenOn);
    }

    public interface OnWifiUnpairListener {
        void onWifiUnpairRequested();
    }

    public interface OnWifiPairListener {
        void onWifiPairRequested();
    }

    public interface OnLanguageChangedListener {
        void onLanguageChanged(WatchStrings.LangPref langPref);
    }
    private static final int WARN_BADGE_BG = 0xFF2B2112;
    private static final int BLOUB_BLUE = 0xFF1F87FC;
    private static final int BLOUB_CHIP_BG = 0xFF10243E;
    private static final int UNPAIR_ARMED_COLOR = 0xFFFFB4AB;
    private static final int UNPAIR_ARMED_BG = 0xFF1A0F12;
    static final long UNPAIR_CONFIRM_WINDOW_MS = 4000L;

    static final int FOCUS_SKIN = 0;
    static final int FOCUS_FIRST_MODE = 1;
    static final int FOCUS_KEEP_SCREEN_ON = 5;
    static final int FOCUS_WIFI_UNPAIR = 6;
    static final int FOCUS_LANGUAGE = 7;

    private final View[] cards = new View[4];
    private final TextView[] cardMainLabels = new TextView[4];
    private final TextView[] cardSubLabels = new TextView[4];
    private final TextView[] wifiPairBadges = new TextView[2];
    private final Mode[] modes = new Mode[]{Mode.USB, Mode.WIFI, Mode.WIFI_MIC, Mode.BLUETOOTH};
    private final LinearLayout headerRow;
    private final TextView titleView;
    private final TextView modesSectionView;
    private final TextView settingsSectionView;
    private int focusedIndex = FOCUS_FIRST_MODE + 1; // Default highlight Wi-Fi necklace mode (index 2)
    private Skin currentSkin = Skin.NOMI;
    private WatchStrings.LangPref currentLangPref = WatchStrings.getLanguagePref();
    private boolean keepScreenOn = false;
    private boolean usbDocked = false;
    private boolean wifiPaired = false;
    private String wifiKeyIdShort = "";
    private boolean wifiUnpairArmed = false;
    private long wifiUnpairArmExpireMs = 0L;
    private final Runnable wifiUnpairTickRunnable = new Runnable() {
        @Override
        public void run() {
            if (!wifiUnpairArmed) return;
            long now = clockNowMs();
            if (now >= wifiUnpairArmExpireMs) {
                disarmWifiUnpair();
            } else {
                updateWifiUnpairStyle();
                long rem = wifiUnpairArmExpireMs - now;
                postDelayed(this, Math.min(rem, 500L));
            }
        }
    };
    private final TextView skinChipView;
    private final TextView keepScreenOnView;
    private final TextView wifiUnpairView;
    private final TextView langChipView;
    private final TextView gestureFooterView;
    private OnModeSelectedListener listener;
    private OnSkinChangedListener skinListener;
    private OnKeepScreenOnChangedListener keepScreenOnListener;
    private OnWifiUnpairListener wifiUnpairListener;
    private OnWifiPairListener wifiPairListener;
    private OnLanguageChangedListener languageListener;

    public ModePickerView(Context context) {
        super(context, 10f, 5f, 4f);

        headerRow = new LinearLayout(context);
        headerRow.setOrientation(HORIZONTAL);
        headerRow.setGravity(Gravity.CENTER_VERTICAL);
        LayoutParams headerLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        headerLp.bottomMargin = dp(4f);

        titleView = new TextView(context);
        titleView.setText(WatchStrings.pickerTitle());
        titleView.setTextColor(FG_PRIMARY);
        titleView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f);
        titleView.setTypeface(Typeface.DEFAULT_BOLD);
        titleView.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
        titleView.setSingleLine(true);
        titleView.setEllipsize(TextUtils.TruncateAt.END);
        LayoutParams titleLp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f);
        titleLp.rightMargin = dp(4f);
        headerRow.addView(titleView, titleLp);

        int chipMinHeightPx = dp(36f);
        int chipMinWidthPx = dp(40f);
        int chipPadH = dp(10f);
        int chipPadV = dp(6f);
        skinChipView = new TextView(context);
        skinChipView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f);
        skinChipView.setTypeface(Typeface.DEFAULT_BOLD);
        skinChipView.setGravity(Gravity.CENTER);
        skinChipView.setSingleLine(true);
        skinChipView.setMinHeight(chipMinHeightPx);
        skinChipView.setMinWidth(chipMinWidthPx);
        skinChipView.setPadding(chipPadH, chipPadV, chipPadH, chipPadV);
        skinChipView.setClickable(true);
        skinChipView.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                disarmWifiUnpair();
                focusFromClick(FOCUS_SKIN);
                toggleSkin();
            }
        });
        headerRow.addView(skinChipView, new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT));
        contentContainer.addView(headerRow, headerLp);

        modesSectionView = buildSectionHeader(context, WatchStrings.pickerSectionModes(), 1f, 2.5f);

        cards[0] = buildCard(context, 0, WatchStrings.modeSubtitle(Mode.USB), Mode.USB);
        cards[1] = buildCard(context, 1, WatchStrings.modeSubtitle(Mode.WIFI), Mode.WIFI);
        cards[2] = buildCard(context, 2, WatchStrings.modeSubtitle(Mode.WIFI_MIC), Mode.WIFI_MIC);
        cards[3] = buildCard(context, 3, WatchStrings.modeSubtitle(Mode.BLUETOOTH), Mode.BLUETOOTH);

        int cardBottomMargin = dp(3.5f);
        for (int i = 0; i < cards.length; i++) {
            LayoutParams lp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
            if (i < cards.length - 1) {
                lp.bottomMargin = cardBottomMargin;
            }
            contentContainer.addView(cards[i], lp);
        }

        View sectionDivider = new View(context);
        sectionDivider.setBackgroundColor(CARD_STROKE);
        LayoutParams dividerLp = new LayoutParams(LayoutParams.MATCH_PARENT, Math.max(1, dp(1f)));
        dividerLp.topMargin = dp(6f);
        dividerLp.bottomMargin = dp(4f);
        contentContainer.addView(sectionDivider, dividerLp);

        settingsSectionView = buildSectionHeader(context, WatchStrings.pickerSectionSettings(), 0f, 1f);

        keepScreenOnView = buildFooterChip(context, 36f, 10f, true, View.VISIBLE, new OnClickListener() {
            @Override
            public void onClick(View v) {
                disarmWifiUnpair();
                focusFromClick(FOCUS_KEEP_SCREEN_ON);
                toggleKeepScreenOn();
            }
        });

        wifiUnpairView = buildFooterChip(context, 38f, 12f, false, View.GONE, new OnClickListener() {
            @Override
            public void onClick(View v) {
                if (isWifiActionEnabled()) {
                    focusFromClick(FOCUS_WIFI_UNPAIR);
                    handleWifiActionActivation();
                }
            }
        });

        langChipView = buildFooterChip(context, 36f, 10f, true, View.VISIBLE, new OnClickListener() {
            @Override
            public void onClick(View v) {
                disarmWifiUnpair();
                focusFromClick(FOCUS_LANGUAGE);
                toggleLanguage();
            }
        });

        gestureFooterView = new TextView(context);
        gestureFooterView.setText(WatchStrings.pickerFooter());
        gestureFooterView.setTextColor(FG_SUB);
        gestureFooterView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9f);
        gestureFooterView.setSingleLine(false);
        gestureFooterView.setMaxLines(2);
        gestureFooterView.setEllipsize(TextUtils.TruncateAt.END);
        gestureFooterView.setGravity(Gravity.CENTER);
        LayoutParams footerLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        footerLp.topMargin = dp(4f);
        contentContainer.addView(gestureFooterView, footerLp);

        updateWifiPairBadges();
        updateFocusStyles();
    }

    private TextView buildSectionHeader(Context context, String label, float topMarginDp, float bottomMarginDp) {
        TextView header = new TextView(context);
        header.setText(label);
        header.setTextColor(FG_SUB);
        header.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9.5f);
        header.setTypeface(Typeface.DEFAULT_BOLD);
        header.setGravity(Gravity.START);
        header.setSingleLine(true);
        header.setEllipsize(TextUtils.TruncateAt.END);
        LayoutParams lp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(topMarginDp);
        lp.bottomMargin = dp(bottomMarginDp);
        contentContainer.addView(header, lp);
        return header;
    }

    private TextView buildFooterChip(
            Context context,
            float minHeightDp,
            float horizPadDp,
            boolean clickable,
            int visibility,
            OnClickListener onClickListener) {
        TextView chip = new TextView(context);
        chip.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
        chip.setTypeface(Typeface.DEFAULT_BOLD);
        chip.setGravity(Gravity.CENTER);
        chip.setSingleLine(true);
        chip.setEllipsize(TextUtils.TruncateAt.END);
        chip.setMinHeight(dp(minHeightDp));
        int padH = dp(horizPadDp);
        int padV = dp(6f);
        chip.setPadding(padH, padV, padH, padV);
        chip.setClickable(clickable);
        chip.setVisibility(visibility);
        chip.setOnClickListener(onClickListener);
        LayoutParams lp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(4f);
        contentContainer.addView(chip, lp);
        return chip;
    }

    private void focusFromClick(int index) {
        int prev = focusedIndex;
        focusedIndex = index;
        if (prev != focusedIndex) {
            updateFocusStyle(prev);
        }
    }

    private View buildCard(Context context, final int idx, String subText, final Mode mode) {
        LinearLayout box = new LinearLayout(context);
        box.setOrientation(VERTICAL);
        box.setGravity(Gravity.CENTER_VERTICAL);
        box.setPadding(dp(9f), dp(3f), dp(9f), dp(3f));
        box.setMinimumHeight(dp(32f));
        box.setClickable(true);

        LinearLayout titleRow = new LinearLayout(context);
        titleRow.setOrientation(HORIZONTAL);
        titleRow.setGravity(Gravity.CENTER_VERTICAL);

        TextView tvMain = new TextView(context);
        tvMain.setText(mode.getLabel());
        tvMain.setTextColor(FG_PRIMARY);
        tvMain.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f);
        tvMain.setTypeface(Typeface.DEFAULT_BOLD);
        titleRow.addView(tvMain, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));
        cardMainLabels[idx] = tvMain;

        if (mode == Mode.WIFI || mode == Mode.WIFI_MIC) {
            TextView badge = new TextView(context);
            badge.setText(WatchStrings.badgeNeedsPair());
            badge.setTextColor(WARN_AMBER);
            badge.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9f);
            badge.setTypeface(Typeface.DEFAULT_BOLD);
            badge.setSingleLine(true);
            badge.setGravity(Gravity.CENTER);
            badge.setPadding(dp(5f), dp(1.5f), dp(5f), dp(1.5f));
            GradientDrawable badgeBg = new GradientDrawable();
            badgeBg.setCornerRadius(dpF(6f));
            badgeBg.setColor(WARN_BADGE_BG);
            badgeBg.setStroke(Math.max(1, dp(0.75f)), WARN_AMBER);
            badge.setBackground(badgeBg);
            titleRow.addView(badge, new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT));
            wifiPairBadges[mode == Mode.WIFI ? 0 : 1] = badge;
        }
        box.addView(titleRow, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));

        TextView tvSub = new TextView(context);
        tvSub.setText(subText);
        tvSub.setTextColor(FG_SUB);
        tvSub.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9.5f);
        box.addView(tvSub);
        cardSubLabels[idx] = tvSub;

        box.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                disarmWifiUnpair();
                int next = FOCUS_FIRST_MODE + idx;
                if (next != focusedIndex) {
                    int prev = focusedIndex;
                    focusedIndex = next;
                    updateFocusStyle(prev);
                    updateFocusStyle(next);
                }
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

    public void setOnKeepScreenOnChangedListener(OnKeepScreenOnChangedListener listener) {
        this.keepScreenOnListener = listener;
    }

    public void setOnWifiUnpairListener(OnWifiUnpairListener listener) {
        this.wifiUnpairListener = listener;
        updateWifiActionAvailability();
    }

    public void setOnWifiPairListener(OnWifiPairListener listener) {
        this.wifiPairListener = listener;
        updateWifiActionAvailability();
    }

    public void setOnLanguageChangedListener(OnLanguageChangedListener listener) {
        this.languageListener = listener;
    }

    public void setLanguagePref(WatchStrings.LangPref langPref) {
        this.currentLangPref = (langPref != null) ? langPref : WatchStrings.LangPref.AUTO;
        refreshLanguage();
    }

    public WatchStrings.LangPref getLanguagePref() {
        return currentLangPref;
    }

    public void refreshLanguage() {
        if (titleView != null) {
            titleView.setText(WatchStrings.pickerTitle());
        }
        if (modesSectionView != null) {
            modesSectionView.setText(WatchStrings.pickerSectionModes());
        }
        if (settingsSectionView != null) {
            settingsSectionView.setText(WatchStrings.pickerSectionSettings());
        }
        for (int i = 0; i < modes.length; i++) {
            if (cardMainLabels[i] != null) {
                cardMainLabels[i].setText(modes[i].getLabel());
            }
            if (cardSubLabels[i] != null) {
                cardSubLabels[i].setText(WatchStrings.modeSubtitle(modes[i]));
            }
        }
        for (TextView badge : wifiPairBadges) {
            if (badge != null) {
                badge.setText(WatchStrings.badgeNeedsPair());
            }
        }
        if (gestureFooterView != null) {
            gestureFooterView.setText(WatchStrings.pickerFooter());
        }
        updateSkinChipStyle();
        updateKeepScreenOnStyle();
        updateWifiUnpairStyle();
        updateLangChipStyle();
    }

    public void setWifiPaired(boolean paired, String keyIdHex) {
        this.wifiPaired = paired;
        if (paired && keyIdHex != null && keyIdHex.length() > 8) {
            this.wifiKeyIdShort = keyIdHex.substring(0, 8);
        } else if (paired && keyIdHex != null) {
            this.wifiKeyIdShort = keyIdHex;
        } else {
            this.wifiKeyIdShort = "";
        }
        disarmWifiUnpair();
        updateWifiPairBadges();
        updateWifiActionAvailability();
    }

    private boolean isWifiActionEnabled() {
        return wifiPaired ? (wifiUnpairListener != null) : (wifiPairListener != null);
    }

    private void updateWifiActionAvailability() {
        if (wifiUnpairView != null) {
            boolean visible = (wifiPairListener != null || wifiUnpairListener != null);
            wifiUnpairView.setVisibility(visible ? View.VISIBLE : View.GONE);
            wifiUnpairView.setClickable(isWifiActionEnabled());
        }
        if (!isWifiActionEnabled() && focusedIndex == FOCUS_WIFI_UNPAIR) {
            int prev = focusedIndex;
            focusedIndex = FOCUS_KEEP_SCREEN_ON;
            updateFocusStyle(prev);
            updateFocusStyle(focusedIndex);
        } else {
            updateWifiUnpairStyle();
        }
    }

    boolean isWifiPairBadgeVisible(Mode mode) {
        if (mode == Mode.WIFI && wifiPairBadges[0] != null) {
            return wifiPairBadges[0].getVisibility() == View.VISIBLE;
        }
        if (mode == Mode.WIFI_MIC && wifiPairBadges[1] != null) {
            return wifiPairBadges[1].getVisibility() == View.VISIBLE;
        }
        return false;
    }

    private void updateWifiPairBadges() {
        int vis = wifiPaired ? View.GONE : View.VISIBLE;
        for (TextView badge : wifiPairBadges) {
            if (badge != null) {
                badge.setVisibility(vis);
            }
        }
    }

    /** Package-private monotonic clock hook for deterministic JVM unit tests. */
    long clockNowMs() {
        return System.nanoTime() / 1_000_000L;
    }

    boolean isWifiUnpairArmed() {
        return wifiUnpairArmed && clockNowMs() < wifiUnpairArmExpireMs;
    }

    private void disarmWifiUnpair() {
        boolean wasArmed = wifiUnpairArmed;
        wifiUnpairArmed = false;
        wifiUnpairArmExpireMs = 0L;
        removeCallbacks(wifiUnpairTickRunnable);
        if (wasArmed) {
            updateWifiUnpairStyle();
        }
    }

    private void handleWifiActionActivation() {
        if (wifiPaired) {
            handleWifiUnpairActivation();
        } else if (wifiPairListener != null) {
            wifiPairListener.onWifiPairRequested();
        }
    }

    private void handleWifiUnpairActivation() {
        if (!wifiPaired || wifiUnpairListener == null) return;
        long now = clockNowMs();
        if (wifiUnpairArmed && now < wifiUnpairArmExpireMs) {
            disarmWifiUnpair();
            wifiUnpairListener.onWifiUnpairRequested();
            return;
        }
        wifiUnpairArmed = true;
        wifiUnpairArmExpireMs = now + UNPAIR_CONFIRM_WINDOW_MS;
        removeCallbacks(wifiUnpairTickRunnable);
        postDelayed(wifiUnpairTickRunnable, 500L);
        updateWifiUnpairStyle();
    }

    @Override
    protected void onDetachedFromWindow() {
        disarmWifiUnpair();
        super.onDetachedFromWindow();
    }

    public void setSkin(Skin skin) {
        this.currentSkin = (skin != null) ? skin : Skin.NOMI;
        updateSkinChipStyle();
    }

    public void setKeepScreenOn(boolean enabled) {
        this.keepScreenOn = enabled;
        updateKeepScreenOnStyle();
    }

    public boolean isKeepScreenOn() {
        return keepScreenOn;
    }

    public void setUsbDocked(boolean usbDocked) {
        if (this.usbDocked != usbDocked) {
            this.usbDocked = usbDocked;
            updateKeepScreenOnStyle();
        }
    }

    public boolean isUsbDocked() {
        return usbDocked;
    }

    private void toggleSkin() {
        currentSkin = currentSkin.next();
        updateSkinChipStyle();
        if (skinListener != null) {
            skinListener.onSkinChanged(currentSkin);
        }
    }

    private void toggleKeepScreenOn() {
        keepScreenOn = !keepScreenOn;
        updateKeepScreenOnStyle();
        if (keepScreenOnListener != null) {
            keepScreenOnListener.onKeepScreenOnChanged(keepScreenOn);
        }
    }

    private void toggleLanguage() {
        currentLangPref = currentLangPref.next();
        WatchStrings.setLanguagePref(currentLangPref);
        refreshLanguage();
        if (languageListener != null) {
            languageListener.onLanguageChanged(currentLangPref);
        }
    }

    private void updateSkinChipStyle() {
        if (skinChipView == null) return;
        boolean isCloud = currentSkin == Skin.BLOUB_CLOUD;
        boolean isFocused = focusedIndex == FOCUS_SKIN;
        setTextIfChanged(skinChipView, "⇄ " + currentSkin.getLabel());
        skinChipView.setTextColor(isCloud ? Color.WHITE : FG_PRIMARY);
        int normalStroke = Math.max(1, dp(1f));
        applyRoundedBackground(
                skinChipView,
                99f,
                isCloud ? BLOUB_CHIP_BG : CARD_BG,
                isFocused ? focusStrokeSelectedPx : normalStroke,
                isFocused ? CARD_SEL_STROKE : (isCloud ? BLOUB_BLUE : CARD_STROKE));
    }

    private void updateKeepScreenOnStyle() {
        if (keepScreenOnView == null) return;
        boolean isFocused = focusedIndex == FOCUS_KEEP_SCREEN_ON;
        setTextIfChanged(keepScreenOnView, WatchStrings.keepScreenOnLabel(keepScreenOn, usbDocked));
        if (keepScreenOn) {
            keepScreenOnView.setTextColor(Color.WHITE);
        } else if (usbDocked) {
            keepScreenOnView.setTextColor(FG_PRIMARY);
        } else {
            keepScreenOnView.setTextColor(FG_SUB);
        }
        applyFocusBackground(keepScreenOnView, 10f, isFocused);
    }

    private void updateLangChipStyle() {
        if (langChipView == null) return;
        boolean isFocused = focusedIndex == FOCUS_LANGUAGE;
        setTextIfChanged(langChipView, WatchStrings.langChipLabel(currentLangPref));
        langChipView.setTextColor(isFocused ? Color.WHITE : FG_PRIMARY);
        applyFocusBackground(langChipView, 10f, isFocused);
    }

    private void updateWifiUnpairStyle() {
        if (wifiUnpairView == null) return;
        long now = clockNowMs();
        if (wifiUnpairArmed && now >= wifiUnpairArmExpireMs) {
            wifiUnpairArmed = false;
            wifiUnpairArmExpireMs = 0L;
            removeCallbacks(wifiUnpairTickRunnable);
        }
        boolean isFocused = focusedIndex == FOCUS_WIFI_UNPAIR;
        boolean armed = wifiPaired && wifiUnpairArmed;
        if (armed) {
            int remainSec = Math.max(1, (int) ((wifiUnpairArmExpireMs - now + 999L) / 1000L));
            setTextIfChanged(wifiUnpairView, WatchStrings.wifiUnpairConfirm(remainSec));
            wifiUnpairView.setTextColor(UNPAIR_ARMED_COLOR);
            applyRoundedBackground(
                    wifiUnpairView, 19f, UNPAIR_ARMED_BG, focusStrokeSelectedPx, UNPAIR_ARMED_COLOR);
        } else if (wifiPaired) {
            setTextIfChanged(wifiUnpairView, WatchStrings.wifiKeyPaired(wifiKeyIdShort));
            wifiUnpairView.setTextColor(FG_PRIMARY);
            applyFocusBackground(wifiUnpairView, 19f, isFocused);
        } else {
            setTextIfChanged(wifiUnpairView, WatchStrings.wifiUnpairedHint());
            boolean actionable = isWifiActionEnabled();
            wifiUnpairView.setTextColor(actionable ? FG_PRIMARY : FG_SUB);
            applyFocusBackground(wifiUnpairView, 19f, actionable && isFocused);
        }
    }

    private boolean isFocusIndexSelectable(int index) {
        if (index < FOCUS_SKIN || index > FOCUS_LANGUAGE) {
            return false;
        }
        if (index == FOCUS_WIFI_UNPAIR) {
            return isWifiActionEnabled();
        }
        return true;
    }

    public void moveFocus(int delta) {
        if (delta == 0) return;
        int dir = delta > 0 ? 1 : -1;
        int next = focusedIndex + dir;
        while (next >= FOCUS_SKIN && next <= FOCUS_LANGUAGE && !isFocusIndexSelectable(next)) {
            next += dir;
        }
        if (next < FOCUS_SKIN || next > FOCUS_LANGUAGE) {
            return;
        }
        if (next != focusedIndex) {
            int prev = focusedIndex;
            focusedIndex = next;
            if (prev == FOCUS_WIFI_UNPAIR) {
                disarmWifiUnpair();
            }
            updateFocusStyle(prev);
            updateFocusStyle(next);
            scrollFocusedItemIntoView();
        }
    }

    public int getFocusedIndex() {
        return focusedIndex;
    }

    public Mode getFocusedMode() {
        int cardIdx = focusedIndex - FOCUS_FIRST_MODE;
        if (cardIdx < 0 || cardIdx >= modes.length) {
            return null;
        }
        return modes[cardIdx];
    }

    public void setFocusedIndex(int index) {
        int clamped = Math.max(FOCUS_SKIN, Math.min(index, FOCUS_LANGUAGE));
        if (clamped == FOCUS_WIFI_UNPAIR && !isFocusIndexSelectable(FOCUS_WIFI_UNPAIR)) {
            clamped = FOCUS_KEEP_SCREEN_ON;
        }
        if (focusedIndex != clamped) {
            int prev = focusedIndex;
            focusedIndex = clamped;
            disarmWifiUnpair();
            updateFocusStyle(prev);
            updateFocusStyle(clamped);
        }
        scrollFocusedItemIntoView();
    }

    public void setFocusedMode(Mode mode) {
        if (mode == null) return;
        for (int i = 0; i < modes.length; i++) {
            if (modes[i] == mode) {
                setFocusedIndex(FOCUS_FIRST_MODE + i);
                return;
            }
        }
    }

    public void activateFocusedItem() {
        if (focusedIndex == FOCUS_SKIN) {
            toggleSkin();
        } else if (focusedIndex == FOCUS_KEEP_SCREEN_ON) {
            toggleKeepScreenOn();
        } else if (focusedIndex == FOCUS_WIFI_UNPAIR) {
            handleWifiActionActivation();
        } else if (focusedIndex == FOCUS_LANGUAGE) {
            toggleLanguage();
        } else {
            int cardIdx = focusedIndex - FOCUS_FIRST_MODE;
            if (cardIdx >= 0 && cardIdx < modes.length && listener != null) {
                listener.onModeSelected(modes[cardIdx]);
            }
        }
    }

    private View getFocusedTargetView() {
        if (focusedIndex == FOCUS_SKIN) {
            return headerRow;
        }
        if (focusedIndex == FOCUS_KEEP_SCREEN_ON) {
            return keepScreenOnView;
        }
        if (focusedIndex == FOCUS_WIFI_UNPAIR) {
            return wifiUnpairView;
        }
        if (focusedIndex == FOCUS_LANGUAGE) {
            return langChipView;
        }
        int cardIdx = focusedIndex - FOCUS_FIRST_MODE;
        if (cardIdx >= 0 && cardIdx < cards.length) {
            return cards[cardIdx];
        }
        return null;
    }

    private void scrollFocusedItemIntoView() {
        scrollTargetIntoView(getFocusedTargetView());
    }

    private void updateFocusStyle(int index) {
        if (index == FOCUS_SKIN) {
            updateSkinChipStyle();
        } else if (index == FOCUS_KEEP_SCREEN_ON) {
            updateKeepScreenOnStyle();
        } else if (index == FOCUS_WIFI_UNPAIR) {
            updateWifiUnpairStyle();
        } else if (index == FOCUS_LANGUAGE) {
            updateLangChipStyle();
        } else {
            int cardIdx = index - FOCUS_FIRST_MODE;
            if (cardIdx >= 0 && cardIdx < cards.length) {
                applyFocusBackground(cards[cardIdx], 10f, index == focusedIndex);
            }
        }
    }

    private void updateFocusStyles() {
        updateSkinChipStyle();
        updateKeepScreenOnStyle();
        updateWifiUnpairStyle();
        updateLangChipStyle();
        for (int i = 0; i < cards.length; i++) {
            boolean selected = (FOCUS_FIRST_MODE + i) == focusedIndex;
            applyFocusBackground(cards[i], 10f, selected);
        }
    }
}
