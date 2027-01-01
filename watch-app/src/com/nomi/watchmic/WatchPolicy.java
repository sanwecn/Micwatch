package com.nomi.watchmic;

/**
 * Pure JVM-testable policy helpers for MainActivity startup, USB auto-switch gating,
 * keep-screen-on creation decision, and saved preference parsing.
 */
final class WatchPolicy {

    private WatchPolicy() {}

    // A full bright/dim cycle takes one second, independent of skipped UI frames.
    static final long DOOR_PHASE_MS = 500L;
    static final long DOOR_ALERT_DURATION_MS = 4000L;
    static final long DOOR_TOUCH_GUARD_MS = 600L;

    static int doorAlertColor(long elapsedMs) {
        if (elapsedMs >= DOOR_ALERT_DURATION_MS) return 0;
        return (elapsedMs / DOOR_PHASE_MS) % 2 == 0 ? 0xffffe681 : 0xffff792e;
    }

    static boolean isDoorAlertStopAllowed(long elapsedMs) {
        return elapsedMs >= DOOR_TOUCH_GUARD_MS;
    }

    static boolean shouldAutoEnterUsb(Mode activeMode) {
        return shouldAutoEnterUsb(activeMode, false, false);
    }

    static boolean shouldAutoEnterUsb(Mode activeMode, boolean recoveryOverlayVisible) {
        return shouldAutoEnterUsb(activeMode, recoveryOverlayVisible, false);
    }

    static boolean shouldAutoEnterUsb(Mode activeMode, boolean recoveryOverlayVisible, boolean suppressAutoUsb) {
        return activeMode == Mode.NONE && !recoveryOverlayVisible && !suppressAutoUsb;
    }

    static boolean shouldResumeFaceAnimation(Mode activeMode, boolean recoveryOverlayVisible) {
        return shouldResumeFaceAnimation(activeMode, recoveryOverlayVisible, false, false);
    }

    static boolean shouldResumeFaceAnimation(Mode activeMode,
                                             boolean recoveryOverlayVisible,
                                             boolean wifiPairingVisible,
                                             boolean calibrationOverlayVisible) {
        return activeMode != null
                && activeMode != Mode.NONE
                && !recoveryOverlayVisible
                && !wifiPairingVisible
                && !calibrationOverlayVisible;
    }

    enum CrownAction {
        RECOVERY_FOCUS,
        IGNORE,
        WIFI_PAIRING_FOCUS,
        MODE_PICKER_FOCUS,
        SPEAKER_VOLUME,
        MIC_GAIN
    }

    /**
     * Resolves how a rotary crown tick should be routed based on modal overlay priority
     * (matching MainActivity.onKeyDown) and active streaming mode.
     */
    static CrownAction resolveCrownAction(boolean recoveryOverlayVisible,
                                          boolean calibrationOverlayVisible,
                                          boolean wifiPairingVisible,
                                          Mode activeMode,
                                          boolean wifiDuplexActive) {
        if (recoveryOverlayVisible) {
            return CrownAction.RECOVERY_FOCUS;
        }
        if (calibrationOverlayVisible) {
            return CrownAction.IGNORE;
        }
        if (wifiPairingVisible) {
            return CrownAction.WIFI_PAIRING_FOCUS;
        }
        if (activeMode == null || activeMode == Mode.NONE) {
            return CrownAction.MODE_PICKER_FOCUS;
        }
        if (activeMode == Mode.WIFI && wifiDuplexActive) {
            return CrownAction.SPEAKER_VOLUME;
        }
        return CrownAction.MIC_GAIN;
    }

    static boolean shouldPromptWifiPairing(Mode mode, boolean wifiPaired) {
        return (mode == Mode.WIFI || mode == Mode.WIFI_MIC) && !wifiPaired;
    }

    static boolean shouldDeferWifiModeStart(Mode mode, boolean wifiPskReady) {
        return (mode == Mode.WIFI || mode == Mode.WIFI_MIC) && !wifiPskReady;
    }

    /**
     * Keep-screen-on policy evaluated ONCE inside MainActivity.onCreate() before view creation:
     * enabled when docked on USB or explicitly opted-in by the user preference.
     * WindowManager.LayoutParams is never mutated at runtime.
     */
    static boolean shouldKeepScreenOnOnCreate(boolean usbPlugged, boolean keepScreenOnPref) {
        return usbPlugged || keepScreenOnPref;
    }

    /**
     * Returns true when the desired screen-on state differs from the flag actually applied
     * in MainActivity.onCreate(), indicating that MainActivity should recreate cleanly.
     */
    static boolean shouldRecreateForKeepScreenOn(boolean appliedKeepScreenOn,
                                                 boolean usbPlugged,
                                                 boolean keepScreenOnPref) {
        return shouldKeepScreenOnOnCreate(usbPlugged, keepScreenOnPref) != appliedKeepScreenOn;
    }

    enum ServiceAttachAction {
        NONE,
        REATTACH_RUNNING,
        START_REQUESTED
    }

    /**
     * Resolves the effective active mode when MainActivity binds to AudioBridgeService.
     * A running service session takes precedence over any Activity-local mode so UI
     * re-attaches without restarting the live bridge.
     */
    static Mode resolveModeOnServiceConnected(Mode serviceMode, Mode activityMode) {
        if (serviceMode != null && serviceMode != Mode.NONE) {
            return serviceMode;
        }
        if (activityMode != null && activityMode != Mode.NONE) {
            return activityMode;
        }
        return Mode.NONE;
    }

    /**
     * Resolves whether onServiceConnected should re-attach to an already-running service
     * session (without calling startMode), start an Activity-requested mode, or remain idle.
     */
    static ServiceAttachAction resolveServiceAttachAction(Mode serviceMode, Mode activityMode) {
        if (serviceMode != null && serviceMode != Mode.NONE) {
            return ServiceAttachAction.REATTACH_RUNNING;
        }
        if (activityMode != null && activityMode != Mode.NONE) {
            return ServiceAttachAction.START_REQUESTED;
        }
        return ServiceAttachAction.NONE;
    }

    /**
     * Determines whether MainActivity.onDestroy() should call stopService(AudioBridgeService).
     * Only stop when the Activity is explicitly finishing (not background-reclaimed), no
     * recreation is in progress, and no foreground session is active.
     */
    static boolean shouldStopServiceOnDestroy(boolean isFinishing,
                                              boolean isChangingConfigurations,
                                              boolean recreatingForWindowFlag,
                                              Mode serviceMode,
                                              Mode activityMode) {
        if (!isFinishing || isChangingConfigurations || recreatingForWindowFlag) {
            return false;
        }
        boolean serviceActive = (serviceMode != null && serviceMode != Mode.NONE);
        boolean activityActive = (activityMode != null && activityMode != Mode.NONE);
        return !serviceActive && !activityActive;
    }

    static Mode parseSavedMode(String modeName, Mode fallback) {
        if (modeName == null || modeName.isEmpty()) {
            return fallback;
        }
        try {
            Mode parsed = Mode.valueOf(modeName);
            return parsed == Mode.NONE ? fallback : parsed;
        } catch (IllegalArgumentException e) {
            return fallback;
        }
    }

    static float parseSavedMicGain(float savedGain) {
        return AudioBridgeService.clampMicGain(savedGain);
    }
}
