package com.nomi.watchmic;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.Closeable;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;

/**
 * JVM unit tests for watch-side protocol version mismatch detection, AudioBridgeService
 * BridgeCallback notifications, once-per-session debounce, core control continuity,
 * disconnect/reconnect reset, and EN/ZH WatchStrings copy.
 */
public class VersionCompatibilityTest {

    private static int assertions = 0;

    private static void assertTrue(boolean cond, String msg) {
        assertions++;
        if (!cond) {
            throw new AssertionError("Assertion failed: " + msg);
        }
    }

    private static void assertEquals(int expected, int actual, String msg) {
        assertions++;
        if (expected != actual) {
            throw new AssertionError(msg + " (expected=" + expected + ", actual=" + actual + ")");
        }
    }

    private static void assertEquals(Object expected, Object actual, String msg) {
        assertions++;
        if (expected == null ? actual != null : !expected.equals(actual)) {
            throw new AssertionError(msg + " (expected=" + expected + ", actual=" + actual + ")");
        }
    }

    private static byte[] frame(int type, int flags, byte[] payload) {
        int len = (payload != null) ? payload.length : 0;
        ByteArrayOutputStream out = new ByteArrayOutputStream(8 + len);
        out.write(Protocol.MAGIC_0);
        out.write(Protocol.MAGIC_1);
        out.write(type & 0xFF);
        out.write(flags & 0xFF);
        out.write(100);
        out.write(48);
        out.write((len >> 8) & 0xFF);
        out.write(len & 0xFF);
        if (len > 0) {
            out.write(payload, 0, len);
        }
        return out.toByteArray();
    }

    private static void testDetailedParsersDistinguishVersionMismatchFromMalformed() {
        // Valid desk alert
        byte[] labelBytes = "Build OK".getBytes(StandardCharsets.UTF_8);
        byte[] validDesk = new byte[Protocol.DESK_ALERT_HEADER_LEN + labelBytes.length];
        validDesk[0] = Protocol.DESK_ALERT_VERSION;
        validDesk[1] = Protocol.DESK_ALERT_SUCCESS;
        validDesk[2] = (byte) labelBytes.length;
        System.arraycopy(labelBytes, 0, validDesk, Protocol.DESK_ALERT_HEADER_LEN, labelBytes.length);

        Protocol.DeskAlertParseResult okDesk = Protocol.parseDeskAlertPayloadDetailed(validDesk, 0, validDesk.length);
        assertTrue(okDesk.isOk(), "valid desk alert should succeed");
        assertTrue(!okDesk.isVersionMismatch(), "valid desk alert is not a version mismatch");
        assertEquals(Protocol.PayloadParseError.NONE, okDesk.error, "valid desk alert error should be NONE");
        assertEquals("Build OK", okDesk.payload.label, "valid desk alert label");

        // Mismatched desk alert version byte
        byte[] badVerDesk = new byte[] {0x02, Protocol.DESK_ALERT_SUCCESS, 0x00};
        Protocol.DeskAlertParseResult mismatchDesk =
                Protocol.parseDeskAlertPayloadDetailed(badVerDesk, 0, badVerDesk.length);
        assertTrue(!mismatchDesk.isOk(), "mismatched desk alert should not be ok");
        assertTrue(mismatchDesk.isVersionMismatch(), "mismatched desk alert should be VERSION_MISMATCH");
        assertEquals(2, mismatchDesk.actualVersion, "desk alert actual version");
        assertEquals(Protocol.DESK_ALERT_VERSION & 0xFF, mismatchDesk.expectedVersion, "desk alert expected version");
        assertTrue(Protocol.parseDeskAlertPayload(badVerDesk, 0, badVerDesk.length) == null,
                "legacy parseDeskAlertPayload still returns null on version mismatch");

        // Malformed desk alert (valid version, truncated header)
        byte[] truncatedDesk = new byte[] {Protocol.DESK_ALERT_VERSION, Protocol.DESK_ALERT_SUCCESS};
        Protocol.DeskAlertParseResult malformedDesk =
                Protocol.parseDeskAlertPayloadDetailed(truncatedDesk, 0, truncatedDesk.length);
        assertEquals(Protocol.PayloadParseError.MALFORMED, malformedDesk.error, "truncated desk alert is MALFORMED");
        assertTrue(!malformedDesk.isVersionMismatch(), "truncated desk alert is not VERSION_MISMATCH");

        // Valid acoustic cmd
        byte[] validCmd = new byte[Protocol.ACOUSTIC_CMD_PAYLOAD_LEN];
        Protocol.encodeAcousticCmdPayload(validCmd, 0, Protocol.ACOUSTIC_CMD_SET_SENSOR_LIVE, 1, 0);
        Protocol.AcousticCmdParseResult okCmd = Protocol.parseAcousticCmdPayloadDetailed(validCmd, 0, validCmd.length);
        assertTrue(okCmd.isOk(), "valid acoustic cmd should succeed");
        assertEquals(Protocol.ACOUSTIC_CMD_SET_SENSOR_LIVE, okCmd.payload.cmd, "acoustic cmd id");

        // Mismatched acoustic cmd version byte
        byte[] badVerCmd = new byte[] {0x03, Protocol.ACOUSTIC_CMD_SET_SENSOR_LIVE, 0x01, 0x00};
        Protocol.AcousticCmdParseResult mismatchCmd =
                Protocol.parseAcousticCmdPayloadDetailed(badVerCmd, 0, badVerCmd.length);
        assertTrue(mismatchCmd.isVersionMismatch(), "mismatched acoustic cmd should be VERSION_MISMATCH");
        assertEquals(3, mismatchCmd.actualVersion, "acoustic cmd actual version");
        assertTrue(Protocol.parseAcousticCmdPayload(badVerCmd, 0, badVerCmd.length) == null,
                "legacy parseAcousticCmdPayload still returns null on version mismatch");

        // Malformed acoustic cmd (valid version, short payload)
        byte[] shortCmd = new byte[] {Protocol.ACOUSTIC_CMD_VERSION, 0x01};
        Protocol.AcousticCmdParseResult malformedCmd =
                Protocol.parseAcousticCmdPayloadDetailed(shortCmd, 0, shortCmd.length);
        assertEquals(Protocol.PayloadParseError.MALFORMED, malformedCmd.error, "short acoustic cmd is MALFORMED");
    }

