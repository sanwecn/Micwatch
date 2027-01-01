package com.nomi.watchmic;

import android.Manifest;
import android.app.Activity;
import android.bluetooth.BluetoothAdapter;
import android.content.ActivityNotFoundException;
import android.content.BroadcastReceiver;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.ServiceConnection;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.net.Uri;
import android.os.BatteryManager;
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

import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public class MainActivity extends Activity implements AudioBridgeService.BridgeCallback {

    private static final int REQ_RECORD_AUDIO = 101;
    private static final int REQ_ENABLE_BLUETOOTH = 102;
    private static final String ACTION_USB_STATE = "android.hardware.usb.action.USB_STATE";
    private static final String PREF_SKIN = "skin_id";
    private static final String PREF_LAST_MODE = "last_mode";
    private static final String PREF_MIC_GAIN = "mic_gain";
    private static final String PREF_KEEP_SCREEN_ON = "keep_screen_on";
    private static final String PREF_MIC_PERM_REQUESTED = "mic_perm_requested";
    private static final String PREF_GESTURE_HINT_SHOWN = "gesture_hint_shown";
    private static final String STATE_PICKER_FOCUS_INDEX = "picker_focus_index";
    private static final String STATE_SUPPRESS_AUTO_USB = "suppress_auto_usb";
    private static final String STATE_ACTIVE_MODE = "active_mode";

    private FrameLayout root;
    private ModePickerView modePickerView;
    private NomiFaceView nomiFaceView;
    private WifiPairingView wifiPairingView;
    private CalibrationOverlayView calibrationOverlayView;
    private RecoveryOverlayView recoveryOverlayView;

    private AudioBridgeService bridgeService;
    private boolean serviceBound = false;
    private Skin activeSkin = Skin.NOMI;
    private Mode activeMode = Mode.NONE;
    private boolean resumed;
    private boolean restoredModeOnly;
    private Mode pendingModeAfterPermission = Mode.NONE;
    private final WatchPolicy.WifiRepairFlow wifiPairingFlow = new WatchPolicy.WifiRepairFlow();
    private Mode pendingWifiModeAfterPskReady = Mode.NONE;
    private boolean wifiPairingStateInitialized = false;
    private boolean keepScreenOnPref = false;
    private boolean sensorsPausedPref = false;
    private boolean appliedKeepScreenOn = false;
    private boolean gestureHintShown = false;
    private boolean recreatingForWindowFlag = false;
    private boolean suppressAutoUsb = false;

    private Vibrator vibrator;
    private boolean hasVibrator = false;
    private float crownAccum = 0f;
    private final Handler uiHandler = new Handler(Looper.getMainLooper());
    private final MicGainDebouncer micGainDebouncer = new MicGainDebouncer(
            new MicGainDebouncer.Scheduler() {
                @Override
                public void cancel(Runnable task) {
                    uiHandler.removeCallbacks(task);
                }

                @Override
                public void postDelayed(Runnable task, long delayMs) {
                    uiHandler.postDelayed(task, delayMs);
                }
            },
            this::persistMicGainPreference);
    private final ExecutorService pairingExecutor = Executors.newSingleThreadExecutor(r -> {
        Thread t = new Thread(r, "WifiPairDerive");
        t.setDaemon(true);
        return t;
    });
    private final WifiPairingCoordinator pairingCoordinator = new WifiPairingCoordinator(
            pairingExecutor,
            this::runOnUiThread,
            new WifiPairingVerifier.Scheduler() {
                @Override
                public void cancel(Runnable task) {
                    uiHandler.removeCallbacks(task);
                }

                @Override
                public void postDelayed(Runnable task, long delayMs) {
                    uiHandler.postDelayed(task, delayMs);
                }
            },
            new WifiPairingCoordinator.Host() {
                @Override
                public boolean isUiAlive() {
                    return !isFinishing() && !isDestroyed();
                }

                @Override
                public boolean isPairingViewVisible() {
                    return isWifiPairingVisible();
                }

                @Override
                public AudioBridgeService getBridgeService() {
                    return bridgeService;
                }

                @Override
                public void onShowBusy() {
                    if (wifiPairingView != null) {
                        wifiPairingView.setBusy(true);
                    }
                    vibrateOneShot(18, 135);
                }

                @Override
                public void onShowVerifying() {
                    if (wifiPairingView != null) {
                        wifiPairingView.setVerifying();
                    }
                }

                @Override
                public void onShowError(String errorMessage, boolean vibrate) {
                    if (vibrate) {
                        vibratePattern(new long[]{0, 26, 45, 26}, new int[]{0, 180, 0, 180});
                    }
                    if (wifiPairingView != null && isWifiPairingVisible()) {
                        wifiPairingView.showValidationError(errorMessage);
                    }
                }

                @Override
                public void onPairingConfirmed(Mode confirmedMode) {
                    completeVerifiedWifiPairing(confirmedMode);
                }
            });
    private boolean lastUsbDataConnected = false;

    private final Runnable delayedUsbCheck = () -> {
        boolean usbPlugged = isUsbPlugged();
        if (modePickerView != null) {
            modePickerView.setUsbDocked(usbPlugged);
        }
        if (!isFinishing() && !isDestroyed()
                && WatchPolicy.shouldAutoEnterUsb(activeMode, isRecoveryOverlayVisible(), suppressAutoUsb)
                && usbPlugged) {
            enterMode(Mode.USB);
        }
        reconcileKeepScreenOnFlag(usbPlugged);
    };

    private final ServiceConnection serviceConn = new ServiceConnection() {
        @Override
        public void onServiceConnected(ComponentName name, IBinder binder) {
            bridgeService = ((AudioBridgeService.LocalBinder) binder).getService();
            serviceBound = true;
            bridgeService.setCallback(MainActivity.this, resumed);

            SharedPreferences prefs = getSharedPreferences(WatchStrings.PREFS_NAME, MODE_PRIVATE);
            float savedGain = WatchPolicy.parseSavedMicGain(
                    prefs.getFloat(PREF_MIC_GAIN, AudioBridgeService.DEFAULT_MIC_GAIN));
            bridgeService.setMicGain(savedGain);
            bridgeService.setWatchSensorsPaused(sensorsPausedPref);
            boolean pskReady = bridgeService.isWifiPskReady();
            boolean wifiPaired = bridgeService.isWifiPaired();
            wifiPairingStateInitialized = pskReady;
            if (modePickerView != null) {
                modePickerView.setWifiPaired(wifiPaired, bridgeService.getWifiKeyIdHex());
            }
            if (resumeDeferredWifiMode(pskReady, wifiPaired, true)) {
                return;
            }

            BridgeError existingError = bridgeService.getActiveError();
            if (existingError != null) {
                if (activeMode == Mode.NONE) {
                    Mode svcMode = bridgeService.getCurrentMode();
                    if (svcMode == Mode.NONE) {
                        svcMode = bridgeService.getLastFailedMode();
                    }
                    if (svcMode != null && svcMode != Mode.NONE) {
                        activeMode = svcMode;
                    }
                }
                showRecoveryOverlay(existingError, bridgeService.isActiveErrorRecoverable());
            } else {
                Mode svcMode = bridgeService.getCurrentMode();
                // A saved face can outlive its service. Only a fresh request may start capture.
                if (restoredModeOnly && svcMode == Mode.NONE) {
                    activeMode = Mode.NONE;
                    showModePickerUi();
                }
                restoredModeOnly = false;
                WatchPolicy.ServiceAttachAction attachAction =
                        WatchPolicy.resolveServiceAttachAction(svcMode, activeMode);
                if (attachAction == WatchPolicy.ServiceAttachAction.REATTACH_RUNNING) {
                    activeMode = WatchPolicy.resolveModeOnServiceConnected(svcMode, activeMode);
                    if (modePickerView != null) {
                        modePickerView.setFocusedMode(activeMode);
                    }
                    reattachNomiFaceFromService(activeMode);
                } else if (attachAction == WatchPolicy.ServiceAttachAction.START_REQUESTED) {
                    activeMode = WatchPolicy.resolveModeOnServiceConnected(svcMode, activeMode);
                    if (modePickerView != null) {
                        modePickerView.setFocusedMode(activeMode);
                    }
                    enterMode(activeMode);
                } else if (WatchPolicy.shouldAutoEnterUsb(activeMode, isRecoveryOverlayVisible(), suppressAutoUsb)
                        && isUsbPlugged()) {
                    enterMode(Mode.USB);
                }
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
                suppressAutoUsb = false;
                uiHandler.removeCallbacks(delayedUsbCheck);
                boolean usbPlugged = isUsbPlugged();
                if (modePickerView != null) {
                    modePickerView.setUsbDocked(usbPlugged);
                }
                if (usbPlugged) {
                    if (WatchPolicy.shouldAutoEnterUsb(activeMode, isRecoveryOverlayVisible(), suppressAutoUsb)) {
                        enterMode(Mode.USB);
                    }
                    reconcileKeepScreenOnFlag(true);
                } else {
                    // On Wear OS, BATTERY_PLUGGED_USB often updates a few hundred ms after POWER_CONNECTED
                    uiHandler.postDelayed(delayedUsbCheck, 600);
                    uiHandler.postDelayed(delayedUsbCheck, 1500);
                }
            } else if (Intent.ACTION_POWER_DISCONNECTED.equals(action)) {
                uiHandler.removeCallbacks(delayedUsbCheck);
                lastUsbDataConnected = false;
                boolean usbPlugged = isUsbPlugged();
                if (modePickerView != null) {
                    modePickerView.setUsbDocked(false);
                }
                if (activeMode == Mode.USB && bridgeService != null) {
                    // Drop any half-open TCP socket immediately so replugging USB connects cleanly
                    bridgeService.resetUsbClient();
                }
                if (!reconcileKeepScreenOnFlag(usbPlugged) && usbPlugged) {
                    uiHandler.postDelayed(delayedUsbCheck, 600);
                }
            } else if (ACTION_USB_STATE.equals(action)) {
                boolean usbConnected = intent.getBooleanExtra("connected", false);
                boolean usbConfigured = intent.getBooleanExtra("configured", usbConnected);
                boolean dataActive = usbConnected && usbConfigured;
                boolean risingEdge = dataActive && !lastUsbDataConnected;
                boolean fallingEdge = !dataActive && lastUsbDataConnected;
                lastUsbDataConnected = dataActive;
                boolean usbPlugged = isUsbPlugged();
                if (modePickerView != null) {
                    modePickerView.setUsbDocked(usbConnected || usbPlugged);
                }
                if (risingEdge) {
                    suppressAutoUsb = false;
                    if (WatchPolicy.shouldAutoEnterUsb(activeMode, isRecoveryOverlayVisible(), suppressAutoUsb)) {
                        uiHandler.removeCallbacks(delayedUsbCheck);
                        enterMode(Mode.USB);
                    }
                } else if (fallingEdge && activeMode == Mode.USB && bridgeService != null) {
                    bridgeService.resetUsbClient();
                }
                if (!reconcileKeepScreenOnFlag(usbPlugged) && usbConnected != usbPlugged) {
                    uiHandler.removeCallbacks(delayedUsbCheck);
                    uiHandler.postDelayed(delayedUsbCheck, 600);
                }
            }
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        vibrator = getSystemService(Vibrator.class);
        hasVibrator = (vibrator != null && vibrator.hasVibrator());

        SharedPreferences prefs = getSharedPreferences(WatchStrings.PREFS_NAME, MODE_PRIVATE);
        WatchStrings.LangPref savedLangPref = WatchStrings.LangPref.fromId(
                prefs.getString(WatchStrings.PREF_LANGUAGE, WatchStrings.LangPref.AUTO.id));
        WatchStrings.setLanguagePref(savedLangPref);
        activeSkin = Skin.fromId(prefs.getString(PREF_SKIN, Skin.NOMI.id));
        Mode savedMode = WatchPolicy.parseSavedMode(prefs.getString(PREF_LAST_MODE, null), Mode.WIFI);
        keepScreenOnPref = prefs.getBoolean(PREF_KEEP_SCREEN_ON, false);
        sensorsPausedPref = prefs.getBoolean(WatchStrings.PREF_SENSORS_PAUSED, false);
        gestureHintShown = prefs.getBoolean(PREF_GESTURE_HINT_SHOWN, false);

        int restoredFocusIndex = -1;
        if (savedInstanceState != null) {
            if (savedInstanceState.containsKey(STATE_PICKER_FOCUS_INDEX)) {
                restoredFocusIndex = savedInstanceState.getInt(STATE_PICKER_FOCUS_INDEX, -1);
            }
            suppressAutoUsb = savedInstanceState.getBoolean(STATE_SUPPRESS_AUTO_USB, false);
            activeMode = WatchPolicy.parseSavedMode(
                    savedInstanceState.getString(STATE_ACTIVE_MODE, null), Mode.NONE);
            restoredModeOnly = activeMode != Mode.NONE;
        }

        // Set FLAG_KEEP_SCREEN_ON ONCE at creation before view construction — NEVER mutate
        // WindowManager.LayoutParams at runtime (Android 9 Wear OS SurfaceFlinger BufferQueue leak).
        boolean usbPlugged = isUsbPlugged();
        appliedKeepScreenOn = WatchPolicy.shouldKeepScreenOnOnCreate(usbPlugged, keepScreenOnPref);
        if (appliedKeepScreenOn) {
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        }

        root = new FrameLayout(this);
        root.setBackgroundColor(android.graphics.Color.BLACK);

        modePickerView = new ModePickerView(this);
        modePickerView.setSkin(activeSkin);
        modePickerView.setLanguagePref(savedLangPref);
        modePickerView.setKeepScreenOn(keepScreenOnPref);
        modePickerView.setSensorsPaused(sensorsPausedPref);
        modePickerView.setUsbDocked(usbPlugged);
        modePickerView.setOnModeSelectedListener(this::enterMode);
        modePickerView.setOnSkinChangedListener(skin -> {
            activeSkin = skin;
            getSharedPreferences(WatchStrings.PREFS_NAME, MODE_PRIVATE)
                    .edit()
                    .putString(PREF_SKIN, skin.id)
                    .apply();
            vibrateOneShot(14, 130);
            if (nomiFaceView != null) {
                nomiFaceView.setSkin(skin);
            }
        });
        modePickerView.setOnKeepScreenOnChangedListener(enabled -> {
            boolean currentUsbPlugged = isUsbPlugged();
            keepScreenOnPref = enabled;
            getSharedPreferences(WatchStrings.PREFS_NAME, MODE_PRIVATE)
                    .edit()
                    .putBoolean(PREF_KEEP_SCREEN_ON, enabled)
                    .apply();
            vibrateOneShot(14, 130);
            modePickerView.setUsbDocked(currentUsbPlugged);
            reconcileKeepScreenOnFlag(currentUsbPlugged);
        });
        modePickerView.setOnWifiUnpairListener(() -> {
            if (bridgeService != null && bridgeService.isWifiPaired()) {
                bridgeService.unpairWifi();
                modePickerView.setWifiPaired(false, "");
                vibratePattern(new long[]{0, 24, 55, 24}, new int[]{0, 200, 0, 200});
            }
        });
        modePickerView.setOnLanguageChangedListener(langPref -> {
            getSharedPreferences(WatchStrings.PREFS_NAME, MODE_PRIVATE)
                    .edit()
                    .putString(WatchStrings.PREF_LANGUAGE, langPref.id)
                    .apply();
            vibrateOneShot(14, 130);
            if (wifiPairingView != null) {
                wifiPairingView.refreshLanguage();
            }
            if (calibrationOverlayView != null) {
                calibrationOverlayView.refreshLanguage();
            }
            if (recoveryOverlayView != null) {
                recoveryOverlayView.refreshLanguage();
            }
            if (nomiFaceView != null) {
                nomiFaceView.wakeUp();
            }
            if (bridgeService != null) {
                bridgeService.refreshNotificationLanguage();
            }
        });
        modePickerView.setOnSensorsPausedChangedListener(paused -> {
            sensorsPausedPref = paused;
            getSharedPreferences(WatchStrings.PREFS_NAME, MODE_PRIVATE)
                    .edit()
                    .putBoolean(WatchStrings.PREF_SENSORS_PAUSED, paused)
                    .apply();
            vibrateOneShot(14, 130);
            if (bridgeService != null) {
                bridgeService.setWatchSensorsPaused(paused);
            }
        });
        if (restoredFocusIndex >= 0) {
            modePickerView.setFocusedIndex(restoredFocusIndex);
        } else {
            modePickerView.setFocusedMode(savedMode);
        }

        nomiFaceView = createNomiFaceView();
        wifiPairingView = new WifiPairingView(this);
        wifiPairingView.setVisibility(View.GONE);
        wifiPairingView.setListener(new WifiPairingView.Listener() {
            @Override
            public void onPairingCodeSubmitted(char[] codeDigits) {
                handleWifiPairingCodeSubmitted(codeDigits);
            }

            @Override
            public void onSwitchToUsb() {
                vibrateOneShot(22, 150);
                cancelPendingWifiPairing(true);
                wifiPairingFlow.clear();
                pendingWifiModeAfterPskReady = Mode.NONE;
                hideWifiPairingUi();
                enterMode(Mode.USB);
            }

            @Override
            public void onCancel() {
                vibrateOneShot(22, 140);
                cancelPendingWifiPairing(true);
                wifiPairingFlow.clear();
                pendingWifiModeAfterPskReady = Mode.NONE;
                showModePickerUi();
            }
        });
        calibrationOverlayView = new CalibrationOverlayView(this);
        calibrationOverlayView.setVisibility(View.GONE);
        calibrationOverlayView.setListener(() -> {
            vibrateOneShot(22, 160);
            if (bridgeService != null) {
                bridgeService.cancelAcousticSweepCalibration();
            }
            hideCalibrationOverlay();
        });
        recoveryOverlayView = new RecoveryOverlayView(this);
        recoveryOverlayView.setVisibility(View.GONE);
        recoveryOverlayView.setListener(new RecoveryOverlayView.Listener() {
            @Override
            public void onPrimaryAction(BridgeError error) {
                handleRecoveryPrimaryAction(error);
            }

            @Override
            public void onBackToModes() {
                vibrateOneShot(28, 160);
                pendingModeAfterPermission = Mode.NONE;
                returnToModePicker();
            }

            @Override
            public void onWifiRepairRequested() {
                handleWifiRepairRequested();
            }
        });

        root.addView(modePickerView);
        root.addView(nomiFaceView);
        root.addView(wifiPairingView);
        root.addView(calibrationOverlayView);
        root.addView(recoveryOverlayView);
        setContentView(root);

        if (activeMode != Mode.NONE) {
            showActiveFaceUi(activeMode, false, false, "", activeMode == Mode.WIFI);
        } else {
            showModePickerUi();
        }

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

        // Request mic permission upfront if needed (never pre-mark PREF_MIC_PERM_REQUESTED)
        if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            if (WatchPolicy.shouldAutoEnterUsb(activeMode, isRecoveryOverlayVisible(), suppressAutoUsb)
                    && usbPlugged) {
                pendingModeAfterPermission = Mode.USB;
            }
            if (isMicPermissionPermanentlyDenied()) {
                showMicPermissionRecovery(true);
            } else {
                requestPermissions(new String[]{Manifest.permission.RECORD_AUDIO}, REQ_RECORD_AUDIO);
            }
        }
    }

    private NomiFaceView createNomiFaceView() {
        NomiFaceView view = new NomiFaceView(this);
        view.setSkin(activeSkin);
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
        if (!WatchPolicy.shouldResumeFaceAnimation(
                activeMode,
                isRecoveryOverlayVisible(),
                isWifiPairingVisible(),
                isCalibrationOverlayVisible())
                || isFinishing()
                || isDestroyed()) {
            return;
        }
        NomiFaceView oldView = nomiFaceView;
        if (oldView != null) {
            oldView.setGestureListener(null);
            oldView.stopAnimation();
            root.removeView(oldView);
        }
        NomiFaceView fresh = createNomiFaceView();
        fresh.setMode(activeMode);
        if (bridgeService != null) {
            fresh.setConnected(bridgeService.isConnected());
            fresh.setMuted(bridgeService.isMuted());
            fresh.setLocalIp(bridgeService.getLocalWifiIp());
            fresh.setWifiDuplexActive(bridgeService.isWifiDuplexActive());
        }
        nomiFaceView = fresh;
        int overlayIdx = root.indexOfChild(recoveryOverlayView);
        if (overlayIdx >= 0) {
            root.addView(fresh, overlayIdx);
        } else {
            root.addView(fresh);
        }
        fresh.setVisibility(View.VISIBLE);
        fresh.startAnimation();
    }

    @Override
    protected void onSaveInstanceState(Bundle outState) {
        super.onSaveInstanceState(outState);
        if (modePickerView != null) {
            outState.putInt(STATE_PICKER_FOCUS_INDEX, modePickerView.getFocusedIndex());
        }
        if (activeMode != null && activeMode != Mode.NONE) {
            outState.putString(STATE_ACTIVE_MODE, activeMode.name());
        }
        outState.putBoolean(STATE_SUPPRESS_AUTO_USB,
                suppressAutoUsb || (recreatingForWindowFlag && activeMode == Mode.NONE));
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        Locale locale = (newConfig != null && !newConfig.getLocales().isEmpty())
                ? newConfig.getLocales().get(0)
                : Locale.getDefault();
        WatchStrings.setLanguagePref(WatchStrings.getLanguagePref(), locale);
        if (modePickerView != null) {
            modePickerView.refreshLanguage();
            modePickerView.requestLayout();
            modePickerView.invalidate();
        }
        if (wifiPairingView != null) {
            wifiPairingView.refreshLanguage();
            wifiPairingView.requestLayout();
            wifiPairingView.invalidate();
        }
        if (recoveryOverlayView != null) {
            recoveryOverlayView.refreshLanguage();
            recoveryOverlayView.requestLayout();
            recoveryOverlayView.invalidate();
        }
        if (nomiFaceView != null) {
            nomiFaceView.wakeUp();
            nomiFaceView.invalidate();
        }
        if (bridgeService != null) {
            bridgeService.refreshNotificationLanguage();
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        resumed = true;
        if (bridgeService != null) {
            bridgeService.setCallbackUiVisible(true);
        }
        boolean usbPlugged = isUsbPlugged();
        if (modePickerView != null) {
            modePickerView.setUsbDocked(usbPlugged);
        }
        if (reconcileKeepScreenOnFlag(usbPlugged)) {
            return;
        }
        if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED) {
            if (pendingModeAfterPermission != Mode.NONE) {
                Mode m = pendingModeAfterPermission;
                pendingModeAfterPermission = Mode.NONE;
                hideRecoveryOverlay();
                enterMode(m);
                return;
            }
            if (isRecoveryOverlayVisible()
                    && recoveryOverlayView.getCurrentError() == BridgeError.MIC_PERMISSION_DENIED) {
                showModePickerUi();
                return;
            }
        }
        boolean recoveryVisible = isRecoveryOverlayVisible();
        boolean wifiPairingVisible = isWifiPairingVisible();
        boolean calibrationVisible = isCalibrationOverlayVisible();
        if (recoveryVisible || wifiPairingVisible || calibrationVisible) {
            if (nomiFaceView != null) {
                nomiFaceView.stopAnimation();
                nomiFaceView.setVisibility(View.GONE);
            }
            return;
        }
        if (WatchPolicy.shouldResumeFaceAnimation(
                        activeMode, recoveryVisible, wifiPairingVisible, calibrationVisible)
                && nomiFaceView != null) {
            nomiFaceView.setVisibility(View.VISIBLE);
            nomiFaceView.wakeUp();
            nomiFaceView.startAnimation();
        }
    }

    @Override
    protected void onPause() {
        resumed = false;
        if (bridgeService != null) {
            bridgeService.setCallbackUiVisible(false);
        }
        micGainDebouncer.flush();
        if (nomiFaceView != null) {
            nomiFaceView.stopAnimation();
        }
        super.onPause();
    }

    @Override
    protected void onStop() {
        resumed = false;
        if (bridgeService != null) {
            bridgeService.setCallbackUiVisible(false);
        }
        micGainDebouncer.flush();
        if (nomiFaceView != null) {
            nomiFaceView.stopAnimation();
        }
        super.onStop();
    }

    @Override
    protected void onDestroy() {
        micGainDebouncer.flush();
        micGainDebouncer.cancel();
        uiHandler.removeCallbacks(delayedUsbCheck);
        cancelPendingWifiPairing(true);
        wifiPairingFlow.clear();
        pairingExecutor.shutdownNow();
        try { unregisterReceiver(powerReceiver); } catch (Exception ignored) {}
        Mode serviceMode = (bridgeService != null) ? bridgeService.getCurrentMode() : Mode.NONE;
        if (serviceBound) {
            if (bridgeService != null) {
                bridgeService.setCallback(null);
            }
            unbindService(serviceConn);
            serviceBound = false;
        }
        if (WatchPolicy.shouldStopServiceOnDestroy(
                isFinishing(), isChangingConfigurations(), recreatingForWindowFlag, serviceMode, activeMode)) {
            stopService(new Intent(this, AudioBridgeService.class));
        }
        super.onDestroy();
    }

    private boolean reconcileKeepScreenOnFlag(boolean usbPlugged) {
        if (isFinishing() || isDestroyed() || recreatingForWindowFlag) {
            return false;
        }
        if (WatchPolicy.shouldRecreateForKeepScreenOn(appliedKeepScreenOn, usbPlugged, keepScreenOnPref)) {
            // Recreate Activity so FLAG_KEEP_SCREEN_ON is only ever applied cleanly in onCreate()
            recreatingForWindowFlag = true;
            recreate();
            return true;
        }
        return false;
    }

    private void reattachNomiFaceFromService(Mode mode) {
        boolean connected = bridgeService != null && bridgeService.isConnected();
        boolean muted = bridgeService != null && bridgeService.isMuted();
        String localIp = bridgeService != null ? bridgeService.getLocalWifiIp() : "";
        boolean duplexActive = bridgeService != null && bridgeService.isWifiDuplexActive();
        boolean echoSuppressed = bridgeService != null && bridgeService.isEchoSuppressed();
        showActiveFaceUi(mode, connected, muted, localIp, duplexActive, echoSuppressed);
    }

    private void showActiveFaceUi(Mode mode, boolean connected, boolean muted,
                                  String localIp, boolean duplexActive) {
        showActiveFaceUi(mode, connected, muted, localIp, duplexActive, false);
    }

    private void showActiveFaceUi(Mode mode, boolean connected, boolean muted,
                                  String localIp, boolean duplexActive, boolean echoSuppressed) {
        hideRecoveryOverlay();
        hideWifiPairingUi();
        if (modePickerView != null) {
            modePickerView.setVisibility(View.GONE);
        }
        if (nomiFaceView != null) {
            nomiFaceView.setSkin(activeSkin);
            nomiFaceView.setMode(mode);
            nomiFaceView.setConnected(connected);
            nomiFaceView.setMuted(muted);
            nomiFaceView.setLocalIp(localIp);
            nomiFaceView.setWifiDuplexActive(duplexActive);
            nomiFaceView.setEchoSuppressed(echoSuppressed);
            nomiFaceView.setVisibility(View.VISIBLE);
            nomiFaceView.startAnimation();
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        if (requestCode != REQ_RECORD_AUDIO) return;
        if (grantResults.length > 0 && grantResults[0] == PackageManager.PERMISSION_GRANTED) {
            hideRecoveryOverlay();
            if (pendingModeAfterPermission != Mode.NONE) {
                Mode m = pendingModeAfterPermission;
                pendingModeAfterPermission = Mode.NONE;
                enterMode(m);
            } else if (activeMode == Mode.NONE) {
                showModePickerUi();
            }
            return;
        }
        if (grantResults.length > 0 && grantResults[0] == PackageManager.PERMISSION_DENIED) {
            markMicPermissionRequested();
            boolean shouldShowRationale =
                    shouldShowRequestPermissionRationale(Manifest.permission.RECORD_AUDIO);
            WatchPolicy.MicPermissionDenialAction action =
                    WatchPolicy.resolveMicPermissionDenialAction(shouldShowRationale);
            showMicPermissionRecovery(action == WatchPolicy.MicPermissionDenialAction.OPEN_SETTINGS);
        } else {
            pendingModeAfterPermission = Mode.NONE;
        }
    }

    private boolean hasRequestedMicPermission() {
        return getSharedPreferences(WatchStrings.PREFS_NAME, MODE_PRIVATE)
                .getBoolean(PREF_MIC_PERM_REQUESTED, false);
    }

    private void markMicPermissionRequested() {
        getSharedPreferences(WatchStrings.PREFS_NAME, MODE_PRIVATE)
                .edit()
                .putBoolean(PREF_MIC_PERM_REQUESTED, true)
                .apply();
    }

    private boolean isMicPermissionPermanentlyDenied() {
        return hasRequestedMicPermission()
                && !shouldShowRequestPermissionRationale(Manifest.permission.RECORD_AUDIO);
    }

    private void enterMode(Mode mode) {
        if (mode == null || mode == Mode.NONE) return;
        if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            pendingModeAfterPermission = mode;
            if (isMicPermissionPermanentlyDenied()) {
                showMicPermissionRecovery(true);
            } else {
                requestPermissions(new String[]{Manifest.permission.RECORD_AUDIO}, REQ_RECORD_AUDIO);
            }
            return;
        }
        pendingModeAfterPermission = Mode.NONE;
        boolean pskReady = bridgeService != null && bridgeService.isWifiPskReady();
        if (WatchPolicy.shouldDeferWifiModeStart(mode, pskReady)) {
            pendingWifiModeAfterPskReady = mode;
            if (modePickerView != null) {
                modePickerView.setFocusedMode(mode);
            }
            return;
        }
        pendingWifiModeAfterPskReady = Mode.NONE;
        boolean wifiPaired = bridgeService != null && bridgeService.isWifiPaired();
        if (WatchPolicy.shouldPromptWifiPairing(mode, wifiPaired)) {
            wifiPairingFlow.beginForMode(mode);
            if (modePickerView != null) {
                modePickerView.setFocusedMode(mode);
            }
            vibrateOneShot(20, 140);
            showWifiPairingUi();
            return;
        }
        wifiPairingFlow.clear();
        if (pairingCoordinator.isActive()) {
            cancelPendingWifiPairing(true);
        }
        suppressAutoUsb = false;
        restoredModeOnly = false;
        boolean startingFresh = (activeMode == Mode.NONE);
        activeMode = mode;

        getSharedPreferences(WatchStrings.PREFS_NAME, MODE_PRIVATE)
                .edit()
                .putString(PREF_LAST_MODE, mode.name())
                .apply();
        if (modePickerView != null) {
            modePickerView.setFocusedMode(mode);
        }

        vibrateOneShot(22, 150);

        boolean initialMuted = !startingFresh && bridgeService != null && bridgeService.isMuted();
        showActiveFaceUi(mode, false, initialMuted, "", mode == Mode.WIFI);

        if (bridgeService != null) {
            bridgeService.startMode(mode);
        }
    }

    private void returnToModePicker() {
        pendingWifiModeAfterPskReady = Mode.NONE;
        if (activeMode == Mode.USB) {
            suppressAutoUsb = true;
        }
        activeMode = Mode.NONE;
        if (bridgeService != null) {
            bridgeService.stopBridge();
        }
        showModePickerUi();
    }

    private void showModePickerUi() {
        hideRecoveryOverlay();
        hideCalibrationOverlay(false);
        hideWifiPairingUi();
        nomiFaceView.stopAnimation();
        nomiFaceView.setVisibility(View.GONE);
        modePickerView.setVisibility(View.VISIBLE);
    }

    private boolean isCalibrationOverlayVisible() {
        return calibrationOverlayView != null && calibrationOverlayView.getVisibility() == View.VISIBLE;
    }

    private void showOrUpdateCalibrationOverlay(float progress01) {
        if (calibrationOverlayView == null) return;
        if (calibrationOverlayView.getVisibility() != View.VISIBLE) {
            hideActiveViewsForModal();
            calibrationOverlayView.show(progress01);
            calibrationOverlayView.setVisibility(View.VISIBLE);
        } else {
            calibrationOverlayView.setProgress(progress01);
        }
    }

    private void hideCalibrationOverlay() {
        hideCalibrationOverlay(true);
    }

    private void hideCalibrationOverlay(boolean restoreFaceIfActive) {
        boolean wasVisible = isCalibrationOverlayVisible();
        if (calibrationOverlayView != null && calibrationOverlayView.getVisibility() != View.GONE) {
            calibrationOverlayView.setVisibility(View.GONE);
        }
        if (restoreFaceIfActive
                && resumed
                && wasVisible
                && !isFinishing()
                && !isDestroyed()
                && WatchPolicy.shouldResumeFaceAnimation(
                        activeMode,
                        isRecoveryOverlayVisible(),
                        isWifiPairingVisible(),
                        isCalibrationOverlayVisible())
                && nomiFaceView != null) {
            nomiFaceView.setVisibility(View.VISIBLE);
            nomiFaceView.wakeUp();
            nomiFaceView.startAnimation();
        }
    }

    private boolean isWifiPairingVisible() {
        return wifiPairingView != null && wifiPairingView.getVisibility() == View.VISIBLE;
    }

    private void hideActiveViewsForModal() {
        hideCalibrationOverlay(false);
        if (nomiFaceView != null) {
            nomiFaceView.stopAnimation();
            nomiFaceView.setVisibility(View.GONE);
        }
        if (modePickerView != null) {
            modePickerView.setVisibility(View.GONE);
        }
    }

    private void showWifiPairingUi() {
        hideRecoveryOverlay();
        hideActiveViewsForModal();
        if (wifiPairingView != null) {
            wifiPairingView.reset();
            wifiPairingView.setVisibility(View.VISIBLE);
        }
    }

    private void hideWifiPairingUi() {
        wifiPairingFlow.clear();
        if (wifiPairingView != null) {
            wifiPairingView.clearDigits();
            wifiPairingView.setVisibility(View.GONE);
        }
    }

    private void cancelPendingWifiPairing(boolean stopTentativeBridge) {
        pairingCoordinator.cancel(stopTentativeBridge);
    }

    private void completeVerifiedWifiPairing(Mode confirmedMode) {
        Mode enterTarget = (confirmedMode != null && confirmedMode != Mode.NONE) ? confirmedMode : Mode.WIFI;
        wifiPairingFlow.clear();
        pendingWifiModeAfterPskReady = Mode.NONE;
        suppressAutoUsb = false;
        restoredModeOnly = false;
        activeMode = enterTarget;

        getSharedPreferences(WatchStrings.PREFS_NAME, MODE_PRIVATE)
                .edit()
                .putString(PREF_LAST_MODE, enterTarget.name())
                .apply();
        if (modePickerView != null) {
            modePickerView.setFocusedMode(enterTarget);
        }

        vibrateOneShot(24, 180);

        boolean muted = bridgeService != null && bridgeService.isMuted();
        String localIp = bridgeService != null ? bridgeService.getLocalWifiIp() : "";
        boolean duplexActive = bridgeService != null
                ? bridgeService.isWifiDuplexActive()
                : (enterTarget == Mode.WIFI);
        showActiveFaceUi(enterTarget, true, muted, localIp, duplexActive);
        if (!gestureHintShown && nomiFaceView != null) {
            gestureHintShown = true;
            getSharedPreferences(WatchStrings.PREFS_NAME, MODE_PRIVATE)
                    .edit()
                    .putBoolean(PREF_GESTURE_HINT_SHOWN, true)
                    .apply();
            nomiFaceView.scheduleOnboardingGestureHint(NomiFaceView.ONBOARDING_HINT_DURATION_MS);
        }
    }

    private void handleWifiPairingCodeSubmitted(char[] codeDigits) {
        Mode pendingTarget = wifiPairingFlow.getPendingTargetMode();
        Mode targetMode = (pendingTarget != Mode.NONE) ? pendingTarget : Mode.WIFI;
        pairingCoordinator.submitCode(codeDigits, targetMode);
    }

    private boolean isRecoveryOverlayVisible() {
        return recoveryOverlayView != null && recoveryOverlayView.getVisibility() == View.VISIBLE;
    }

    private void showRecoveryOverlay(BridgeError error, boolean recoverable) {
        if (error == null) return;
        hideWifiPairingUi();
        hideActiveViewsForModal();
        if (recoveryOverlayView != null) {
            recoveryOverlayView.showError(error, recoverable);
            recoveryOverlayView.setVisibility(View.VISIBLE);
        }
    }

    private void showMicPermissionRecovery(boolean permanentlyDenied) {
        hideWifiPairingUi();
        hideActiveViewsForModal();
        if (recoveryOverlayView != null) {
            recoveryOverlayView.showMicPermissionDenied(permanentlyDenied);
            recoveryOverlayView.setVisibility(View.VISIBLE);
        }
    }

    private void showWifiKeyMismatchRecovery(String keyIdHex) {
        hideWifiPairingUi();
        hideActiveViewsForModal();
        if (recoveryOverlayView != null) {
            recoveryOverlayView.showWifiKeyMismatch(keyIdHex);
            recoveryOverlayView.setVisibility(View.VISIBLE);
        }
    }

    private void hideRecoveryOverlay() {
        if (recoveryOverlayView != null) {
            recoveryOverlayView.setVisibility(View.GONE);
        }
    }

    private void handleRecoveryPrimaryAction(BridgeError error) {
        vibrateOneShot(20, 140);
        if (error == BridgeError.MIC_PERMISSION_DENIED) {
            if (recoveryOverlayView != null && recoveryOverlayView.isMicPermissionRetryPrompt()) {
                requestPermissions(new String[]{Manifest.permission.RECORD_AUDIO}, REQ_RECORD_AUDIO);
            } else {
                openAppSettings();
            }
        } else if (error == BridgeError.BLUETOOTH_DISABLED) {
            requestEnableBluetooth();
        } else if (activeMode != Mode.NONE) {
            enterMode(activeMode);
        } else {
            returnToModePicker();
        }
    }

    private void handleWifiRepairRequested() {
        vibrateOneShot(20, 140);
        Mode targetMode = wifiPairingFlow.beginForMode(activeMode);
        pendingWifiModeAfterPskReady = Mode.NONE;
        activeMode = Mode.NONE;
        if (bridgeService != null) {
            bridgeService.stopBridge();
        }
        if (modePickerView != null) {
            modePickerView.setFocusedMode(targetMode);
        }
        showWifiPairingUi();
    }

    private void openAppSettings() {
        Intent intent = new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS);
        intent.setData(Uri.fromParts("package", getPackageName(), null));
        try {
            startActivity(intent);
        } catch (ActivityNotFoundException e) {
            if (recoveryOverlayView != null) {
                recoveryOverlayView.showManualGuide(RecoveryOverlayView.ManualGuide.APP_SETTINGS);
            }
        }
    }

    private void requestEnableBluetooth() {
        Intent intent = new Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE);
        try {
            startActivityForResult(intent, REQ_ENABLE_BLUETOOTH);
        } catch (ActivityNotFoundException e) {
            if (recoveryOverlayView != null) {
                recoveryOverlayView.showManualGuide(RecoveryOverlayView.ManualGuide.BLUETOOTH_SETTINGS);
            }
        }
    }

    private void toggleMuteWithHaptic() {
        if (bridgeService == null || activeMode == Mode.NONE) return;
        // onMuteChanged() is invoked synchronously by toggleMute() and serves as the single
        // trigger for nomiFaceView.setMuted(...) + nomiFaceView.showStatusBanner(...)
        boolean nowMuted = bridgeService.toggleMute();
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

    private void persistMicGainPreference(float gain) {
        getSharedPreferences(WatchStrings.PREFS_NAME, MODE_PRIVATE)
                .edit()
                .putFloat(PREF_MIC_GAIN, gain)
                .apply();
    }

    private void onCrownTick(int step) {
        boolean wifiDuplexActive = bridgeService != null && bridgeService.isWifiDuplexActive();
        WatchPolicy.CrownAction action = WatchPolicy.resolveCrownAction(
                isRecoveryOverlayVisible(),
                isCalibrationOverlayVisible(),
                isWifiPairingVisible(),
                activeMode,
                wifiDuplexActive);
        if (action == WatchPolicy.CrownAction.IGNORE) {
            return;
        }
        vibrateOneShot(10, 85); // Crisp mechanical ratchet tick
        switch (action) {
            case RECOVERY_FOCUS:
                recoveryOverlayView.moveFocus(step);
                return;
            case WIFI_PAIRING_FOCUS:
                wifiPairingView.moveFocus(step);
                return;
            case MODE_PICKER_FOCUS:
                modePickerView.moveFocus(step);
                return;
            case SPEAKER_VOLUME:
                if (bridgeService == null) return;
                float vol = bridgeService.adjustSpeakerVolume(step);
                if (!Float.isNaN(vol)) {
                    nomiFaceView.showCrownHud(WatchStrings.crownVolumeHud(Math.round(vol * 100)), vol);
                }
                return;
            case MIC_GAIN:
                if (bridgeService == null) return;
                float beforeGain = bridgeService.getMicGain();
                float gain = bridgeService.adjustMicGain(step * 3.0f);
                if (Float.compare(beforeGain, gain) != 0) {
                    micGainDebouncer.schedule(gain);
                }
                float norm = (gain - AudioBridgeService.MIC_GAIN_MIN)
                        / (AudioBridgeService.MIC_GAIN_MAX - AudioBridgeService.MIC_GAIN_MIN);
                nomiFaceView.showCrownHud(WatchStrings.crownGainHud(Math.round(gain)), norm);
                return;
            case IGNORE:
                return;
        }
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        if (keyCode == KeyEvent.KEYCODE_STEM_1 || keyCode == KeyEvent.KEYCODE_STEM_2
                || keyCode == KeyEvent.KEYCODE_STEM_3) {
            if (isRecoveryOverlayVisible()) {
                recoveryOverlayView.triggerFocusedAction();
            } else if (isCalibrationOverlayVisible()) {
                calibrationOverlayView.triggerStop();
            } else if (isWifiPairingVisible()) {
                wifiPairingView.activateFocusedItem();
            } else if (activeMode == Mode.NONE) {
                modePickerView.activateFocusedItem();
            } else {
                toggleMuteWithHaptic();
            }
            return true;
        }
        if (keyCode == KeyEvent.KEYCODE_BACK) {
            if (isRecoveryOverlayVisible()) {
                pendingModeAfterPermission = Mode.NONE;
                returnToModePicker();
                return true;
            }
            if (isCalibrationOverlayVisible()) {
                calibrationOverlayView.triggerStop();
                return true;
            }
            if (isWifiPairingVisible()) {
                cancelPendingWifiPairing(true);
                wifiPairingFlow.clear();
                pendingWifiModeAfterPskReady = Mode.NONE;
                showModePickerUi();
                return true;
            }
            if (activeMode != Mode.NONE) {
                returnToModePicker();
                return true;
            }
        }
        return super.onKeyDown(keyCode, event);
    }

    // ==================== SERVICE CALLBACKS ====================

    @Override
    public void onConnectionChanged(boolean connected) {
        runOnUiThread(() -> {
            if (!connected) {
                hideCalibrationOverlay();
            } else if (isRecoveryOverlayVisible()
                    && recoveryOverlayView.isWifiKeyMismatchShown()
                    && activeMode != Mode.NONE) {
                reattachNomiFaceFromService(activeMode);
            }
            if (nomiFaceView == null) return;
            nomiFaceView.setConnected(connected);
            if (connected && activeMode != Mode.NONE && !gestureHintShown) {
                gestureHintShown = true;
                getSharedPreferences(WatchStrings.PREFS_NAME, MODE_PRIVATE)
                        .edit()
                        .putBoolean(PREF_GESTURE_HINT_SHOWN, true)
                        .apply();
                nomiFaceView.scheduleOnboardingGestureHint(NomiFaceView.ONBOARDING_HINT_DURATION_MS);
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
            if (activeMode == Mode.NONE || nomiFaceView == null) return;
            boolean changed = (nomiFaceView.isMuted() != muted);
            nomiFaceView.setMuted(muted);
            if (changed) {
                nomiFaceView.showStatusBanner(NomiFaceView.getMuteBannerText(muted));
            }
        });
    }

    @Override
    public void onLocalIpChanged(String ip) {
        runOnUiThread(() -> {
            if (nomiFaceView != null) {
                nomiFaceView.setLocalIp(ip);
            }
        });
    }

    @Override
    public void onBridgeError(BridgeError error, boolean recoverable) {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) return;
            if (pairingCoordinator.isActive()) {
                cancelPendingWifiPairing(false);
            }
            vibratePattern(new long[]{0, 26, 45, 26}, new int[]{0, 180, 0, 180});
            showRecoveryOverlay(error, recoverable);
        });
    }

    @Override
    public void onBridgeErrorCleared() {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed() || !isRecoveryOverlayVisible()) return;
            if (recoveryOverlayView.getCurrentError() == BridgeError.MIC_PERMISSION_DENIED
                    || recoveryOverlayView.isWifiKeyMismatchShown()) {
                return;
            }
            if (activeMode != Mode.NONE) {
                reattachNomiFaceFromService(activeMode);
            } else {
                showModePickerUi();
            }
        });
    }

    @Override
    public void onSessionStopped(Mode stoppedMode) {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed() || isRecoveryOverlayVisible()) return;
            if (activeMode == Mode.NONE) return;
            if (stoppedMode != null && activeMode != stoppedMode) return;
            if (bridgeService != null && bridgeService.getCurrentMode() != Mode.NONE) return;
            activeMode = Mode.NONE;
            showModePickerUi();
        });
    }

    @Override
    public void onWifiPairingChanged(boolean paired, String keyIdHex) {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) return;
            boolean initialLoad = !wifiPairingStateInitialized;
            wifiPairingStateInitialized = true;
            if (modePickerView != null) {
                modePickerView.setWifiPaired(paired, keyIdHex);
            }
            if (!initialLoad && paired && activeMode == Mode.USB && nomiFaceView != null) {
                nomiFaceView.showStatusBanner(WatchStrings.keySyncedBanner(WatchStrings.shortKeyId(keyIdHex)));
                vibrateOneShot(24, 180);
            }
            if (paired && pairingCoordinator.isActive()) {
                cancelPendingWifiPairing(true);
            }
            boolean pskReady = bridgeService != null && bridgeService.isWifiPskReady();
            resumeDeferredWifiMode(pskReady, paired, false);
        });
    }

    @Override
    public void onWifiPairingHandshakeConfirmed(long attemptId) {
        runOnUiThread(() -> pairingCoordinator.onWifiPairingHandshakeConfirmed(attemptId));
    }

    private boolean resumeDeferredWifiMode(boolean pskReady, boolean paired, boolean hidePairingWhenNoTarget) {
        if (pskReady && pendingWifiModeAfterPskReady != Mode.NONE) {
            Mode deferred = pendingWifiModeAfterPskReady;
            pendingWifiModeAfterPskReady = Mode.NONE;
            if (activeMode == Mode.NONE && !isRecoveryOverlayVisible() && !isWifiPairingVisible()) {
                enterMode(deferred);
                return true;
            }
        }
        if (paired && isWifiPairingVisible()) {
            Mode target = wifiPairingFlow.consumeOnPairingChanged(true, true);
            if (target != Mode.NONE) {
                hideWifiPairingUi();
                enterMode(target);
                return true;
            }
            if (hidePairingWhenNoTarget) {
                wifiPairingFlow.clear();
                hideWifiPairingUi();
            }
        }
        return false;
    }

    @Override
    public void onWifiDuplexChanged(boolean duplexActive) {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) return;
            if (nomiFaceView != null) {
                nomiFaceView.setWifiDuplexActive(duplexActive);
                if (activeMode == Mode.WIFI && !duplexActive) {
                    nomiFaceView.showStatusBanner(WatchStrings.wifiDuplexDowngradedBanner());
                }
            }
        });
    }

    @Override
    public void onEchoSuppressedChanged(boolean suppressed) {
        runOnUiThread(() -> {
            if (nomiFaceView != null) {
                nomiFaceView.setEchoSuppressed(suppressed);
            }
        });
    }

    @Override
    public void onWifiKeyMismatchHint(boolean active) {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) return;
            if (active
                    && (activeMode == Mode.WIFI || activeMode == Mode.WIFI_MIC)
                    && !isRecoveryOverlayVisible()
                    && !isWifiPairingVisible()) {
                vibratePattern(new long[]{0, 26, 45, 26}, new int[]{0, 180, 0, 180});
                String keyIdHex = (bridgeService != null) ? bridgeService.getWifiKeyIdHex() : "";
                showWifiKeyMismatchRecovery(keyIdHex);
            }
        });
    }

    @Override
    public void onWifiPairingKeyMismatch(long attemptId) {
        runOnUiThread(() -> pairingCoordinator.onWifiPairingKeyMismatch(attemptId));
    }

    @Override
    public void onSpeakerVolumeChanged(float volume01) {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed() || nomiFaceView == null) return;
            if (activeMode != Mode.WIFI || bridgeService == null || !bridgeService.isWifiDuplexActive()) {
                return;
            }
            float latest = bridgeService.getCachedSpeakerVolumeNormalized();
            float display = Float.isNaN(latest) ? volume01 : latest;
            nomiFaceView.showCrownHud(WatchStrings.crownVolumeHud(Math.round(display * 100)), display);
        });
    }

    @Override
    public void onDeskAlert(int kind, String label) {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) return;
            if (kind == Protocol.DESK_ALERT_SUCCESS) {
                vibratePattern(new long[]{0, 22, 55, 38}, new int[]{0, 165, 0, 235});
            } else if (kind == Protocol.DESK_ALERT_ERROR) {
                vibratePattern(new long[]{0, 42, 48, 42, 48, 60}, new int[]{0, 240, 0, 240, 0, 255});
            } else if (Protocol.isStrongAlert(kind)) {
                vibratePattern(new long[]{0, 55, 45, 55}, new int[]{0, 255, 0, 255});
                startActivity(new Intent(this, StrongAlertActivity.class)
                        .putExtra(Intent.EXTRA_TEXT, label)
                        .putExtra(StrongAlertActivity.EXTRA_KIND, kind)
                        .putExtra(StrongAlertActivity.EXTRA_SKIN, activeSkin.id));
                return; // No stale face banner after early dismissal.
            } else {
                vibrateOneShot(26, 180);
            }
            if (nomiFaceView != null && activeMode != Mode.NONE) {
                nomiFaceView.triggerDeskAlert(kind, label);
            }
        });
    }

    @Override
    public void onRoomCalibrationChanged(boolean active, float progress01) {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) return;
            if (active && activeMode == Mode.USB && !isRecoveryOverlayVisible() && !isWifiPairingVisible()) {
                showOrUpdateCalibrationOverlay(progress01);
            } else {
                hideCalibrationOverlay();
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

    private void vibrateOneShot(long ms, int amp) {
        if (vibrator == null || !hasVibrator) return;
        vibrator.vibrate(VibrationEffect.createOneShot(ms, amp));
    }

    private void vibratePattern(long[] timings, int[] amps) {
        if (vibrator == null || !hasVibrator) return;
        vibrator.vibrate(VibrationEffect.createWaveform(timings, amps, -1));
    }
}
