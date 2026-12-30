package com.nomi.watchmic;

public class WatchTelemetryTest {
    private static int readU16BE(byte[] buf, int off) {
        return ((buf[off] & 0xFF) << 8) | (buf[off + 1] & 0xFF);
    }

    private static void assertEquals(int expected, int actual, String msg) {
        if (expected != actual) {
            throw new AssertionError(msg + " expected=" + expected + " actual=" + actual);
        }
    }

    private static void assertTrue(boolean cond, String msg) {
        if (!cond) {
            throw new AssertionError(msg);
        }
    }

    public static void main(String[] args) throws Exception {
        testEncodeTelemetryPayloadAndClamping();
        testServiceTelemetrySchedulingAndEncoding();
        testSensorCapabilitiesWirelessLightGatingAndWatchOptOut();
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

        assertEquals(Protocol.TELEMETRY_PAYLOAD_LEN, written, "payload length");
        assertEquals(Protocol.TELEMETRY_VERSION, buf[8] & 0xFF, "version");
        assertEquals(Mode.WIFI.ordinal(), buf[9] & 0xFF, "modeCode");
        assertEquals(flags, buf[10] & 0xFF, "flags");
        assertEquals(84, buf[11] & 0xFF, "batteryPct");
        assertEquals(160, readU16BE(buf, 12), "srHundreds");
        assertEquals(325, readU16BE(buf, 14), "durationSec");
        assertEquals(2, readU16BE(buf, 16), "audioReadErrors");
        assertEquals(7, readU16BE(buf, 18), "audioTrackUnderruns");
        assertEquals(412, readU16BE(buf, 20), "dtxPermille");
        assertEquals(3, readU16BE(buf, 22), "wifiRehandshakes");
        assertEquals(1, readU16BE(buf, 24), "bridgeErrorCount");
        assertEquals(BridgeError.AUDIO_INIT_FAILED.ordinal(), buf[26] & 0xFF, "lastBridgeErrorOrdinal");
        assertEquals(5, buf[27] & 0xFF, "batteryDropPct");
        assertEquals(245, readU16BE(buf, 28), "micGainDeci");
        assertEquals(6, readU16BE(buf, 30), "watchVersionCode");

        // Verify out-of-range clamping
        byte[] clamped = new byte[Protocol.TELEMETRY_PAYLOAD_LEN];
        Protocol.encodeTelemetryPayload(
                clamped, 0, -1, 0, 150, 48000, 999999, -5, 70000, 5000, -1, 70000, 0xFF, -3, 99999, 6);
        assertEquals(0, clamped[1] & 0xFF, "mode clamped low");
        assertEquals(100, clamped[3] & 0xFF, "battery clamped high");
        assertEquals(480, readU16BE(clamped, 4), "48kHz -> 480");
        assertEquals(65535, readU16BE(clamped, 6), "duration clamped u16");
        assertEquals(0, readU16BE(clamped, 8), "audioReadErrors clamped low");
        assertEquals(65535, readU16BE(clamped, 10), "underruns clamped u16");
        assertEquals(1000, readU16BE(clamped, 12), "dtxPermille clamped 1000");
        assertEquals(0, readU16BE(clamped, 14), "rehandshakes clamped low");
        assertEquals(65535, readU16BE(clamped, 16), "bridgeErrorCount clamped u16");
        assertEquals(0xFF, clamped[18] & 0xFF, "no bridge error sentinel");
        assertEquals(0, clamped[19] & 0xFF, "batteryDrop clamped low");
        assertEquals(65535, readU16BE(clamped, 20), "micGainDeci clamped u16");
    }

