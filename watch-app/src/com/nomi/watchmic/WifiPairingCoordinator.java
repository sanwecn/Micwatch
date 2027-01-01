package com.nomi.watchmic;

import java.util.Arrays;
import java.util.concurrent.Executor;
import java.util.concurrent.RejectedExecutionException;

/**
 * Coordinates 6-digit Wi-Fi pairing between the watch UI and AudioBridgeService with strict
 * attemptId scoping so stale derivation tasks, late connection callbacks, or failed commits
 * can never overwrite, clear, or falsely confirm another pairing attempt or an existing pairing.
 */
final class WifiPairingCoordinator {
    static final int CODE_LENGTH = 6;

    interface Host {
        boolean isUiAlive();
        boolean isPairingViewVisible();
        AudioBridgeService getBridgeService();
        void onShowBusy();
        void onShowVerifying();
        void onShowError(String errorMessage, boolean vibrate);
        void onPairingConfirmed(Mode confirmedMode);
    }

    private final Executor deriveExecutor;
    private final Executor uiExecutor;
    private final Host host;
    private final WifiPairingVerifier verifier;

    WifiPairingCoordinator(
            Executor deriveExecutor,
            Executor uiExecutor,
            WifiPairingVerifier.Scheduler timeoutScheduler,
            Host host) {
        this(deriveExecutor, uiExecutor, timeoutScheduler, WifiPairingVerifier.DEFAULT_TIMEOUT_MS, host);
    }

    WifiPairingCoordinator(
            Executor deriveExecutor,
            Executor uiExecutor,
            WifiPairingVerifier.Scheduler timeoutScheduler,
            long timeoutMs,
            Host host) {
        this.deriveExecutor = deriveExecutor;
        this.uiExecutor = uiExecutor;
        this.host = host;
        this.verifier = new WifiPairingVerifier(
                timeoutScheduler,
                this::onVerificationTimedOut,
                timeoutMs);
    }

    boolean isActive() {
        return verifier.isActive();
    }

    boolean isVerifying() {
        return verifier.isVerifying();
    }

    long getCurrentAttemptId() {
        return verifier.getCurrentAttemptId();
    }

    WifiPairingVerifier.State getState() {
        return verifier.getState();
    }

    long submitCode(char[] codeDigits, Mode desiredMode) {
        if (verifier.isActive()) {
            return 0L;
        }
        if (codeDigits == null || codeDigits.length < CODE_LENGTH) {
            host.onShowError(WatchStrings.pairingErrSixDigits(), false);
            return 0L;
        }
        final AudioBridgeService svc = host.getBridgeService();
        if (svc == null) {
            host.onShowError(WatchStrings.pairingErrServiceNotReady(), false);
            return 0L;
        }
        final char[] codeCopy = Arrays.copyOf(codeDigits, codeDigits.length);
        final Mode targetMode = (desiredMode != null && desiredMode != Mode.NONE) ? desiredMode : Mode.WIFI;
        final long attemptId = verifier.beginDeriving(targetMode, svc.allocateWifiPairingAttemptId());
        if (attemptId == 0L) {
            Arrays.fill(codeCopy, '\0');
            return 0L;
        }
        host.onShowBusy();
        try {
            deriveExecutor.execute(() -> {
                byte[] derived = null;
                try {
                    derived = WifiCrypto.derivePskFromPairingCode(new String(codeCopy));
                } catch (IllegalArgumentException ignored) {
                    derived = null;
                } finally {
                    Arrays.fill(codeCopy, '\0');
                }
                final byte[] derivedPsk = derived;
                try {
                    uiExecutor.execute(() -> completeDerivationOnUi(svc, attemptId, targetMode, derivedPsk));
                } catch (RejectedExecutionException e) {
                    if (derivedPsk != null) {
                        Arrays.fill(derivedPsk, (byte) 0);
                    }
                }
            });
            return attemptId;
        } catch (RejectedExecutionException e) {
            Arrays.fill(codeCopy, '\0');
            verifier.onDeriveFailed(attemptId);
            if (host.isUiAlive()) {
                host.onShowError(WatchStrings.pairingErrCanceled(), false);
            }
            return 0L;
        }
    }

