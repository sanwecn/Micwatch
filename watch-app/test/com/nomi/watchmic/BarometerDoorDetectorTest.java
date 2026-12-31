package com.nomi.watchmic;

import java.nio.charset.StandardCharsets;

public final class BarometerDoorDetectorTest {

    private static void feedQuietRoom(BarometerDoorDetector det, long startMs, int count, float baseHpa) {
        // Deterministic pseudo-noise around +/-0.8 Pa (matches real icp101xx quiet std=0.61 Pa)
        double[] noisePa = {0.5, -0.4, 0.7, -0.6, 0.2, -0.8, 0.4, -0.3, 0.6, -0.5};
        for (int i = 0; i < count; i++) {
            float hpa = (float) (baseHpa + noisePa[i % noisePa.length] / 100.0);
            BarometerDoorDetector.Event ev = det.onSampleHpa(hpa, startMs + i * 40L);
            TestSupport.assertTrue("Quiet room must not false-trigger at i=" + i, ev == null);
        }
    }

    private static void testQuietRoomAndSlowDriftNeverTrigger() {
        BarometerDoorDetector det = new BarometerDoorDetector();
        long t = 1000L;
        // 30 seconds of quiet room + slow weather drift (+12 Pa over 30s = 0.4 Pa/s)
        for (int i = 0; i < 750; i++) {
            double driftPa = i * 0.016;
            double ripplePa = ((i % 2 == 0) ? 0.55 : -0.55);
            float hpa = (float) (1004.90 + (driftPa + ripplePa) / 100.0);
            BarometerDoorDetector.Event ev = det.onSampleHpa(hpa, t + i * 40L);
            TestSupport.assertTrue("Slow weather drift must not trigger at i=" + i, ev == null);
        }
    }

    private static void testSingleSampleGlitchRejected() {
        BarometerDoorDetector det = new BarometerDoorDetector();
        long t = 1000L;
        feedQuietRoom(det, t, 80, 1004.90f); // 3.2 s warmup
        t += 80L * 40L;

        // Single-sample +8 Pa quantization spike must NOT trigger
        TestSupport.assertTrue("Single spike must not trigger", det.onSampleHpa(1004.98f, t) == null);
        TestSupport.assertTrue("Return to baseline must not trigger", det.onSampleHpa(1004.90f, t + 40L) == null);
        TestSupport.assertTrue("Steady after spike must not trigger", det.onSampleHpa(1004.90f, t + 80L) == null);
    }

    private static void testDoorOpenDropAndCooldown() {
        BarometerDoorDetector det = new BarometerDoorDetector();
        long t = 1000L;
        feedQuietRoom(det, t, 80, 1004.90f);
        t += 80L * 40L;

        // Simulate door pulling open: -6.5 Pa Helmholtz negative pulse lasting 320 ms (8 samples)
        BarometerDoorDetector.Event triggered = null;
        double[] pulsePa = {-2.5, -4.8, -6.2, -6.5, -5.8, -4.1, -2.0, -0.5};
        for (int i = 0; i < pulsePa.length; i++) {
            float hpa = (float) (1004.90 + pulsePa[i] / 100.0);
            BarometerDoorDetector.Event ev = det.onSampleHpa(hpa, t + i * 40L);
            if (ev != null) {
                TestSupport.assertTrue("Single door pulse must trigger only once", triggered == null);
                triggered = ev;
            }
        }
        TestSupport.assertTrue("Door open pulse (-6.5 Pa) must trigger", triggered != null);
        TestSupport.assertEquals("Drop pulse kind", Protocol.DOOR_KIND_OPEN_DROP, triggered.kind);
        TestSupport.assertTrue(
                "Expected negative delta <= -32 dPa, got " + triggered.deltaDeciPa,
                triggered.deltaDeciPa <= -32);

        // Immediate rebound/close within 1 second must be suppressed by 4s cooldown
        t += pulsePa.length * 40L + 400L;
        for (int i = 0; i < 6; i++) {
            BarometerDoorDetector.Event ev = det.onSampleHpa(1004.97f, t + i * 40L);
            TestSupport.assertTrue("Cooldown must suppress immediate second pulse", ev == null);
        }

        // After 5 seconds of quiet settling, a door close (+7.0 Pa) must trigger
        t += 6L * 40L;
        feedQuietRoom(det, t, 130, 1004.90f);
        t += 130L * 40L;

        BarometerDoorDetector.Event closeEvt = null;
        for (int i = 0; i < 6; i++) {
            BarometerDoorDetector.Event ev = det.onSampleHpa(1004.97f, t + i * 40L);
            if (ev != null) {
                closeEvt = ev;
                break;
            }
        }
        TestSupport.assertTrue("Door close (+7 Pa) after cooldown must trigger", closeEvt != null);
        TestSupport.assertEquals("Close pulse kind", Protocol.DOOR_KIND_CLOSE_RISE, closeEvt.kind);
        TestSupport.assertTrue("Expected positive delta >= 32 dPa", closeEvt.deltaDeciPa >= 32);
    }

