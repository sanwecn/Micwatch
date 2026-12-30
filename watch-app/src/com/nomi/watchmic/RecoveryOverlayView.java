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
 * Monochrome OLED recovery overlay styled to match ModePickerView for both round and square
 * Wear OS displays. Supports touch, rotary crown focus movement, and watch stem button activation.
 */
public final class RecoveryOverlayView extends LinearLayout {

    public interface Listener {
        void onPrimaryAction(BridgeError error);
        void onBackToModes();
    }

    private static final int FG_PRIMARY = 0xFFEAF4FF;
    private static final int FG_SUB = 0xFF8A98A8;
    private static final int CARD_BG = 0xFF12151A;
    private static final int CARD_STROKE = 0xFF343E4A;
    private static final int CARD_SEL_STROKE = 0xFFEAF4FF;

    private static final int BTN_PRIMARY = 0;
    private static final int BTN_BACK = 1;

    private final ScrollView scrollView;
    private final LinearLayout contentContainer;
    private final TextView titleView;
    private final TextView messageView;
    private final TextView primaryButton;
    private final TextView backButton;

    private BridgeError currentError;
    private boolean primaryVisible = false;
    private int focusedIndex = BTN_BACK;
    private Listener listener;
    private boolean isScreenRound;
    private int bottomChinInsetPx = 0;

    public RecoveryOverlayView(Context context) {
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

        TextView badgeView = new TextView(context);
        badgeView.setText("!");
        badgeView.setTextColor(FG_PRIMARY);
        badgeView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f);
        badgeView.setTypeface(Typeface.DEFAULT_BOLD);
        badgeView.setGravity(Gravity.CENTER);
        GradientDrawable badgeBg = new GradientDrawable();
        badgeBg.setShape(GradientDrawable.OVAL);
        badgeBg.setColor(CARD_BG);
        badgeBg.setStroke(Math.max(1, dp(1f)), CARD_SEL_STROKE);
        badgeView.setBackground(badgeBg);
        int badgeSize = dp(22f);
        LayoutParams badgeLp = new LayoutParams(badgeSize, badgeSize);
        badgeLp.bottomMargin = dp(6f);
        contentContainer.addView(badgeView, badgeLp);