    private static void testServiceTelemetrySchedulingAndEncoding() {
        AudioBridgeService svc = new AudioBridgeService();
        svc.telemetryInitialDelayMs = 1000L;
        svc.telemetryIntervalMs = 15000L;

        assertTrue(!svc.shouldEmitTelemetry(500L, 100L, 0L), "too early for initial telemetry");
        assertTrue(svc.shouldEmitTelemetry(1100L, 100L, 0L), "due for initial telemetry");
        assertTrue(!svc.shouldEmitTelemetry(10000L, 100L, 1100L), "interval not elapsed yet");
        assertTrue(svc.shouldEmitTelemetry(16100L, 100L, 1100L), "interval elapsed");

        byte[] pkt = new byte[Protocol.TELEMETRY_PAYLOAD_LEN];
        int len = svc.encodeSessionTelemetry(
                pkt, 0, Mode.USB, true, false, false, false,
                79, 85, 48000, 120_500L, 0, 0, 1000L, 250L, 0);
        assertEquals(Protocol.TELEMETRY_PAYLOAD_LEN, len, "encoded len");
        assertEquals(Mode.USB.ordinal(), pkt[1] & 0xFF, "USB mode");
        assertEquals(Protocol.TELEMETRY_FLAG_MUTED, pkt[2] & 0xFF, "muted flag");
        assertEquals(79, pkt[3] & 0xFF, "current batt");
        assertEquals(480, readU16BE(pkt, 4), "48kHz");
        assertEquals(120, readU16BE(pkt, 6), "120s");
        assertEquals(250, readU16BE(pkt, 12), "25% DTX = 250 permille");
        assertEquals(6, pkt[19] & 0xFF, "battery drop 85 -> 79 = 6%");
        assertEquals(7, readU16BE(pkt, 22), "appVersionCode");
    }