    private static void testServiceCallbackDebounceAndReset() {
        AudioBridgeService service = new AudioBridgeService();
        try {
            AtomicInteger triggerCount = new AtomicInteger(0);
            AtomicInteger clearCount = new AtomicInteger(0);
            AtomicInteger lastType = new AtomicInteger(0);
            AtomicInteger lastVer = new AtomicInteger(0);

            service.setCallback(new AudioBridgeService.BridgeCallback() {
                @Override
                public void onConnectionChanged(boolean connected) {}

                @Override
                public void onAudioLevel(float level) {}

                @Override
                public void onMuteChanged(boolean muted) {}

                @Override
                public void onVersionCompatibilityChanged(boolean incompatible, int packetType, int actualVersion) {
                    if (incompatible) {
                        triggerCount.incrementAndGet();
                        lastType.set(packetType);
                        lastVer.set(actualVersion);
                    } else {
                        clearCount.incrementAndGet();
                    }
                }
            });

            // Desk alert version mismatch triggers callback once
            byte[] badDesk = new byte[] {0x02, Protocol.DESK_ALERT_INFO, 0x00};
            service.handleDeskAlertPayload(badDesk, 0, badDesk.length);
            assertTrue(service.isVersionIncompatibleActive(), "service should mark version incompatible");
            assertEquals(1, triggerCount.get(), "callback triggered once");
            assertEquals(Protocol.TYPE_DESK_ALERT, lastType.get(), "packet type recorded");
            assertEquals(2, lastVer.get(), "actual version recorded");

            // Repeated mismatched packets in same session are debounced
            byte[] badAcoustic = new byte[] {0x04, Protocol.ACOUSTIC_CMD_SET_SENSOR_LIVE, 0x01, 0x00};
            service.handleAcousticCmdPayload(badAcoustic, 0, badAcoustic.length, true);
            assertEquals(1, triggerCount.get(), "second mismatch in same session must be debounced");

            // Clear on disconnect/reconnect
            service.clearVersionIncompatibleState();
            assertTrue(!service.isVersionIncompatibleActive(), "version incompatible flag cleared");
            assertEquals(1, clearCount.get(), "clear callback dispatched");

            // New session can report acoustic cmd mismatch
            service.handleAcousticCmdPayload(badAcoustic, 0, badAcoustic.length, true);
            assertEquals(2, triggerCount.get(), "new session reports mismatch again");
            assertEquals(Protocol.TYPE_ACOUSTIC_CMD, lastType.get(), "acoustic cmd type recorded");
            assertEquals(4, lastVer.get(), "acoustic cmd version recorded");
        } finally {
            service.onDestroy();
        }
    }

