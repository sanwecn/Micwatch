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
 * Monochrome OLED recovery overlay styled to match ModePickerView for the 368x448 watch display.
 * Supports touch, rotary crown focus movement, and watch stem button activation.
 */
public final class RecoveryOverlayView extends LinearLayout {

    public interface Listener {
        void onPrimaryAction(BridgeError error);
        void onBackToModes();
    }

    private static final int FG_PRIMARY = Color.rgb(234, 244, 255);
    private static final int FG_SUB = Color.rgb(138, 152, 168);
    private static final int CARD_BG = Color.rgb(18, 21, 26);
    private static final int CARD_STROKE = Color.rgb(52, 62, 74);
    private static final int CARD_SEL_STROKE = Color.rgb(234, 244, 255);

    private static final int BTN_PRIMARY = 0;
    private static final int BTN_BACK = 1;

    private final TextView titleView;
    private final TextView messageView;
    private final TextView primaryButton;
    private final TextView backButton;

    private BridgeError currentError;
    private boolean primaryVisible = false;
    private int focusedIndex = BTN_BACK;
    private Listener listener;

    public RecoveryOverlayView(Context context) {
        super(context);
        setOrientation(VERTICAL);
        setBackgroundColor(Color.BLACK);
        setGravity(Gravity.CENTER_HORIZONTAL);
        setPadding(24, 24, 24, 20);
        setClickable(true);
        setFocusable(true);

        TextView badgeView = new TextView(context);
        badgeView.setText("!");
        badgeView.setTextColor(FG_PRIMARY);
        badgeView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f);
        badgeView.setTypeface(Typeface.DEFAULT_BOLD);
        badgeView.setGravity(Gravity.CENTER);
        GradientDrawable badgeBg = new GradientDrawable();
        badgeBg.setShape(GradientDrawable.OVAL);
        badgeBg.setColor(CARD_BG);
        badgeBg.setStroke(2, CARD_SEL_STROKE);
        badgeView.setBackground(badgeBg);
        LayoutParams badgeLp = new LayoutParams(44, 44);
        badgeLp.bottomMargin = 12;
        addView(badgeView, badgeLp);

        titleView = new TextView(context);
        titleView.setTextColor(FG_PRIMARY);
        titleView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16f);
        titleView.setTypeface(Typeface.DEFAULT_BOLD);
        titleView.setGravity(Gravity.CENTER);
        LayoutParams titleLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        titleLp.bottomMargin = 8;
        addView(titleView, titleLp);

        messageView = new TextView(context);
        messageView.setTextColor(FG_SUB);
        messageView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f);
        messageView.setGravity(Gravity.CENTER);
        messageView.setLineSpacing(2f, 1.15f);
        LayoutParams msgLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        msgLp.bottomMargin = 12;
        addView(messageView, msgLp);

        View spacer = new View(context);
        addView(spacer, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f));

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
        primaryLp.bottomMargin = 10;
        addView(primaryButton, primaryLp);

        backButton = buildActionButton(context, "返回模式");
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
        addView(backButton, backLp);

        updateFocusStyles();
    }

    private TextView buildActionButton(Context context, String text) {
        TextView btn = new TextView(context);
        btn.setText(text);
        btn.setTextColor(FG_PRIMARY);
        btn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f);
        btn.setTypeface(Typeface.DEFAULT_BOLD);
        btn.setGravity(Gravity.CENTER);
        btn.setPadding(16, 14, 16, 14);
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
        titleView.setText(error.title);
        messageView.setText(error.message);

        primaryVisible = recoverable && error.primaryActionLabel != null;
        if (primaryVisible) {
            primaryButton.setText(error.primaryActionLabel);
            primaryButton.setVisibility(View.VISIBLE);
            focusedIndex = BTN_PRIMARY;
        } else {
            primaryButton.setVisibility(View.GONE);
            focusedIndex = BTN_BACK;
        }
        updateFocusStyles();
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
    }

    public void triggerFocusedAction() {
        if (listener == null) return;
        if (primaryVisible && focusedIndex == BTN_PRIMARY && currentError != null) {
            listener.onPrimaryAction(currentError);
        } else {
            listener.onBackToModes();
        }
    }

    private void updateFocusStyles() {
        applyButtonStyle(primaryButton, primaryVisible && focusedIndex == BTN_PRIMARY);
        applyButtonStyle(backButton, focusedIndex == BTN_BACK);
    }

    private void applyButtonStyle(TextView button, boolean selected) {
        GradientDrawable gd = new GradientDrawable();
        gd.setCornerRadius(20f);
        gd.setColor(CARD_BG);
        gd.setStroke(selected ? 3 : 1, selected ? CARD_SEL_STROKE : CARD_STROKE);
        button.setBackground(gd);
    }
}