    private static void testProtocolEncodeAndParseRoundTrips() {
        byte[] doorBuf = new byte[16];
        int n = Protocol.encodeDoorEventPayload(doorBuf, 4, Protocol.DOOR_KIND_OPEN_DROP, -64, 6, 240);
        TestSupport.assertEquals("Door payload len", Protocol.DOOR_EVENT_PAYLOAD_LEN, n);
        TestSupport.assertEquals("Door version", (int) Protocol.DOOR_EVENT_VERSION, (int) doorBuf[4]);
        TestSupport.assertEquals("Door kind", Protocol.DOOR_KIND_OPEN_DROP, doorBuf[5] & 0xFF);
        short decodedDelta = (short) (((doorBuf[6] & 0xFF) << 8) | (doorBuf[7] & 0xFF));
        TestSupport.assertEquals("Signed int16 BE deltaDeciPa", -64, (int) decodedDelta);
        int decodedNoise = ((doorBuf[8] & 0xFF) << 8) | (doorBuf[9] & 0xFF);
        TestSupport.assertEquals("Noise deciPa", 6, decodedNoise);
        int decodedDur = ((doorBuf[10] & 0xFF) << 8) | (doorBuf[11] & 0xFF);
        TestSupport.assertEquals("Duration ms", 240, decodedDur);

        // Desk alert parse
        byte[] text = "Build OK!\nLine2".getBytes(StandardCharsets.UTF_8);
        byte[] alert = new byte[Protocol.DESK_ALERT_HEADER_LEN + text.length];
        alert[0] = Protocol.DESK_ALERT_VERSION;
        alert[1] = (byte) Protocol.DESK_ALERT_SUCCESS;
        alert[2] = (byte) text.length;
        System.arraycopy(text, 0, alert, 3, text.length);
        Protocol.DeskAlertPayload parsed = Protocol.parseDeskAlertPayload(alert, 0, alert.length);
        TestSupport.assertTrue("Valid desk alert should parse", parsed != null);
        TestSupport.assertEquals("Desk alert kind", Protocol.DESK_ALERT_SUCCESS, parsed.kind);
        TestSupport.assertEquals("Control chars sanitized", "Build OK! Line2", parsed.label);

        // Acoustic cmd parse
        byte[] cmd = new byte[]{
                Protocol.ACOUSTIC_CMD_VERSION,
                (byte) Protocol.ACOUSTIC_CMD_SET_DOOR_SENTINEL,
                1,
                0
        };
        Protocol.AcousticCmdPayload parsedCmd = Protocol.parseAcousticCmdPayload(cmd, 0, cmd.length);
        TestSupport.assertTrue("Valid acoustic cmd should parse", parsedCmd != null);
        TestSupport.assertEquals("Cmd id", Protocol.ACOUSTIC_CMD_SET_DOOR_SENTINEL, parsedCmd.cmd);
        TestSupport.assertEquals("Cmd arg0", 1, parsedCmd.arg0);
        TestSupport.assertEquals("Cmd arg1", 0, parsedCmd.arg1);

        // Live sensor telemetry 12-byte payload encode
        byte[] live = new byte[16];
        int liveN = Protocol.encodeSensorLivePayload(
                live, 2, Protocol.SENSOR_LIVE_HAS_LIGHT | Protocol.SENSOR_LIVE_HAS_BARO,
                42, 115, -42, 32, 20492);
        TestSupport.assertEquals("Sensor live payload len", Protocol.SENSOR_LIVE_PAYLOAD_LEN, liveN);
        TestSupport.assertEquals("Sensor live version", (int) Protocol.SENSOR_LIVE_VERSION, (int) live[2]);
        TestSupport.assertEquals("Sensor live flags", 3, live[3] & 0xFF);
        int curLux = ((live[4] & 0xFF) << 8) | (live[5] & 0xFF);
        TestSupport.assertEquals("Sensor live curLux", 42, curLux);
        short deltaDpa = (short) (((live[8] & 0xFF) << 8) | (live[9] & 0xFF));
        TestSupport.assertEquals("Sensor live baroDeltaDeciPa", -42, (int) deltaDpa);
        int baseOff = ((live[12] & 0xFF) << 8) | (live[13] & 0xFF);
        TestSupport.assertEquals("Sensor live baroBaseOffset", 20492, baseOff);
    }

