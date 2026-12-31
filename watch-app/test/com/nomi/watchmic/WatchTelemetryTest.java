package com.nomi.watchmic;

public class WatchTelemetryTest {
    private static int readU16BE(byte[] buf, int off) {
        return ((buf[off] & 0xFF) << 8) | (buf[off + 1] & 0xFF);
    }

    public static void main(String[] args) throws Exception {
        testEncodeTelemetryPayloadAndClamping();
        testServiceTelemetrySchedulingAndEncoding();
        testSensorCapabilitiesWirelessLightGatingAndWatchOptOut();
        testSensorCapabilityCachingPerSensorManager();
        System.out.println("WatchTelemetryTest PASSED");
    }

    private static void testEncodeTelemetryPayloadAndClamping() {
        byte[] buf = new byte[8 + Protocol.TELEMETRY_PAYLOAD_LEN];
        int flags = Protocol.TELEMETRY_FLAG_MUTED
                | Protocol.TELEMETRY_FLAG_DUPLEX
                | Protocol.TELEMETRY_FLAG_LOW_LATENCY_TRACK;

        int written = Protocol.encodeTelemetryPayload(
                buf,
                8,
                Mode.WIFI.ordinal(),
                flags,
                84,
                16000,
                325,
                2,
                7,
                412,
                3,
                1,
                BridgeError.AUDIO_INIT_FAILED.ordinal(),
                5,
                245,
                6);

        TestSupport.assertEquals("payload length", Protocol.TELEMETRY_PAYLOAD_LEN, written);
        TestSupport.assertEquals("version", Protocol.TELEMETRY_VERSION, buf[8] & 0xFF);
        TestSupport.assertEquals("modeCode", Mode.WIFI.ordinal(), buf[9] & 0xFF);
        TestSupport.assertEquals("flags", flags, buf[10] & 0xFF);
        TestSupport.assertEquals("batteryPct", 84, buf[11] & 0xFF);
        TestSupport.assertEquals("srHundreds", 160, readU16BE(buf, 12));
        TestSupport.assertEquals("durationSec", 325, readU16BE(buf, 14));
        TestSupport.assertEquals("audioReadErrors", 2, readU16BE(buf, 16));
        TestSupport.assertEquals("audioTrackUnderruns", 7, readU16BE(buf, 18));
        TestSupport.assertEquals("dtxPermille", 412, readU16BE(buf, 20));
        TestSupport.assertEquals("wifiRehandshakes", 3, readU16BE(buf, 22));
        TestSupport.assertEquals("bridgeErrorCount", 1, readU16BE(buf, 24));
        TestSupport.assertEquals("lastBridgeErrorOrdinal", BridgeError.AUDIO_INIT_FAILED.ordinal(), buf[26] & 0xFF);
        TestSupport.assertEquals("batteryDropPct", 5, buf[27] & 0xFF);
        TestSupport.assertEquals("micGainDeci", 245, readU16BE(buf, 28));
        TestSupport.assertEquals("watchVersionCode", 6, readU16BE(buf, 30));

        // Verify out-of-range clamping
        byte[] clamped = new byte[Protocol.TELEMETRY_PAYLOAD_LEN];
        Protocol.encodeTelemetryPayload(
                clamped, 0, -1, 0, 150, 48000, 999999, -5, 70000, 5000, -1, 70000, 0xFF, -3, 99999, 6);
        TestSupport.assertEquals("mode clamped low", 0, clamped[1] & 0xFF);
        TestSupport.assertEquals("battery clamped high", 100, clamped[3] & 0xFF);
        TestSupport.assertEquals("48kHz -> 480", 480, readU16BE(clamped, 4));
        TestSupport.assertEquals("duration clamped u16", 65535, readU16BE(clamped, 6));
        TestSupport.assertEquals("audioReadErrors clamped low", 0, readU16BE(clamped, 8));
        TestSupport.assertEquals("underruns clamped u16", 65535, readU16BE(clamped, 10));
        TestSupport.assertEquals("dtxPermille clamped 1000", 1000, readU16BE(clamped, 12));
        TestSupport.assertEquals("rehandshakes clamped low", 0, readU16BE(clamped, 14));
        TestSupport.assertEquals("bridgeErrorCount clamped u16", 65535, readU16BE(clamped, 16));
        TestSupport.assertEquals("no bridge error sentinel", 0xFF, clamped[18] & 0xFF);
        TestSupport.assertEquals("batteryDrop clamped low", 0, clamped[19] & 0xFF);
        TestSupport.assertEquals("micGainDeci clamped u16", 65535, readU16BE(clamped, 20));
    }

