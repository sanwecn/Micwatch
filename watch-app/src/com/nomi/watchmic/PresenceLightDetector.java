package com.nomi.watchmic;

/**
 * Pure-Java ambient light presence detector tuned for desk-mounted Wear OS watches
 * (e.g. Mi Watch Lite-On LTR-308 at ~2.2-5 Hz on-change sampling).
 *
 * Detects two sudden illumination transitions while ignoring slow daylight/cloud drift:
 *   1. LIGHT_DROP: person approaching desk / casting shadow / hand hover over watch face
 *   2. LIGHT_RISE: room light or desk lamp turned on (works even from 0 lux dark room)
 *
 * All timing uses caller-supplied monotonic milliseconds for deterministic unit testing.
 */
public final class PresenceLightDetector {

    public static final class Event {
        public final int reason;
        public final int baselineLux;
        public final int currentLux;

        public Event(int reason, int baselineLux, int currentLux) {
            this.reason = reason;
            this.baselineLux = baselineLux;
            this.currentLux = currentLux;
        }
    }

    static final long WARMUP_MS = 1200L;
    static final long COOLDOWN_MS = 3000L;
    static final float MIN_DROP_BASELINE_LUX = 18.0f;
    static final float DROP_RATIO_THRESHOLD = 0.55f; // >= 45% sudden drop
    static final float DROP_MIN_ABS_LUX = 12.0f;
    static final float RISE_RATIO_THRESHOLD = 1.80f; // >= +80% sudden rise
    static final float RISE_MIN_ABS_LUX = 25.0f;
    static final float BASELINE_TAU_MS = 6000.0f;
    static final float COOLDOWN_TAU_MS = 400.0f;
    static final float MAX_CLAMP_LUX = 65535.0f;

    private boolean initialized = false;
    private float baselineLux = 0f;
    private float currentLux = 0f;
    private long initTimeMs = 0L;
    private long lastSampleMs = 0L;
    private long cooldownUntilMs = 0L;

    public synchronized void reset() {
        initialized = false;
        baselineLux = 0f;
        currentLux = 0f;
        initTimeMs = 0L;
        lastSampleMs = 0L;
        cooldownUntilMs = 0L;
    }

    public static final class Snapshot {
        public boolean initialized;
        public float currentLux;
        public float baselineLux;
    }

    public synchronized float getCurrentLux() {
        return currentLux;
    }

    public synchronized float getBaselineLux() {
        return baselineLux;
    }

    public synchronized boolean isInitialized() {
        return initialized;
    }

    public synchronized void readSnapshot(Snapshot out) {
        if (out == null) {
            return;
        }
        out.initialized = initialized;
        out.currentLux = currentLux;
        out.baselineLux = baselineLux;
    }

    /**
     * Feeds one ambient light reading (in lux) at monotonic timestamp {@code nowMs}.
     * Returns an {@link Event} when a sudden human-presence light transition occurs, else null.
     */
    public synchronized Event onSample(float rawLux, long nowMs) {
        if (Float.isNaN(rawLux) || Float.isInfinite(rawLux) || rawLux < 0f) {
            return null;
        }
        float lux = Math.min(rawLux, MAX_CLAMP_LUX);
        currentLux = lux;

        if (!initialized) {
            initialized = true;
            baselineLux = lux;
            initTimeMs = nowMs;
            lastSampleMs = nowMs;
            cooldownUntilMs = 0L;
            return null;
        }

        long dtMs = Math.max(0L, nowMs - lastSampleMs);
        lastSampleMs = nowMs;

        // Warmup window: converge baseline before arming triggers
        if (nowMs - initTimeMs < WARMUP_MS) {
            baselineLux = emaUpdate(baselineLux, lux, dtMs, COOLDOWN_TAU_MS);
            return null;
        }

        // Refractory cooldown after firing: suppress bounce (e.g. hand lifting away) while
        // fast-tracking baseline back to the steady ambient light level.
        if (nowMs < cooldownUntilMs) {
            baselineLux = emaUpdate(baselineLux, lux, dtMs, COOLDOWN_TAU_MS);
            return null;
        }

        float base = baselineLux;
        boolean suddenDrop = (base >= MIN_DROP_BASELINE_LUX)
                && ((base - lux) >= DROP_MIN_ABS_LUX)
                && (lux <= base * DROP_RATIO_THRESHOLD);

        boolean suddenRise = ((lux - base) >= RISE_MIN_ABS_LUX)
                && (base < 15.0f || lux >= base * RISE_RATIO_THRESHOLD);

        if (suddenDrop || suddenRise) {
            int reason = suddenDrop
                    ? Protocol.PRESENCE_REASON_LIGHT_DROP
                    : Protocol.PRESENCE_REASON_LIGHT_RISE;
            int snapBase = clampLuxInt(base);
            int snapCurr = clampLuxInt(lux);
            baselineLux = lux;
            cooldownUntilMs = nowMs + COOLDOWN_MS;
            return new Event(reason, snapBase, snapCurr);
        }

        // Smoothly track slow ambient drift (sunlight / clouds / gradual lamp dimming).
        baselineLux = emaUpdate(base, lux, dtMs, BASELINE_TAU_MS);
        return null;
    }

    private static float emaUpdate(float current, float target, long dtMs, float tauMs) {
        if (dtMs <= 0L) {
            return current;
        }
        float alpha = 1.0f - (float) Math.exp(-((double) dtMs / (double) tauMs));
        if (alpha < 0f) alpha = 0f;
        if (alpha > 1f) alpha = 1f;
        return current + alpha * (target - current);
    }

    private static int clampLuxInt(float lux) {
        int rounded = Math.round(lux);
        if (rounded < 0) return 0;
        if (rounded > 65535) return 65535;
        return rounded;
    }
}