    private static void testPermanentPressureStepTriggersOnlyOnce() {
        BarometerDoorDetector det = new BarometerDoorDetector();
        long t = 1000L;
        feedQuietRoom(det, t, 80, 1004.90f);
        t += 80L * 40L;

        // Simulate a permanent -9.5 Pa step (e.g., lifting watch ~80cm or leaving window open)
        // held for 20 full seconds (500 samples at 25 Hz). Must trigger ONCE and NEVER repeat every 4s.
        int triggers = 0;
        for (int i = 0; i < 500; i++) {
            float hpa = (float) (1004.90 - 9.5 / 100.0);
            BarometerDoorDetector.Event ev = det.onSampleHpa(hpa, t + i * 40L);
            if (ev != null) {
                triggers++;
            }
        }
        TestSupport.assertEquals("Permanent pressure step must trigger exactly once", 1, triggers);
        TestSupport.assertTrue(
                "Baseline must re-anchor near new steady pressure",
                Math.abs(det.getCurrentDeltaPa()) < 0.5);
    }

    private static void testSensitivityPresetsAndWireCodes() {
        TestSupport.assertTrue("Low sensitivity maps to 5.0 Pa",
                Math.abs(BarometerDoorDetector.thresholdPaForSensitivityCode(Protocol.DOOR_SENSITIVITY_LOW) - 5.0) < 0.01);
        TestSupport.assertTrue("Medium sensitivity maps to 3.2 Pa",
                Math.abs(BarometerDoorDetector.thresholdPaForSensitivityCode(Protocol.DOOR_SENSITIVITY_MEDIUM) - 3.2) < 0.01);
        TestSupport.assertTrue("High sensitivity maps to 2.0 Pa",
                Math.abs(BarometerDoorDetector.thresholdPaForSensitivityCode(Protocol.DOOR_SENSITIVITY_HIGH) - 2.0) < 0.01);
        TestSupport.assertTrue("Unknown sensitivity code defaults to Medium (3.2 Pa)",
                Math.abs(BarometerDoorDetector.thresholdPaForSensitivityCode(99) - 3.2) < 0.01);

        // Warm up with low-noise baseline (+/-0.2 Pa) so minThresholdPa presets (2.0 / 3.2 / 5.0 Pa) govern triggering
        // -2.6 Pa drop: does NOT trigger at Medium (3.2 Pa), DOES trigger at High (2.0 Pa)
        BarometerDoorDetector medDet = new BarometerDoorDetector();
        medDet.setSensitivityCode(Protocol.DOOR_SENSITIVITY_MEDIUM);
        long t = 1000L;
        for (int i = 0; i < 80; i++) {
            float hpa = (float) (1005.00 + ((i % 2 == 0) ? 0.15 : -0.15) / 100.0);
            medDet.onSampleHpa(hpa, t + i * 40L);
        }
        t += 80L * 40L;
        BarometerDoorDetector.Event medEv = null;
        for (int i = 0; i < 6; i++) {
            BarometerDoorDetector.Event ev = medDet.onSampleHpa((float) (1005.00 - 2.6 / 100.0), t + i * 40L);
            if (ev != null) medEv = ev;
        }
        TestSupport.assertTrue("2.6 Pa drop must not trigger at Medium (3.2 Pa)", medEv == null);

        BarometerDoorDetector highDet = new BarometerDoorDetector();
        highDet.setSensitivityCode(Protocol.DOOR_SENSITIVITY_HIGH);
        TestSupport.assertTrue("High sensitivity sets minThresholdPa to 2.0",
                Math.abs(highDet.getMinThresholdPa() - 2.0) < 0.01);
        t = 1000L;
        for (int i = 0; i < 80; i++) {
            float hpa = (float) (1005.00 + ((i % 2 == 0) ? 0.15 : -0.15) / 100.0);
            highDet.onSampleHpa(hpa, t + i * 40L);
        }
        t += 80L * 40L;
        BarometerDoorDetector.Event highEv = null;
        for (int i = 0; i < 6; i++) {
            BarometerDoorDetector.Event ev = highDet.onSampleHpa((float) (1005.00 - 2.6 / 100.0), t + i * 40L);
            if (ev != null) highEv = ev;
        }
        TestSupport.assertTrue("2.6 Pa drop must trigger at High (2.0 Pa)", highEv != null);

        // -4.0 Pa drop: does NOT trigger at Low (5.0 Pa)
        BarometerDoorDetector lowDet = new BarometerDoorDetector();
        lowDet.setSensitivityCode(Protocol.DOOR_SENSITIVITY_LOW);
        t = 1000L;
        for (int i = 0; i < 80; i++) {
            float hpa = (float) (1005.00 + ((i % 2 == 0) ? 0.15 : -0.15) / 100.0);
            lowDet.onSampleHpa(hpa, t + i * 40L);
        }
        t += 80L * 40L;
        BarometerDoorDetector.Event lowEv = null;
        for (int i = 0; i < 6; i++) {
            BarometerDoorDetector.Event ev = lowDet.onSampleHpa((float) (1005.00 - 4.0 / 100.0), t + i * 40L);
            if (ev != null) lowEv = ev;
        }
        TestSupport.assertTrue("4.0 Pa drop must not trigger at Low (5.0 Pa)", lowEv == null);
    }

