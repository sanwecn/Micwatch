package com.nomi.watchmic;

/**
 * Pure-JVM barometric pressure-pulse detector tuned to the Mi Watch TDK-InvenSense icp101xx
 * barometer (25 Hz, 0.01 Pa resolution, 0.010 mA, quiet-room std ~0.61 Pa).
 *
 * Detects indoor room door open/close Helmholtz pressure pulses (typically 3-15 Pa over
 * 0.15-1.5 s) while ignoring slow weather/HVAC drift and single-sample quantization spikes.
 * Zero per-sample heap allocations in the hot path (only allocates Event when triggered).
 */
public final class BarometerDoorDetector {
    public static final double THRESHOLD_LOW_SENSITIVITY_PA = 5.0;
    public static final double THRESHOLD_MEDIUM_SENSITIVITY_PA = 3.2;
    public static final double THRESHOLD_HIGH_SENSITIVITY_PA = 2.0;
    public static final double DEFAULT_MIN_THRESHOLD_PA = THRESHOLD_MEDIUM_SENSITIVITY_PA;
    public static final double DEFAULT_SNR_MULTIPLIER = 4.5;
    public static final double DEFAULT_NOISE_FLOOR_PA = 0.60;
    public static final double DEFAULT_MAX_NOISE_PA = 4.0;
    public static final long DEFAULT_WARMUP_MS = 2000L;
    public static final long DEFAULT_COOLDOWN_MS = 4000L;
    public static final int DEFAULT_CONFIRM_SAMPLES = 3;
    public static final long MAX_SAMPLE_GAP_MS = 5000L;

    public static final class Event {
        public final int kind;
        public final int deltaDeciPa;
        public final int noiseDeciPa;
        public final int durationMs;

        public Event(int kind, int deltaDeciPa, int noiseDeciPa, int durationMs) {
            this.kind = kind;
            this.deltaDeciPa = deltaDeciPa;
            this.noiseDeciPa = noiseDeciPa;
            this.durationMs = durationMs;
        }
    }

    private double minThresholdPa;
    private double snrMultiplier;
    private final long warmupMs;
    private final long cooldownMs;
    private final int confirmSamples;

    private boolean initialized = false;
    private long startMs = 0L;
    private long lastSampleMs = 0L;
    private long lastTriggerMs = Long.MIN_VALUE / 4L;
    private int warmupSampleCount = 0;

    private double baselinePa = 0.0;
    private double fastPa = 0.0;
    private double noiseMadPa = DEFAULT_NOISE_FLOOR_PA;

    private int activeSign = 0;
    private int consecutiveAbove = 0;
    private long pulseStartMs = 0L;
    private long freezeStartMs = 0L;
    private double pulsePeakDeltaPa = 0.0;

    // Interval-keyed decay factor cache (skips Math.exp() on steady 40 ms barometer ticks)
    private long cachedDtMs = -1L;
    private double cachedFastAlpha = 0.0;
    private boolean cachedSteadyAlphasValid = false;
    private double cachedBaseAlpha = 0.0;
    private double cachedNoiseAlpha = 0.0;
    private int expComputeCount = 0;

    public BarometerDoorDetector() {
        this(DEFAULT_MIN_THRESHOLD_PA, DEFAULT_SNR_MULTIPLIER, DEFAULT_WARMUP_MS,
                DEFAULT_COOLDOWN_MS, DEFAULT_CONFIRM_SAMPLES);
    }

    public BarometerDoorDetector(
            double minThresholdPa,
            double snrMultiplier,
            long warmupMs,
            long cooldownMs,
            int confirmSamples) {
        this.minThresholdPa = Math.max(1.0, minThresholdPa);
        this.snrMultiplier = Math.max(2.0, snrMultiplier);
        this.warmupMs = Math.max(200L, warmupMs);
        this.cooldownMs = Math.max(500L, cooldownMs);
        this.confirmSamples = Math.max(2, confirmSamples);
    }

    public static double thresholdPaForSensitivityCode(int sensitivityCode) {
        if (sensitivityCode == Protocol.DOOR_SENSITIVITY_LOW) {
            return THRESHOLD_LOW_SENSITIVITY_PA;
        }
        if (sensitivityCode == Protocol.DOOR_SENSITIVITY_HIGH) {
            return THRESHOLD_HIGH_SENSITIVITY_PA;
        }
        return THRESHOLD_MEDIUM_SENSITIVITY_PA;
    }

