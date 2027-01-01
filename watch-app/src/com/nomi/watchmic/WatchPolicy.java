package com.nomi.watchmic;

import java.util.concurrent.atomic.AtomicBoolean;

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

    enum MicPermissionDenialAction {
        RETRY_PROMPT,
        OPEN_SETTINGS
    }

    /**
     * Resolves the recovery action after RECORD_AUDIO is denied:
     * when Android allows showing rationale (first-time/non-permanent denial), offer a direct
     * re-request prompt; when permanently denied, guide the user to app settings.
     */
    static MicPermissionDenialAction resolveMicPermissionDenialAction(boolean shouldShowRationale) {
        return shouldShowRationale
                ? MicPermissionDenialAction.RETRY_PROMPT
                : MicPermissionDenialAction.OPEN_SETTINGS;
    }

    /**
     * Resolves which Wi-Fi mode should be resumed after one-tap re-pairing from a key mismatch.
     */
    static Mode resolveWifiRepairTargetMode(Mode activeMode) {
        return (activeMode == Mode.WIFI_MIC) ? Mode.WIFI_MIC : Mode.WIFI;
    }

    /**
     * Tracks the pending Wi-Fi mode and active async submission across non-destructive
     * pairing / re-pairing flows. Existing pairing credentials remain untouched until a
     * non-canceled valid 6-digit code is committed.
     */
    static final class WifiRepairFlow {
        static final class PairingSubmission {
            private final Mode targetMode;
            private final AtomicBoolean canceled = new AtomicBoolean(false);

            PairingSubmission(Mode targetMode) {
                this.targetMode = targetMode;
            }

            void cancel() {
                canceled.set(true);
            }

            boolean isCanceled() {
                return canceled.get();
            }

            Mode getTargetMode() {
                return targetMode;
            }
        }

        private Mode pendingTargetMode = Mode.NONE;
        private PairingSubmission activeSubmission = null;

        synchronized Mode beginForMode(Mode requestedMode) {
            pendingTargetMode = resolveWifiRepairTargetMode(requestedMode);
            return pendingTargetMode;
        }

        synchronized Mode getPendingTargetMode() {
            return pendingTargetMode;
        }

        synchronized boolean isSubmissionInFlight() {
            return activeSubmission != null && !activeSubmission.isCanceled();
        }

        synchronized PairingSubmission beginSubmission(Mode fallbackTarget) {
            if (isSubmissionInFlight()) {
                return null;
            }
            Mode target = (pendingTargetMode != Mode.NONE)
                    ? pendingTargetMode
                    : resolveWifiRepairTargetMode(fallbackTarget);
            activeSubmission = new PairingSubmission(target);
            return activeSubmission;
        }

        synchronized void clear() {
            pendingTargetMode = Mode.NONE;
            if (activeSubmission != null) {
                activeSubmission.cancel();
                activeSubmission = null;
            }
        }

        synchronized void onSubmissionRejected(PairingSubmission submission) {
            if (submission != null && submission == activeSubmission) {
                activeSubmission = null;
            }
        }

        synchronized boolean shouldShowSubmissionError(PairingSubmission submission,
                                                       boolean pairedOk,
                                                       boolean pairingUiVisible) {
            return submission != null
                    && submission == activeSubmission
                    && !submission.isCanceled()
                    && !pairedOk
                    && pairingUiVisible;
        }

        synchronized Mode completeSubmission(PairingSubmission submission,
                                             boolean pairedOk,
                                             boolean pairingUiVisible) {
            if (submission == null || submission != activeSubmission || submission.isCanceled()) {
                return Mode.NONE;
            }
            activeSubmission = null;
            return onSubmissionCompleted(pairedOk, pairingUiVisible, submission.getTargetMode());
        }

        synchronized Mode onSubmissionCompleted(boolean pairedOk, boolean pairingUiVisible, Mode fallbackTarget) {
            if (!pairedOk || !pairingUiVisible) {
                return Mode.NONE;
            }
            Mode enterTarget = (pendingTargetMode != Mode.NONE)
                    ? pendingTargetMode
                    : resolveWifiRepairTargetMode(fallbackTarget);
            pendingTargetMode = Mode.NONE;
            return enterTarget;
        }

        synchronized Mode consumeOnPairingChanged(boolean paired, boolean pairingUiVisible) {
            if (!paired || !pairingUiVisible || pendingTargetMode == Mode.NONE) {
                return Mode.NONE;
            }
            Mode target = pendingTargetMode;
            pendingTargetMode = Mode.NONE;
            activeSubmission = null;
            return target;
        }
    }
}
