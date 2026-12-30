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

    private static final int WARN_BADGE_BG = 0xFF2B2112;
    private static final int BLOUB_BLUE = 0xFF1F87FC;
    private static final int BLOUB_CHIP_BG = 0xFF10243E;
    private static final int UNPAIR_ARMED_COLOR = 0xFFFFB4AB;
    private static final int UNPAIR_ARMED_BG = 0xFF1A0F12;
    static final long UNPAIR_CONFIRM_WINDOW_MS = 4000L;

    static final int FOCUS_SKIN = 0;
    static final int FOCUS_FIRST_MODE = 1;
    static final int FOCUS_LAST_MODE = 4;
    static final int FOCUS_KEEP_SCREEN_ON = 5;
    static final int FOCUS_WIFI_UNPAIR = 6;

    private final View[] cards = new View[4];
    private final TextView[] wifiPairBadges = new TextView[2];
    private final Mode[] modes = new Mode[]{Mode.USB, Mode.WIFI, Mode.WIFI_MIC, Mode.BLUETOOTH};
    private final LinearLayout headerRow;
    private int focusedIndex = FOCUS_FIRST_MODE + 1; // Default highlight Wi-Fi necklace mode (index 2)
    private Skin currentSkin = Skin.NOMI;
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
    private OnModeSelectedListener listener;
    private OnSkinChangedListener skinListener;
    private OnKeepScreenOnChangedListener keepScreenOnListener;
    private OnWifiUnpairListener wifiUnpairListener;

    public ModePickerView(Context context) {
        super(context, 10f, 5f, 4f);

        headerRow = new LinearLayout(context);
        headerRow.setOrientation(HORIZONTAL);
        headerRow.setGravity(Gravity.CENTER_VERTICAL);
        LayoutParams headerLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        headerLp.bottomMargin = dp(4f);

        TextView title = new TextView(context);
        title.setText("音频模式");
        title.setTextColor(FG_PRIMARY);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
        LayoutParams titleLp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f);
        headerRow.addView(title, titleLp);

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
                focusedIndex = FOCUS_SKIN;
                toggleSkin();
                updateFocusStyles();
            }
        });
        headerRow.addView(skinChipView, new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT));
        contentContainer.addView(headerRow, headerLp);

        cards[0] = buildCard(context, 0, "有线 48kHz · 插线自动连", Mode.USB);
        cards[1] = buildCard(context, 1, "双向听+说 · 防回声互锁", Mode.WIFI);
        cards[2] = buildCard(context, 2, "无外放 · 无线纯收音省电", Mode.WIFI_MIC);
        cards[3] = buildCard(context, 3, "无网直连 · 离线省电", Mode.BLUETOOTH);

        int cardBottomMargin = dp(3.5f);
        for (int i = 0; i < cards.length; i++) {
            LayoutParams lp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
            if (i < cards.length - 1) {
                lp.bottomMargin = cardBottomMargin;
            }
            contentContainer.addView(cards[i], lp);
        }

        keepScreenOnView = new TextView(context);
        keepScreenOnView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
        keepScreenOnView.setTypeface(Typeface.DEFAULT_BOLD);
        keepScreenOnView.setGravity(Gravity.CENTER);
        keepScreenOnView.setSingleLine(true);
        keepScreenOnView.setEllipsize(TextUtils.TruncateAt.END);
        keepScreenOnView.setMinHeight(dp(36f));
        keepScreenOnView.setPadding(dp(10f), dp(6f), dp(10f), dp(6f));
        keepScreenOnView.setClickable(true);
        keepScreenOnView.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                disarmWifiUnpair();
                focusedIndex = FOCUS_KEEP_SCREEN_ON;
                toggleKeepScreenOn();
                updateFocusStyles();
            }
        });
        LayoutParams keepLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        keepLp.topMargin = dp(4f);
        contentContainer.addView(keepScreenOnView, keepLp);

        wifiUnpairView = new TextView(context);
        wifiUnpairView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
        wifiUnpairView.setTypeface(Typeface.DEFAULT_BOLD);
        wifiUnpairView.setGravity(Gravity.CENTER);
        wifiUnpairView.setSingleLine(true);
        wifiUnpairView.setEllipsize(TextUtils.TruncateAt.END);
        wifiUnpairView.setMinHeight(dp(38f));
        wifiUnpairView.setPadding(dp(12f), dp(6f), dp(12f), dp(6f));
        wifiUnpairView.setClickable(false);
        wifiUnpairView.setVisibility(View.GONE);
        wifiUnpairView.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                if (wifiPaired && wifiUnpairListener != null) {
                    focusedIndex = FOCUS_WIFI_UNPAIR;
                    handleWifiUnpairActivation();
                    updateFocusStyles();
                }
            }
        });
        LayoutParams unpairLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        unpairLp.topMargin = dp(4f);
        contentContainer.addView(wifiUnpairView, unpairLp);

        TextView gestureFooter = new TextView(context);
        gestureFooter.setText("双击/侧键静音 · 长按退出 · 表冠调节");
        gestureFooter.setTextColor(FG_SUB);
        gestureFooter.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9f);
        gestureFooter.setSingleLine(true);
        gestureFooter.setEllipsize(TextUtils.TruncateAt.END);
        gestureFooter.setGravity(Gravity.CENTER);
        LayoutParams footerLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        footerLp.topMargin = dp(4f);
        contentContainer.addView(gestureFooter, footerLp);

        updateWifiPairBadges();
        updateFocusStyles();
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
        tvMain.setText(mode.label);
        tvMain.setTextColor(FG_PRIMARY);
        tvMain.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f);
        tvMain.setTypeface(Typeface.DEFAULT_BOLD);
        titleRow.addView(tvMain, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

        if (mode == Mode.WIFI || mode == Mode.WIFI_MIC) {
            TextView badge = new TextView(context);
            badge.setText("需配对");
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

        box.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                disarmWifiUnpair();
                focusedIndex = FOCUS_FIRST_MODE + idx;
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

    public void setOnKeepScreenOnChangedListener(OnKeepScreenOnChangedListener listener) {
        this.keepScreenOnListener = listener;
    }

    public void setOnWifiUnpairListener(OnWifiUnpairListener listener) {
        this.wifiUnpairListener = listener;
        if (wifiUnpairView != null) {
            wifiUnpairView.setVisibility(listener != null ? View.VISIBLE : View.GONE);
        }
        updateWifiUnpairStyle();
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
        if (wifiUnpairView != null) {
            wifiUnpairView.setClickable(paired);
        }
        if (!paired && focusedIndex == FOCUS_WIFI_UNPAIR) {
            focusedIndex = FOCUS_KEEP_SCREEN_ON;
            updateFocusStyles();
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

    private void updateSkinChipStyle() {
        if (skinChipView == null) return;
        boolean isCloud = currentSkin == Skin.BLOUB_CLOUD;
        boolean isFocused = focusedIndex == FOCUS_SKIN;
        skinChipView.setText("⇄ " + currentSkin.label);
        skinChipView.setTextColor(isCloud ? Color.WHITE : FG_PRIMARY);
        GradientDrawable gd = new GradientDrawable();
        gd.setCornerRadius(dpF(99f));
        gd.setColor(isCloud ? BLOUB_CHIP_BG : CARD_BG);
        int selectedStroke = Math.max(2, dp(1.5f));
        int normalStroke = Math.max(1, dp(1f));
        gd.setStroke(isFocused ? selectedStroke : normalStroke,
                isFocused ? CARD_SEL_STROKE : (isCloud ? BLOUB_BLUE : CARD_STROKE));
        skinChipView.setBackground(gd);
    }

    private void updateKeepScreenOnStyle() {
        if (keepScreenOnView == null) return;
        boolean isFocused = focusedIndex == FOCUS_KEEP_SCREEN_ON;
        if (keepScreenOn) {
            keepScreenOnView.setText("常亮: 开");
            keepScreenOnView.setTextColor(Color.WHITE);
        } else if (usbDocked) {
            keepScreenOnView.setText("常亮: 关 · USB 常亮");
            keepScreenOnView.setTextColor(FG_PRIMARY);
        } else {
            keepScreenOnView.setText("常亮: 关");
            keepScreenOnView.setTextColor(FG_SUB);
        }
        applyFocusBackground(keepScreenOnView, 10f, isFocused);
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
            wifiUnpairView.setText("再次点击确认取消 (" + remainSec + "s)");
            wifiUnpairView.setTextColor(UNPAIR_ARMED_COLOR);
            GradientDrawable gd = new GradientDrawable();
            gd.setCornerRadius(dpF(19f));
            gd.setColor(UNPAIR_ARMED_BG);
            gd.setStroke(Math.max(2, dp(1.5f)), UNPAIR_ARMED_COLOR);
            wifiUnpairView.setBackground(gd);
        } else if (wifiPaired) {
            String suffix = wifiKeyIdShort.isEmpty() ? "" : (" " + wifiKeyIdShort);
            wifiUnpairView.setText("Wi-Fi 密钥" + suffix + " · 取消配对");
            wifiUnpairView.setTextColor(FG_PRIMARY);
            applyFocusBackground(wifiUnpairView, 19f, isFocused);
        } else {
            wifiUnpairView.setText("Wi-Fi 未配对 · 插 USB 自动配对");
            wifiUnpairView.setTextColor(FG_SUB);
            applyFocusBackground(wifiUnpairView, 19f, false);
        }
    }

    private int getMaxFocusIndex() {
        return (wifiUnpairListener != null && wifiPaired) ? FOCUS_WIFI_UNPAIR : FOCUS_KEEP_SCREEN_ON;
    }

    public void moveFocus(int delta) {
        if (delta == 0) return;
        int next = focusedIndex + (delta > 0 ? 1 : -1);
        int maxFocus = getMaxFocusIndex();
        if (next < FOCUS_SKIN) next = FOCUS_SKIN;
        if (next > maxFocus) next = maxFocus;
        if (next != focusedIndex) {
            if (focusedIndex == FOCUS_WIFI_UNPAIR) {
                disarmWifiUnpair();
            }
            focusedIndex = next;
            updateFocusStyles();
        }
        scrollFocusedItemIntoView();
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
        int clamped = Math.max(FOCUS_SKIN, Math.min(index, getMaxFocusIndex()));
        if (focusedIndex != clamped) {
            disarmWifiUnpair();
            focusedIndex = clamped;
            updateFocusStyles();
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
            handleWifiUnpairActivation();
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
        int cardIdx = focusedIndex - FOCUS_FIRST_MODE;
        if (cardIdx >= 0 && cardIdx < cards.length) {
            return cards[cardIdx];
        }
        return null;
    }

    private void scrollFocusedItemIntoView() {
        scrollTargetIntoView(getFocusedTargetView());
    }

    private void updateFocusStyles() {
        updateSkinChipStyle();
        updateKeepScreenOnStyle();
        updateWifiUnpairStyle();
        for (int i = 0; i < cards.length; i++) {
            boolean selected = (FOCUS_FIRST_MODE + i) == focusedIndex;
            applyFocusBackground(cards[i], 10f, selected);
        }
    }
}