    public synchronized void setMinThresholdPa(double minThresholdPa) {
        this.minThresholdPa = Math.max(1.0, minThresholdPa);
    }

    public synchronized double getMinThresholdPa() {
        return minThresholdPa;
    }

    public synchronized void setSensitivityCode(int sensitivityCode) {
        setMinThresholdPa(thresholdPaForSensitivityCode(sensitivityCode));
        if (sensitivityCode == Protocol.DOOR_SENSITIVITY_HIGH) {
            this.snrMultiplier = 3.2;
        } else if (sensitivityCode == Protocol.DOOR_SENSITIVITY_LOW) {
            this.snrMultiplier = 5.5;
        } else {
            this.snrMultiplier = DEFAULT_SNR_MULTIPLIER;
        }
    }

    public synchronized void reset() {
        initialized = false;
        startMs = 0L;
        lastSampleMs = 0L;
        lastTriggerMs = Long.MIN_VALUE / 4L;
        warmupSampleCount = 0;
        baselinePa = 0.0;
        fastPa = 0.0;
        noiseMadPa = DEFAULT_NOISE_FLOOR_PA;
        freezeStartMs = 0L;
        cachedDtMs = -1L;
        cachedFastAlpha = 0.0;
        cachedSteadyAlphasValid = false;
        cachedBaseAlpha = 0.0;
        cachedNoiseAlpha = 0.0;
        expComputeCount = 0;
        resetCandidate();
    }

    synchronized int getExpComputeCountForTest() {
        return expComputeCount;
    }

    private void resetCandidate() {
        activeSign = 0;
        consecutiveAbove = 0;
        pulseStartMs = 0L;
        pulsePeakDeltaPa = 0.0;
    }

    public static final class Snapshot {
        public boolean initialized;
        public double currentDeltaPa;
        public double baselinePa;
        public double currentThresholdPa;
    }

    public synchronized boolean isInitialized() {
        return initialized;
    }

    public synchronized double getCurrentDeltaPa() {
        return initialized ? (fastPa - baselinePa) : 0.0;
    }

    public synchronized double getBaselinePa() {
        return baselinePa;
    }

    public synchronized double getCurrentThresholdPa() {
        return Math.max(minThresholdPa, noiseMadPa * snrMultiplier);
    }

    public synchronized void readSnapshot(Snapshot out) {
        if (out == null) {
            return;
        }
        out.initialized = initialized;
        out.currentDeltaPa = initialized ? (fastPa - baselinePa) : 0.0;
        out.baselinePa = baselinePa;
        out.currentThresholdPa = Math.max(minThresholdPa, noiseMadPa * snrMultiplier);
    }

