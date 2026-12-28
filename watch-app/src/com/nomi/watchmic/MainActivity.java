package com.nomi.watchmic;

import android.Manifest;
import android.app.Activity;
import android.content.BroadcastReceiver;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.ServiceConnection;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.os.BatteryManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import android.view.accessibility.AccessibilityManager;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;

public class MainActivity extends Activity implements AudioBridgeService.BridgeCallback {

    private static final int REQ_RECORD_AUDIO = 101;
    private static final String ACTION_USB_STATE = "android.hardware.usb.action.USB_STATE";
    private static final long OVERLAY_AUTO_HIDE_MS = 6000L;
    private static final long CROWN_ANNOUNCE_DELAY_MS = 350L;

    private static final int COLOR_FG = Color.rgb(234, 244, 255);
    private static final int COLOR_BTN_BG = Color.rgb(20, 24, 30);
    private static final int COLOR_BTN_BG_PRESSED = Color.rgb(44, 52, 64);
    private static final int COLOR_BTN_STROKE = Color.rgb(168, 184, 200);
    private static final int COLOR_OVERLAY_BG = Color.argb(220, 0, 0, 0);

    private FrameLayout root;
    private ModePickerView modePickerView;
    private NomiFaceView nomiFaceView;
    private LinearLayout controlOverlay;
    private Button muteOverlayButton;
    private Button backOverlayButton;

    private final Handler uiHandler = new Handler(Looper.getMainLooper());

    private AccessibilityManager accessibilityManager;
    private final AccessibilityManager.AccessibilityStateChangeListener a11yStateListener =
            enabled -> uiHandler.post(this::syncAccessibilityState);
    private final AccessibilityManager.TouchExplorationStateChangeListener touchExploreListener =
            enabled -> uiHandler.post(this::syncAccessibilityState);

    private AudioBridgeService bridgeService;
    private boolean serviceBound = false;
    private Mode activeMode = Mode.NONE;
    private Mode pendingModeAfterPermission = Mode.NONE;
    private boolean currentConnected = false;
    private boolean currentMuted = false;

    private Vibrator vibrator;
    private float crownAccum = 0f;
    private boolean lastUsbDataConnected = false;
    private String pendingCrownAnnouncement = "";
    private final Runnable crownAnnounceRunnable = () -> {
        if (!isFinishing() && !isDestroyed() && activeMode != Mode.NONE
                && pendingCrownAnnouncement != null && !pendingCrownAnnouncement.isEmpty()) {
            announceStatus(pendingCrownAnnouncement);
        }
    };
    private final Runnable overlayAutoHideRunnable = () -> {
        if (!isFinishing() && !isDestroyed() && !isAccessibilityActive()) {
            hideControlOverlay();
        }
    };
    private final Runnable delayedUsbCheck = () -> {
        if (!isFinishing() && !isDestroyed() && activeMode != Mode.USB && isUsbPlugged()) {
            enterMode(Mode.USB);
        }
    };

    private final ServiceConnection serviceConn = new ServiceConnection() {
        @Override
        public void onServiceConnected(ComponentName name, IBinder binder) {
            bridgeService = ((AudioBridgeService.LocalBinder) binder).getService();
            serviceBound = true;
            bridgeService.setCallback(MainActivity.this);

            if (activeMode != Mode.NONE) {
                bridgeService.startMode(activeMode);
            } else if (isUsbPlugged()) {
                enterMode(Mode.USB);
            }
        }

        @Override
        public void onServiceDisconnected(ComponentName name) {
            serviceBound = false;
            bridgeService = null;
        }
    };

