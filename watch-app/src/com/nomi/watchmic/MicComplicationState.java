package com.nomi.watchmic;

import android.content.SharedPreferences;

/**
 * Shared state snapshot, tap routing policy, and SharedPreferences persistence helper for
 * the Wear OS watch-face Complication.
 */
final class MicComplicationState {
    static final String PREF_LAST_MODE = "last_mode";
    static final String PREF_COMPLICATION_MODE = "complication_mode";
    static final String PREF_COMPLICATION_CONNECTED = "complication_connected";
    static final String PREF_COMPLICATION_MUTED = "complication_muted";
    static final String PREF_COMPLICATION_WIFI_PAIRED = "complication_wifi_paired";

    enum TapAction {
        START_MODE,
        TOGGLE_MUTE,
        OPEN_MAIN_FOR_SETUP
    }

    static final class Snapshot {
        final Mode mode;
        final boolean connected;
        final boolean muted;
        final Mode savedMode;
        final boolean wifiPaired;

        Snapshot(Mode mode, boolean connected, boolean muted, Mode savedMode, boolean wifiPaired) {
            this.mode = (mode != null) ? mode : Mode.NONE;
            this.connected = (this.mode != Mode.NONE) && connected;
            this.muted = (this.mode != Mode.NONE) && muted;
            this.savedMode = (savedMode != null && savedMode != Mode.NONE) ? savedMode : Mode.WIFI;
            this.wifiPaired = wifiPaired;
        }

        WatchStrings.ComplicationStatus getStatus() {
            return resolveStatus(mode, connected, muted);
        }
    }

    private MicComplicationState() {}

    static WatchStrings.ComplicationStatus resolveStatus(Mode mode, boolean connected, boolean muted) {
        if (mode == null || mode == Mode.NONE) {
            return WatchStrings.ComplicationStatus.IDLE;
        }
        if (muted) {
            return WatchStrings.ComplicationStatus.MUTED;
        }
        if (connected) {
            return WatchStrings.ComplicationStatus.LIVE;
        }
        return WatchStrings.ComplicationStatus.WAITING;
    }

    /**
     * Resolves what tapping the watch-face Complication should do:
     * - While streaming (any non-NONE mode): immediately toggle mute without opening MainActivity.
     * - While idle without RECORD_AUDIO permission: open MainActivity for the permission flow.
     * - While idle in WIFI/WIFI_MIC without a stored pairing key: open MainActivity for pairing.
     * - Otherwise while idle: start the saved mode (or Mode.WIFI default) directly.
     */
    static TapAction resolveTapAction(Mode currentMode,
                                      Mode savedMode,
                                      boolean hasRecordAudioPermission,
                                      boolean wifiPaired) {
        if (currentMode != null && currentMode != Mode.NONE) {
            return TapAction.TOGGLE_MUTE;
        }
        if (!hasRecordAudioPermission) {
            return TapAction.OPEN_MAIN_FOR_SETUP;
        }
        Mode targetMode = (savedMode != null && savedMode != Mode.NONE) ? savedMode : Mode.WIFI;
        if (WatchPolicy.shouldPromptWifiPairing(targetMode, wifiPaired)) {
            return TapAction.OPEN_MAIN_FOR_SETUP;
        }
        return TapAction.START_MODE;
    }

    static Mode loadSavedMode(SharedPreferences prefs) {
        if (prefs == null) {
            return Mode.WIFI;
        }
        return WatchPolicy.parseSavedMode(prefs.getString(PREF_LAST_MODE, null), Mode.WIFI);
    }

    static Snapshot loadFromPreferences(SharedPreferences prefs) {
        if (prefs == null) {
            return new Snapshot(Mode.NONE, false, false, Mode.WIFI, false);
        }
        Mode mode = WatchPolicy.parseSavedMode(prefs.getString(PREF_COMPLICATION_MODE, null), Mode.NONE);
        boolean connected = (mode != Mode.NONE) && prefs.getBoolean(PREF_COMPLICATION_CONNECTED, false);
        boolean muted = (mode != Mode.NONE) && prefs.getBoolean(PREF_COMPLICATION_MUTED, false);
        Mode savedMode = loadSavedMode(prefs);
        boolean wifiPaired = prefs.getBoolean(PREF_COMPLICATION_WIFI_PAIRED, false);
        return new Snapshot(mode, connected, muted, savedMode, wifiPaired);
    }

    static void saveStatusSnapshot(SharedPreferences prefs, Mode mode, boolean connected, boolean muted) {
        if (prefs == null) {
            return;
        }
        Mode safeMode = (mode != null) ? mode : Mode.NONE;
        boolean safeConnected = (safeMode != Mode.NONE) && connected;
        boolean safeMuted = (safeMode != Mode.NONE) && muted;
        prefs.edit()
                .putString(PREF_COMPLICATION_MODE, safeMode.name())
                .putBoolean(PREF_COMPLICATION_CONNECTED, safeConnected)
                .putBoolean(PREF_COMPLICATION_MUTED, safeMuted)
                .apply();
    }

    static void saveWifiPaired(SharedPreferences prefs, boolean wifiPaired) {
        if (prefs == null) {
            return;
        }
        prefs.edit()
                .putBoolean(PREF_COMPLICATION_WIFI_PAIRED, wifiPaired)
                .apply();
    }
}