    /**
     * Exact uncached reference model mirroring BarometerDoorDetector math without interval caching.
     */
    private static final class UncachedBarometerReference {
        boolean initialized = false;
        long startMs = 0L;
        long lastSampleMs = 0L;
        long lastTriggerMs = Long.MIN_VALUE / 4L;
        int warmupSampleCount = 0;
        double baselinePa = 0.0;
        double fastPa = 0.0;
        double noiseMadPa = BarometerDoorDetector.DEFAULT_NOISE_FLOOR_PA;
        int activeSign = 0;
        int consecutiveAbove = 0;
        long pulseStartMs = 0L;
        long freezeStartMs = 0L;
        double pulsePeakDeltaPa = 0.0;

        BarometerDoorDetector.Event onSampleHpa(float pressureHpa, long nowMs) {
            if (!Float.isFinite(pressureHpa) || pressureHpa < 300.0f || pressureHpa > 1200.0f) {
                return null;
            }
            double pressurePa = pressureHpa * 100.0;
            if (!initialized || (nowMs - lastSampleMs) > BarometerDoorDetector.MAX_SAMPLE_GAP_MS || nowMs < lastSampleMs) {
                initialized = true;
                startMs = nowMs;
                lastSampleMs = nowMs;
                warmupSampleCount = 1;
                baselinePa = pressurePa;
                fastPa = pressurePa;
                noiseMadPa = BarometerDoorDetector.DEFAULT_NOISE_FLOOR_PA;
                freezeStartMs = 0L;
                resetCandidate();
                return null;
            }
            double dtSec = Math.max(0.005, (nowMs - lastSampleMs) / 1000.0);
            lastSampleMs = nowMs;
            warmupSampleCount++;

            double fastAlpha = 1.0 - Math.exp(-dtSec / 0.06);
            fastPa += (pressurePa - fastPa) * fastAlpha;

            double deltaPa = fastPa - baselinePa;
            double absDelta = Math.abs(deltaPa);
            double thresholdPa = getCurrentThresholdPa();
            boolean warmedUp = (nowMs - startMs) >= BarometerDoorDetector.DEFAULT_WARMUP_MS && warmupSampleCount >= 12;
            boolean inPulse = (absDelta > Math.max(2.0, thresholdPa * 0.65));

            if (!warmedUp) {
                double warmAlpha = 1.0 - Math.exp(-dtSec / 0.8);
                baselinePa += (pressurePa - baselinePa) * warmAlpha;
                double rawErr = Math.abs(pressurePa - baselinePa);
                double noiseAlpha = 1.0 - Math.exp(-dtSec / 2.0);
                noiseMadPa = clampNoise(noiseMadPa + (rawErr - noiseMadPa) * noiseAlpha);
                resetCandidate();
                return null;
            }
            if ((nowMs - lastTriggerMs) < BarometerDoorDetector.DEFAULT_COOLDOWN_MS) {
                double recoverAlpha = 1.0 - Math.exp(-dtSec / 0.5);
                baselinePa += (fastPa - baselinePa) * recoverAlpha;
                freezeStartMs = 0L;
                resetCandidate();
                return null;
            }
            if (inPulse) {
                if (freezeStartMs == 0L) freezeStartMs = nowMs;
                if ((nowMs - freezeStartMs) > 1500L) {
                    double reanchorAlpha = 1.0 - Math.exp(-dtSec / 1.0);
                    baselinePa += (fastPa - baselinePa) * reanchorAlpha;
                }
            } else {
                freezeStartMs = 0L;
                double baseAlpha = 1.0 - Math.exp(-dtSec / 6.0);
                baselinePa += (pressurePa - baselinePa) * baseAlpha;
                double rawErr = Math.abs(pressurePa - baselinePa);
                double noiseAlpha = 1.0 - Math.exp(-dtSec / 10.0);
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
                if (consecutiveAbove >= BarometerDoorDetector.DEFAULT_CONFIRM_SAMPLES) {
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
                    return new BarometerDoorDetector.Event(kind, deltaDeciPa, noiseDeciPa, durationMs);
                }
            } else {
                resetCandidate();
            }
            return null;
        }