    private final BroadcastReceiver powerReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            String action = intent.getAction();
            if (Intent.ACTION_POWER_CONNECTED.equals(action)) {
                uiHandler.removeCallbacks(delayedUsbCheck);
                if (activeMode != Mode.USB) {
                    if (isUsbPlugged()) {
                        enterMode(Mode.USB);
                    } else {
                        // On Wear OS, BATTERY_PLUGGED_USB often updates a few hundred ms after POWER_CONNECTED
                        uiHandler.postDelayed(delayedUsbCheck, 600);
                        uiHandler.postDelayed(delayedUsbCheck, 1500);
                    }
                }
            } else if (Intent.ACTION_POWER_DISCONNECTED.equals(action)) {
                uiHandler.removeCallbacks(delayedUsbCheck);
                lastUsbDataConnected = false;
                if (activeMode == Mode.USB && bridgeService != null) {
                    // Drop any half-open TCP socket immediately so replugging USB connects cleanly
                    bridgeService.resetUsbClient();
                }
            } else if (ACTION_USB_STATE.equals(action)) {
                boolean usbConnected = intent.getBooleanExtra("connected", false);
                boolean usbConfigured = intent.getBooleanExtra("configured", usbConnected);
                boolean dataActive = usbConnected && usbConfigured;
                boolean risingEdge = dataActive && !lastUsbDataConnected;
                boolean fallingEdge = !dataActive && lastUsbDataConnected;
                lastUsbDataConnected = dataActive;
                if (risingEdge && activeMode != Mode.USB) {
                    uiHandler.removeCallbacks(delayedUsbCheck);
                    enterMode(Mode.USB);
                } else if (fallingEdge && activeMode == Mode.USB && bridgeService != null) {
                    bridgeService.resetUsbClient();
                }
            }
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        // Set KEEP_SCREEN_ON once at creation — never mutate WindowManager.LayoutParams at runtime
        // to avoid Android 9 Wear OS SurfaceFlinger BufferQueue buffer leaks.
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        vibrator = (Vibrator) getSystemService(Context.VIBRATOR_SERVICE);
        accessibilityManager = (AccessibilityManager) getSystemService(Context.ACCESSIBILITY_SERVICE);
        if (accessibilityManager != null) {
            accessibilityManager.addAccessibilityStateChangeListener(a11yStateListener);
            accessibilityManager.addTouchExplorationStateChangeListener(touchExploreListener);
        }

        root = new FrameLayout(this);
        root.setBackgroundColor(android.graphics.Color.BLACK);

        modePickerView = new ModePickerView(this);
        modePickerView.setOnModeSelectedListener(this::enterMode);

        nomiFaceView = createNomiFaceView();
        controlOverlay = buildControlOverlay();

        root.addView(modePickerView);
        root.addView(nomiFaceView);
        root.addView(controlOverlay);
        setContentView(root);

        showModePickerUi();

        // Start & bind foreground service
        Intent svcIntent = new Intent(this, AudioBridgeService.class);
        startService(svcIntent);
        bindService(svcIntent, serviceConn, Context.BIND_AUTO_CREATE);

        IntentFilter pf = new IntentFilter();
        pf.addAction(Intent.ACTION_POWER_CONNECTED);
        pf.addAction(Intent.ACTION_POWER_DISCONNECTED);
        pf.addAction(ACTION_USB_STATE);
        Intent stickyUsb = registerReceiver(null, new IntentFilter(ACTION_USB_STATE));
        if (stickyUsb != null) {
            boolean c = stickyUsb.getBooleanExtra("connected", false);
            lastUsbDataConnected = c && stickyUsb.getBooleanExtra("configured", c);
        }
        registerReceiver(powerReceiver, pf);