    private static void testStreamControlReaderUnknownTypeAndControlContinuity() throws Exception {
        final int gen = 11;
        AudioBridgeService service = new AudioBridgeService();
        ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
        ((AtomicInteger) TestSupport.getField(service, "sessionGen")).set(gen);
        TestSupport.setField(service, "currentMode", Mode.USB);
        try {
            AtomicInteger mismatchCount = new AtomicInteger(0);
            AtomicInteger mismatchType = new AtomicInteger(0);
            AtomicInteger mismatchVer = new AtomicInteger(0);
            AtomicBoolean muteObserved = new AtomicBoolean(false);

            service.setCallback(new AudioBridgeService.BridgeCallback() {
                @Override
                public void onConnectionChanged(boolean connected) {}

                @Override
                public void onAudioLevel(float level) {}

                @Override
                public void onMuteChanged(boolean muted) {
                    if (muted) {
                        muteObserved.set(true);
                    }
                }

                @Override
                public void onVersionCompatibilityChanged(boolean incompatible, int packetType, int actualVersion) {
                    if (incompatible) {
                        mismatchCount.incrementAndGet();
                        mismatchType.set(packetType);
                        mismatchVer.set(actualVersion);
                    }
                }
            });

            // USB stream: unknown extension packet type 0x7F followed by core TYPE_CTRL (mute)
            ByteArrayOutputStream usbStream = new ByteArrayOutputStream();
            usbStream.write(frame(0x7F, 0, new byte[] {0x01, 0x02, 0x03}));
            usbStream.write(frame(Protocol.TYPE_CTRL, Protocol.FLAG_MUTED, null));

            AtomicBoolean alive = new AtomicBoolean(true);
            AtomicLong lastRx = new AtomicLong(0L);
            AtomicBoolean hbArmed = new AtomicBoolean(false);
            Closeable noopCloseable = () -> {};

            service.runStreamControlReaderLoop(
                    noopCloseable,
                    new ByteArrayInputStream(usbStream.toByteArray()),
                    Protocol.SR_USB,
                    gen,
                    true,
                    alive,
                    lastRx,
                    hbArmed);

            assertEquals(1, mismatchCount.get(), "USB unknown extension type triggers compatibility callback");
            assertEquals(0x7F, mismatchType.get(), "unknown extension type reported");
            assertEquals(-1, mismatchVer.get(), "unknown extension type version is -1");
            assertTrue(muteObserved.get(), "core TYPE_CTRL still processed without interruption");

            // Bluetooth stream (allowKeySync=false): unknown type must NOT trigger extension version alert
            service.clearVersionIncompatibleState();
            mismatchCount.set(0);
            ByteArrayOutputStream btStream = new ByteArrayOutputStream();
            btStream.write(frame(0x7F, 0, new byte[] {0x01, 0x02}));
            alive.set(true);
            service.runStreamControlReaderLoop(
                    noopCloseable,
                    new ByteArrayInputStream(btStream.toByteArray()),
                    Protocol.SR_BT,
                    gen,
                    false,
                    alive,
                    lastRx,
                    hbArmed);
            assertEquals(0, mismatchCount.get(), "Bluetooth mode excluded from extension version negotiation");
        } finally {
            service.onDestroy();
        }
    }

    private static void testWatchStringsEnAndZh() {
        String enBanner = WatchStrings.versionMismatchBanner(WatchStrings.Lang.EN);
        String zhBanner = WatchStrings.versionMismatchBanner(WatchStrings.Lang.ZH);
        String enHint = WatchStrings.versionMismatchHint(WatchStrings.Lang.EN);
        String zhHint = WatchStrings.versionMismatchHint(WatchStrings.Lang.ZH);

        assertTrue(enBanner != null && !enBanner.isEmpty(), "EN banner non-empty");
        assertTrue(zhBanner != null && !zhBanner.isEmpty(), "ZH banner non-empty");
        assertTrue(enHint != null && !enHint.isEmpty(), "EN hint non-empty");
        assertTrue(zhHint != null && !zhHint.isEmpty(), "ZH hint non-empty");
        assertTrue(!enBanner.equals(zhBanner), "EN and ZH banners distinct");
        assertTrue(!enHint.equals(zhHint), "EN and ZH hints distinct");
    }

    public static void main(String[] args) throws Exception {
        testDetailedParsersDistinguishVersionMismatchFromMalformed();
        testServiceCallbackDebounceAndReset();
        testStreamControlReaderUnknownTypeAndControlContinuity();
        testWatchStringsEnAndZh();
        System.out.println("VersionCompatibilityTest: all " + assertions + " assertions passed.");
    }
}
