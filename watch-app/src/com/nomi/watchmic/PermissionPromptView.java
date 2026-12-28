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
 * Monochrome AMOLED inline prompt for RECORD_AUDIO permission rationale
 * (first denial) and App Settings recovery (permanent denial).
 */
public class PermissionPromptView extends LinearLayout {

    public interface ActionListener {
        void onRetryPermission();
        void onOpenSettings();
        void onDismiss();
    }

    private static final int FG_PRIMARY = Color.rgb(234, 244, 255);
    private static final int FG_SUB = Color.rgb(152, 166, 182);
    private static final int CARD_BG = Color.rgb(18, 21, 26);
    private static final int CARD_STROKE = Color.rgb(62, 74, 88);

    private final TextView titleView;
    private final TextView bodyView;
    private final TextView primaryBtn;
    private final TextView dismissBtn;

    private boolean settingsMode = false;
    private ActionListener listener;

    public PermissionPromptView(Context context) {
        super(context);
        setOrientation(VERTICAL);
        setBackgroundColor(Color.BLACK);
        setGravity(Gravity.CENTER);
        setPadding(24, 20, 24, 20);
        setClickable(true);

        LinearLayout card = new LinearLayout(context);
        card.setOrientation(VERTICAL);
        card.setGravity(Gravity.CENTER_HORIZONTAL);
        card.setPadding(22, 22, 22, 20);

        GradientDrawable cardBg = new GradientDrawable();
        cardBg.setCornerRadius(24f);
        cardBg.setColor(CARD_BG);
        cardBg.setStroke(2, FG_PRIMARY);
        card.setBackground(cardBg);

        titleView = new TextView(context);
        titleView.setTextColor(FG_PRIMARY);
        titleView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f);
        titleView.setTypeface(Typeface.DEFAULT_BOLD);
        titleView.setGravity(Gravity.CENTER);
        LayoutParams titleLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        titleLp.bottomMargin = 10;
        card.addView(titleView, titleLp);

        bodyView = new TextView(context);
        bodyView.setTextColor(FG_SUB);
        bodyView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f);
        bodyView.setGravity(Gravity.CENTER);
        LayoutParams bodyLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        bodyLp.bottomMargin = 18;
        card.addView(bodyView, bodyLp);

        primaryBtn = buildButton(context, true);
        primaryBtn.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                triggerPrimaryAction();
            }
        });
        LayoutParams primaryLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        primaryLp.bottomMargin = 10;
        card.addView(primaryBtn, primaryLp);

        dismissBtn = buildButton(context, false);
        dismissBtn.setText("返回");
        dismissBtn.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                if (listener != null) {
                    listener.onDismiss();
                }
            }
        });
        LayoutParams dismissLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        card.addView(dismissBtn, dismissLp);

        LayoutParams cardLp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        addView(card, cardLp);
    }

    private TextView buildButton(Context context, boolean primary) {
        TextView btn = new TextView(context);
        btn.setGravity(Gravity.CENTER);
        btn.setPadding(16, 12, 16, 12);
        btn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f);
        btn.setTypeface(Typeface.DEFAULT_BOLD);
        btn.setClickable(true);

        GradientDrawable gd = new GradientDrawable();
        gd.setCornerRadius(18f);
        if (primary) {
            gd.setColor(FG_PRIMARY);
            btn.setTextColor(Color.BLACK);
        } else {
            gd.setColor(Color.rgb(26, 30, 36));
            gd.setStroke(1, CARD_STROKE);
            btn.setTextColor(FG_PRIMARY);
        }
        btn.setBackground(gd);
        return btn;
    }

    public void setActionListener(ActionListener listener) {
        this.listener = listener;
    }

    public void showRationale(Mode targetMode) {
        settingsMode = false;
        String modeHint = (targetMode != null && targetMode != Mode.NONE)
                ? ("启动" + targetMode.label + "需要麦克风权限，用于采集语音并传至电脑。")
                : "需要麦克风权限，用于采集手表语音并传至电脑。";
        titleView.setText("需要麦克风权限");
        bodyView.setText(modeHint);
        primaryBtn.setText("重试授权");
        setVisibility(View.VISIBLE);
    }

    public void showSettingsRecovery(Mode targetMode) {
        settingsMode = true;
        String modeHint = (targetMode != null && targetMode != Mode.NONE)
                ? ("麦克风权限已被拒绝，无法启动" + targetMode.label + "。请在应用设置中开启。")
                : "麦克风权限已被拒绝，请在应用设置中手动开启。";
        titleView.setText("麦克风权限已禁用");
        bodyView.setText(modeHint);
        primaryBtn.setText("打开设置");
        setVisibility(View.VISIBLE);
    }

    public boolean isSettingsMode() {
        return settingsMode;
    }

    public void triggerPrimaryAction() {
        if (listener == null) return;
        if (settingsMode) {
            listener.onOpenSettings();
        } else {
            listener.onRetryPermission();
        }
    }
}
