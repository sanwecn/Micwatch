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

import java.util.Arrays;

/**
 * Compact monochrome OLED 6-digit numeric Wi-Fi pairing keypad for square (368x448) and round
 * Wear OS displays. Supports touch, rotary crown navigation, and watch stem button activation.
 */
public final class WifiPairingView extends LinearLayout {

    public interface Listener {
        void onPairingCodeSubmitted(char[] codeDigits);
        void onSwitchToUsb();
        void onCancel();
    }

    static final int CODE_LENGTH = 6;
    static final float KEY_MIN_HEIGHT_DP = 36f;
    static final float SECONDARY_BTN_MIN_HEIGHT_DP = 36f;
    static final int FOCUS_KEY_1 = 0;
    static final int FOCUS_KEY_DELETE = 9;
    static final int FOCUS_KEY_0 = 10;
    static final int FOCUS_KEY_CONFIRM = 11;
    static final int FOCUS_BTN_USB = 12;
    static final int FOCUS_BTN_BACK = 13;
    static final int FOCUS_COUNT = 14;

    private static final int FG_PRIMARY = 0xFFEAF4FF;
    private static final int FG_SUB = 0xFF8A98A8;
    private static final int WARN_AMBER = 0xFFF0B050;
    private static final int CARD_BG = 0xFF12151A;
    private static final int CARD_STROKE = 0xFF343E4A;
    private static final int CARD_SEL_STROKE = 0xFFEAF4FF;

    private static final String[] KEY_LABELS = new String[]{
            "1", "2", "3",
            "4", "5", "6",
            "7", "8", "9",
            "⌫", "0", "✓"
    };

    private final ScrollView scrollView;
    private final LinearLayout contentContainer;
    private final TextView titleView;
    private final TextView codeDisplayView;
    private final TextView hintView;
    private final TextView[] focusTargets = new TextView[FOCUS_COUNT];
    private final View[] focusRows = new View[FOCUS_COUNT];

    private final char[] digits = new char[CODE_LENGTH];
    private int digitCount = 0;
    private int focusedIndex = FOCUS_KEY_1;
    private boolean busy = false;
    private boolean showingError = false;
    private Listener listener;
    private boolean isScreenRound;
    private int bottomChinInsetPx = 0;

    public WifiPairingView(Context context) {
        super(context);
        setOrientation(VERTICAL);
        setBackgroundColor(Color.BLACK);
        setGravity(Gravity.CENTER_HORIZONTAL);
        setClickable(true);
        setFocusable(true);

        isScreenRound = context.getResources().getConfiguration().isScreenRound();

        scrollView = new ScrollView(context);
        scrollView.setClipToPadding(false);
        scrollView.setFillViewport(true);
        scrollView.setVerticalScrollBarEnabled(false);

        contentContainer = new LinearLayout(context);
        contentContainer.setOrientation(VERTICAL);
        contentContainer.setGravity(Gravity.CENTER_HORIZONTAL);

        titleView = new TextView(context);
        titleView.setText(WatchStrings.pairingTitle());
        titleView.setTextColor(FG_PRIMARY);
        titleView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f);
        titleView.setTypeface(Typeface.DEFAULT_BOLD);
        titleView.setGravity(Gravity.CENTER);
        titleView.setSingleLine(true);
        LayoutParams titleLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        titleLp.bottomMargin = dp(3f);
        contentContainer.addView(titleView, titleLp);

