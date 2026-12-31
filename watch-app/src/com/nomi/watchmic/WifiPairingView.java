package com.nomi.watchmic;

import android.content.Context;
import android.graphics.Typeface;
import android.text.TextUtils;
import android.util.DisplayMetrics;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/**
 * Compact monochrome OLED 6-digit numeric Wi-Fi pairing keypad for square (368x448) and round
 * Wear OS displays. Supports touch, rotary crown navigation, and watch stem button activation.
 */
public final class WifiPairingView extends WatchOverlayView {

    public interface Listener {
        void onPairingCodeSubmitted(char[] codeDigits);
        void onSwitchToUsb();
        void onCancel();
    }

    static final int CODE_LENGTH = 6;
    static final int KEYPAD_KEY_COUNT = 12;
    static final int DEFAULT_KEYPAD_COLUMNS = 3;
    static final float KEY_MIN_HEIGHT_DP = MIN_TOUCH_TARGET_DP;
    static final float SECONDARY_BTN_MIN_HEIGHT_DP = MIN_TOUCH_TARGET_DP;
    private static final float ACTION_USB_WEIGHT = 1.3f;
    private static final float ACTION_BACK_WEIGHT = 1.0f;
    static final int FOCUS_KEY_1 = 0;
    static final int FOCUS_KEY_DELETE = 9;
    static final int FOCUS_KEY_0 = 10;
    static final int FOCUS_KEY_CONFIRM = 11;
    static final int FOCUS_BTN_USB = 12;
    static final int FOCUS_BTN_BACK = 13;
    static final int FOCUS_COUNT = 14;

    private static final String[] KEY_LABELS = new String[]{
            "1", "2", "3",
            "4", "5", "6",
            "7", "8", "9",
            "⌫", "0", "✓"
    };

    private final TextView titleView;
    private final TextView codeDisplayView;
    private final TextView hintView;
    private final TextView[] focusTargets = new TextView[FOCUS_COUNT];
    private final View[] focusRows = new View[FOCUS_COUNT];
    private final List<LinearLayout> dynamicRows = new ArrayList<>();
    private final int keyGapPx;
    private final int minTouchTargetPx;
    private int keypadColumns = 0;
    private int actionColumns = 0;

    private final char[] digits = new char[CODE_LENGTH];
    private int digitCount = 0;
    private int focusedIndex = FOCUS_KEY_1;
    private boolean busy = false;
    private boolean showingError = false;
    private Listener listener;

    public WifiPairingView(Context context) {
        super(context, 8f, 6f, 6f);
        setClickable(true);
        setFocusable(true);

        titleView = new TextView(context);
        titleView.setText(WatchStrings.pairingTitle());
        titleView.setTextColor(FG_PRIMARY);
        titleView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f);
        titleView.setTypeface(Typeface.DEFAULT_BOLD);
        titleView.setGravity(Gravity.CENTER);
        titleView.setSingleLine(true);
        titleView.setEllipsize(TextUtils.TruncateAt.END);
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
        applyFocusBackground(codeDisplayView, 8f, false);
        LayoutParams codeLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        codeLp.bottomMargin = dp(2.5f);
        contentContainer.addView(codeDisplayView, codeLp);

