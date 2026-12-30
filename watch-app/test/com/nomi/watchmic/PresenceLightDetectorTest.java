package com.nomi.watchmic;

import android.content.Context;
import android.hardware.Sensor;
import android.hardware.SensorManager;

/**
 * Standalone JVM unit tests for PresenceLightDetector, Protocol presence wake framing,
 * and AudioBridgeService light sensor lifecycle.
 */
public final class PresenceLightDetectorTest {

    private static void assertTrue(boolean cond, String msg) {
        if (!cond) {
            throw new AssertionError("FAIL: " + msg);
        }
    }

    private static void assertEquals(int expected, int actual, String msg) {
        if (expected != actual) {
            throw new AssertionError("FAIL: " + msg + " expected=" + expected + " actual=" + actual);
        }
    }

    private static void testWarmupAndNormalJitterIgnored() {
        PresenceLightDetector det = new PresenceLightDetector();
        // Warmup samples within 1200ms should never trigger even with large changes
        assertTrue(det.onSample(1000f, 0L) == null, "first sample initializes baseline");
        assertTrue(det.onSample(100f, 454L) == null, "warmup suppresses drop");
        assertTrue(det.onSample(1180f, 908L) == null, "warmup suppresses rise");
        assertTrue(det.onSample(1185f, 1500L) == null, "steady after warmup");

        // Real Mi Watch desk jitter (1185 -> 950 -> 1160 -> 860, ~17-27% dip) must not trigger
        assertTrue(det.onSample(980f, 2000L) == null, "17% dip ignored");
        assertTrue(det.onSample(1150f, 2454L) == null, "return to steady ignored");
        assertTrue(det.onSample(860f, 3000L) == null, "25% dip ignored");
        assertTrue(det.onSample(1170f, 3454L) == null, "normal recovery ignored");
    }

    private static void testSlowDaylightDriftIgnored() {
        PresenceLightDetector det = new PresenceLightDetector();
        det.onSample(1000f, 0L);
        det.onSample(1000f, 1500L);
        // Drift slowly from 1000 lux down to 150 lux over 60 seconds (~454ms LTR-308 cadence)
        float lux = 1000f;
        for (long t = 2000L; t <= 62000L; t += 454L) {
            lux *= 0.985f;
            assertTrue(det.onSample(lux, t) == null, "slow drift at t=" + t + " lux=" + lux + " must not trigger");
        }
    }

    private static void testSuddenDropAndCooldownRecovery() {
        PresenceLightDetector det = new PresenceLightDetector();
        det.onSample(400f, 0L);
        det.onSample(400f, 1500L);

        // Person approaches / hand hovers: 400 -> 90 lux in one 454ms step
        PresenceLightDetector.Event ev = det.onSample(90f, 1954L);
        assertTrue(ev != null, "sudden drop must trigger");
        assertEquals(Protocol.PRESENCE_REASON_LIGHT_DROP, ev.reason, "drop reason");
        assertEquals(400, ev.baselineLux, "baseline snapshot");
        assertEquals(90, ev.currentLux, "current snapshot");

        // Hand lifts 454ms later (90 -> 400 lux) during 3000ms cooldown: must NOT fire LIGHT_RISE
        assertTrue(det.onSample(400f, 2408L) == null, "bounce inside cooldown ignored");
        assertTrue(det.onSample(400f, 3500L) == null, "still inside cooldown");
        assertTrue(det.onSample(400f, 4500L) == null, "still inside cooldown converging baseline");

        // After 3000ms cooldown (1954 + 3000 = 4954ms), baseline has reconverged near 400 lux
        assertTrue(det.getBaselineLux() > 350f, "baseline reconverged during cooldown: " + det.getBaselineLux());
        PresenceLightDetector.Event ev2 = det.onSample(80f, 5200L);
        assertTrue(ev2 != null, "next sudden drop after cooldown must trigger");
        assertEquals(Protocol.PRESENCE_REASON_LIGHT_DROP, ev2.reason, "second drop reason");
    }

    private static void testDarkRoomDropSuppressedButLampRiseTriggers() {
        PresenceLightDetector det = new PresenceLightDetector();
        det.onSample(4f, 0L);
        det.onSample(4f, 1500L);

        // Dark room drop (4 -> 0 lux) must NOT fire
        assertTrue(det.onSample(0f, 2000L) == null, "dark room drop ignored");

        // Turning on desk lamp (0 -> 35 lux) MUST fire LIGHT_RISE
        PresenceLightDetector.Event ev = det.onSample(35f, 2454L);
        assertTrue(ev != null, "lamp turned on from dark room must trigger");
        assertEquals(Protocol.PRESENCE_REASON_LIGHT_RISE, ev.reason, "rise reason");
        assertTrue(ev.baselineLux <= 5, "dark baseline");
        assertEquals(35, ev.currentLux, "lamp lux");
    }

    private static void testInvalidLuxIgnored() {
        PresenceLightDetector det = new PresenceLightDetector();
        assertTrue(det.onSample(Float.NaN, 0L) == null, "NaN ignored");
        assertTrue(det.onSample(Float.POSITIVE_INFINITY, 100L) == null, "Inf ignored");
        assertTrue(det.onSample(-10f, 200L) == null, "negative ignored");
        assertTrue(!det.isInitialized(), "invalid readings do not initialize detector");
    }

    private static void testProtocolEncoding() {
        byte[] buf = new byte[14];
        int n = Protocol.encodePresenceWakePayload(
                buf, 8, Protocol.PRESENCE_REASON_LIGHT_DROP, 1185, 92);
        assertEquals(Protocol.PRESENCE_WAKE_PAYLOAD_LEN, n, "payload length");
        assertEquals(Protocol.PRESENCE_WAKE_VERSION, buf[8] & 0xFF, "version byte");
        assertEquals(Protocol.PRESENCE_REASON_LIGHT_DROP, buf[9] & 0xFF, "reason byte");
        int base = ((buf[10] & 0xFF) << 8) | (buf[11] & 0xFF);
        int cur = ((buf[12] & 0xFF) << 8) | (buf[13] & 0xFF);
        assertEquals(1185, base, "baseline lux BE");
        assertEquals(92, cur, "current lux BE");
    }

    private static void testServiceSensorLifecycle() {
        final SensorManager fakeSm = new SensorManager();
        fakeSm.lightWakeSensor = new Sensor(Sensor.TYPE_LIGHT, true);
        fakeSm.lightNonWakeSensor = new Sensor(Sensor.TYPE_LIGHT, false);

        AudioBridgeService svc = new AudioBridgeService() {
            @Override
            public Object getSystemService(String name) {
                if (Context.SENSOR_SERVICE.equals(name)) {
                    return fakeSm;
                }
                return super.getSystemService(name);
            }
        };
        svc.onCreate();
        // No pending event when disconnected
        svc.onAmbientLightSample(400f, 0L);
        svc.onAmbientLightSample(400f, 1500L);
        svc.onAmbientLightSample(50f, 2000L);
        assertTrue(svc.takePendingPresenceWakeForTest() == null, "disconnected service does not queue wake");

        svc.onDestroy();
        assertTrue(fakeSm.registeredListeners.isEmpty(), "no leaked sensor listener on destroy");
    }

    public static void main(String[] args) {
        testWarmupAndNormalJitterIgnored();
        testSlowDaylightDriftIgnored();
        testSuddenDropAndCooldownRecovery();
        testDarkRoomDropSuppressedButLampRiseTriggers();
        testInvalidLuxIgnored();
        testProtocolEncoding();
        testServiceSensorLifecycle();
        System.out.println("PresenceLightDetectorTest PASSED");
    }
}