        double getCurrentDeltaPa() {
            return initialized ? (fastPa - baselinePa) : 0.0;
        }

        double getBaselinePa() {
            return baselinePa;
        }

        double getCurrentThresholdPa() {
            return Math.max(BarometerDoorDetector.DEFAULT_MIN_THRESHOLD_PA,
                    noiseMadPa * BarometerDoorDetector.DEFAULT_SNR_MULTIPLIER);
        }

        private void resetCandidate() {
            activeSign = 0;
            consecutiveAbove = 0;
            pulseStartMs = 0L;
            pulsePeakDeltaPa = 0.0;
        }

        private static double clampNoise(double val) {
            if (val < BarometerDoorDetector.DEFAULT_NOISE_FLOOR_PA) return BarometerDoorDetector.DEFAULT_NOISE_FLOOR_PA;
            if (val > BarometerDoorDetector.DEFAULT_MAX_NOISE_PA) return BarometerDoorDetector.DEFAULT_MAX_NOISE_PA;
            return val;
        }
    }

    private static void assertEventsAndStateMatch(
            String label,
            BarometerDoorDetector det,
            UncachedBarometerReference ref,
            BarometerDoorDetector.Event actual,
            BarometerDoorDetector.Event expected) {
        TestSupport.assertTrue(label + ": event nullness mismatch", (actual == null) == (expected == null));
        if (actual != null && expected != null) {
            TestSupport.assertEquals(label + ": event kind", expected.kind, actual.kind);
            TestSupport.assertEquals(label + ": event deltaDeciPa", expected.deltaDeciPa, actual.deltaDeciPa);
            TestSupport.assertEquals(label + ": event noiseDeciPa", expected.noiseDeciPa, actual.noiseDeciPa);
            TestSupport.assertEquals(label + ": event durationMs", expected.durationMs, actual.durationMs);
        }
        TestSupport.assertTrue(
                label + ": deltaPa diff=" + Math.abs(det.getCurrentDeltaPa() - ref.getCurrentDeltaPa()),
                Math.abs(det.getCurrentDeltaPa() - ref.getCurrentDeltaPa()) <= 1e-12);
        TestSupport.assertTrue(
                label + ": baselinePa diff=" + Math.abs(det.getBaselinePa() - ref.getBaselinePa()),
                Math.abs(det.getBaselinePa() - ref.getBaselinePa()) <= 1e-12);
        TestSupport.assertTrue(
                label + ": thresholdPa diff=" + Math.abs(det.getCurrentThresholdPa() - ref.getCurrentThresholdPa()),
                Math.abs(det.getCurrentThresholdPa() - ref.getCurrentThresholdPa()) <= 1e-12);
    }