        hintView = new TextView(context);
        hintView.setText(WatchStrings.pairingHintDefault());
        hintView.setTextColor(FG_SUB);
        hintView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9.5f);
        hintView.setGravity(Gravity.CENTER);
        hintView.setSingleLine(true);
        hintView.setEllipsize(TextUtils.TruncateAt.END);
        LayoutParams hintLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        hintLp.bottomMargin = dp(4f);
        contentContainer.addView(hintView, hintLp);

        keyGapPx = dp(3f);
        minTouchTargetPx = dp(MIN_TOUCH_TARGET_DP);

        // Create all 14 interactive buttons once so responsive re-layout preserves views & drawables
        for (int idx = 0; idx < KEYPAD_KEY_COUNT; idx++) {
            focusTargets[idx] = buildButton(
                    context, KEY_LABELS[idx], idx, FG_PRIMARY, 13f, KEY_MIN_HEIGHT_DP, 2f);
        }
        focusTargets[FOCUS_BTN_USB] = buildButton(
                context, WatchStrings.pairingBtnUsb(), FOCUS_BTN_USB,
                FG_SUB, 10.5f, SECONDARY_BTN_MIN_HEIGHT_DP, 4f);
        focusTargets[FOCUS_BTN_BACK] = buildButton(
                context, WatchStrings.pairingBtnBack(), FOCUS_BTN_BACK,
                FG_SUB, 10.5f, SECONDARY_BTN_MIN_HEIGHT_DP, 4f);

        DisplayMetrics dm = getResources().getDisplayMetrics();
        int initialAvailWidthPx = Math.max(
                0, dm.widthPixels - scrollView.getPaddingLeft() - scrollView.getPaddingRight());
        applyResponsiveGridLayout(initialAvailWidthPx, false);

        updateCodeDisplay();
        updateFocusStyles();
    }

    static int computeKeypadColumns(int availableWidthPx, int minTargetWidthPx, int gapPx) {
        int safeAvail = Math.max(0, availableWidthPx);
        int safeMinW = Math.max(1, minTargetWidthPx);
        int safeGap = Math.max(0, gapPx);
        for (int cols = DEFAULT_KEYPAD_COLUMNS; cols >= 1; cols--) {
            int required = cols * safeMinW + (cols - 1) * safeGap;
            if (safeAvail >= required) {
                return cols;
            }
        }
        return 1;
    }

    static int computeActionColumns(int availableWidthPx, int minTargetWidthPx, int gapPx) {
        int safeAvail = Math.max(0, availableWidthPx);
        int safeMinW = Math.max(1, minTargetWidthPx);
        int safeGap = Math.max(0, gapPx);
        int remaining = safeAvail - safeGap;
        if (remaining > 0) {
            float totalWeight = ACTION_USB_WEIGHT + ACTION_BACK_WEIGHT;
            int backWidth = (int) (remaining * (ACTION_BACK_WEIGHT / totalWeight));
            int usbWidth = remaining - backWidth;
            if (backWidth >= safeMinW && usbWidth >= safeMinW) {
                return 2;
            }
        }
        return 1;
    }

    @Override
    protected void updateSafePadding(int widthPx, int heightPx) {
        super.updateSafePadding(widthPx, heightPx);
        if (focusTargets == null || focusTargets[0] == null || scrollView == null || widthPx <= 0) {
            return;
        }
        int availWidthPx = Math.max(
                0, widthPx - scrollView.getPaddingLeft() - scrollView.getPaddingRight());
        boolean gridChanged = applyResponsiveGridLayout(availWidthPx, false);
        if (gridChanged || getWidth() > 0) {
            scrollFocusedItemIntoView();
        }
    }

    private boolean applyResponsiveGridLayout(int availWidthPx, boolean scrollToFocus) {
        int nextKeypadCols = computeKeypadColumns(availWidthPx, minTouchTargetPx, keyGapPx);
        int nextActionCols = computeActionColumns(availWidthPx, minTouchTargetPx, keyGapPx);
        if (nextKeypadCols == keypadColumns && nextActionCols == actionColumns) {
            return false;
        }
        keypadColumns = nextKeypadCols;
        actionColumns = nextActionCols;

        Context context = getContext();
        for (int i = 0; i < dynamicRows.size(); i++) {
            LinearLayout row = dynamicRows.get(i);
            row.removeAllViews();
            contentContainer.removeView(row);
        }
        dynamicRows.clear();

        // Build numeric keypad rows (4x3, 6x2, or 12x1 depending on available safe width)
        int keypadRowCount = (KEYPAD_KEY_COUNT + keypadColumns - 1) / keypadColumns;
        for (int row = 0; row < keypadRowCount; row++) {
            LinearLayout rowLayout = new LinearLayout(context);
            rowLayout.setOrientation(HORIZONTAL);
            rowLayout.setGravity(Gravity.CENTER);
            int rowStart = row * keypadColumns;
            int rowEnd = Math.min(KEYPAD_KEY_COUNT, rowStart + keypadColumns);
            for (int idx = rowStart; idx < rowEnd; idx++) {
                TextView keyBtn = focusTargets[idx];
                LayoutParams keyLp = (keypadColumns == 1)
                        ? new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT)
                        : new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f);
                if (idx < rowEnd - 1) {
                    keyLp.rightMargin = keyGapPx;
                }
                rowLayout.addView(keyBtn, keyLp);
                focusRows[idx] = rowLayout;
            }
            LayoutParams rowLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
            rowLp.bottomMargin = keyGapPx;
            contentContainer.addView(rowLayout, rowLp);
            dynamicRows.add(rowLayout);
        }

        // Secondary action row(s): side-by-side when both buttons fit >= 48dp, stacked otherwise
        if (actionColumns == 2) {
            LinearLayout actionRow = new LinearLayout(context);
            actionRow.setOrientation(HORIZONTAL);
            actionRow.setGravity(Gravity.CENTER);

            LayoutParams usbLp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, ACTION_USB_WEIGHT);
            usbLp.rightMargin = keyGapPx;
            actionRow.addView(focusTargets[FOCUS_BTN_USB], usbLp);
            focusRows[FOCUS_BTN_USB] = actionRow;

            LayoutParams backLp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, ACTION_BACK_WEIGHT);
            actionRow.addView(focusTargets[FOCUS_BTN_BACK], backLp);
            focusRows[FOCUS_BTN_BACK] = actionRow;

            LayoutParams actionLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
            actionLp.topMargin = dp(1f);
            contentContainer.addView(actionRow, actionLp);
            dynamicRows.add(actionRow);
        } else {
            LinearLayout usbRow = new LinearLayout(context);
            usbRow.setOrientation(HORIZONTAL);
            usbRow.setGravity(Gravity.CENTER);
            usbRow.addView(
                    focusTargets[FOCUS_BTN_USB],
                    new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
            focusRows[FOCUS_BTN_USB] = usbRow;
            LayoutParams usbRowLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
            usbRowLp.topMargin = dp(1f);
            usbRowLp.bottomMargin = keyGapPx;
            contentContainer.addView(usbRow, usbRowLp);
            dynamicRows.add(usbRow);

            LinearLayout backRow = new LinearLayout(context);
            backRow.setOrientation(HORIZONTAL);
            backRow.setGravity(Gravity.CENTER);
            backRow.addView(
                    focusTargets[FOCUS_BTN_BACK],
                    new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
            focusRows[FOCUS_BTN_BACK] = backRow;
            LayoutParams backRowLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
            contentContainer.addView(backRow, backRowLp);
            dynamicRows.add(backRow);
        }

        if (scrollToFocus) {
            scrollFocusedItemIntoView();
        }
        return true;
    }

    private TextView buildButton(
            Context context,
            String label,
            final int index,
            int textColor,
            float textSizeSp,
            float minHeightDp,
            float horizPadDp) {
        TextView btn = new TextView(context);
        btn.setText(label);
        btn.setTextColor(textColor);
        btn.setTextSize(TypedValue.COMPLEX_UNIT_SP, textSizeSp);
        btn.setTypeface(Typeface.DEFAULT_BOLD);
        btn.setGravity(Gravity.CENTER);
        btn.setSingleLine(true);
        btn.setEllipsize(TextUtils.TruncateAt.END);
        int minH = dp(minHeightDp);
        btn.setMinHeight(minH);
        btn.setMinimumHeight(minH);
        int padH = dp(horizPadDp);
        int padV = dp(4f);
        btn.setPadding(padH, padV, padH, padV);
        btn.setClickable(true);
        btn.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                if (index != focusedIndex) {
                    int prev = focusedIndex;
                    focusedIndex = index;
                    updateFocusStyle(prev);
                    updateFocusStyle(index);
                }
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
        int prev = focusedIndex;
        focusedIndex = FOCUS_KEY_1;
        setHint(WatchStrings.pairingHintDefault(), false);
        if (prev != focusedIndex) {
            updateFocusStyle(prev);
            updateFocusStyle(focusedIndex);
        }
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

    View[] getFocusRowsForTest() {
        return focusRows;
    }

    int getKeypadColumns() {
        return keypadColumns;
    }

    int getActionColumns() {
        return actionColumns;
    }

    public void moveFocus(int delta) {
        if (delta == 0) return;
        int next = focusedIndex + (delta > 0 ? 1 : -1);
        if (next < 0) next = 0;
        if (next >= FOCUS_COUNT) next = FOCUS_COUNT - 1;
        if (next != focusedIndex) {
            int prev = focusedIndex;
            focusedIndex = next;
            updateFocusStyle(prev);
            updateFocusStyle(next);
            scrollFocusedItemIntoView();
        }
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

    private void updateFocusStyle(int index) {
        if (index < 0 || index >= FOCUS_COUNT) return;
        TextView target = focusTargets[index];
        if (target == null) return;
        boolean selected = (index == focusedIndex);
        applyFocusBackground(target, 8f, selected);
        if (index == FOCUS_BTN_USB || index == FOCUS_BTN_BACK) {
            target.setTextColor(selected ? FG_PRIMARY : FG_SUB);
        }
    }

    private void updateFocusStyles() {
        for (int i = 0; i < FOCUS_COUNT; i++) {
            updateFocusStyle(i);
        }
    }

    private void scrollFocusedItemIntoView() {
        if (focusedIndex < 0 || focusedIndex >= FOCUS_COUNT) return;
        scrollTargetIntoView(focusRows[focusedIndex]);
    }
}
