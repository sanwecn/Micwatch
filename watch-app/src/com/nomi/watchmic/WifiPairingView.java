package com.nomi.watchmic;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.Arrays;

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
    static final float KEY_MIN_HEIGHT_DP = 36f;
    static final float SECONDARY_BTN_MIN_HEIGHT_DP = 36f;
    static final int FOCUS_KEY_1 = 0;
    static final int FOCUS_KEY_DELETE = 9;
    static final int FOCUS_KEY_0 = 10;
    static final int FOCUS_KEY_CONFIRM = 11;
    static final int FOCUS_BTN_USB = 12;
    static final int FOCUS_BTN_BACK = 13;
    static final int FOCUS_COUNT = 14;

    static final int KEY_DISABLED_BG = 0xFF0A0C0F;
    static final int KEY_DISABLED_STROKE = 0xFF1F262E;
    static final int KEY_DISABLED_FG = 0xFF4C5663;
    static final int BUSY_ACCENT = 0xFF38BDF8;
    static final int BUSY_TRACK = 0xFF1F262E;

    private static final String[] KEY_LABELS = new String[]{
            "1", "2", "3",
            "4", "5", "6",
            "7", "8", "9",
            "⌫", "0", "✓"
    };

    private final TextView titleView;
    private final TextView codeDisplayView;
    private final TextView hintView;
    private final BusyProgressBarView busyProgressBar;
    private final TextView[] focusTargets = new TextView[FOCUS_COUNT];
    private final View[] focusRows = new View[FOCUS_COUNT];

    private enum BusyPhase {
        NONE,
        DERIVING,
        VERIFYING
    }

    private final char[] digits = new char[CODE_LENGTH];
    private int digitCount = 0;
    private int focusedIndex = FOCUS_KEY_1;
    private boolean busy = false;
    private BusyPhase busyPhase = BusyPhase.NONE;
    private boolean showingError = false;
    private WifiPairingError activeError = null;
    private Listener listener;

    public WifiPairingView(Context context) {
        super(context, 8f, 6f, 6f, true);
        setClickable(true);
        setFocusable(true);

        titleView = new TextView(context);
        titleView.setText(WatchStrings.pairingTitle());
        titleView.setTextColor(FG_PRIMARY);
        titleView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f);
        titleView.setTypeface(Typeface.DEFAULT_BOLD);
        titleView.setGravity(Gravity.CENTER);
        titleView.setSingleLine(true);
        titleView.setEllipsize(TextUtils.TruncateAt.END);
        LayoutParams titleLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        titleLp.bottomMargin = dp(2f);
        headerContainer.addView(titleView, titleLp);

        codeDisplayView = new TextView(context);
        codeDisplayView.setTextColor(FG_PRIMARY);
        codeDisplayView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15.5f);
        codeDisplayView.setTypeface(Typeface.DEFAULT_BOLD);
        codeDisplayView.setGravity(Gravity.CENTER);
        codeDisplayView.setSingleLine(true);
        codeDisplayView.setPadding(dp(8f), dp(3f), dp(8f), dp(3f));
        applyFocusBackground(codeDisplayView, 8f, false);
        LayoutParams codeLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        codeLp.bottomMargin = dp(2f);
        headerContainer.addView(codeDisplayView, codeLp);

        hintView = new TextView(context);
        hintView.setText(WatchStrings.pairingHintDefault());
        hintView.setTextColor(FG_SUB);
        hintView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9.5f);
        hintView.setGravity(Gravity.CENTER);
        hintView.setSingleLine(true);
        hintView.setEllipsize(TextUtils.TruncateAt.END);
        LayoutParams hintLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        hintLp.bottomMargin = dp(2f);
        headerContainer.addView(hintView, hintLp);

        busyProgressBar = new BusyProgressBarView(context);
        busyProgressBar.setVisibility(INVISIBLE);
        LayoutParams progressLp = new LayoutParams(LayoutParams.MATCH_PARENT, Math.max(2, dp(3f)));
        progressLp.bottomMargin = dp(2f);
        headerContainer.addView(busyProgressBar, progressLp);

        // Compact 3x4 numeric keypad grid
        int keyGap = dp(3f);
        for (int row = 0; row < 4; row++) {
            LinearLayout rowLayout = new LinearLayout(context);
            rowLayout.setOrientation(HORIZONTAL);
            rowLayout.setGravity(Gravity.CENTER);
            for (int col = 0; col < 3; col++) {
                final int idx = row * 3 + col;
                TextView keyBtn = buildButton(
                        context, KEY_LABELS[idx], idx, FG_PRIMARY, 13f, KEY_MIN_HEIGHT_DP, 2f);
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

        TextView usbBtn = buildButton(
                context, WatchStrings.pairingBtnUsb(), FOCUS_BTN_USB,
                FG_SUB, 10.5f, SECONDARY_BTN_MIN_HEIGHT_DP, 4f);
        LayoutParams usbLp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1.3f);
        usbLp.rightMargin = keyGap;
        actionRow.addView(usbBtn, usbLp);
        focusTargets[FOCUS_BTN_USB] = usbBtn;
        focusRows[FOCUS_BTN_USB] = actionRow;

        TextView backBtn = buildButton(
                context, WatchStrings.pairingBtnBack(), FOCUS_BTN_BACK,
                FG_SUB, 10.5f, SECONDARY_BTN_MIN_HEIGHT_DP, 4f);
        LayoutParams backLp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f);
        actionRow.addView(backBtn, backLp);
        focusTargets[FOCUS_BTN_BACK] = backBtn;
        focusRows[FOCUS_BTN_BACK] = actionRow;

        LayoutParams actionLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        actionLp.topMargin = dp(1f);
        contentContainer.addView(actionRow, actionLp);

        updateCodeDisplay();
        updateFocusStyles();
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
                if (busy && isKeypadIndex(index)) {
                    return;
                }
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
        busyPhase = BusyPhase.NONE;
        activeError = null;
        showingError = false;
        focusedIndex = FOCUS_KEY_1;
        updateBusyChrome();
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
            setHint(busyPhase == BusyPhase.VERIFYING
                    ? WatchStrings.pairingHintVerifying()
                    : WatchStrings.pairingHintDeriving(), false);
        } else if (showingError) {
            if (activeError != null) {
                setHint(activeError.getMessage(), true);
            }
        } else {
            setHint(WatchStrings.pairingHintDefault(), false);
        }
    }

    public void clearDigits() {
        Arrays.fill(digits, '\0');
        digitCount = 0;
        updateCodeDisplay();
    }

    @Override
    public void setVisibility(int visibility) {
        if (visibility != VISIBLE && codeDisplayView != null) {
            stopBusyIndicator();
            clearDigits();
        }
        super.setVisibility(visibility);
    }

    @Override
    protected void onDetachedFromWindow() {
        stopBusyIndicator();
        clearDigits();
        super.onDetachedFromWindow();
    }

    public void setBusy(boolean busy) {
        this.busy = busy;
        if (busy) {
            this.busyPhase = BusyPhase.DERIVING;
            this.activeError = null;
            setHint(WatchStrings.pairingHintDeriving(), false);
            updateBusyChrome();
            moveFocusOutOfKeypadIfNeeded();
        } else {
            this.busyPhase = BusyPhase.NONE;
            updateBusyChrome();
        }
        updateFocusStyles();
    }

    public void setVerifying() {
        this.busy = true;
        this.busyPhase = BusyPhase.VERIFYING;
        this.activeError = null;
        setHint(WatchStrings.pairingHintVerifying(), false);
        updateBusyChrome();
        moveFocusOutOfKeypadIfNeeded();
        updateFocusStyles();
    }

    public boolean isBusy() {
        return busy;
    }

    public void showValidationError(WifiPairingError error) {
        WifiPairingError resolved = (error != null) ? error : WifiPairingError.SIX_DIGITS;
        busy = false;
        busyPhase = BusyPhase.NONE;
        activeError = resolved;
        updateBusyChrome();
        setHint(resolved.getMessage(), true);
        restoreFocusForError(resolved);
        updateFocusStyles();
    }

    public void showValidationError(String message) {
        busy = false;
        busyPhase = BusyPhase.NONE;
        activeError = null;
        updateBusyChrome();
        setHint(message != null ? message : WatchStrings.pairingErrSixDigits(), true);
        if (!isKeypadIndex(focusedIndex)) {
            focusedIndex = FOCUS_KEY_DELETE;
            scrollFocusedItemIntoView();
        }
        updateFocusStyles();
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

    LinearLayout getHeaderContainerForTest() {
        return headerContainer;
    }

    ScrollView getScrollViewForTest() {
        return scrollView;
    }

    View getBusyProgressBarForTest() {
        return busyProgressBar;
    }

    View[] getFocusRowsForTest() {
        return focusRows;
    }

    TextView[] getFocusTargetsForTest() {
        return focusTargets;
    }

    TextView getCodeDisplayViewForTest() {
        return codeDisplayView;
    }

    TextView getHintViewForTest() {
        return hintView;
    }

    boolean isBusyIndicatorVisibleForTest() {
        return busyProgressBar != null && busyProgressBar.getVisibility() == VISIBLE;
    }

    WifiPairingError getActiveErrorForTest() {
        return activeError;
    }

    boolean isDigitBufferZeroedForTest() {
        for (int i = 0; i < digits.length; i++) {
            if (digits[i] != '\0') {
                return false;
            }
        }
        return true;
    }

    public void moveFocus(int delta) {
        if (delta == 0) return;
        int minIndex = busy ? FOCUS_BTN_USB : 0;
        int maxIndex = FOCUS_COUNT - 1;
        int next;
        if (busy && focusedIndex < minIndex) {
            next = (delta > 0) ? FOCUS_BTN_BACK : FOCUS_BTN_USB;
        } else {
            next = focusedIndex + (delta > 0 ? 1 : -1);
            if (next < minIndex) next = minIndex;
            if (next > maxIndex) next = maxIndex;
        }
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
        if (index == FOCUS_BTN_USB) {
            clearDigits();
            if (listener != null) {
                listener.onSwitchToUsb();
            }
            return;
        }
        if (index == FOCUS_BTN_BACK) {
            clearDigits();
            if (listener != null) {
                listener.onCancel();
            }
            return;
        }
        if (busy) return;
        if (index >= 0 && index <= 8) {
            appendDigit((char) ('1' + index));
        } else if (index == FOCUS_KEY_0) {
            appendDigit('0');
        } else if (index == FOCUS_KEY_DELETE) {
            deleteLastDigit();
        } else if (index == FOCUS_KEY_CONFIRM) {
            submitCode();
        }
    }

    private void appendDigit(char d) {
        if (digitCount >= CODE_LENGTH) {
            return;
        }
        digits[digitCount++] = d;
        activeError = null;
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
        activeError = null;
        if (showingError) {
            setHint(WatchStrings.pairingHintDefault(), false);
        }
        updateCodeDisplay();
    }

    private void submitCode() {
        if (digitCount < CODE_LENGTH) {
            showValidationError(WifiPairingError.SIX_DIGITS);
            return;
        }
        activeError = null;
        if (showingError) {
            setHint(WatchStrings.pairingHintDefault(), false);
        }
        char[] copy = Arrays.copyOf(digits, digitCount);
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
        if (isError) {
            hintView.setTextColor(WARN_AMBER);
        } else if (busy) {
            hintView.setTextColor(BUSY_ACCENT);
        } else {
            hintView.setTextColor(FG_SUB);
        }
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

    private static boolean isKeypadIndex(int index) {
        return index >= FOCUS_KEY_1 && index <= FOCUS_KEY_CONFIRM;
    }

    private void moveFocusOutOfKeypadIfNeeded() {
        if (isKeypadIndex(focusedIndex)) {
            focusedIndex = FOCUS_BTN_BACK;
            scrollFocusedItemIntoView();
        }
    }

    private void restoreFocusForError(WifiPairingError error) {
        int target = focusedIndex;
        switch (error) {
            case KEY_MISMATCH:
            case INVALID_CODE:
                target = FOCUS_KEY_DELETE;
                break;
            case TIMEOUT:
            case SERVICE_NOT_READY:
            case CANCELED:
                target = FOCUS_KEY_CONFIRM;
                break;
            case SIX_DIGITS:
            default:
                if (!isKeypadIndex(focusedIndex)) {
                    target = FOCUS_KEY_1;
                }
                break;
        }
        focusedIndex = target;
        scrollFocusedItemIntoView();
    }

    private void updateBusyChrome() {
        if (busy) {
            busyProgressBar.setPhase(busyPhase);
            busyProgressBar.setVisibility(VISIBLE);
            applyRoundedBackground(codeDisplayView, 8f, CARD_BG, focusStrokeNormalPx, BUSY_ACCENT);
        } else {
            stopBusyIndicator();
            applyFocusBackground(codeDisplayView, 8f, false);
        }
    }

    private void stopBusyIndicator() {
        if (busyProgressBar != null) {
            busyProgressBar.stopAnimation();
            busyProgressBar.setVisibility(INVISIBLE);
        }
    }

    private void updateFocusStyle(int index) {
        if (index < 0 || index >= FOCUS_COUNT) return;
        TextView target = focusTargets[index];
        if (target == null) return;
        boolean selected = (index == focusedIndex);
        if (busy && isKeypadIndex(index)) {
            target.setEnabled(false);
            applyRoundedBackground(target, 8f, KEY_DISABLED_BG, focusStrokeNormalPx, KEY_DISABLED_STROKE);
            target.setTextColor(KEY_DISABLED_FG);
            return;
        }
        target.setEnabled(true);
        applyFocusBackground(target, 8f, selected);
        if (index == FOCUS_BTN_USB || index == FOCUS_BTN_BACK) {
            target.setTextColor(selected ? FG_PRIMARY : FG_SUB);
        } else {
            target.setTextColor(FG_PRIMARY);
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

    private static final class BusyProgressBarView extends View {
        private static final long FRAME_DELAY_MS = 80L;

        private final Paint trackPaint;
        private final Paint barPaint;
        private final RectF trackRect = new RectF();
        private final RectF barRect = new RectF();
        private BusyPhase phase = BusyPhase.NONE;
        private float sweepOffset = 0f;
        private boolean animating = false;
        private final Runnable tickRunnable = new Runnable() {
            @Override
            public void run() {
                if (!animating) return;
                sweepOffset += 0.08f;
                if (sweepOffset > 1f) {
                    sweepOffset -= 1f;
                }
                invalidate();
                postDelayed(this, FRAME_DELAY_MS);
            }
        };

        BusyProgressBarView(Context context) {
            super(context);
            trackPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
            trackPaint.setStyle(Paint.Style.FILL);
            trackPaint.setColor(BUSY_TRACK);

            barPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
            barPaint.setStyle(Paint.Style.FILL);
            barPaint.setColor(BUSY_ACCENT);
        }

        void setPhase(BusyPhase nextPhase) {
            this.phase = (nextPhase != null) ? nextPhase : BusyPhase.NONE;
            if (this.phase == BusyPhase.NONE) {
                stopAnimation();
            } else if (!animating) {
                animating = true;
                sweepOffset = 0f;
                removeCallbacks(tickRunnable);
                postDelayed(tickRunnable, FRAME_DELAY_MS);
            }
            invalidate();
        }

        void stopAnimation() {
            animating = false;
            removeCallbacks(tickRunnable);
        }

        @Override
        protected void onDetachedFromWindow() {
            stopAnimation();
            super.onDetachedFromWindow();
        }

        @Override
        protected void onDraw(Canvas canvas) {
            int w = getWidth();
            int h = getHeight();
            if (w <= 0 || h <= 0) return;
            float r = h * 0.5f;
            trackRect.set(0f, 0f, w, h);
            canvas.drawRoundRect(trackRect, r, r, trackPaint);

            float segFraction = (phase == BusyPhase.VERIFYING) ? 0.52f : 0.34f;
            float segWidth = w * segFraction;
            float travel = Math.max(0f, w - segWidth);
            float left = travel * sweepOffset;
            barRect.set(left, 0f, left + segWidth, h);
            canvas.drawRoundRect(barRect, r, r, barPaint);
        }
    }
}