    private static void testCachedDecayFactorsSteady40msAndJittered() {
        // 1. Steady 40 ms sequence: warmup + 500 steady samples (must execute 0 Math.exp after first steady fill) + door pulse
        BarometerDoorDetector detSteady = new BarometerDoorDetector();
        UncachedBarometerReference refSteady = new UncachedBarometerReference();
        double[] noisePa = {0.4, -0.5, 0.6, -0.3, 0.2, -0.7, 0.5, -0.4};
        long t = 1000L;

        // Warmup (60 samples = 2.4 s) + 1 steady-state sample to fill steady cache
        for (int i = 0; i < 61; i++) {
            float hpa = (float) (1004.90 + noisePa[i % noisePa.length] / 100.0);
            BarometerDoorDetector.Event ev = detSteady.onSampleHpa(hpa, t);
            BarometerDoorDetector.Event refEv = refSteady.onSampleHpa(hpa, t);
            assertEventsAndStateMatch("steady-warmup-" + i, detSteady, refSteady, ev, refEv);
            t += 40L;
        }

        int expCountAfterCacheFill = detSteady.getExpComputeCountForTest();
        for (int i = 0; i < 500; i++) {
            float hpa = (float) (1004.90 + noisePa[i % noisePa.length] / 100.0);
            BarometerDoorDetector.Event ev = detSteady.onSampleHpa(hpa, t);
            BarometerDoorDetector.Event refEv = refSteady.onSampleHpa(hpa, t);
            assertEventsAndStateMatch("steady-run-" + i, detSteady, refSteady, ev, refEv);
            t += 40L;
        }
        TestSupport.assertEquals(
                "Steady 40 ms samples must execute 0 Math.exp() calls after cache fill",
                expCountAfterCacheFill,
                detSteady.getExpComputeCountForTest());

        // Door open pulse on steady 40 ms cadence
        int steadyEvents = 0;
        double[] pulsePa = {-2.2, -4.9, -6.4, -6.8, -5.2, -3.0, -1.0};
        for (int i = 0; i < pulsePa.length; i++) {
            float hpa = (float) (1004.90 + pulsePa[i] / 100.0);
            BarometerDoorDetector.Event ev = detSteady.onSampleHpa(hpa, t);
            BarometerDoorDetector.Event refEv = refSteady.onSampleHpa(hpa, t);
            assertEventsAndStateMatch("steady-pulse-" + i, detSteady, refSteady, ev, refEv);
            if (ev != null) steadyEvents++;
            t += 40L;
        }
        TestSupport.assertEquals("Steady cached detector must trigger door open event", 1, steadyEvents);

        // 2. Jittered interval sequence: mixed dtMs (25, 38, 40, 40, 43, 60, 18, 55 ms) + door close pulse
        BarometerDoorDetector detJitter = new BarometerDoorDetector();
        UncachedBarometerReference refJitter = new UncachedBarometerReference();
        long[] dtPattern = {40L, 38L, 42L, 40L, 40L, 25L, 60L, 40L, 18L, 55L};
        long tj = 2000L;
        for (int i = 0; i < 160; i++) {
            float hpa = (float) (1004.90 + noisePa[i % noisePa.length] / 100.0);
            BarometerDoorDetector.Event ev = detJitter.onSampleHpa(hpa, tj);
            BarometerDoorDetector.Event refEv = refJitter.onSampleHpa(hpa, tj);
            assertEventsAndStateMatch("jitter-quiet-" + i, detJitter, refJitter, ev, refEv);
            tj += dtPattern[i % dtPattern.length];
        }
        int jitterEvents = 0;
        double[] closePulsePa = {2.5, 5.1, 6.9, 7.2, 5.8, 3.1, 1.0};
        for (int i = 0; i < closePulsePa.length; i++) {
            float hpa = (float) (1004.90 + closePulsePa[i] / 100.0);
            BarometerDoorDetector.Event ev = detJitter.onSampleHpa(hpa, tj);
            BarometerDoorDetector.Event refEv = refJitter.onSampleHpa(hpa, tj);
            assertEventsAndStateMatch("jitter-pulse-" + i, detJitter, refJitter, ev, refEv);
            if (ev != null) jitterEvents++;
            tj += dtPattern[(i + 3) % dtPattern.length];
        }
        TestSupport.assertEquals("Jittered cached detector must trigger door close event", 1, jitterEvents);
    }

