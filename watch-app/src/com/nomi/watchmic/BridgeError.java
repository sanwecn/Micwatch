package com.nomi.watchmic;

/**
 * Structured error states surfaced from AudioBridgeService and MainActivity
 * to the watch RecoveryOverlayView.
 */
public enum BridgeError {
    MIC_PERMISSION_DENIED(0, true),
    BLUETOOTH_UNAVAILABLE(1, false),
    BLUETOOTH_DISABLED(2, true),
    AUDIO_INIT_FAILED(3, true),
    NETWORK_BIND_FAILED(4, true),
    BLUETOOTH_PERMISSION_DENIED(5, true),
    WIFI_KEY_MISMATCH(6, true);

    public final int wireCode;
    public final boolean defaultRecoverable;

    BridgeError(int wireCode, boolean defaultRecoverable) {
        this.wireCode = wireCode;
        this.defaultRecoverable = defaultRecoverable;
    }

    public String getTitle() {
        return WatchStrings.errorTitle(this);
    }

    public String getTitle(WatchStrings.Lang lang) {
        return WatchStrings.errorTitle(this, lang);
    }

    public String getMessage() {
        return WatchStrings.errorMessage(this);
    }

    public String getMessage(WatchStrings.Lang lang) {
        return WatchStrings.errorMessage(this, lang);
    }

    public String getPrimaryActionLabel() {
        return WatchStrings.errorAction(this);
    }

    public String getPrimaryActionLabel(WatchStrings.Lang lang) {
        return WatchStrings.errorAction(this, lang);
    }
}