        titleView = new TextView(context);
        titleView.setTextColor(FG_PRIMARY);
        titleView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f);
        titleView.setTypeface(Typeface.DEFAULT_BOLD);
        titleView.setGravity(Gravity.CENTER);
        LayoutParams titleLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        titleLp.bottomMargin = dp(4f);
        contentContainer.addView(titleView, titleLp);

        messageView = new TextView(context);
        messageView.setTextColor(FG_SUB);
        messageView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f);
        messageView.setGravity(Gravity.CENTER);
        messageView.setLineSpacing(2f, 1.15f);
        LayoutParams msgLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        msgLp.bottomMargin = dp(8f);
        contentContainer.addView(messageView, msgLp);

        View spacer = new View(context);
        contentContainer.addView(spacer, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f));

        primaryButton = buildActionButton(context, "");
        primaryButton.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                focusedIndex = BTN_PRIMARY;
                updateFocusStyles();
                if (listener != null && currentError != null) {
                    listener.onPrimaryAction(currentError);
                }
            }
        });
        LayoutParams primaryLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        primaryLp.bottomMargin = dp(6f);
        contentContainer.addView(primaryButton, primaryLp);

        backButton = buildActionButton(context, WatchStrings.recoveryBackBtn());
        backButton.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                focusedIndex = BTN_BACK;
                updateFocusStyles();
                if (listener != null) {
                    listener.onBackToModes();
                }
            }
        });
        LayoutParams backLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        contentContainer.addView(backButton, backLp);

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

    private void updateSafePadding(int widthPx, int heightPx) {
        if (scrollView == null) return;
        int[] pad = ModePickerView.computeSafePadding(
                widthPx,
                heightPx,
                isScreenRound,
                bottomChinInsetPx,
                dp(12f),
                dp(12f),
                dp(10f));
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

    private TextView buildActionButton(Context context, String text) {
        TextView btn = new TextView(context);
        btn.setText(text);
        btn.setTextColor(FG_PRIMARY);
        btn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f);
        btn.setTypeface(Typeface.DEFAULT_BOLD);
        btn.setGravity(Gravity.CENTER);
        btn.setPadding(dp(8f), dp(7f), dp(8f), dp(7f));
        btn.setClickable(true);
        return btn;
    }

    public void setListener(Listener listener) {
        this.listener = listener;
    }

    public BridgeError getCurrentError() {
        return currentError;
    }

    public void showError(BridgeError error, boolean recoverable) {
        if (error == null) return;
        this.currentError = error;
        titleView.setText(error.getTitle());
        messageView.setText(error.getMessage());

        String actionLabel = error.getPrimaryActionLabel();
        primaryVisible = recoverable && actionLabel != null;
        if (primaryVisible) {
            primaryButton.setText(actionLabel);
            primaryButton.setVisibility(View.VISIBLE);
            focusedIndex = BTN_PRIMARY;
        } else {
            primaryButton.setVisibility(View.GONE);
            focusedIndex = BTN_BACK;
        }
        updateFocusStyles();
        scrollFocusedButtonIntoView();
    }

    public void refreshLanguage() {
        if (backButton != null) {
            backButton.setText(WatchStrings.recoveryBackBtn());
        }
        if (currentError != null) {
            titleView.setText(currentError.getTitle());
            messageView.setText(currentError.getMessage());
            String actionLabel = currentError.getPrimaryActionLabel();
            if (primaryVisible && actionLabel != null) {
                primaryButton.setText(actionLabel);
            }
        }
    }

    public void moveFocus(int delta) {
        if (!primaryVisible) {
            focusedIndex = BTN_BACK;
            updateFocusStyles();
            return;
        }
        int next = focusedIndex + (delta > 0 ? 1 : -1);
        if (next < BTN_PRIMARY) next = BTN_PRIMARY;
        if (next > BTN_BACK) next = BTN_BACK;
        if (next != focusedIndex) {
            focusedIndex = next;
            updateFocusStyles();
        }
        scrollFocusedButtonIntoView();
    }

    public void triggerFocusedAction() {
        if (listener == null) return;
        if (primaryVisible && focusedIndex == BTN_PRIMARY && currentError != null) {
            listener.onPrimaryAction(currentError);
        } else {
            listener.onBackToModes();
        }
    }

    private void scrollFocusedButtonIntoView() {
        if (scrollView == null) return;
        final View target = (primaryVisible && focusedIndex == BTN_PRIMARY) ? primaryButton : backButton;
        if (target == null) return;
        scrollView.post(new Runnable() {
            @Override
            public void run() {
                int viewportHeight = scrollView.getHeight()
                        - scrollView.getPaddingTop()
                        - scrollView.getPaddingBottom();
                if (viewportHeight <= 0) return;
                int btnCenter = (target.getTop() + target.getBottom()) / 2;
                int targetScrollY = Math.max(0, btnCenter - viewportHeight / 2);
                scrollView.smoothScrollTo(0, targetScrollY);
            }
        });
    }

    private void updateFocusStyles() {
        applyButtonStyle(primaryButton, primaryVisible && focusedIndex == BTN_PRIMARY);
        applyButtonStyle(backButton, focusedIndex == BTN_BACK);
    }

    private void applyButtonStyle(TextView button, boolean selected) {
        GradientDrawable gd = new GradientDrawable();
        gd.setCornerRadius(dpF(10f));
        gd.setColor(CARD_BG);
        gd.setStroke(selected ? Math.max(2, dp(1.5f)) : Math.max(1, dp(0.75f)),
                selected ? CARD_SEL_STROKE : CARD_STROKE);
        button.setBackground(gd);
    }
}