    private static void assertBaroSnapshotMatchesGetters(String label, BarometerDoorDetector det) {
        BarometerDoorDetector.Snapshot snap = new BarometerDoorDetector.Snapshot();
        det.readSnapshot(snap);
        TestSupport.assertEquals(label + ": initialized", det.isInitialized(), snap.initialized);
        TestSupport.assertTrue(label + ": currentDeltaPa",
                Math.abs(det.getCurrentDeltaPa() - snap.currentDeltaPa) <= 1e-12);
        TestSupport.assertTrue(label + ": baselinePa",
                Math.abs(det.getBaselinePa() - snap.baselinePa) <= 1e-12);
        TestSupport.assertTrue(label + ": currentThresholdPa",
                Math.abs(det.getCurrentThresholdPa() - snap.currentThresholdPa) <= 1e-12);
    }

    private static void testReadSnapshotParity() {
        BarometerDoorDetector det = new BarometerDoorDetector();
        det.readSnapshot(null); // must be a safe no-op
        assertBaroSnapshotMatchesGetters("uninitialized", det);

        det.setSensitivityCode(Protocol.DOOR_SENSITIVITY_HIGH);
        assertBaroSnapshotMatchesGetters("high-sensitivity-uninitialized", det);

        long t = 1000L;
        det.onSampleHpa(1004.90f, t);
        assertBaroSnapshotMatchesGetters("first-sample", det);

        feedQuietRoom(det, t + 40L, 80, 1004.90f);
        assertBaroSnapshotMatchesGetters("post-warmup", det);

        det.onSampleHpa(1004.84f, t + 81L * 40L);
        assertBaroSnapshotMatchesGetters("in-pulse", det);

        det.reset();
        assertBaroSnapshotMatchesGetters("post-reset", det);
    }

