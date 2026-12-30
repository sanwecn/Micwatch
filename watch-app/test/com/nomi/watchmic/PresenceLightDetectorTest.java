package com.nomi.watchmic;

import android.content.Context;
import android.hardware.Sensor;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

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

    private static void testSensorsRegisterWithBackgroundHandlerThread() throws Exception {
        final SensorManager fakeSm = new SensorManager();
        fakeSm.lightWakeSensor = new Sensor(Sensor.TYPE_LIGHT, true);
        fakeSm.lightNonWakeSensor = new Sensor(Sensor.TYPE_LIGHT, false);
        fakeSm.pressureSensor = new Sensor(Sensor.TYPE_PRESSURE, false);

        AudioBridgeService svc = new AudioBridgeService() {
            @Override
            public Object getSystemService(String name) {
                if (Context.SENSOR_SERVICE.equals(name)) {
                    return fakeSm;
                }
                return super.getSystemService(name);
            }
        };

        try {
            svc.onCreate();
            svc.startPresenceLightMonitor();
            svc.startBarometerMonitor();

            assertEquals(2, fakeSm.registerCalls, "both sensors registered");
            assertEquals(2, fakeSm.registerWithHandlerCalls, "both sensors registered with Handler");
            assertEquals(2, fakeSm.registeredListeners.size(), "two active listeners");

            SensorEventListener lightListener =
                    (SensorEventListener) TestSupport.getField(svc, "presenceLightListener");
            SensorEventListener baroListener =
                    (SensorEventListener) TestSupport.getField(svc, "barometerListener");

            Handler lightHandler = fakeSm.registeredHandlers.get(lightListener);
            Handler baroHandler = fakeSm.registeredHandlers.get(baroListener);
            assertTrue(lightHandler != null, "light listener must use non-null Handler");
            assertTrue(baroHandler != null, "barometer listener must use non-null Handler");

            Looper lightLooper = lightHandler.getLooper();
            Looper baroLooper = baroHandler.getLooper();
            assertTrue(lightLooper != null, "light Handler must have a Looper");
            assertTrue(lightLooper == baroLooper, "both sensors should share the dedicated sensor HandlerThread Looper");
            assertTrue(lightLooper != Looper.getMainLooper(), "sensor Looper must not be main Looper");
            assertTrue(lightLooper.getThread() instanceof HandlerThread, "sensor Looper thread must be a HandlerThread");
            assertTrue(lightLooper.getThread() != Thread.currentThread(), "sensor Looper thread must not be caller thread");
            assertTrue(lightLooper.getThread().isAlive(), "sensor HandlerThread must be alive while active");
        } finally {
            svc.onDestroy();
            ((ExecutorService) TestSupport.getField(svc, "controlExecutor")).awaitTermination(5, TimeUnit.SECONDS);
        }
    }

    private static void testLiveSnapshotWaitFreeAndNoTornReads() throws Exception {
        final SensorManager fakeSm = new SensorManager();
        fakeSm.lightWakeSensor = new Sensor(Sensor.TYPE_LIGHT, true);
        fakeSm.pressureSensor = new Sensor(Sensor.TYPE_PRESSURE, false);

        AudioBridgeService svc = new AudioBridgeService() {
            @Override
            public Object getSystemService(String name) {
                if (Context.SENSOR_SERVICE.equals(name)) {
                    return fakeSm;
                }
                return super.getSystemService(name);
            }
        };

        try {
            svc.onCreate();
            byte[] buf = new byte[Protocol.SENSOR_LIVE_PAYLOAD_LEN];

            final int expectedCapFlags = Protocol.SENSOR_LIVE_CAP_KNOWN
                    | Protocol.SENSOR_LIVE_HW_HAS_LIGHT
                    | Protocol.SENSOR_LIVE_HW_HAS_PRESSURE;
            final int expectedActiveFlags = expectedCapFlags
                    | Protocol.SENSOR_LIVE_HAS_LIGHT
                    | Protocol.SENSOR_LIVE_HAS_BARO;

            // Uninitialized sensors emit capability-only packet with HAS_LIGHT/HAS_BARO clear
            assertTrue(svc.encodeCurrentSensorLivePayload(buf, 0),
                    "encodeCurrentSensorLivePayload must emit capability packet when no sensor is initialized");
            assertEquals(expectedCapFlags, buf[1] & 0xFF, "capability-only flags before monitors start");

            svc.startPresenceLightMonitor();
            svc.startBarometerMonitor();
            TestSupport.setField(svc, "doorSentinelEnabled", true);
            TestSupport.setField(svc, "connected", true);
            ((AtomicBoolean) TestSupport.getField(svc, "running")).set(true);

            // Still capability-only until first samples arrive
            assertTrue(svc.encodeCurrentSensorLivePayload(buf, 0),
                    "encodeCurrentSensorLivePayload must emit capability packet before first samples");
            assertEquals(expectedCapFlags, buf[1] & 0xFF, "capability-only flags before first samples");

            svc.onAmbientLightSample(250f, 1000L);
            svc.onBarometerSample(1004.90f, 1000L);
            assertTrue(svc.encodeCurrentSensorLivePayload(buf, 0),
                    "encodeCurrentSensorLivePayload must return true after light and baro samples");
            assertEquals(Protocol.SENSOR_LIVE_VERSION, buf[0] & 0xFF, "snapshot version");
            assertEquals(expectedActiveFlags, buf[1] & 0xFF, "snapshot flags");
            int curLux = ((buf[2] & 0xFF) << 8) | (buf[3] & 0xFF);
            int baseOff = ((buf[10] & 0xFF) << 8) | (buf[11] & 0xFF);
            assertEquals(250, curLux, "snapshot current lux");
            assertEquals(20490, baseOff, "snapshot baro base offset for 1004.90 hPa");

            // Prove encodeCurrentSensorLivePayload() acquires ZERO detector or presenceSensorLock monitors:
            // hold all 3 locks on another thread and verify audio-thread read returns immediately.
            final Object presenceSensorLock = TestSupport.getField(svc, "presenceSensorLock");
            final Object presenceLightDetector = TestSupport.getField(svc, "presenceLightDetector");
            final Object barometerDoorDetector = TestSupport.getField(svc, "barometerDoorDetector");
            final CountDownLatch locksHeld = new CountDownLatch(1);
            final CountDownLatch releaseLocks = new CountDownLatch(1);
            Thread lockHolder = new Thread(() -> {
                synchronized (presenceSensorLock) {
                    synchronized (presenceLightDetector) {
                        synchronized (barometerDoorDetector) {
                            locksHeld.countDown();
                            try {
                                releaseLocks.await(5, TimeUnit.SECONDS);
                            } catch (InterruptedException ignored) {}
                        }
                    }
                }
            }, "test-lock-holder");
            lockHolder.start();
            assertTrue(locksHeld.await(2, TimeUnit.SECONDS), "lock holder should acquire all detector monitors");

            try {
                byte[] lockFreeBuf = new byte[Protocol.SENSOR_LIVE_PAYLOAD_LEN];
                assertTrue(svc.encodeCurrentSensorLivePayload(lockFreeBuf, 0),
                        "encodeCurrentSensorLivePayload must succeed wait-free while all detector monitors are held");
                assertEquals(250, ((lockFreeBuf[2] & 0xFF) << 8) | (lockFreeBuf[3] & 0xFF),
                        "wait-free read returns consistent lux");
            } finally {
                releaseLocks.countDown();
                lockHolder.join(2000);
            }

            // Concurrent writers (light + barometer) with continuous reader checking for torn snapshots
            final AtomicBoolean stopWriters = new AtomicBoolean(false);
            final AtomicReference<Throwable> workerError = new AtomicReference<>();
            Thread lightWriter = new Thread(() -> {
                try {
                    long t = 2000L;
                    for (int i = 0; !stopWriters.get() && i < 2000; i++) {
                        svc.onAmbientLightSample(100f + (i % 500), t);
                        t += 20L;
                    }
                } catch (Throwable th) {
                    workerError.compareAndSet(null, th);
                }
            }, "test-light-writer");
            Thread baroWriter = new Thread(() -> {
                try {
                    long t = 2000L;
                    for (int i = 0; !stopWriters.get() && i < 2000; i++) {
                        float hpa = 1004.90f + ((i % 2 == 0) ? 0.005f : -0.005f);
                        svc.onBarometerSample(hpa, t);
                        t += 40L;
                    }
                } catch (Throwable th) {
                    workerError.compareAndSet(null, th);
                }
            }, "test-baro-writer");
            lightWriter.start();
            baroWriter.start();

            byte[] readBuf = new byte[Protocol.SENSOR_LIVE_PAYLOAD_LEN];
            for (int r = 0; r < 2000; r++) {
                assertTrue(svc.encodeCurrentSensorLivePayload(readBuf, 0), "concurrent snapshot must remain present");
                assertEquals(Protocol.SENSOR_LIVE_VERSION, readBuf[0] & 0xFF, "concurrent version");
                assertEquals(expectedActiveFlags, readBuf[1] & 0xFF,
                        "concurrent flags must never be torn");
                int readLux = ((readBuf[2] & 0xFF) << 8) | (readBuf[3] & 0xFF);
                int readBaseOff = ((readBuf[10] & 0xFF) << 8) | (readBuf[11] & 0xFF);
                assertTrue(readLux >= 100 && readLux <= 600, "concurrent lux in valid range: " + readLux);
                assertTrue(readBaseOff >= 20480 && readBaseOff <= 20500,
                        "concurrent baro base offset in valid range: " + readBaseOff);
            }
            stopWriters.set(true);
            lightWriter.join(2000);
            baroWriter.join(2000);
            assertTrue(workerError.get() == null, "concurrent writers must not throw: " + workerError.get());

            // Stopping both monitors clears HAS_LIGHT and HAS_BARO while preserving capability flags
            svc.stopPresenceLightMonitor();
            svc.stopBarometerMonitor();
            assertTrue(svc.encodeCurrentSensorLivePayload(readBuf, 0),
                    "stopping both monitors keeps capability snapshot");
            assertEquals(expectedCapFlags, readBuf[1] & 0xFF,
                    "stopping both monitors must clear live sensor reading flags");
        } finally {
            svc.onDestroy();
            ((ExecutorService) TestSupport.getField(svc, "controlExecutor")).awaitTermination(5, TimeUnit.SECONDS);
        }
    }

    public static void main(String[] args) throws Exception {
        testWarmupAndNormalJitterIgnored();
        testSlowDaylightDriftIgnored();
        testSuddenDropAndCooldownRecovery();
        testDarkRoomDropSuppressedButLampRiseTriggers();
        testInvalidLuxIgnored();
        testProtocolEncoding();
        testServiceSensorLifecycle();
        testSensorsRegisterWithBackgroundHandlerThread();
        testLiveSnapshotWaitFreeAndNoTornReads();
        System.out.println("PresenceLightDetectorTest PASSED");
    }
}