    private void completeDerivationOnUi(
            AudioBridgeService svc,
            long attemptId,
            Mode targetMode,
            byte[] derivedPsk) {
        try {
            if (!host.isUiAlive() || !verifier.isCurrentAttempt(attemptId)) {
                // Stale or canceled attempt: never install or clear pending PSK in service.
                return;
            }
            if (derivedPsk == null || !host.isPairingViewVisible()) {
                verifier.onDeriveFailed(attemptId);
                if (host.isPairingViewVisible()) {
                    host.onShowError(WatchStrings.pairingErrInvalidCode(), false);
                }
                return;
            }
            if (!svc.setPendingWifiPsk(attemptId, derivedPsk)) {
                verifier.onDeriveFailed(attemptId);
                host.onShowError(WatchStrings.pairingErrCanceled(), false);
                return;
            }
            if (!verifier.onDeriveSucceeded(attemptId)) {
                svc.clearPendingWifiPsk(attemptId);
                return;
            }
            host.onShowVerifying();
            svc.startMode(targetMode);
        } finally {
            if (derivedPsk != null) {
                Arrays.fill(derivedPsk, (byte) 0);
            }
        }
    }

    boolean onWifiPairingHandshakeConfirmed(long attemptId) {
        if (attemptId <= 0L) {
            return false;
        }
        AudioBridgeService svc = host.getBridgeService();
        if (!host.isUiAlive()) {
            if (svc != null) {
                svc.clearPendingWifiPsk(attemptId);
            }
            return false;
        }
        if (!verifier.isVerifyingAttempt(attemptId)) {
            return false;
        }
        boolean committed = (svc != null) && svc.commitPendingWifiPsk(attemptId);
        if (!committed) {
            if (verifier.onCommitFailed(attemptId)) {
                handleVerificationFailure(attemptId, WatchStrings.pairingErrCanceled());
            }
            return false;
        }
        Mode confirmedMode = verifier.onHandshakeConfirmed(attemptId);
        if (confirmedMode == Mode.NONE) {
            return false;
        }
        host.onPairingConfirmed(confirmedMode);
        return true;
    }

    boolean onWifiPairingKeyMismatch(long attemptId) {
        if (!host.isUiAlive() || attemptId <= 0L) {
            return false;
        }
        if (!verifier.onKeyMismatch(attemptId)) {
            return false;
        }
        handleVerificationFailure(attemptId, WatchStrings.pairingErrKeyMismatch());
        return true;
    }

    boolean cancel(boolean stopTentativeBridge) {
        WifiPairingVerifier.CancelResult canceled = verifier.cancelWithResult();
        AudioBridgeService svc = host.getBridgeService();
        if (svc != null) {
            if (stopTentativeBridge && canceled.wasVerifying) {
                svc.stopBridge();
            }
            if (canceled.canceledAttemptId > 0L) {
                svc.clearPendingWifiPsk(canceled.canceledAttemptId);
            }
        }
        return canceled.wasVerifying;
    }

    private void onVerificationTimedOut(long attemptId) {
        if (!host.isUiAlive()) {
            AudioBridgeService svc = host.getBridgeService();
            if (svc != null) {
                svc.clearPendingWifiPsk(attemptId);
            }
            return;
        }
        handleVerificationFailure(attemptId, WatchStrings.pairingErrTimeout());
    }

    private void handleVerificationFailure(long attemptId, String errorMessage) {
        AudioBridgeService svc = host.getBridgeService();
        if (svc != null) {
            svc.stopBridge();
            svc.clearPendingWifiPsk(attemptId);
        }
        if (host.isPairingViewVisible()) {
            host.onShowError(errorMessage, true);
        }
    }
}
