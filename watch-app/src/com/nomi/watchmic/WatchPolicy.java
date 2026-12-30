package com.nomi.watchmic;

/**
 * Pure JVM-testable policy helpers for MainActivity startup, USB auto-switch gating,
 * keep-screen-on creation decision, and saved preference parsing.
 */
final class WatchPolicy {

    private WatchPolicy() {}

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
        return activeMode != null && activeMode != Mode.NONE && !recoveryOverlayVisible;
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