        // Request mic permission upfront if needed
        if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            if (isUsbPlugged()) {
                pendingModeAfterPermission = Mode.USB;
            }
            requestPermissions(new String[]{Manifest.permission.RECORD_AUDIO}, REQ_RECORD_AUDIO);
        }
    }

    private NomiFaceView createNomiFaceView() {
        NomiFaceView view = new NomiFaceView(this);
        view.setId(R.id.nomi_face_view);
        view.setNextFocusDownId(R.id.btn_toggle_mute);
        view.setAccessibilityActive(isAccessibilityActive());
        view.setGestureListener(new NomiFaceView.GestureListener() {
            @Override
            public void onSingleTap() {
                runOnUiThread(() -> {
                    if (activeMode == Mode.NONE) return;
                    if (!isAccessibilityActive()) {
                        toggleControlOverlayForTouch();
                    }
                });
            }

            @Override
            public void onDoubleTapMute() {
                runOnUiThread(() -> toggleMuteWithHaptic());
            }

            @Override
            public void onLongPressBackToModes() {
                runOnUiThread(() -> {
                    vibrateOneShot(42, 180);
                    returnToModePicker();
                });
            }

            @Override
            public void onIdleSleepChanged(boolean sleeping) {
                // Dimming is handled purely via AMOLED pixel luminance inside NomiFaceView
            }

            @Override
            public void onSurfaceWedged() {
                runOnUiThread(() -> hotSwapNomiSurface());
            }
        });
        return view;
    }

    private LinearLayout buildControlOverlay() {
        LinearLayout bar = new LinearLayout(this);
        bar.setId(R.id.control_overlay);
        bar.setOrientation(LinearLayout.HORIZONTAL);
        bar.setGravity(Gravity.CENTER);
        bar.setBackgroundColor(COLOR_OVERLAY_BG);
        int padH = dpToPx(10);
        int padTop = dpToPx(8);
        int padBottom = dpToPx(10);
        bar.setPadding(padH, padTop, padH, padBottom);

        FrameLayout.LayoutParams barLp = new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
        bar.setLayoutParams(barLp);

        int minTouchPx = dpToPx(48);
        int gapPx = dpToPx(8);

        muteOverlayButton = createOverlayButton(R.id.btn_toggle_mute, "静音", minTouchPx);
        muteOverlayButton.setNextFocusUpId(R.id.nomi_face_view);
        muteOverlayButton.setNextFocusRightId(R.id.btn_return_modes);
        muteOverlayButton.setOnClickListener(v -> {
            toggleMuteWithHaptic();
            if (!isAccessibilityActive() && controlOverlay != null
                    && controlOverlay.getVisibility() == View.VISIBLE) {
                scheduleOverlayAutoHide();
            }
        });

        backOverlayButton = createOverlayButton(R.id.btn_return_modes, "返回模式", minTouchPx);
        backOverlayButton.setContentDescription("返回模式选择");
        backOverlayButton.setNextFocusUpId(R.id.nomi_face_view);
        backOverlayButton.setNextFocusLeftId(R.id.btn_toggle_mute);
        backOverlayButton.setOnClickListener(v -> {
            vibrateOneShot(42, 180);
            returnToModePicker();
        });

        LinearLayout.LayoutParams muteLp = new LinearLayout.LayoutParams(0, minTouchPx, 1f);
        bar.addView(muteOverlayButton, muteLp);

        LinearLayout.LayoutParams backLp = new LinearLayout.LayoutParams(0, minTouchPx, 1f);
        backLp.leftMargin = gapPx;
        bar.addView(backOverlayButton, backLp);

        bar.setVisibility(View.GONE);
        updateOverlayMuteButton();
        return bar;
    }

    private Button createOverlayButton(int id, String label, int minTouchPx) {
        Button btn = new Button(this);
        btn.setId(id);
        btn.setText(label);
        btn.setAllCaps(false);
        btn.setSingleLine(true);
        btn.setTextColor(COLOR_FG);
        btn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f);
        btn.setTypeface(Typeface.DEFAULT_BOLD);
        btn.setGravity(Gravity.CENTER);
        btn.setMinimumHeight(minTouchPx);
        btn.setMinimumWidth(minTouchPx);
        btn.setPadding(dpToPx(8), 0, dpToPx(8), 0);
        btn.setFocusable(true);
        btn.setBackground(buildMonochromeButtonBackground(false));
        return btn;
    }

    private StateListDrawable buildMonochromeButtonBackground(boolean inverted) {
        int radius = dpToPx(14);
        int normalFill = inverted ? COLOR_FG : COLOR_BTN_BG;
        int pressedFill = inverted ? Color.rgb(196, 210, 224) : COLOR_BTN_BG_PRESSED;
        int normalStroke = inverted ? COLOR_FG : COLOR_BTN_STROKE;

        GradientDrawable focused = new GradientDrawable();
        focused.setCornerRadius(radius);
        focused.setColor(normalFill);
        focused.setStroke(dpToPx(3), COLOR_FG);

        GradientDrawable pressed = new GradientDrawable();
        pressed.setCornerRadius(radius);
        pressed.setColor(pressedFill);
        pressed.setStroke(dpToPx(2), COLOR_FG);

        GradientDrawable normal = new GradientDrawable();
        normal.setCornerRadius(radius);
        normal.setColor(normalFill);
        normal.setStroke(dpToPx(1), normalStroke);

        StateListDrawable states = new StateListDrawable();
        states.addState(new int[]{android.R.attr.state_pressed}, pressed);
        states.addState(new int[]{android.R.attr.state_focused}, focused);
        states.addState(new int[]{}, normal);
        return states;
    }

    private void updateOverlayMuteButton() {
        if (muteOverlayButton == null) return;
        muteOverlayButton.setText(currentMuted ? "取消静音" : "静音");
        muteOverlayButton.setContentDescription(currentMuted ? "取消静音，当前已静音" : "静音，当前麦克风开启");
        muteOverlayButton.setTextColor(currentMuted ? Color.BLACK : COLOR_FG);
        muteOverlayButton.setBackground(buildMonochromeButtonBackground(currentMuted));
    }

    private boolean isAccessibilityActive() {
        return accessibilityManager != null
                && (accessibilityManager.isEnabled() || accessibilityManager.isTouchExplorationEnabled());
    }

    private void syncAccessibilityState() {
        boolean active = isAccessibilityActive();
        if (nomiFaceView != null) {
            nomiFaceView.setAccessibilityActive(active);
        }
        if (activeMode == Mode.NONE) {
            hideControlOverlay();
            return;
        }
        if (active) {
            showControlOverlay(false);
        } else if (controlOverlay != null && controlOverlay.getVisibility() == View.VISIBLE) {
            scheduleOverlayAutoHide();
        }
    }

    private void toggleControlOverlayForTouch() {
        if (controlOverlay == null) return;
        if (controlOverlay.getVisibility() == View.VISIBLE) {
            hideControlOverlay();
        } else {
            showControlOverlay(true);
        }
    }

    private void showControlOverlay(boolean autoHide) {
        if (controlOverlay == null || activeMode == Mode.NONE) return;
        uiHandler.removeCallbacks(overlayAutoHideRunnable);
        updateOverlayMuteButton();
        controlOverlay.setVisibility(View.VISIBLE);
        controlOverlay.bringToFront();
        if (autoHide && !isAccessibilityActive()) {
            scheduleOverlayAutoHide();
        }
    }

    private void scheduleOverlayAutoHide() {
        uiHandler.removeCallbacks(overlayAutoHideRunnable);
        uiHandler.postDelayed(overlayAutoHideRunnable, OVERLAY_AUTO_HIDE_MS);
    }

    private void hideControlOverlay() {
        uiHandler.removeCallbacks(overlayAutoHideRunnable);
        if (controlOverlay != null) {
            controlOverlay.setVisibility(View.GONE);
        }
    }

    private void announceStatus(String message) {
        if (message == null || message.isEmpty() || !isAccessibilityActive()) return;
        View target = (nomiFaceView != null && nomiFaceView.getVisibility() == View.VISIBLE) ? nomiFaceView : root;
        if (target != null) {
            target.announceForAccessibility(message);
        }
    }

    private void scheduleCrownAnnouncement(String label) {
        if (label == null || label.isEmpty() || !isAccessibilityActive()) return;
        pendingCrownAnnouncement = label;
        uiHandler.removeCallbacks(crownAnnounceRunnable);
        uiHandler.postDelayed(crownAnnounceRunnable, CROWN_ANNOUNCE_DELAY_MS);
    }

    private int dpToPx(int dp) {
        return Math.round(TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_DIP, dp, getResources().getDisplayMetrics()));
    }

    /**
     * Transparently replaces a wedged SurfaceView with a fresh BufferQueueProducer
     * without interrupting the active audio bridge.
     */
    private void hotSwapNomiSurface() {
        if (activeMode == Mode.NONE || isFinishing() || isDestroyed()) return;
        NomiFaceView oldView = nomiFaceView;
        boolean hadFocus = oldView != null && oldView.isFocused();
        if (oldView != null) {
            oldView.setGestureListener(null);
            oldView.stopAnimation();
            root.removeView(oldView);
        }
        NomiFaceView fresh = createNomiFaceView();
        fresh.setAccessibilityActive(isAccessibilityActive());
        fresh.setMode(activeMode);
        boolean conn = (bridgeService != null) ? bridgeService.isConnected() : currentConnected;
        boolean mut = (bridgeService != null) ? bridgeService.isMuted() : currentMuted;
        currentConnected = conn;
        currentMuted = mut;
        fresh.setConnected(conn);
        fresh.setMuted(mut);
        if (oldView != null) {
            fresh.copyCrownHudStateFrom(oldView);
        }
        nomiFaceView = fresh;

        int overlayIdx = (controlOverlay != null) ? root.indexOfChild(controlOverlay) : -1;
        if (overlayIdx >= 0) {
            root.addView(fresh, overlayIdx);
        } else {
            root.addView(fresh);
        }
        if (controlOverlay != null) {
            controlOverlay.bringToFront();
        }
        fresh.setVisibility(View.VISIBLE);
        fresh.startAnimation();
        if (hadFocus) {
            fresh.requestFocus();
        }
        updateOverlayMuteButton();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (activeMode != Mode.NONE && nomiFaceView != null) {
            nomiFaceView.setVisibility(View.VISIBLE);
            nomiFaceView.wakeUp();
        }
        syncAccessibilityState();
    }

    @Override
    protected void onDestroy() {
        uiHandler.removeCallbacks(delayedUsbCheck);
        uiHandler.removeCallbacks(crownAnnounceRunnable);
        uiHandler.removeCallbacks(overlayAutoHideRunnable);
        if (accessibilityManager != null) {
            accessibilityManager.removeAccessibilityStateChangeListener(a11yStateListener);
            accessibilityManager.removeTouchExplorationStateChangeListener(touchExploreListener);
        }
        try { unregisterReceiver(powerReceiver); } catch (Exception ignored) {}
        if (serviceBound) {
            if (bridgeService != null) {
                bridgeService.setCallback(null);
                bridgeService.stopBridge();
            }
            unbindService(serviceConn);
            serviceBound = false;
        }
        stopService(new Intent(this, AudioBridgeService.class));
        super.onDestroy();
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        if (requestCode == REQ_RECORD_AUDIO && grantResults.length > 0
                && grantResults[0] == PackageManager.PERMISSION_GRANTED) {
            if (pendingModeAfterPermission != Mode.NONE) {
                Mode m = pendingModeAfterPermission;
                pendingModeAfterPermission = Mode.NONE;
                enterMode(m);
            }
        }
    }

    private void enterMode(Mode mode) {
        if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            pendingModeAfterPermission = mode;
            requestPermissions(new String[]{Manifest.permission.RECORD_AUDIO}, REQ_RECORD_AUDIO);
            return;
        }
        activeMode = mode;
        currentConnected = false;
        currentMuted = false;
        pendingCrownAnnouncement = "";
        uiHandler.removeCallbacks(crownAnnounceRunnable);
        vibrateOneShot(22, 150);

        modePickerView.setVisibility(View.GONE);
        nomiFaceView.setAccessibilityActive(isAccessibilityActive());
        nomiFaceView.setMode(mode);
        nomiFaceView.setConnected(false);
        nomiFaceView.setMuted(false);
        nomiFaceView.setVisibility(View.VISIBLE);
        nomiFaceView.startAnimation();
        updateOverlayMuteButton();
        if (isAccessibilityActive()) {
            showControlOverlay(false);
            announceStatus(mode.label + "，等待连接");
        } else {
            hideControlOverlay();
        }

        if (bridgeService != null) {
            bridgeService.startMode(mode);
        }
    }

    private void returnToModePicker() {
        activeMode = Mode.NONE;
        currentConnected = false;
        currentMuted = false;
        pendingCrownAnnouncement = "";
        uiHandler.removeCallbacks(crownAnnounceRunnable);
        if (bridgeService != null) {
            bridgeService.stopBridge();
        }
        showModePickerUi();
        announceStatus("已返回模式选择");
    }

    private void showModePickerUi() {
        hideControlOverlay();
        nomiFaceView.stopAnimation();
        nomiFaceView.setVisibility(View.GONE);
        modePickerView.setVisibility(View.VISIBLE);
    }

    private void toggleMuteWithHaptic() {
        if (bridgeService == null || activeMode == Mode.NONE) return;
        boolean nowMuted = bridgeService.toggleMute();
        applyMuteState(nowMuted, true);
        if (nowMuted) {
            vibratePattern(new long[]{0, 24, 55, 24}, new int[]{0, 200, 0, 200});
        } else {
            vibrateOneShot(28, 210);
        }
    }

    private void applyMuteState(boolean muted, boolean announce) {
        boolean changed = (currentMuted != muted);
        currentMuted = muted;
        if (nomiFaceView != null) {
            nomiFaceView.setMuted(muted);
        }
        updateOverlayMuteButton();
        if (changed && announce && activeMode != Mode.NONE) {
            announceStatus(muted ? "已静音" : "麦克风已开启");
        }
    }

    // ==================== ROTARY CROWN & SIDE BUTTON ====================

    @Override
    public boolean onGenericMotionEvent(MotionEvent event) {
        if (event.getAction() == MotionEvent.ACTION_SCROLL
                && event.isFromSource(InputDevice.SOURCE_ROTARY_ENCODER)) {
            float delta = -event.getAxisValue(MotionEvent.AXIS_SCROLL);
            crownAccum += delta;
            if (Math.abs(crownAccum) >= 0.45f) {
                int step = crownAccum > 0 ? 1 : -1;
                crownAccum = 0f;
                onCrownTick(step);
            }
            return true;
        }
        return super.onGenericMotionEvent(event);
    }

    private void onCrownTick(int step) {
        vibrateOneShot(10, 85); // Crisp mechanical ratchet tick
        if (activeMode == Mode.NONE) {
            modePickerView.moveFocus(step);
            return;
        }
        if (bridgeService == null) return;

        if (activeMode == Mode.WIFI) {
            float vol = bridgeService.adjustSpeakerVolume(step);
            String label = "音量 " + Math.round(vol * 100) + "%";
            nomiFaceView.showCrownHud(label, vol);
            scheduleCrownAnnouncement(label);
        } else {
            float gain = bridgeService.adjustMicGain(step * 3.0f);
            float norm = (gain - 6.0f) / (50.0f - 6.0f);
            String label = "增益 " + Math.round(gain) + "x";
            nomiFaceView.showCrownHud(label, norm);
            scheduleCrownAnnouncement(label);
        }
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        if (keyCode == KeyEvent.KEYCODE_STEM_1 || keyCode == KeyEvent.KEYCODE_STEM_2
                || keyCode == KeyEvent.KEYCODE_STEM_3) {
            if (activeMode == Mode.NONE) {
                enterMode(modePickerView.getFocusedMode());
            } else {
                toggleMuteWithHaptic();
            }
            return true;
        }
        if (keyCode == KeyEvent.KEYCODE_DPAD_CENTER || keyCode == KeyEvent.KEYCODE_ENTER
                || keyCode == KeyEvent.KEYCODE_NUMPAD_ENTER || keyCode == KeyEvent.KEYCODE_SPACE) {
            View focused = getCurrentFocus();
            if (controlOverlay != null && controlOverlay.getVisibility() == View.VISIBLE
                    && (focused == muteOverlayButton || focused == backOverlayButton)) {
                return super.onKeyDown(keyCode, event);
            }
            if (activeMode == Mode.NONE) {
                enterMode(modePickerView.getFocusedMode());
            } else {
                toggleMuteWithHaptic();
            }
            return true;
        }
        if ((keyCode == KeyEvent.KEYCODE_BACK || keyCode == KeyEvent.KEYCODE_ESCAPE)
                && activeMode != Mode.NONE) {
            returnToModePicker();
            return true;
        }
        return super.onKeyDown(keyCode, event);
    }

    // ==================== SERVICE CALLBACKS ====================

    @Override
    public void onConnectionChanged(boolean connected, String peerInfo) {
        runOnUiThread(() -> {
            if (activeMode == Mode.NONE) return;
            boolean changed = (currentConnected != connected);
            currentConnected = connected;
            if (nomiFaceView != null) {
                nomiFaceView.setConnected(connected);
            }
            if (changed) {
                announceStatus(activeMode.label + (connected ? "，已连接" : "，已断开，等待连接"));
            }
        });
    }

    @Override
    public void onAudioLevel(float level) {
        nomiFaceView.updateAudioLevel(level);
    }

    @Override
    public void onMuteChanged(boolean muted) {
        runOnUiThread(() -> applyMuteState(muted, true));
    }

    // ==================== HARDWARE HELPERS ====================

    private boolean isUsbPlugged() {
        Intent bi = registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        if (bi == null) return false;
        int plugged = bi.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0);
        return (plugged & BatteryManager.BATTERY_PLUGGED_USB) != 0;
    }

    private void setScreenBrightness(float value) {
        WindowManager.LayoutParams lp = getWindow().getAttributes();
        if (Math.abs(lp.screenBrightness - value) > 0.01f) {
            lp.screenBrightness = value;
            getWindow().setAttributes(lp);
        }
    }

    private void vibrateOneShot(long ms, int amp) {
        if (vibrator == null || !vibrator.hasVibrator()) return;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            vibrator.vibrate(VibrationEffect.createOneShot(ms, amp));
        } else {
            vibrator.vibrate(ms);
        }
    }

    private void vibratePattern(long[] timings, int[] amps) {
        if (vibrator == null || !vibrator.hasVibrator()) return;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            vibrator.vibrate(VibrationEffect.createWaveform(timings, amps, -1));
        } else {
            vibrator.vibrate(timings, -1);
        }
    }
}
