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

    boolean isCurrentAttempt(long attemptId) {
        return attemptId > 0L && attemptId == currentAttemptId && state != State.IDLE;
    }

    Mode getTargetMode() {
        return targetMode;
    }

    long beginDeriving(Mode desiredMode) {
        if (state != State.IDLE) {
            return 0L;
        }
        clearTimeoutLocked();
        currentAttemptId++;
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

    Mode onHandshakeConfirmed() {
        if (state != State.VERIFYING) {
            return Mode.NONE;
        }
        clearTimeoutLocked();
        Mode confirmed = targetMode;
        state = State.IDLE;
        targetMode = Mode.NONE;
        currentAttemptId++;
        return confirmed;
    }

    boolean onKeyMismatch() {
        if (state != State.VERIFYING) {
            return false;
        }
        clearTimeoutLocked();
        state = State.IDLE;
        targetMode = Mode.NONE;
        currentAttemptId++;
        return true;
    }

    /**
     * Cancels any active derivation or handshake verification attempt and invalidates its attemptId.
     *
     * @return true if the verifier was in VERIFYING state (so caller should stop the tentative Wi-Fi bridge)
     */
    boolean cancel() {
        boolean wasVerifying = (state == State.VERIFYING);
        clearTimeoutLocked();
        state = State.IDLE;
        targetMode = Mode.NONE;
        currentAttemptId++;
        return wasVerifying;
    }

    private void handleTimeout(long expectedAttemptId) {
        if (state != State.VERIFYING || expectedAttemptId != currentAttemptId) {
            return;
        }
        pendingTimeoutTask = null;
        state = State.IDLE;
        targetMode = Mode.NONE;
        currentAttemptId++;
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
