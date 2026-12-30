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

    public static void main(String[] args) {
        testQuietRoomAndSlowDriftNeverTrigger();
        testSingleSampleGlitchRejected();
        testDoorOpenDropAndCooldown();
        testProtocolEncodeAndParseRoundTrips();
        testPermanentPressureStepTriggersOnlyOnce();
        testSensitivityPresetsAndWireCodes();
        System.out.println("BarometerDoorDetectorTest PASSED");
    }
}
