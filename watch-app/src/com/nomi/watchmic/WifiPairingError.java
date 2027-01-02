package com.nomi.watchmic;

/**
 * Semantic error states for the 6-digit Wi-Fi pairing flow so UI hints remain
 * language-reactive and error recovery can restore focus appropriately.
 */
public enum WifiPairingError {
    SIX_DIGITS,
    SERVICE_NOT_READY,
    INVALID_CODE,
    KEY_MISMATCH,
    TIMEOUT,
    CANCELED;

    public String getMessage() {
        return WatchStrings.pairingError(this);
    }

    public String getMessage(WatchStrings.Lang lang) {
        return WatchStrings.pairingError(this, lang);
    }
}
