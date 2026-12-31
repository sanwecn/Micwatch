package com.nomi.watchmic;

/**
 * Pure JVM-testable policy helpers for MainActivity startup, USB auto-switch gating,
 * keep-screen-on creation decision, and saved preference parsing.
 */
final class WatchPolicy {

    private WatchPolicy() {}

    // Wear OS inscribed-square safe inset factor: (1 - sqrt(2)/2) / 2 ~= 0.14645
    static final float ROUND_INSET_FACTOR = 0.1465f;
    static final float DOOR_ALERT_BASE_PADDING_DP = 12f;

    // A full bright/dim cycle takes one second, independent of skipped UI frames.
    static final long DOOR_PHASE_MS = 500L;
    static int doorAlertColor(long elapsedMs) {
        if (elapsedMs >= 4000L) return 0;
        return (elapsedMs / DOOR_PHASE_MS) % 2 == 0 ? 0xffffe681 : 0xffff792e;
    }

    static int[] computeSafePadding(
            int widthPx,
            int heightPx,
            boolean isRound,
            int bottomChinPx,
            int baseHorizPx,
            int baseTopPx,
            int baseBottomPx) {
        int safeHoriz = Math.max(0, baseHorizPx);
        int safeTop = Math.max(0, baseTopPx);
        int safeBottom = Math.max(0, baseBottomPx);
        int safeChin = Math.max(0, bottomChinPx);

        int roundSafe = 0;
        if (isRound && widthPx > 0 && heightPx > 0) {
            int minDim = Math.min(widthPx, heightPx);
            roundSafe = (int) Math.ceil(minDim * ROUND_INSET_FACTOR);
        }

        int left = Math.max(safeHoriz, roundSafe);
        int right = Math.max(safeHoriz, roundSafe);
        int top = Math.max(safeTop, roundSafe);
        int bottom = Math.max(safeBottom, roundSafe) + safeChin;
        return new int[]{left, top, right, bottom};
    }

    static int[] doorAlertSafePadding(
            int widthPx,
            int heightPx,
            boolean isRound,
            int bottomChinPx,
            float density) {
        float safeDensity = Math.max(0.5f, density);
        int basePx = Math.round(DOOR_ALERT_BASE_PADDING_DP * safeDensity);
        return computeSafePadding(widthPx, heightPx, isRound, bottomChinPx, basePx, basePx, basePx);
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