    private static void testFiveSampleBatchedHardwareTimestampParityAndCacheHitRate() {
        // 1. Build a 234-sample sequence: warmup (80) + door open pulse (8) + cooldown/settling (140) + door close pulse (6)
        double[] noisePa = {0.5, -0.4, 0.7, -0.6, 0.2, -0.8, 0.4, -0.3, 0.6, -0.5};
        double[] openPulsePa = {-2.5, -4.8, -6.2, -6.5, -5.8, -4.1, -2.0, -0.5};
        double[] closePulsePa = {2.4, 5.0, 6.8, 7.0, 5.4, 2.8};
        int totalSamples = 80 + openPulsePa.length + 140 + closePulsePa.length;
        float[] samplesHpa = new float[totalSamples];
        long[] hwTimestampsNs = new long[totalSamples];

        int idx = 0;
        for (int i = 0; i < 80; i++, idx++) {
            samplesHpa[idx] = (float) (1004.90 + noisePa[i % noisePa.length] / 100.0);
        }
        for (int i = 0; i < openPulsePa.length; i++, idx++) {
            samplesHpa[idx] = (float) (1004.90 + openPulsePa[i] / 100.0);
        }
        for (int i = 0; i < 140; i++, idx++) {
            samplesHpa[idx] = (float) (1004.90 + noisePa[i % noisePa.length] / 100.0);
        }
        for (int i = 0; i < closePulsePa.length; i++, idx++) {
            samplesHpa[idx] = (float) (1004.90 + closePulsePa[i] / 100.0);
        }
        long startMs = 1_000L;
        for (int i = 0; i < totalSamples; i++) {
            hwTimestampsNs[i] = (startMs + i * 40L) * 1_000_000L;
        }

        // Feed unbatched vs 5-sample hardware-timestamped bursts
        BarometerDoorDetector unbatched = new BarometerDoorDetector();
        BarometerDoorDetector batchedHw = new BarometerDoorDetector();
        int unbatchedEvents = 0;
        int batchedEvents = 0;
        double maxDeltaDiffPa = 0.0;
        double maxBaselineDiffPa = 0.0;

        for (int i = 0; i < totalSamples; i += 5) {
            int batchEnd = Math.min(totalSamples, i + 5);
            for (int j = i; j < batchEnd; j++) {
                long unbatchedMs = startMs + j * 40L;
                long batchedHwMs = hwTimestampsNs[j] / 1_000_000L;
                BarometerDoorDetector.Event evU = unbatched.onSampleHpa(samplesHpa[j], unbatchedMs);
                BarometerDoorDetector.Event evB = batchedHw.onSampleHpa(samplesHpa[j], batchedHwMs);

                TestSupport.assertTrue("Batch parity event nullness at sample " + j,
                        (evU == null) == (evB == null));
                if (evU != null && evB != null) {
                    unbatchedEvents++;
                    batchedEvents++;
                    TestSupport.assertEquals("Batch parity event kind at " + j, evU.kind, evB.kind);
                    TestSupport.assertEquals("Batch parity deltaDeciPa at " + j, evU.deltaDeciPa, evB.deltaDeciPa);
                    TestSupport.assertEquals("Batch parity noiseDeciPa at " + j, evU.noiseDeciPa, evB.noiseDeciPa);
                    TestSupport.assertEquals("Batch parity durationMs at " + j, evU.durationMs, evB.durationMs);
                }
                maxDeltaDiffPa = Math.max(maxDeltaDiffPa,
                        Math.abs(unbatched.getCurrentDeltaPa() - batchedHw.getCurrentDeltaPa()));
                maxBaselineDiffPa = Math.max(maxBaselineDiffPa,
                        Math.abs(unbatched.getBaselinePa() - batchedHw.getBaselinePa()));
            }
        }
        TestSupport.assertEquals("Unbatched door event count (open + close)", 2, unbatchedEvents);
        TestSupport.assertEquals("5-sample batched hardware-timestamp door event count", 2, batchedEvents);
        TestSupport.assertTrue("5-sample batched hardware-timestamp deltaPa max diff must be 0.0 Pa, got " + maxDeltaDiffPa,
                maxDeltaDiffPa == 0.0);
        TestSupport.assertTrue("5-sample batched hardware-timestamp baselinePa max diff must be 0.0 Pa, got " + maxBaselineDiffPa,
                maxBaselineDiffPa == 0.0);

        // 2. cachedDtMs hit-rate check: 5-sample hardware-timestamp bursts execute 0 Math.exp() after steady cache fill,
        //    whereas wall-clock burst delivery (5 samples stamped at burst arrival time) invalidates cachedDtMs repeatedly.
        BarometerDoorDetector steadyBatchedHw = new BarometerDoorDetector();
        BarometerDoorDetector wallClockBatched = new BarometerDoorDetector();
        long tMs = 1_000L;
        for (int i = 0; i < 61; i++) {
            float hpa = (float) (1004.90 + noisePa[i % noisePa.length] / 100.0);
            steadyBatchedHw.onSampleHpa(hpa, (tMs + i * 40L) * 1_000_000L / 1_000_000L);
            wallClockBatched.onSampleHpa(hpa, tMs + i * 40L);
        }
        int hwExpAfterFill = steadyBatchedHw.getExpComputeCountForTest();
        int wallExpAfterFill = wallClockBatched.getExpComputeCountForTest();

        int steadySamples = 500;
        for (int b = 0; b < steadySamples; b += 5) {
            long burstArrivalMs = tMs + (61 + b + 4) * 40L;
            for (int j = 0; j < 5; j++) {
                int sampleIdx = 61 + b + j;
                float hpa = (float) (1004.90 + noisePa[sampleIdx % noisePa.length] / 100.0);
                long hwNs = (tMs + sampleIdx * 40L) * 1_000_000L;
                steadyBatchedHw.onSampleHpa(hpa, hwNs / 1_000_000L);
                // Wall-clock burst stamps all 5 samples with arrival time (dt=200ms on first, 0ms on next 4)
                wallClockBatched.onSampleHpa(hpa, burstArrivalMs);
            }
        }
        TestSupport.assertEquals(
                "5-sample batched hardware timestamps must preserve 100% cachedDtMs hit rate (0 Math.exp calls)",
                hwExpAfterFill,
                steadyBatchedHw.getExpComputeCountForTest());
        TestSupport.assertTrue(
                "Wall-clock burst timestamps must suffer repeated cachedDtMs misses",
                wallClockBatched.getExpComputeCountForTest() > wallExpAfterFill + 100);
    }

    public static void main(String[] args) {
        testQuietRoomAndSlowDriftNeverTrigger();
        testSingleSampleGlitchRejected();
        testDoorOpenDropAndCooldown();
        testProtocolEncodeAndParseRoundTrips();
        testPermanentPressureStepTriggersOnlyOnce();
        testSensitivityPresetsAndWireCodes();
        testCachedDecayFactorsSteady40msAndJittered();
        testReadSnapshotParity();
        testFiveSampleBatchedHardwareTimestampParityAndCacheHitRate();
        System.out.println("BarometerDoorDetectorTest PASSED");
    }
}
