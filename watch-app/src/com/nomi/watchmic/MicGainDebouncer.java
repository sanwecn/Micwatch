package com.nomi.watchmic;

/**
 * Debounces rotary-crown mic gain preference writes with explicit flush/cancel hooks
 * for Activity lifecycle transitions (onPause / onStop / onDestroy).
 */
final class MicGainDebouncer {

    static final long SAVE_DELAY_MS = 350L;

    interface Scheduler {
        void cancel(Runnable task);
        void postDelayed(Runnable task, long delayMs);
    }

    interface GainWriter {
        void writeMicGain(float gain);
    }

    private final Scheduler scheduler;
    private final GainWriter gainWriter;
    private final long saveDelayMs;

    private boolean dirty = false;
    private float pendingGain = AudioBridgeService.DEFAULT_MIC_GAIN;
    private final Runnable flushRunnable = this::flush;

    MicGainDebouncer(Scheduler scheduler, GainWriter gainWriter) {
        this(scheduler, gainWriter, SAVE_DELAY_MS);
    }

    MicGainDebouncer(Scheduler scheduler, GainWriter gainWriter, long saveDelayMs) {
        this.scheduler = scheduler;
        this.gainWriter = gainWriter;
        this.saveDelayMs = Math.max(0L, saveDelayMs);
    }

    void schedule(float gain) {
        pendingGain = gain;
        dirty = true;
        scheduler.cancel(flushRunnable);
        scheduler.postDelayed(flushRunnable, saveDelayMs);
    }

    boolean flush() {
        scheduler.cancel(flushRunnable);
        if (!dirty) {
            return false;
        }
        dirty = false;
        if (gainWriter != null) {
            gainWriter.writeMicGain(pendingGain);
        }
        return true;
    }

    void cancel() {
        scheduler.cancel(flushRunnable);
    }

    boolean isDirty() {
        return dirty;
    }

    float getPendingGain() {
        return pendingGain;
    }
}