        codeDisplayView = new TextView(context);
        codeDisplayView.setTextColor(FG_PRIMARY);
        codeDisplayView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15.5f);
        codeDisplayView.setTypeface(Typeface.DEFAULT_BOLD);
        codeDisplayView.setGravity(Gravity.CENTER);
        codeDisplayView.setSingleLine(true);
        codeDisplayView.setPadding(dp(8f), dp(4f), dp(8f), dp(4f));
        GradientDrawable codeBg = new GradientDrawable();
        codeBg.setCornerRadius(dpF(8f));
        codeBg.setColor(CARD_BG);
        codeBg.setStroke(Math.max(1, dp(0.75f)), CARD_STROKE);
        codeDisplayView.setBackground(codeBg);
        LayoutParams codeLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        codeLp.bottomMargin = dp(2.5f);
        contentContainer.addView(codeDisplayView, codeLp);

        hintView = new TextView(context);
        hintView.setText(WatchStrings.pairingHintDefault());
        hintView.setTextColor(FG_SUB);
        hintView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9.5f);
        hintView.setGravity(Gravity.CENTER);
        hintView.setSingleLine(true);
        LayoutParams hintLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        hintLp.bottomMargin = dp(4f);
        contentContainer.addView(hintView, hintLp);

        // Compact 3x4 numeric keypad grid
        int keyGap = dp(3f);
        for (int row = 0; row < 4; row++) {
            LinearLayout rowLayout = new LinearLayout(context);
            rowLayout.setOrientation(HORIZONTAL);
            rowLayout.setGravity(Gravity.CENTER);
            for (int col = 0; col < 3; col++) {
                final int idx = row * 3 + col;
                TextView keyBtn = buildKeyButton(context, KEY_LABELS[idx], idx);
                LayoutParams keyLp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f);
                if (col < 2) {
                    keyLp.rightMargin = keyGap;
                }
                rowLayout.addView(keyBtn, keyLp);
                focusTargets[idx] = keyBtn;
                focusRows[idx] = rowLayout;
            }
            LayoutParams rowLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
            rowLp.bottomMargin = keyGap;
            contentContainer.addView(rowLayout, rowLp);
        }

        // Secondary action row: USB wired fallback + Back to mode picker
        LinearLayout actionRow = new LinearLayout(context);
        actionRow.setOrientation(HORIZONTAL);
        actionRow.setGravity(Gravity.CENTER);

        TextView usbBtn = buildSecondaryButton(context, WatchStrings.pairingBtnUsb(), FOCUS_BTN_USB);
        LayoutParams usbLp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1.3f);
        usbLp.rightMargin = keyGap;
        actionRow.addView(usbBtn, usbLp);
        focusTargets[FOCUS_BTN_USB] = usbBtn;
        focusRows[FOCUS_BTN_USB] = actionRow;

        TextView backBtn = buildSecondaryButton(context, WatchStrings.pairingBtnBack(), FOCUS_BTN_BACK);
        LayoutParams backLp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f);
        actionRow.addView(backBtn, backLp);
        focusTargets[FOCUS_BTN_BACK] = backBtn;
        focusRows[FOCUS_BTN_BACK] = actionRow;

        LayoutParams actionLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        actionLp.topMargin = dp(1f);
        contentContainer.addView(actionRow, actionLp);

        scrollView.addView(contentContainer, new ScrollView.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        addView(scrollView, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        DisplayMetrics dm = getResources().getDisplayMetrics();
        updateSafePadding(dm.widthPixels, dm.heightPixels);
        updateCodeDisplay();
        updateFocusStyles();
    }

    private float dpF(float dp) {
        return TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_DIP, dp, getResources().getDisplayMetrics());
    }

    private int dp(float dp) {
        return Math.round(dpF(dp));
    }

    private void updateSafePadding(int widthPx, int heightPx) {
        if (scrollView == null) return;
        int[] pad = ModePickerView.computeSafePadding(
                widthPx,
                heightPx,
                isScreenRound,
                bottomChinInsetPx,
                dp(8f),
                dp(6f),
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

    private TextView buildKeyButton(Context context, String label, final int index) {
        TextView btn = new TextView(context);
        btn.setText(label);
        btn.setTextColor(FG_PRIMARY);
        btn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13f);
        btn.setTypeface(Typeface.DEFAULT_BOLD);
        btn.setGravity(Gravity.CENTER);
        btn.setSingleLine(true);
        int minH = dp(KEY_MIN_HEIGHT_DP);
        btn.setMinHeight(minH);
        btn.setMinimumHeight(minH);
        btn.setPadding(dp(2f), dp(4f), dp(2f), dp(4f));
        btn.setClickable(true);
        btn.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                focusedIndex = index;
                updateFocusStyles();
                handleAction(index);
            }
        });
        return btn;
    }

    private TextView buildSecondaryButton(Context context, String label, final int index) {
        TextView btn = new TextView(context);
        btn.setText(label);
        btn.setTextColor(FG_SUB);
        btn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
        btn.setTypeface(Typeface.DEFAULT_BOLD);
        btn.setGravity(Gravity.CENTER);
        btn.setSingleLine(true);
        int minH = dp(SECONDARY_BTN_MIN_HEIGHT_DP);
        btn.setMinHeight(minH);
        btn.setMinimumHeight(minH);
        btn.setPadding(dp(4f), dp(4f), dp(4f), dp(4f));
        btn.setClickable(true);
        btn.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                focusedIndex = index;
                updateFocusStyles();
                handleAction(index);
            }
        });
        return btn;
    }

    public void setListener(Listener listener) {
        this.listener = listener;
    }

    public void reset() {
        clearDigits();
        busy = false;
        showingError = false;
        focusedIndex = FOCUS_KEY_1;
        setHint(WatchStrings.pairingHintDefault(), false);
        updateFocusStyles();
        scrollFocusedItemIntoView();
    }

    public void refreshLanguage() {
        if (titleView != null) {
            titleView.setText(WatchStrings.pairingTitle());
        }
        if (focusTargets[FOCUS_BTN_USB] != null) {
            focusTargets[FOCUS_BTN_USB].setText(WatchStrings.pairingBtnUsb());
        }
        if (focusTargets[FOCUS_BTN_BACK] != null) {
            focusTargets[FOCUS_BTN_BACK].setText(WatchStrings.pairingBtnBack());
        }
        if (busy) {
            setHint(WatchStrings.pairingHintDeriving(), false);
        } else if (!showingError) {
            setHint(WatchStrings.pairingHintDefault(), false);
        }
    }

    public void clearDigits() {
        Arrays.fill(digits, '\0');
        digitCount = 0;
        updateCodeDisplay();
    }

    public void setBusy(boolean busy) {
        this.busy = busy;
        if (busy) {
            setHint(WatchStrings.pairingHintDeriving(), false);
        }
    }

    public void showValidationError(String message) {
        busy = false;
        setHint(message != null ? message : WatchStrings.pairingErrSixDigits(), true);
    }

    public int getDigitCount() {
        return digitCount;
    }

    public int getFocusedIndex() {
        return focusedIndex;
    }

    public CharSequence getDisplayedCodeText() {
        return codeDisplayView.getText();
    }

    public CharSequence getHintText() {
        return hintView.getText();
    }

    public boolean isShowingError() {
        return showingError;
    }

    TextView[] getFocusTargetsForTest() {
        return focusTargets;
    }

    public void moveFocus(int delta) {
        if (delta == 0) return;
        int next = focusedIndex + (delta > 0 ? 1 : -1);
        if (next < 0) next = 0;
        if (next >= FOCUS_COUNT) next = FOCUS_COUNT - 1;
        if (next != focusedIndex) {
            focusedIndex = next;
            updateFocusStyles();
        }
        scrollFocusedItemIntoView();
    }

    public void activateFocusedItem() {
        handleAction(focusedIndex);
    }

    private void handleAction(int index) {
        if (busy) return;
        if (index >= 0 && index <= 8) {
            appendDigit((char) ('1' + index));
        } else if (index == FOCUS_KEY_0) {
            appendDigit('0');
        } else if (index == FOCUS_KEY_DELETE) {
            deleteLastDigit();
        } else if (index == FOCUS_KEY_CONFIRM) {
            submitCode();
        } else if (index == FOCUS_BTN_USB) {
            clearDigits();
            if (listener != null) {
                listener.onSwitchToUsb();
            }
        } else if (index == FOCUS_BTN_BACK) {
            clearDigits();
            if (listener != null) {
                listener.onCancel();
            }
        }
    }

    private void appendDigit(char d) {
        if (digitCount >= CODE_LENGTH) {
            return;
        }
        digits[digitCount++] = d;
        if (showingError) {
            setHint(WatchStrings.pairingHintDefault(), false);
        }
        updateCodeDisplay();
    }

    private void deleteLastDigit() {
        if (digitCount <= 0) {
            return;
        }
        digits[--digitCount] = '\0';
        if (showingError) {
            setHint(WatchStrings.pairingHintDefault(), false);
        }
        updateCodeDisplay();
    }

    private void submitCode() {
        if (digitCount < CODE_LENGTH) {
            showValidationError(WatchStrings.pairingErrSixDigits());
            return;
        }
        char[] copy = Arrays.copyOf(digits, digitCount);
        clearDigits();
        if (listener != null) {
            try {
                listener.onPairingCodeSubmitted(copy);
            } finally {
                Arrays.fill(copy, '\0');
            }
        } else {
            Arrays.fill(copy, '\0');
        }
    }

    private void setHint(String text, boolean isError) {
        showingError = isError;
        hintView.setText(text);
        hintView.setTextColor(isError ? WARN_AMBER : FG_SUB);
    }

    private void updateCodeDisplay() {
        StringBuilder sb = new StringBuilder(13);
        for (int i = 0; i < CODE_LENGTH; i++) {
            if (i == 3) {
                sb.append("  ");
            } else if (i > 0) {
                sb.append(' ');
            }
            sb.append(i < digitCount ? digits[i] : '_');
        }
        codeDisplayView.setText(sb.toString());
    }

    private void updateFocusStyles() {
        int selectedStroke = Math.max(2, dp(1.5f));
        int normalStroke = Math.max(1, dp(0.75f));
        float keyRadius = dpF(8f);
        for (int i = 0; i < FOCUS_COUNT; i++) {
            TextView target = focusTargets[i];
            if (target == null) continue;
            boolean selected = (i == focusedIndex);
            GradientDrawable gd = new GradientDrawable();
            gd.setCornerRadius(keyRadius);
            gd.setColor(CARD_BG);
            gd.setStroke(selected ? selectedStroke : normalStroke,
                    selected ? CARD_SEL_STROKE : CARD_STROKE);
            target.setBackground(gd);
            if (i == FOCUS_BTN_USB || i == FOCUS_BTN_BACK) {
                target.setTextColor(selected ? FG_PRIMARY : FG_SUB);
            }
        }
    }

    private void scrollFocusedItemIntoView() {
        if (scrollView == null || focusedIndex < 0 || focusedIndex >= FOCUS_COUNT) return;
        final View row = focusRows[focusedIndex];
        if (row == null) return;
        scrollView.post(new Runnable() {
            @Override
            public void run() {
                int viewportHeight = scrollView.getHeight()
                        - scrollView.getPaddingTop()
                        - scrollView.getPaddingBottom();
                if (viewportHeight <= 0) return;
                int itemCenter = (row.getTop() + row.getBottom()) / 2;
                int targetScrollY = Math.max(0, itemCenter - viewportHeight / 2);
                scrollView.smoothScrollTo(0, targetScrollY);
            }
        });
    }
}
