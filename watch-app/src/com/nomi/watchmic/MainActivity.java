package com.nomi.watchmic;

import android.Manifest;
import android.app.Activity;
import android.content.BroadcastReceiver;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.ServiceConnection;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.BatteryManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.provider.Settings;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;

public class MainActivity extends Activity implements AudioBridgeService.BridgeCallback {

    private static final int REQ_RECORD_AUDIO = 101;
    private static final String ACTION_USB_STATE = "android.hardware.usb.action.USB_STATE";
    private static final String PREFS_NAME = "nomi_watchmic_prefs";
    private static final String KEY_MIC_PERM_REQUESTED = "mic_perm_requested";

    private FrameLayout root;
    private ModePickerView modePickerView;
    private NomiFaceView nomiFaceView;
    private PermissionPromptView permissionPromptView;

    private AudioBridgeService bridgeService;
    private boolean serviceBound = false;
    private Mode activeMode = Mode.NONE;
    private Mode pendingModeAfterPermission = Mode.NONE;
    private AudioBridgeService.BridgeState lastBridgeState = AudioBridgeService.BridgeState.CONNECTING;
    private AudioBridgeService.ErrorCategory lastErrorCategory = AudioBridgeService.ErrorCategory.NONE;
    private String lastStatusMessage = "";

    private Vibrator vibrator;
    private float crownAccum = 0f;
    private final Handler uiHandler = new Handler(Looper.getMainLooper());
    private boolean lastUsbDataConnected = false;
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

        root = new FrameLayout(this);
        root.setBackgroundColor(android.graphics.Color.BLACK);

        modePickerView = new ModePickerView(this);
        modePickerView.setOnModeSelectedListener(this::enterMode);

        nomiFaceView = createNomiFaceView();

        permissionPromptView = new PermissionPromptView(this);
        permissionPromptView.setVisibility(View.GONE);
        permissionPromptView.setActionListener(new PermissionPromptView.ActionListener() {
            @Override
            public void onRetryPermission() {
                permissionPromptView.setVisibility(View.GONE);
                requestMicPermission();
            }

            @Override
            public void onOpenSettings() {
                openAppSettings();
            }

            @Override
            public void onDismiss() {
                pendingModeAfterPermission = Mode.NONE;
                permissionPromptView.setVisibility(View.GONE);
            }
        });

        root.addView(modePickerView);
        root.addView(nomiFaceView);
        root.addView(permissionPromptView);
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

