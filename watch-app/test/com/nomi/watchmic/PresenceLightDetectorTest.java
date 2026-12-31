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

    private static void testWarmupAndNormalJitterIgnored() {
        PresenceLightDetector det = new PresenceLightDetector();
        // Warmup samples within 1200ms should never trigger even with large changes
        TestSupport.assertTrue("first sample initializes baseline", det.onSample(1000f, 0L) == null);
        TestSupport.assertTrue("warmup suppresses drop", det.onSample(100f, 454L) == null);
        TestSupport.assertTrue("warmup suppresses rise", det.onSample(1180f, 908L) == null);
        TestSupport.assertTrue("steady after warmup", det.onSample(1185f, 1500L) == null);

        // Real Mi Watch desk jitter (1185 -> 950 -> 1160 -> 860, ~17-27% dip) must not trigger
        TestSupport.assertTrue("17% dip ignored", det.onSample(980f, 2000L) == null);
        TestSupport.assertTrue("return to steady ignored", det.onSample(1150f, 2454L) == null);
        TestSupport.assertTrue("25% dip ignored", det.onSample(860f, 3000L) == null);
        TestSupport.assertTrue("normal recovery ignored", det.onSample(1170f, 3454L) == null);
    }

    private static void testSlowDaylightDriftIgnored() {
        PresenceLightDetector det = new PresenceLightDetector();
        det.onSample(1000f, 0L);
        det.onSample(1000f, 1500L);
        // Drift slowly from 1000 lux down to 150 lux over 60 seconds (~454ms LTR-308 cadence)
        float lux = 1000f;
        for (long t = 2000L; t <= 62000L; t += 454L) {
            lux *= 0.985f;
            TestSupport.assertTrue("slow drift at t=" + t + " lux=" + lux + " must not trigger",
                    det.onSample(lux, t) == null);
        }
    }

    private static void testSuddenDropAndCooldownRecovery() {
        PresenceLightDetector det = new PresenceLightDetector();
        det.onSample(400f, 0L);
        det.onSample(400f, 1500L);

        // Person approaches / hand hovers: 400 -> 90 lux in one 454ms step
        PresenceLightDetector.Event ev = det.onSample(90f, 1954L);
        TestSupport.assertTrue("sudden drop must trigger", ev != null);
        TestSupport.assertEquals("drop reason", Protocol.PRESENCE_REASON_LIGHT_DROP, ev.reason);
        TestSupport.assertEquals("baseline snapshot", 400, ev.baselineLux);
        TestSupport.assertEquals("current snapshot", 90, ev.currentLux);

        // Hand lifts 454ms later (90 -> 400 lux) during 3000ms cooldown: must NOT fire LIGHT_RISE
        TestSupport.assertTrue("bounce inside cooldown ignored", det.onSample(400f, 2408L) == null);
        TestSupport.assertTrue("still inside cooldown", det.onSample(400f, 3500L) == null);
        TestSupport.assertTrue("still inside cooldown converging baseline", det.onSample(400f, 4500L) == null);

        // After 3000ms cooldown (1954 + 3000 = 4954ms), baseline has reconverged near 400 lux
        TestSupport.assertTrue("baseline reconverged during cooldown: " + det.getBaselineLux(),
                det.getBaselineLux() > 350f);
        PresenceLightDetector.Event ev2 = det.onSample(80f, 5200L);
        TestSupport.assertTrue("next sudden drop after cooldown must trigger", ev2 != null);
        TestSupport.assertEquals("second drop reason", Protocol.PRESENCE_REASON_LIGHT_DROP, ev2.reason);
    }

    private static void testDarkRoomDropSuppressedButLampRiseTriggers() {
        PresenceLightDetector det = new PresenceLightDetector();
        det.onSample(4f, 0L);
        det.onSample(4f, 1500L);

        // Dark room drop (4 -> 0 lux) must NOT fire
        TestSupport.assertTrue("dark room drop ignored", det.onSample(0f, 2000L) == null);

        // Turning on desk lamp (0 -> 35 lux) MUST fire LIGHT_RISE
        PresenceLightDetector.Event ev = det.onSample(35f, 2454L);
        TestSupport.assertTrue("lamp turned on from dark room must trigger", ev != null);
        TestSupport.assertEquals("rise reason", Protocol.PRESENCE_REASON_LIGHT_RISE, ev.reason);
        TestSupport.assertTrue("dark baseline", ev.baselineLux <= 5);
        TestSupport.assertEquals("lamp lux", 35, ev.currentLux);
    }

    private static void testInvalidLuxIgnored() {
        PresenceLightDetector det = new PresenceLightDetector();
        TestSupport.assertTrue("NaN ignored", det.onSample(Float.NaN, 0L) == null);
        TestSupport.assertTrue("Inf ignored", det.onSample(Float.POSITIVE_INFINITY, 100L) == null);
        TestSupport.assertTrue("negative ignored", det.onSample(-10f, 200L) == null);
        TestSupport.assertTrue("invalid readings do not initialize detector", !det.isInitialized());
    }

    private static void testProtocolEncoding() {
        byte[] buf = new byte[14];
        int n = Protocol.encodePresenceWakePayload(
                buf, 8, Protocol.PRESENCE_REASON_LIGHT_DROP, 1185, 92);
        TestSupport.assertEquals("payload length", Protocol.PRESENCE_WAKE_PAYLOAD_LEN, n);
        TestSupport.assertEquals("version byte", Protocol.PRESENCE_WAKE_VERSION, buf[8] & 0xFF);
        TestSupport.assertEquals("reason byte", Protocol.PRESENCE_REASON_LIGHT_DROP, buf[9] & 0xFF);
        int base = ((buf[10] & 0xFF) << 8) | (buf[11] & 0xFF);
        int cur = ((buf[12] & 0xFF) << 8) | (buf[13] & 0xFF);
        TestSupport.assertEquals("baseline lux BE", 1185, base);
        TestSupport.assertEquals("current lux BE", 92, cur);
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
        TestSupport.assertTrue("disconnected service does not queue wake", svc.takePendingPresenceWakeForTest() == null);

        svc.onDestroy();
        TestSupport.assertTrue("no leaked sensor listener on destroy", fakeSm.registeredListeners.isEmpty());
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

            TestSupport.assertEquals("both sensors registered", 2, fakeSm.registerCalls);
            TestSupport.assertEquals("both sensors registered with Handler", 2, fakeSm.registerWithHandlerCalls);
            TestSupport.assertEquals("two active listeners", 2, fakeSm.registeredListeners.size());

            SensorEventListener lightListener =
                    (SensorEventListener) TestSupport.getField(svc, "presenceLightListener");
            SensorEventListener baroListener =
                    (SensorEventListener) TestSupport.getField(svc, "barometerListener");

            Handler lightHandler = fakeSm.registeredHandlers.get(lightListener);
            Handler baroHandler = fakeSm.registeredHandlers.get(baroListener);
            TestSupport.assertTrue("light listener must use non-null Handler", lightHandler != null);
            TestSupport.assertTrue("barometer listener must use non-null Handler", baroHandler != null);

            Looper lightLooper = lightHandler.getLooper();
            Looper baroLooper = baroHandler.getLooper();
            TestSupport.assertTrue("light Handler must have a Looper", lightLooper != null);
            TestSupport.assertTrue("both sensors should share the dedicated sensor HandlerThread Looper",
                    lightLooper == baroLooper);
            TestSupport.assertTrue("sensor Looper must not be main Looper", lightLooper != Looper.getMainLooper());
            TestSupport.assertTrue("sensor Looper thread must be a HandlerThread",
                    lightLooper.getThread() instanceof HandlerThread);
            TestSupport.assertTrue("sensor Looper thread must not be caller thread",
                    lightLooper.getThread() != Thread.currentThread());
            TestSupport.assertTrue("sensor HandlerThread must be alive while active",
                    lightLooper.getThread().isAlive());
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
            TestSupport.assertTrue(
                    "encodeCurrentSensorLivePayload must emit capability packet when no sensor is initialized",
                    svc.encodeCurrentSensorLivePayload(buf, 0));
            TestSupport.assertEquals("capability-only flags before monitors start", expectedCapFlags, buf[1] & 0xFF);

            svc.startPresenceLightMonitor();
            svc.startBarometerMonitor();
            TestSupport.setField(svc, "doorSentinelEnabled", true);
            TestSupport.setField(svc, "connected", true);
            ((AtomicBoolean) TestSupport.getField(svc, "running")).set(true);

            // Still capability-only until first samples arrive
            TestSupport.assertTrue(
                    "encodeCurrentSensorLivePayload must emit capability packet before first samples",
                    svc.encodeCurrentSensorLivePayload(buf, 0));
            TestSupport.assertEquals("capability-only flags before first samples", expectedCapFlags, buf[1] & 0xFF);

            svc.onAmbientLightSample(250f, 1000L);
            svc.onBarometerSample(1004.90f, 1000L);
            TestSupport.assertTrue(
                    "encodeCurrentSensorLivePayload must return true after light and baro samples",
                    svc.encodeCurrentSensorLivePayload(buf, 0));
            TestSupport.assertEquals("snapshot version", Protocol.SENSOR_LIVE_VERSION, buf[0] & 0xFF);
            TestSupport.assertEquals("snapshot flags", expectedActiveFlags, buf[1] & 0xFF);
            int curLux = ((buf[2] & 0xFF) << 8) | (buf[3] & 0xFF);
            int baseOff = ((buf[10] & 0xFF) << 8) | (buf[11] & 0xFF);
            TestSupport.assertEquals("snapshot current lux", 250, curLux);
            TestSupport.assertEquals("snapshot baro base offset for 1004.90 hPa", 20490, baseOff);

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
            TestSupport.assertTrue("lock holder should acquire all detector monitors",
                    locksHeld.await(2, TimeUnit.SECONDS));

            try {
                byte[] lockFreeBuf = new byte[Protocol.SENSOR_LIVE_PAYLOAD_LEN];
                TestSupport.assertTrue(
                        "encodeCurrentSensorLivePayload must succeed wait-free while all detector monitors are held",
                        svc.encodeCurrentSensorLivePayload(lockFreeBuf, 0));
                TestSupport.assertEquals("wait-free read returns consistent lux",
                        250, ((lockFreeBuf[2] & 0xFF) << 8) | (lockFreeBuf[3] & 0xFF));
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
                TestSupport.assertTrue("concurrent snapshot must remain present",
                        svc.encodeCurrentSensorLivePayload(readBuf, 0));
                TestSupport.assertEquals("concurrent version", Protocol.SENSOR_LIVE_VERSION, readBuf[0] & 0xFF);
                TestSupport.assertEquals("concurrent flags must never be torn",
                        expectedActiveFlags, readBuf[1] & 0xFF);
                int readLux = ((readBuf[2] & 0xFF) << 8) | (readBuf[3] & 0xFF);
                int readBaseOff = ((readBuf[10] & 0xFF) << 8) | (readBuf[11] & 0xFF);
                TestSupport.assertTrue("concurrent lux in valid range: " + readLux,
                        readLux >= 100 && readLux <= 600);
                TestSupport.assertTrue("concurrent baro base offset in valid range: " + readBaseOff,
                        readBaseOff >= 20480 && readBaseOff <= 20500);
            }
            stopWriters.set(true);
            lightWriter.join(2000);
            baroWriter.join(2000);
            TestSupport.assertTrue("concurrent writers must not throw: " + workerError.get(),
                    workerError.get() == null);

            // Stopping both monitors clears HAS_LIGHT and HAS_BARO while preserving capability flags
            svc.stopPresenceLightMonitor();
            svc.stopBarometerMonitor();
            TestSupport.assertTrue("stopping both monitors keeps capability snapshot",
                    svc.encodeCurrentSensorLivePayload(readBuf, 0));
            TestSupport.assertEquals("stopping both monitors must clear live sensor reading flags",
                    expectedCapFlags, readBuf[1] & 0xFF);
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
