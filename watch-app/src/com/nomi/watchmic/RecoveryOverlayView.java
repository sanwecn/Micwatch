package com.nomi.watchmic;

import android.content.Context;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.TextView;

/**
 * Monochrome OLED recovery overlay styled to match ModePickerView for both round and square
 * Wear OS displays. Supports touch, rotary crown focus movement, and watch stem button activation.
 */
public final class RecoveryOverlayView extends WatchOverlayView {

    public interface Listener {
        void onPrimaryAction(BridgeError error);
        void onBackToModes();
        default void onWifiRepairRequested() {}
    }

    public enum ManualGuide {
        NONE,
        APP_SETTINGS,
        BLUETOOTH_SETTINGS
    }

    private static final int BTN_PRIMARY = 0;
    private static final int BTN_BACK = 1;

    private final TextView titleView;
    private final TextView messageView;
    private final TextView primaryButton;
    private final TextView backButton;

    private BridgeError currentError;
    private boolean micPermissionRetryPrompt = false;
    private boolean wifiKeyMismatch = false;
    private ManualGuide manualGuide = ManualGuide.NONE;
    private String wifiKeyIdShort = "";
    private boolean primaryVisible = false;
    private int focusedIndex = BTN_BACK;
    private Listener listener;

    public RecoveryOverlayView(Context context) {
        super(context, 12f, 12f, 10f);
        setClickable(true);
        setFocusable(true);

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
                if (focusedIndex != BTN_PRIMARY) {
                    focusedIndex = BTN_PRIMARY;
                    updateFocusStyles();
                }
                dispatchPrimaryAction();
            }
        });
        LayoutParams primaryLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        primaryLp.bottomMargin = dp(6f);
        contentContainer.addView(primaryButton, primaryLp);

        backButton = buildActionButton(context, WatchStrings.recoveryBackBtn());
        backButton.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                if (focusedIndex != BTN_BACK) {
                    focusedIndex = BTN_BACK;
                    updateFocusStyles();
                }
                if (listener != null) {
                    listener.onBackToModes();
                }
            }
        });
        LayoutParams backLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        contentContainer.addView(backButton, backLp);

        updateFocusStyles();
    }

    private TextView buildActionButton(Context context, String text) {
        TextView btn = new TextView(context);
        btn.setText(text);
        btn.setTextColor(FG_PRIMARY);
        btn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f);
        btn.setTypeface(Typeface.DEFAULT_BOLD);
        btn.setGravity(Gravity.CENTER);
        btn.setSingleLine(true);
        btn.setEllipsize(TextUtils.TruncateAt.END);
        int minH = dp(40f);
        btn.setMinHeight(minH);
        btn.setMinimumHeight(minH);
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

    public boolean isMicPermissionRetryPrompt() {
        return currentError == BridgeError.MIC_PERMISSION_DENIED && micPermissionRetryPrompt;
    }

    public boolean isWifiKeyMismatchShown() {
        return wifiKeyMismatch;
    }

    public ManualGuide getManualGuide() {
        return manualGuide;
    }

    public String getWifiKeyIdShort() {
        return wifiKeyIdShort;
    }

    public void showError(BridgeError error, boolean recoverable) {
        if (error == null) return;
        this.currentError = error;
        this.micPermissionRetryPrompt = false;
        this.wifiKeyMismatch = false;
        this.manualGuide = ManualGuide.NONE;
        this.wifiKeyIdShort = "";
        applyCurrentErrorPresentation(recoverable);
    }

    public void showMicPermissionDenied(boolean permanentlyDenied) {
        this.currentError = BridgeError.MIC_PERMISSION_DENIED;
        this.micPermissionRetryPrompt = !permanentlyDenied;
        this.wifiKeyMismatch = false;
        this.manualGuide = ManualGuide.NONE;
        this.wifiKeyIdShort = "";
        applyCurrentErrorPresentation(true);
    }

    public void showWifiKeyMismatch(String keyIdHex) {
        this.currentError = null;
        this.micPermissionRetryPrompt = false;
        this.wifiKeyMismatch = true;
        this.manualGuide = ManualGuide.NONE;
        this.wifiKeyIdShort = WatchStrings.shortKeyId(keyIdHex);
        applyCurrentErrorPresentation(true);
    }

    public void showManualGuide(ManualGuide guide) {
        this.manualGuide = (guide != null) ? guide : ManualGuide.NONE;
        if (currentError != null || wifiKeyMismatch) {
            messageView.setText(resolveMessageText());
        }
    }

    private void applyCurrentErrorPresentation(boolean recoverable) {
        titleView.setText(resolveTitleText());
        messageView.setText(resolveMessageText());

        String actionLabel = resolvePrimaryActionLabel();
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

    private String resolveTitleText() {
        if (wifiKeyMismatch) {
            return WatchStrings.wifiKeyMismatchTitle();
        }
        return (currentError != null) ? currentError.getTitle() : "";
    }

    private String resolveMessageText() {
        if (manualGuide == ManualGuide.APP_SETTINGS) {
            return WatchStrings.manualAppSettingsGuide();
        }
        if (manualGuide == ManualGuide.BLUETOOTH_SETTINGS) {
            return WatchStrings.manualBluetoothSettingsGuide();
        }
        if (isMicPermissionRetryPrompt()) {
            return WatchStrings.micPermissionRetryMessage();
        }
        if (wifiKeyMismatch) {
            return WatchStrings.wifiKeyMismatchMessage(wifiKeyIdShort);
        }
        return (currentError != null) ? currentError.getMessage() : "";
    }

    private String resolvePrimaryActionLabel() {
        if (isMicPermissionRetryPrompt()) {
            return WatchStrings.micPermissionRetryAction();
        }
        if (wifiKeyMismatch) {
            return WatchStrings.wifiKeyMismatchAction();
        }
        return (currentError != null) ? currentError.getPrimaryActionLabel() : null;
    }

    private void dispatchPrimaryAction() {
        if (listener == null) return;
        if (wifiKeyMismatch) {
            listener.onWifiRepairRequested();
        } else if (currentError != null) {
            listener.onPrimaryAction(currentError);
        }
    }

    public void refreshLanguage() {
        if (backButton != null) {
            backButton.setText(WatchStrings.recoveryBackBtn());
        }
        if (wifiKeyMismatch || currentError != null) {
            titleView.setText(resolveTitleText());
            messageView.setText(resolveMessageText());
            String actionLabel = resolvePrimaryActionLabel();
            if (primaryVisible && actionLabel != null) {
                primaryButton.setText(actionLabel);
            }
        }
    }

    public void moveFocus(int delta) {
        if (delta == 0) return;
        if (!primaryVisible) {
            if (focusedIndex != BTN_BACK) {
                focusedIndex = BTN_BACK;
                updateFocusStyles();
            }
            return;
        }
        int next = focusedIndex + (delta > 0 ? 1 : -1);
        if (next < BTN_PRIMARY) next = BTN_PRIMARY;
        if (next > BTN_BACK) next = BTN_BACK;
        if (next != focusedIndex) {
            focusedIndex = next;
            updateFocusStyles();
            scrollFocusedButtonIntoView();
        }
    }

    public void triggerFocusedAction() {
        if (listener == null) return;
        if (primaryVisible && focusedIndex == BTN_PRIMARY && (wifiKeyMismatch || currentError != null)) {
            dispatchPrimaryAction();
        } else {
            listener.onBackToModes();
        }
    }

    private void scrollFocusedButtonIntoView() {
        View target = (primaryVisible && focusedIndex == BTN_PRIMARY) ? primaryButton : backButton;
        scrollTargetIntoView(target);
    }

    private void updateFocusStyles() {
        applyFocusBackground(primaryButton, 10f, primaryVisible && focusedIndex == BTN_PRIMARY);
        applyFocusBackground(backButton, 10f, focusedIndex == BTN_BACK);
    }
}