    /**
     * Feeds a barometric pressure reading in hPa (as delivered by Android Sensor.TYPE_PRESSURE)
     * and returns an Event if a confirmed door pressure pulse is detected.
     */
    public synchronized Event onSampleHpa(float pressureHpa, long nowMs) {
        if (!Float.isFinite(pressureHpa) || pressureHpa < 300.0f || pressureHpa > 1200.0f) {
            return null;
        }
        double pressurePa = pressureHpa * 100.0;
        if (!initialized || (nowMs - lastSampleMs) > MAX_SAMPLE_GAP_MS || nowMs < lastSampleMs) {
            initialized = true;
            startMs = nowMs;
            lastSampleMs = nowMs;
            warmupSampleCount = 1;
            baselinePa = pressurePa;
            fastPa = pressurePa;
            noiseMadPa = DEFAULT_NOISE_FLOOR_PA;
            freezeStartMs = 0L;
            resetCandidate();
            return null;
        }

        long dtMs = nowMs - lastSampleMs;
        double dtSec = Math.max(0.005, dtMs / 1000.0);
        lastSampleMs = nowMs;
        warmupSampleCount++;

        // Light 2-sample smoothing (tau=0.06s) suppresses single-sample quantization spikes
        if (dtMs != cachedDtMs) {
            cachedDtMs = dtMs;
            cachedFastAlpha = 1.0 - Math.exp(-dtSec / 0.06);
            expComputeCount++;
            cachedSteadyAlphasValid = false;
        }
        double fastAlpha = cachedFastAlpha;
        fastPa += (pressurePa - fastPa) * fastAlpha;

        double deltaPa = fastPa - baselinePa;
        double absDelta = Math.abs(deltaPa);
        double thresholdPa = getCurrentThresholdPa();

        boolean warmedUp = (nowMs - startMs) >= warmupMs && warmupSampleCount >= 12;
        boolean inPulse = (absDelta > Math.max(1.2, thresholdPa * 0.65));

        if (!warmedUp) {
            // Fast baseline convergence during warmup
            double warmAlpha = 1.0 - Math.exp(-dtSec / 0.8);
            expComputeCount++;
            baselinePa += (pressurePa - baselinePa) * warmAlpha;
            double rawErr = Math.abs(pressurePa - baselinePa);
            double noiseAlpha = 1.0 - Math.exp(-dtSec / 2.0);
            expComputeCount++;
            noiseMadPa = clampNoise(noiseMadPa + (rawErr - noiseMadPa) * noiseAlpha);
            resetCandidate();
            return null;
        }

        // During post-trigger cooldown, fast-track baseline to the new room pressure so a
        // permanent step (lifting the watch or leaving a door/window open) never re-triggers.
        boolean inCooldown = (nowMs - lastTriggerMs) < cooldownMs;
        if (inCooldown) {
            double recoverAlpha = 1.0 - Math.exp(-dtSec / 0.5);
            expComputeCount++;
            baselinePa += (fastPa - baselinePa) * recoverAlpha;
            freezeStartMs = 0L;
            resetCandidate();
            return null;
        }

        // Freeze slow baseline only briefly (<= 1.5s) while a real door pulse peaks; if pressure
        // stays offset longer than 1.5s (e.g. steady altitude/HVAC change), re-converge cleanly.
        if (inPulse) {
            if (freezeStartMs == 0L) {
                freezeStartMs = nowMs;
            }
            if ((nowMs - freezeStartMs) > 1500L) {
                double reanchorAlpha = 1.0 - Math.exp(-dtSec / 1.0);
                expComputeCount++;
                baselinePa += (fastPa - baselinePa) * reanchorAlpha;
            }
        } else {
            freezeStartMs = 0L;
            if (!cachedSteadyAlphasValid) {
                cachedBaseAlpha = 1.0 - Math.exp(-dtSec / 6.0);
                cachedNoiseAlpha = 1.0 - Math.exp(-dtSec / 10.0);
                expComputeCount += 2;
                cachedSteadyAlphasValid = true;
            }
            double baseAlpha = cachedBaseAlpha;
            baselinePa += (pressurePa - baselinePa) * baseAlpha;
            double rawErr = Math.abs(pressurePa - baselinePa);
            double noiseAlpha = cachedNoiseAlpha;
            noiseMadPa = clampNoise(noiseMadPa + (rawErr - noiseMadPa) * noiseAlpha);
        }

        if (absDelta >= thresholdPa) {
            int sign = (deltaPa < 0.0) ? -1 : 1;
            if (sign != activeSign) {
                activeSign = sign;
                consecutiveAbove = 1;
                pulseStartMs = nowMs;
                pulsePeakDeltaPa = deltaPa;
            } else {
                consecutiveAbove++;
                if (Math.abs(deltaPa) > Math.abs(pulsePeakDeltaPa)) {
                    pulsePeakDeltaPa = deltaPa;
                }
            }

            if (consecutiveAbove >= confirmSamples) {
                lastTriggerMs = nowMs;
                int kind = (pulsePeakDeltaPa < 0.0)
                        ? Protocol.DOOR_KIND_OPEN_DROP
                        : Protocol.DOOR_KIND_CLOSE_RISE;
                int deltaDeciPa = (int) Math.round(pulsePeakDeltaPa * 10.0);
                int noiseDeciPa = (int) Math.round(noiseMadPa * 10.0);
                int durationMs = (int) Math.max(40L, Math.min(60000L, nowMs - pulseStartMs));
                baselinePa = fastPa;
                freezeStartMs = 0L;
                resetCandidate();
                return new Event(kind, deltaDeciPa, noiseDeciPa, durationMs);
            }
        } else {
            resetCandidate();
        }
        return null;
    }

    private static double clampNoise(double val) {
        if (val < DEFAULT_NOISE_FLOOR_PA) return DEFAULT_NOISE_FLOOR_PA;
        if (val > DEFAULT_MAX_NOISE_PA) return DEFAULT_MAX_NOISE_PA;
        return val;
    }
}