    private static void testServiceTelemetrySchedulingAndEncoding() {
        AudioBridgeService svc = new AudioBridgeService();
        svc.telemetryInitialDelayMs = 1000L;
        svc.telemetryIntervalMs = 15000L;

        TestSupport.assertTrue("too early for initial telemetry", !svc.shouldEmitTelemetry(500L, 100L, 0L));
        TestSupport.assertTrue("due for initial telemetry", svc.shouldEmitTelemetry(1100L, 100L, 0L));
        TestSupport.assertTrue("interval not elapsed yet", !svc.shouldEmitTelemetry(10000L, 100L, 1100L));
        TestSupport.assertTrue("interval elapsed", svc.shouldEmitTelemetry(16100L, 100L, 1100L));

        byte[] pkt = new byte[Protocol.TELEMETRY_PAYLOAD_LEN];
        int len = svc.encodeSessionTelemetry(
                pkt, 0, Mode.USB, true, false, false, false,
                79, 85, 48000, 120_500L, 0, 0, 1000L, 250L, 0);
        TestSupport.assertEquals("encoded len", Protocol.TELEMETRY_PAYLOAD_LEN, len);
        TestSupport.assertEquals("USB mode", Mode.USB.ordinal(), pkt[1] & 0xFF);
        TestSupport.assertEquals("muted flag", Protocol.TELEMETRY_FLAG_MUTED, pkt[2] & 0xFF);
        TestSupport.assertEquals("current batt", 79, pkt[3] & 0xFF);
        TestSupport.assertEquals("48kHz", 480, readU16BE(pkt, 4));
        TestSupport.assertEquals("120s", 120, readU16BE(pkt, 6));
        TestSupport.assertEquals("25% DTX = 250 permille", 250, readU16BE(pkt, 12));
        TestSupport.assertEquals("battery drop 85 -> 79 = 6%", 6, pkt[19] & 0xFF);
        TestSupport.assertEquals("appVersionCode", 7, readU16BE(pkt, 22));
    }

