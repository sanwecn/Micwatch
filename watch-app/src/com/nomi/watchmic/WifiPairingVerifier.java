package com.nomi.watchmic;

/**
 * Pure JVM-testable state machine for watch-side Wi-Fi pairing handshake verification.
 *
 * Lifecycle:
 *   IDLE --beginDeriving(mode)--> DERIVING --onDeriveSucceeded(id)--> VERIFYING (timeout armed)
 *   VERIFYING --onHandshakeConfirmed()--> IDLE (returns confirmed target Mode; caller commits PSK)
 *   VERIFYING --onKeyMismatch() / timeout--> IDLE (caller stops bridge, rolls back transient PSK, shows error)
 *   DERIVING / VERIFYING --cancel()--> IDLE (invalidates attemptId, cancels timeout; caller rolls back PSK)
 */
final class WifiPairingVerifier {

    static final long DEFAULT_TIMEOUT_MS = 10_000L;

    enum State {
        IDLE,
        DERIVING,
        VERIFYING
    }

    interface Scheduler {
        void cancel(Runnable task);
        void postDelayed(Runnable task, long delayMs);
    }

    interface TimeoutListener {
        void onVerificationTimedOut(long attemptId);
    }

    static final class CancelResult {
        final long canceledAttemptId;
        final boolean wasVerifying;

        CancelResult(long canceledAttemptId, boolean wasVerifying) {
            this.canceledAttemptId = canceledAttemptId;
            this.wasVerifying = wasVerifying;
        }
    }

    private final Scheduler scheduler;
    private final TimeoutListener timeoutListener;
    private final long timeoutMs;

    private State state = State.IDLE;
    private long currentAttemptId = 0L;
    private Mode targetMode = Mode.NONE;
    private Runnable pendingTimeoutTask;

    WifiPairingVerifier(Scheduler scheduler, TimeoutListener timeoutListener) {
        this(scheduler, timeoutListener, DEFAULT_TIMEOUT_MS);
    }

    WifiPairingVerifier(Scheduler scheduler, TimeoutListener timeoutListener, long timeoutMs) {
        this.scheduler = scheduler;
        this.timeoutListener = timeoutListener;
        this.timeoutMs = timeoutMs > 0L ? timeoutMs : DEFAULT_TIMEOUT_MS;
    }

    State getState() {
        return state;
    }

    boolean isActive() {
        return state != State.IDLE;
    }

    boolean isVerifying() {
        return state == State.VERIFYING;
    }

    long getCurrentAttemptId() {
        return state != State.IDLE ? currentAttemptId : 0L;
    }

    boolean isCurrentAttempt(long attemptId) {
        return attemptId > 0L && attemptId == currentAttemptId && state != State.IDLE;
    }

    boolean isVerifyingAttempt(long attemptId) {
        return attemptId > 0L && attemptId == currentAttemptId && state == State.VERIFYING;
    }

    Mode getTargetMode() {
        return targetMode;
    }

    long beginDeriving(Mode desiredMode) {
        return beginDeriving(desiredMode, currentAttemptId + 1L);
    }

    long beginDeriving(Mode desiredMode, long attemptId) {
        if (state != State.IDLE || attemptId <= 0L || attemptId <= currentAttemptId) {
            return 0L;
        }
        clearTimeoutLocked();
        currentAttemptId = attemptId;
        targetMode = (desiredMode != null && desiredMode != Mode.NONE) ? desiredMode : Mode.WIFI;
        state = State.DERIVING;
        return currentAttemptId;
    }

    boolean onDeriveSucceeded(long attemptId) {
        if (state != State.DERIVING || attemptId != currentAttemptId) {
            return false;
        }
        state = State.VERIFYING;
        final long expectedId = attemptId;
        clearTimeoutLocked();
        pendingTimeoutTask = () -> handleTimeout(expectedId);
        if (scheduler != null) {
            scheduler.postDelayed(pendingTimeoutTask, timeoutMs);
        }
        return true;
    }

    boolean onDeriveFailed(long attemptId) {
        if (state != State.DERIVING || attemptId != currentAttemptId) {
            return false;
        }
        clearTimeoutLocked();
        state = State.IDLE;
        targetMode = Mode.NONE;
        return true;
    }

    Mode onHandshakeConfirmed(long attemptId) {
        if (!isVerifyingAttempt(attemptId)) {
            return Mode.NONE;
        }
        clearTimeoutLocked();
        Mode confirmed = targetMode;
        state = State.IDLE;
        targetMode = Mode.NONE;
        return confirmed;
    }

    boolean onCommitFailed(long attemptId) {
        if (!isVerifyingAttempt(attemptId)) {
            return false;
        }
        clearTimeoutLocked();
        state = State.IDLE;
        targetMode = Mode.NONE;
        return true;
    }

    boolean onKeyMismatch(long attemptId) {
        if (!isVerifyingAttempt(attemptId)) {
            return false;
        }
        clearTimeoutLocked();
        state = State.IDLE;
        targetMode = Mode.NONE;
        return true;
    }

    /**
     * Cancels any active derivation or handshake verification attempt and invalidates its attemptId.
     *
     * @return the canceled attemptId (0 if idle) and whether the verifier was in VERIFYING state
     */
    CancelResult cancelWithResult() {
        long canceledId = (state != State.IDLE) ? currentAttemptId : 0L;
        boolean wasVerifying = (state == State.VERIFYING);
        clearTimeoutLocked();
        state = State.IDLE;
        targetMode = Mode.NONE;
        return new CancelResult(canceledId, wasVerifying);
    }

    /**
     * Cancels any active derivation or handshake verification attempt and invalidates its attemptId.
     *
     * @return true if the verifier was in VERIFYING state (so caller should stop the tentative Wi-Fi bridge)
     */
    boolean cancel() {
        return cancelWithResult().wasVerifying;
    }

    private void handleTimeout(long expectedAttemptId) {
        if (state != State.VERIFYING || expectedAttemptId != currentAttemptId) {
            return;
        }
        pendingTimeoutTask = null;
        state = State.IDLE;
        targetMode = Mode.NONE;
        if (timeoutListener != null) {
            timeoutListener.onVerificationTimedOut(expectedAttemptId);
        }
    }

    private void clearTimeoutLocked() {
        if (pendingTimeoutTask != null) {
            if (scheduler != null) {
                scheduler.cancel(pendingTimeoutTask);
            }
            pendingTimeoutTask = null;
        }
    }
}
