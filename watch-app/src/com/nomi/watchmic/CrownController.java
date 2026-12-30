package com.nomi.watchmic;

/**
 * Pure JVM-testable controller for rotary crown mic-gain debouncing,
 * clamped-tick gating, and crown haptic rate-limiting.
 */
final class CrownController {

    static final long MIC_GAIN_SAVE_DELAY_MS = 350L;
    static final long CROWN_HAPTIC_MIN_INTERVAL_MS = 35L;
    static final long CROWN_HAPTIC_DURATION_MS = 10L;
    static final int CROWN_HAPTIC_AMPLITUDE = 85;

    interface Scheduler {
        void cancel(Runnable task);
        void postDelayed(Runnable task, long delayMs);
    }

    interface GainWriter {
        void writeMicGain(float gain);
    }

    interface Clock {
        long uptimeMillis();
    }

    interface HapticDispatcher {
        void dispatchOneShot(long durationMs, int amplitude);
    }

    interface GainHudCallback {
        void showGainHud(float gain, float norm01);
    }

    interface VolumeHudCallback {
        void showVolumeHud(float volume01);
    }

    private final Scheduler scheduler;
    private final GainWriter gainWriter;
    private final Clock clock;
    private final HapticDispatcher hapticDispatcher;
    private final long micGainSaveDelayMs;
    private final long minHapticIntervalMs;

    private boolean micGainDirty = false;
    private float pendingMicGain = AudioBridgeService.DEFAULT_MIC_GAIN;
    private long lastCrownHapticMs = Long.MIN_VALUE;

    private final Runnable flushMicGainRunnable = this::flushPendingMicGain;

    CrownController(
            Scheduler scheduler,
            GainWriter gainWriter,
            Clock clock,
            HapticDispatcher hapticDispatcher) {
        this(scheduler, gainWriter, clock, hapticDispatcher,
                MIC_GAIN_SAVE_DELAY_MS, CROWN_HAPTIC_MIN_INTERVAL_MS);
    }

    CrownController(
            Scheduler scheduler,
            GainWriter gainWriter,
            Clock clock,
            HapticDispatcher hapticDispatcher,
            long micGainSaveDelayMs,
            long minHapticIntervalMs) {
        this.scheduler = scheduler;
        this.gainWriter = gainWriter;
        this.clock = clock;
        this.hapticDispatcher = hapticDispatcher;
        this.micGainSaveDelayMs = Math.max(0L, micGainSaveDelayMs);
        this.minHapticIntervalMs = Math.max(0L, minHapticIntervalMs);
    }

    static float normalizeMicGain(float gain) {
        float clamped = AudioBridgeService.clampMicGain(gain);
        return (clamped - AudioBridgeService.MIC_GAIN_MIN)
                / (AudioBridgeService.MIC_GAIN_MAX - AudioBridgeService.MIC_GAIN_MIN);
    }

    /**
     * Handles a mic-gain rotary crown tick.
     * Skips haptics, preference writes, and HUD refreshes when gain is unchanged (clamped).
     *
     * @return true if the gain changed and HUD/save/haptic handling ran; false if clamped.
     */
    boolean handleMicGainTick(float beforeGain, float afterGain, GainHudCallback hudCallback) {
        if (Float.compare(beforeGain, afterGain) == 0) {
            return false;
        }
        triggerCrownHaptic();
        scheduleMicGainSave(afterGain);
        if (hudCallback != null) {
            hudCallback.showGainHud(afterGain, normalizeMicGain(afterGain));
        }
        return true;
    }

    /**
     * Handles a Wi-Fi duplex speaker-volume rotary crown tick.
     * Skips haptics and HUD refreshes when volume is unchanged/clamped (represented as NaN).
     *
     * @return true if the volume changed and HUD/haptic handling ran; false if clamped.
     */
    boolean handleSpeakerVolumeTick(float volumeOrNaN, VolumeHudCallback hudCallback) {
        if (Float.isNaN(volumeOrNaN)) {
            return false;
        }
        triggerCrownHaptic();
        if (hudCallback != null) {
            hudCallback.showVolumeHud(volumeOrNaN);
        }
        return true;
    }

    /**
     * Dispatches a rate-limited mechanical crown ratchet tick if enough time has elapsed
     * since the previous crown tick.
     *
     * @return true if a haptic tick was dispatched; false if rate-limited.
     */
    boolean triggerCrownHaptic() {
        long now = clock.uptimeMillis();
        if (lastCrownHapticMs != Long.MIN_VALUE && (now - lastCrownHapticMs) < minHapticIntervalMs) {
            return false;
        }
        lastCrownHapticMs = now;
        if (hapticDispatcher != null) {
            hapticDispatcher.dispatchOneShot(CROWN_HAPTIC_DURATION_MS, CROWN_HAPTIC_AMPLITUDE);
        }
        return true;
    }

    void scheduleMicGainSave(float gain) {
        pendingMicGain = gain;
        micGainDirty = true;
        scheduler.cancel(flushMicGainRunnable);
        scheduler.postDelayed(flushMicGainRunnable, micGainSaveDelayMs);
    }

    /**
     * Cancels any pending debounce timer and writes the dirty mic gain immediately if present.
     *
     * @return true if a dirty mic gain was flushed; false if nothing was pending.
     */
    boolean flushPendingMicGain() {
        scheduler.cancel(flushMicGainRunnable);
        if (!micGainDirty) {
            return false;
        }
        micGainDirty = false;
        float gainToWrite = pendingMicGain;
        if (gainWriter != null) {
            gainWriter.writeMicGain(gainToWrite);
        }
        return true;
    }

    void cancelPending() {
        scheduler.cancel(flushMicGainRunnable);
    }

    boolean isMicGainDirty() {
        return micGainDirty;
    }

    float getPendingMicGain() {
        return pendingMicGain;
    }
}