    private static void testSensorCapabilitiesWirelessLightGatingAndWatchOptOut() throws Exception {
        // 1. Watch without light or pressure hardware emits CAP_KNOWN with HW_HAS_* cleared
        AudioBridgeService noHwSvc = new AudioBridgeService();
        try {
            android.hardware.SensorManager emptySm = new android.hardware.SensorManager();
            TestSupport.setField(noHwSvc, "sensorManager", emptySm);
            byte[] liveBuf = new byte[Protocol.SENSOR_LIVE_PAYLOAD_LEN];
            TestSupport.assertTrue(
                    "encodeCurrentSensorLivePayload must emit capability packet even with no readings",
                    noHwSvc.encodeCurrentSensorLivePayload(liveBuf, 0));
            int flags = liveBuf[1] & 0xFF;
            TestSupport.assertTrue("CAP_KNOWN must be set", (flags & Protocol.SENSOR_LIVE_CAP_KNOWN) != 0);
            TestSupport.assertTrue("HW_HAS_LIGHT must be clear", (flags & Protocol.SENSOR_LIVE_HW_HAS_LIGHT) == 0);
            TestSupport.assertTrue("HW_HAS_PRESSURE must be clear", (flags & Protocol.SENSOR_LIVE_HW_HAS_PRESSURE) == 0);
            TestSupport.assertTrue("PAUSED_ON_WATCH must be clear", (flags & Protocol.SENSOR_LIVE_PAUSED_ON_WATCH) == 0);
        } finally {
            noHwSvc.onDestroy();
        }

        // 2. Wireless modes (WIFI, WIFI_MIC, BLUETOOTH) must NOT register wake-up light by default,
        //    and when PC enables Presence Wake on wireless, only non-wake-up light is registered.
        AudioBridgeService svc = new AudioBridgeService();
        try {
            android.hardware.SensorManager sm = new android.hardware.SensorManager();
            sm.lightWakeSensor = new android.hardware.Sensor(android.hardware.Sensor.TYPE_LIGHT, true);
            sm.lightNonWakeSensor = new android.hardware.Sensor(android.hardware.Sensor.TYPE_LIGHT, false);
            sm.pressureSensor = new android.hardware.Sensor(android.hardware.Sensor.TYPE_PRESSURE, false);
            TestSupport.setField(svc, "sensorManager", sm);

            java.lang.reflect.Method startInternal = AudioBridgeService.class.getDeclaredMethod("startModeInternal", Mode.class);
            startInternal.setAccessible(true);

            // Start BLUETOOTH -> light must NOT be registered
            startInternal.invoke(svc, Mode.BLUETOOTH);
            TestSupport.assertEquals("BLUETOOTH must not register light sensor by default",
                    0, sm.registeredListeners.size());

            // Start WIFI_MIC -> light must NOT be registered
            startInternal.invoke(svc, Mode.WIFI_MIC);
            TestSupport.assertEquals("WIFI_MIC must not register light sensor by default",
                    0, sm.registeredListeners.size());

            // Start WIFI -> light must NOT be registered (and session stays active for command checks)
            startInternal.invoke(svc, Mode.WIFI);
            TestSupport.assertEquals("WIFI must not register light sensor by default",
                    0, sm.registeredListeners.size());

            // PC enables Presence Wake on wireless -> registers NON-wake-up light sensor
            byte[] wakeOnCmd = new byte[]{
                    Protocol.ACOUSTIC_CMD_VERSION,
                    (byte) Protocol.ACOUSTIC_CMD_SET_PRESENCE_WAKE,
                    1,
                    0
            };
            svc.handleAcousticCmdPayload(wakeOnCmd, 0, wakeOnCmd.length, false);
            TestSupport.assertEquals("Wireless Presence Wake should register light listener",
                    1, sm.registeredListeners.size());
            TestSupport.assertTrue("Wireless Presence Wake must use non-wake-up light sensor",
                    sm.lastRegisteredSensor == sm.lightNonWakeSensor && !sm.lastRegisteredSensor.isWakeUpSensor());

            // PC enables Door Sentinel with Low sensitivity (5.0 Pa)
            byte[] doorLowCmd = new byte[]{
                    Protocol.ACOUSTIC_CMD_VERSION,
                    (byte) Protocol.ACOUSTIC_CMD_SET_DOOR_SENTINEL,
                    1,
                    (byte) Protocol.DOOR_SENSITIVITY_LOW
            };
            svc.handleAcousticCmdPayload(doorLowCmd, 0, doorLowCmd.length, false);
            TestSupport.assertEquals("Door Sentinel should register barometer listener",
                    2, sm.registeredListeners.size());
            byte[] liveBuf = new byte[Protocol.SENSOR_LIVE_PAYLOAD_LEN];
            TestSupport.assertTrue("Live payload should encode", svc.encodeCurrentSensorLivePayload(liveBuf, 0));
            TestSupport.assertEquals("Low sensitivity threshold should report 50 dPa (5.0 Pa)",
                    50, readU16BE(liveBuf, 8));

            // Watch user pauses sensors -> stops light and barometer immediately, sets PAUSED_ON_WATCH
            svc.setWatchSensorsPaused(true);
            TestSupport.assertEquals("Pausing sensors on watch must unregister all listeners",
                    0, sm.registeredListeners.size());
            TestSupport.assertTrue("Paused live payload should still encode",
                    svc.encodeCurrentSensorLivePayload(liveBuf, 0));
            int pausedFlags = liveBuf[1] & 0xFF;
            TestSupport.assertTrue("PAUSED_ON_WATCH must be set", (pausedFlags & Protocol.SENSOR_LIVE_PAUSED_ON_WATCH) != 0);
            TestSupport.assertTrue("HW_HAS_LIGHT remains set", (pausedFlags & Protocol.SENSOR_LIVE_HW_HAS_LIGHT) != 0);
            TestSupport.assertTrue("HW_HAS_PRESSURE remains set", (pausedFlags & Protocol.SENSOR_LIVE_HW_HAS_PRESSURE) != 0);

            // Telemetry also carries hardware capability and pause bits
            byte[] telBuf = new byte[Protocol.TELEMETRY_PAYLOAD_LEN];
            svc.encodeSessionTelemetry(
                    telBuf, 0, Mode.BLUETOOTH, false, false, false, false,
                    80, 80, 16000, 5000L, 0, 0, 100L, 0L, 0);
            int tFlags = telBuf[2] & 0xFF;
            TestSupport.assertTrue("TELEMETRY_FLAG_HAS_LIGHT set", (tFlags & Protocol.TELEMETRY_FLAG_HAS_LIGHT) != 0);
            TestSupport.assertTrue("TELEMETRY_FLAG_HAS_PRESSURE set", (tFlags & Protocol.TELEMETRY_FLAG_HAS_PRESSURE) != 0);
            TestSupport.assertTrue("TELEMETRY_FLAG_PAUSED_ON_WATCH set", (tFlags & Protocol.TELEMETRY_FLAG_PAUSED_ON_WATCH) != 0);

            // Authoritative opt-out: remote PC commands MUST NOT re-enable watch sensors while paused
            svc.handleAcousticCmdPayload(wakeOnCmd, 0, wakeOnCmd.length, false);
            svc.handleAcousticCmdPayload(doorLowCmd, 0, doorLowCmd.length, false);
            TestSupport.assertEquals("Remote PC commands must not re-enable sensors while paused on watch",
                    0, sm.registeredListeners.size());

            // Unpausing on watch restores USB wake-up light on Mode.USB
            svc.setWatchSensorsPaused(false);
            startInternal.invoke(svc, Mode.USB);
            TestSupport.assertTrue("Mode.USB must use wake-up light sensor by default",
                    sm.lastRegisteredSensor == sm.lightWakeSensor && sm.lastRegisteredSensor.isWakeUpSensor());
        } finally {
            svc.onDestroy();
        }
    }

