package com.nomi.watchmic;

/**
 * Structured error states surfaced from AudioBridgeService and MainActivity
 * to the watch RecoveryOverlayView.
 */
public enum BridgeError {
    MIC_PERMISSION_DENIED(true),
    BLUETOOTH_UNAVAILABLE(false),
    BLUETOOTH_DISABLED(true),
    AUDIO_INIT_FAILED(true),
    NETWORK_BIND_FAILED(true);

    public final boolean defaultRecoverable;

    BridgeError(boolean defaultRecoverable) {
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