    private static void testSensorCapabilitiesWirelessLightGatingAndWatchOptOut() throws Exception {
        // 1. Watch without light or pressure hardware emits CAP_KNOWN with HW_HAS_* cleared
        AudioBridgeService noHwSvc = new AudioBridgeService();
        try {
            android.hardware.SensorManager emptySm = new android.hardware.SensorManager();
            TestSupport.setField(noHwSvc, "sensorManager", emptySm);
            byte[] liveBuf = new byte[Protocol.SENSOR_LIVE_PAYLOAD_LEN];
            assertTrue(noHwSvc.encodeCurrentSensorLivePayload(liveBuf, 0),
                    "encodeCurrentSensorLivePayload must emit capability packet even with no readings");
            int flags = liveBuf[1] & 0xFF;
            assertTrue((flags & Protocol.SENSOR_LIVE_CAP_KNOWN) != 0, "CAP_KNOWN must be set");
            assertTrue((flags & Protocol.SENSOR_LIVE_HW_HAS_LIGHT) == 0, "HW_HAS_LIGHT must be clear");
            assertTrue((flags & Protocol.SENSOR_LIVE_HW_HAS_PRESSURE) == 0, "HW_HAS_PRESSURE must be clear");
            assertTrue((flags & Protocol.SENSOR_LIVE_PAUSED_ON_WATCH) == 0, "PAUSED_ON_WATCH must be clear");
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
            assertEquals(0, sm.registeredListeners.size(), "BLUETOOTH must not register light sensor by default");

            // Start WIFI_MIC -> light must NOT be registered
            startInternal.invoke(svc, Mode.WIFI_MIC);
            assertEquals(0, sm.registeredListeners.size(), "WIFI_MIC must not register light sensor by default");

            // Start WIFI -> light must NOT be registered (and session stays active for command checks)
            startInternal.invoke(svc, Mode.WIFI);
            assertEquals(0, sm.registeredListeners.size(), "WIFI must not register light sensor by default");

            // PC enables Presence Wake on wireless -> registers NON-wake-up light sensor
            byte[] wakeOnCmd = new byte[]{
                    Protocol.ACOUSTIC_CMD_VERSION,
                    (byte) Protocol.ACOUSTIC_CMD_SET_PRESENCE_WAKE,
                    1,
                    0
            };
            svc.handleAcousticCmdPayload(wakeOnCmd, 0, wakeOnCmd.length, false);
            assertEquals(1, sm.registeredListeners.size(), "Wireless Presence Wake should register light listener");
            assertTrue(sm.lastRegisteredSensor == sm.lightNonWakeSensor && !sm.lastRegisteredSensor.isWakeUpSensor(),
                    "Wireless Presence Wake must use non-wake-up light sensor");

            // PC enables Door Sentinel with Low sensitivity (5.0 Pa)
            byte[] doorLowCmd = new byte[]{
                    Protocol.ACOUSTIC_CMD_VERSION,
                    (byte) Protocol.ACOUSTIC_CMD_SET_DOOR_SENTINEL,
                    1,
                    (byte) Protocol.DOOR_SENSITIVITY_LOW
            };
            svc.handleAcousticCmdPayload(doorLowCmd, 0, doorLowCmd.length, false);
            assertEquals(2, sm.registeredListeners.size(), "Door Sentinel should register barometer listener");
            byte[] liveBuf = new byte[Protocol.SENSOR_LIVE_PAYLOAD_LEN];
            assertTrue(svc.encodeCurrentSensorLivePayload(liveBuf, 0), "Live payload should encode");
            assertEquals(50, readU16BE(liveBuf, 8), "Low sensitivity threshold should report 50 dPa (5.0 Pa)");

            // Watch user pauses sensors -> stops light and barometer immediately, sets PAUSED_ON_WATCH
            svc.setWatchSensorsPaused(true);
            assertEquals(0, sm.registeredListeners.size(), "Pausing sensors on watch must unregister all listeners");
            assertTrue(svc.encodeCurrentSensorLivePayload(liveBuf, 0), "Paused live payload should still encode");
            int pausedFlags = liveBuf[1] & 0xFF;
            assertTrue((pausedFlags & Protocol.SENSOR_LIVE_PAUSED_ON_WATCH) != 0, "PAUSED_ON_WATCH must be set");
            assertTrue((pausedFlags & Protocol.SENSOR_LIVE_HW_HAS_LIGHT) != 0, "HW_HAS_LIGHT remains set");
            assertTrue((pausedFlags & Protocol.SENSOR_LIVE_HW_HAS_PRESSURE) != 0, "HW_HAS_PRESSURE remains set");

            // Telemetry also carries hardware capability and pause bits
            byte[] telBuf = new byte[Protocol.TELEMETRY_PAYLOAD_LEN];
            svc.encodeSessionTelemetry(
                    telBuf, 0, Mode.BLUETOOTH, false, false, false, false,
                    80, 80, 16000, 5000L, 0, 0, 100L, 0L, 0);
            int tFlags = telBuf[2] & 0xFF;
            assertTrue((tFlags & Protocol.TELEMETRY_FLAG_HAS_LIGHT) != 0, "TELEMETRY_FLAG_HAS_LIGHT set");
            assertTrue((tFlags & Protocol.TELEMETRY_FLAG_HAS_PRESSURE) != 0, "TELEMETRY_FLAG_HAS_PRESSURE set");
            assertTrue((tFlags & Protocol.TELEMETRY_FLAG_PAUSED_ON_WATCH) != 0, "TELEMETRY_FLAG_PAUSED_ON_WATCH set");

            // Authoritative opt-out: remote PC commands MUST NOT re-enable watch sensors while paused
            svc.handleAcousticCmdPayload(wakeOnCmd, 0, wakeOnCmd.length, false);
            svc.handleAcousticCmdPayload(doorLowCmd, 0, doorLowCmd.length, false);
            assertEquals(0, sm.registeredListeners.size(),
                    "Remote PC commands must not re-enable sensors while paused on watch");

            // Unpausing on watch restores USB wake-up light on Mode.USB
            svc.setWatchSensorsPaused(false);
            startInternal.invoke(svc, Mode.USB);
            assertTrue(sm.lastRegisteredSensor == sm.lightWakeSensor && sm.lastRegisteredSensor.isWakeUpSensor(),
                    "Mode.USB must use wake-up light sensor by default");
        } finally {
            svc.onDestroy();
        }
    }
}