    private static final class CountingSensorManager extends android.hardware.SensorManager {
        int getDefaultSensorCalls = 0;

        @Override
        public android.hardware.Sensor getDefaultSensor(int type) {
            getDefaultSensorCalls++;
            return super.getDefaultSensor(type);
        }

        @Override
        public android.hardware.Sensor getDefaultSensor(int type, boolean wakeUp) {
            getDefaultSensorCalls++;
            return super.getDefaultSensor(type, wakeUp);
        }
    }

    private static void testSensorCapabilityCachingPerSensorManager() throws Exception {
        // 1. onCreate() populates cached capabilities once; repeated queries/telemetry/snapshots do 0 extra lookups
        final CountingSensorManager sm1 = new CountingSensorManager();
        sm1.lightWakeSensor = new android.hardware.Sensor(android.hardware.Sensor.TYPE_LIGHT, true);
        sm1.pressureSensor = new android.hardware.Sensor(android.hardware.Sensor.TYPE_PRESSURE, false);

        AudioBridgeService svc = new AudioBridgeService() {
            @Override
            public Object getSystemService(String name) {
                if (android.content.Context.SENSOR_SERVICE.equals(name)) {
                    return sm1;
                }
                return super.getSystemService(name);
            }
        };
        try {
            svc.onCreate();
            int callsAfterCreate = sm1.getDefaultSensorCalls;
            TestSupport.assertEquals("onCreate queries light(wake) + pressure once", 2, callsAfterCreate);

            byte[] telBuf = new byte[Protocol.TELEMETRY_PAYLOAD_LEN];
            byte[] liveBuf = new byte[Protocol.SENSOR_LIVE_PAYLOAD_LEN];
            for (int i = 0; i < 10; i++) {
                TestSupport.assertTrue("cached hasLight", svc.hasLightSensorHardware());
                TestSupport.assertTrue("cached hasPressure", svc.hasPressureSensorHardware());
                svc.encodeSessionTelemetry(
                        telBuf, 0, Mode.USB, false, false, false, false,
                        90, 90, 48000, 1000L, 0, 0, 100L, 0L, 0);
                TestSupport.assertTrue("live payload encodes", svc.encodeCurrentSensorLivePayload(liveBuf, 0));
            }
            TestSupport.assertEquals(
                    "repeated capability/telemetry/snapshot calls must perform 0 additional getDefaultSensor calls",
                    callsAfterCreate,
                    sm1.getDefaultSensorCalls);
        } finally {
            svc.onDestroy();
        }

        // 2. Reflection-injected SensorManager without onCreate() populates lazily once and refreshes on SM change
        AudioBridgeService refSvc = new AudioBridgeService();
        try {
            CountingSensorManager emptySm = new CountingSensorManager();
            TestSupport.setField(refSvc, "sensorManager", emptySm);
            TestSupport.assertTrue("emptySm has no light", !refSvc.hasLightSensorHardware());
            TestSupport.assertTrue("emptySm has no pressure", !refSvc.hasPressureSensorHardware());
            int callsAfterEmptyInit = emptySm.getDefaultSensorCalls;
            TestSupport.assertEquals("emptySm queries 3 light variants + 1 pressure once", 4, callsAfterEmptyInit);

            TestSupport.assertTrue("second hasLight uses cache", !refSvc.hasLightSensorHardware());
            TestSupport.assertTrue("second hasPressure uses cache", !refSvc.hasPressureSensorHardware());
            TestSupport.assertEquals("no extra queries for same emptySm",
                    callsAfterEmptyInit, emptySm.getDefaultSensorCalls);

            CountingSensorManager hwSm = new CountingSensorManager();
            hwSm.lightNonWakeSensor = new android.hardware.Sensor(android.hardware.Sensor.TYPE_LIGHT, false);
            hwSm.pressureSensor = new android.hardware.Sensor(android.hardware.Sensor.TYPE_PRESSURE, false);
            TestSupport.setField(refSvc, "sensorManager", hwSm);
            TestSupport.assertTrue("swapped SensorManager refreshes hasLight", refSvc.hasLightSensorHardware());
            TestSupport.assertTrue("swapped SensorManager refreshes hasPressure", refSvc.hasPressureSensorHardware());
            int callsAfterSwap = hwSm.getDefaultSensorCalls;
            TestSupport.assertEquals("hwSm queries light(wake miss + non-wake hit) + pressure once", 3, callsAfterSwap);

            TestSupport.assertTrue("cached hasLight after swap", refSvc.hasLightSensorHardware());
            TestSupport.assertTrue("cached hasPressure after swap", refSvc.hasPressureSensorHardware());
            TestSupport.assertEquals("no extra queries for same hwSm", callsAfterSwap, hwSm.getDefaultSensorCalls);
        } finally {
            refSvc.onDestroy();
        }
    }
}