        // Request mic permission upfront on first launch; if previously denied, show rationale/settings only when needed
        if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            if (isUsbPlugged()) {
                pendingModeAfterPermission = Mode.USB;
            }
            if (!hasRequestedMicPermission()) {
                requestMicPermission();
            } else if (pendingModeAfterPermission != Mode.NONE) {
                showPermissionRecoveryFor(pendingModeAfterPermission);
            }
        }
    }

    private NomiFaceView createNomiFaceView() {
        NomiFaceView view = new NomiFaceView(this);
        view.setGestureListener(new NomiFaceView.GestureListener() {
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
            public void onManualRetry() {
                runOnUiThread(() -> retryActiveModeWithHaptic());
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

    /**
     * Transparently replaces a wedged SurfaceView with a fresh BufferQueueProducer
     * without interrupting the active audio bridge.
     */
    private void hotSwapNomiSurface() {
        if (activeMode == Mode.NONE || isFinishing() || isDestroyed()) return;
        NomiFaceView oldView = nomiFaceView;
        if (oldView != null) {
            oldView.setGestureListener(null);
            oldView.stopAnimation();
            root.removeView(oldView);
        }
        NomiFaceView fresh = createNomiFaceView();
        fresh.setMode(activeMode);
        if (bridgeService != null) {
            lastBridgeState = bridgeService.getBridgeState();
            lastErrorCategory = bridgeService.getErrorCategory();
            lastStatusMessage = bridgeService.getStatusMessage();
            fresh.setBridgeState(lastBridgeState, lastErrorCategory, lastStatusMessage);
            fresh.setMuted(bridgeService.isMuted());
        } else {
            fresh.setBridgeState(lastBridgeState, lastErrorCategory, lastStatusMessage);
        }
        nomiFaceView = fresh;
        int insertIndex = root.indexOfChild(permissionPromptView);
        if (insertIndex >= 0) {
            root.addView(fresh, insertIndex);
        } else {
            root.addView(fresh);
        }
        fresh.setVisibility(View.VISIBLE);
        fresh.startAnimation();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (bridgeService != null && activeMode != Mode.NONE
                && bridgeService.getCurrentMode() == Mode.NONE) {
            activeMode = Mode.NONE;
            showModePickerUi();
        } else if (activeMode != Mode.NONE && nomiFaceView != null) {
            nomiFaceView.setVisibility(View.VISIBLE);
            nomiFaceView.wakeUp();
        }

        if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED) {
            if (permissionPromptView != null && permissionPromptView.getVisibility() == View.VISIBLE) {
                permissionPromptView.setVisibility(View.GONE);
            }
            if (pendingModeAfterPermission != Mode.NONE && activeMode == Mode.NONE) {
                Mode m = pendingModeAfterPermission;
                pendingModeAfterPermission = Mode.NONE;
                enterMode(m);
            }
        }
    }

    @Override
    protected void onDestroy() {
        uiHandler.removeCallbacks(delayedUsbCheck);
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
        if (requestCode != REQ_RECORD_AUDIO) return;
        if (grantResults.length > 0 && grantResults[0] == PackageManager.PERMISSION_GRANTED) {
            if (permissionPromptView != null) {
                permissionPromptView.setVisibility(View.GONE);
            }
            if (pendingModeAfterPermission != Mode.NONE) {
                Mode m = pendingModeAfterPermission;
                pendingModeAfterPermission = Mode.NONE;
                enterMode(m);
            }
        } else {
            showPermissionRecoveryFor(pendingModeAfterPermission);
        }
    }

    private void enterMode(Mode mode) {
        if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            pendingModeAfterPermission = mode;
            if (shouldShowRequestPermissionRationale(Manifest.permission.RECORD_AUDIO)) {
                permissionPromptView.showRationale(mode);
            } else if (hasRequestedMicPermission()) {
                permissionPromptView.showSettingsRecovery(mode);
            } else {
                requestMicPermission();
            }
            return;
        }
        if (permissionPromptView != null) {
            permissionPromptView.setVisibility(View.GONE);
        }
        activeMode = mode;
        vibrateOneShot(22, 150);

        lastBridgeState = AudioBridgeService.BridgeState.CONNECTING;
        lastErrorCategory = AudioBridgeService.ErrorCategory.NONE;
        lastStatusMessage = mode.label + " · 等待连接";

        modePickerView.setVisibility(View.GONE);
        nomiFaceView.setMode(mode);
        nomiFaceView.setBridgeState(lastBridgeState, lastErrorCategory, lastStatusMessage);
        nomiFaceView.setMuted(false);
        nomiFaceView.setVisibility(View.VISIBLE);
        nomiFaceView.startAnimation();

        if (bridgeService != null) {
            bridgeService.startMode(mode);
        }
    }

    private void showPermissionRecoveryFor(Mode mode) {
        if (permissionPromptView == null) return;
        if (shouldShowRequestPermissionRationale(Manifest.permission.RECORD_AUDIO)) {
            permissionPromptView.showRationale(mode);
        } else {
            permissionPromptView.showSettingsRecovery(mode);
        }
    }

    private boolean hasRequestedMicPermission() {
        SharedPreferences sp = getSharedPreferences(PREFS_NAME, MODE_PRIVATE);
        return sp.getBoolean(KEY_MIC_PERM_REQUESTED, false);
    }

    private void requestMicPermission() {
        SharedPreferences sp = getSharedPreferences(PREFS_NAME, MODE_PRIVATE);
        sp.edit().putBoolean(KEY_MIC_PERM_REQUESTED, true).apply();
        requestPermissions(new String[]{Manifest.permission.RECORD_AUDIO}, REQ_RECORD_AUDIO);
    }

    private void openAppSettings() {
        Intent intent = new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS);
        intent.setData(Uri.fromParts("package", getPackageName(), null));
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        try {
            startActivity(intent);
        } catch (Exception ignored) {
            Intent fallback = new Intent(Settings.ACTION_APPLICATION_SETTINGS);
            fallback.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            try { startActivity(fallback); } catch (Exception ignored2) {}
        }
    }

    private void retryActiveModeWithHaptic() {
        if (activeMode == Mode.NONE) return;
        vibrateOneShot(22, 160);
        lastBridgeState = AudioBridgeService.BridgeState.CONNECTING;
        lastErrorCategory = AudioBridgeService.ErrorCategory.NONE;
        lastStatusMessage = activeMode.label + " · 重试中";
        if (nomiFaceView != null) {
            nomiFaceView.setBridgeState(lastBridgeState, lastErrorCategory, lastStatusMessage);
        }
        if (bridgeService != null) {
            bridgeService.retryCurrentMode();
        }
    }

    private void returnToModePicker() {
        activeMode = Mode.NONE;
        if (bridgeService != null) {
            bridgeService.stopBridge();
        }
        showModePickerUi();
    }

    private void showModePickerUi() {
        nomiFaceView.stopAnimation();
        nomiFaceView.setVisibility(View.GONE);
        modePickerView.setVisibility(View.VISIBLE);
    }

    private void toggleMuteWithHaptic() {
        if (bridgeService == null || activeMode == Mode.NONE) return;
        boolean nowMuted = bridgeService.toggleMute();
        nomiFaceView.setMuted(nowMuted);
        if (nowMuted) {
            vibratePattern(new long[]{0, 24, 55, 24}, new int[]{0, 200, 0, 200});
        } else {
            vibrateOneShot(28, 210);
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
            nomiFaceView.showCrownHud("音量 " + Math.round(vol * 100) + "%", vol);
        } else {
            float gain = bridgeService.adjustMicGain(step * 3.0f);
            float norm = (gain - 6.0f) / (50.0f - 6.0f);
            nomiFaceView.showCrownHud("增益 " + Math.round(gain) + "x", norm);
        }
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        if (permissionPromptView != null && permissionPromptView.getVisibility() == View.VISIBLE) {
            if (keyCode == KeyEvent.KEYCODE_STEM_1 || keyCode == KeyEvent.KEYCODE_STEM_2
                    || keyCode == KeyEvent.KEYCODE_STEM_3) {
                permissionPromptView.triggerPrimaryAction();
                return true;
            }
            if (keyCode == KeyEvent.KEYCODE_BACK) {
                pendingModeAfterPermission = Mode.NONE;
                permissionPromptView.setVisibility(View.GONE);
                return true;
            }
            return super.onKeyDown(keyCode, event);
        }

        if (keyCode == KeyEvent.KEYCODE_STEM_1 || keyCode == KeyEvent.KEYCODE_STEM_2
                || keyCode == KeyEvent.KEYCODE_STEM_3) {
            if (activeMode == Mode.NONE) {
                enterMode(modePickerView.getFocusedMode());
            } else if (lastBridgeState == AudioBridgeService.BridgeState.ERROR
                    || (bridgeService != null
                        && bridgeService.getBridgeState() == AudioBridgeService.BridgeState.ERROR)) {
                retryActiveModeWithHaptic();
            } else {
                toggleMuteWithHaptic();
            }
            return true;
        }
        if (keyCode == KeyEvent.KEYCODE_BACK && activeMode != Mode.NONE) {
            returnToModePicker();
            return true;
        }
        return super.onKeyDown(keyCode, event);
    }

    // ==================== SERVICE CALLBACKS ====================

    @Override
    public void onStateChanged(
            AudioBridgeService.BridgeState state,
            AudioBridgeService.ErrorCategory errorCategory,
            String statusMessage) {
        runOnUiThread(() -> {
            lastBridgeState = state;
            lastErrorCategory = errorCategory;
            lastStatusMessage = (statusMessage != null) ? statusMessage : "";
            if (nomiFaceView != null) {
                nomiFaceView.setBridgeState(state, errorCategory, lastStatusMessage);
            }
        });
    }

    @Override
    public void onAudioLevel(float level) {
        if (nomiFaceView != null) {
            nomiFaceView.updateAudioLevel(level);
        }
    }

    @Override
    public void onMuteChanged(boolean muted) {
        runOnUiThread(() -> {
            if (nomiFaceView != null) {
                nomiFaceView.setMuted(muted);
            }
        });
    }

    @Override
    public void onSessionStopped() {
        runOnUiThread(() -> {
            if (activeMode != Mode.NONE) {
                activeMode = Mode.NONE;
                lastBridgeState = AudioBridgeService.BridgeState.CONNECTING;
                lastErrorCategory = AudioBridgeService.ErrorCategory.NONE;
                lastStatusMessage = "";
                showModePickerUi();
            }
        });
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
