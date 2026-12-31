package com.nomi.watchmic;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.Closeable;
import java.io.IOException;
import java.io.InputStream;
import java.io.PipedInputStream;
import java.io.PipedOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;
import java.util.concurrent.atomic.AtomicReference;

/**
 * JVM unit tests for AudioBridgeService.runStreamControlReaderLoop:
 * buffered stream read counts, reusable payload scratch array, frame dispatch,
 * magic-byte resync, oversize payload disconnect, non-stalling short frames, and EOF teardown.
 */
public class StreamControlReaderTest {

    private static final class CountingInputStream extends InputStream {
        private final InputStream delegate;
        final AtomicInteger singleByteReads = new AtomicInteger(0);
        final AtomicInteger bulkReads = new AtomicInteger(0);

        CountingInputStream(InputStream delegate) {
            this.delegate = delegate;
        }

        int totalReads() {
            return singleByteReads.get() + bulkReads.get();
        }

        @Override
        public int read() throws IOException {
            singleByteReads.incrementAndGet();
            return delegate.read();
        }

        @Override
        public int read(byte[] b, int off, int len) throws IOException {
            bulkReads.incrementAndGet();
            return delegate.read(b, off, len);
        }

        @Override
        public void close() throws IOException {
            delegate.close();
        }
    }

    /**
     * Simulates discrete socket flushes where each bulk read returns at most one queued chunk.
     */
    private static final class ChunkedInputStream extends InputStream {
        private final byte[][] chunks;
        private int chunkIndex = 0;
        private int chunkOffset = 0;

        ChunkedInputStream(byte[]... chunks) {
            this.chunks = chunks;
        }

        @Override
        public int read() {
            while (chunkIndex < chunks.length && chunkOffset >= chunks[chunkIndex].length) {
                chunkIndex++;
                chunkOffset = 0;
            }
            if (chunkIndex >= chunks.length) {
                return -1;
            }
            return chunks[chunkIndex][chunkOffset++] & 0xFF;
        }

        @Override
        public int read(byte[] b, int off, int len) {
            if (len == 0) {
                return 0;
            }
            while (chunkIndex < chunks.length && chunkOffset >= chunks[chunkIndex].length) {
                chunkIndex++;
                chunkOffset = 0;
            }
            if (chunkIndex >= chunks.length) {
                return -1;
            }
            byte[] cur = chunks[chunkIndex];
            int avail = cur.length - chunkOffset;
            int toCopy = Math.min(len, avail);
            System.arraycopy(cur, chunkOffset, b, off, toCopy);
            chunkOffset += toCopy;
            return toCopy;
        }
    }

    private static final class RecordingCloseable implements Closeable {
        final AtomicInteger closeCalls = new AtomicInteger(0);

        @Override
        public void close() {
            closeCalls.incrementAndGet();
        }
    }

    private static final class AlertRecord {
        final int kind;
        final String label;

        AlertRecord(int kind, String label) {
            this.kind = kind;
            this.label = label;
        }
    }

    public static void main(String[] args) throws Exception {
        TestSupport.resetPassed();
        testDispatchAllFrameTypesAndSingleBatchReadCount();
        testKeySyncSkippedWhenDisallowed();
        testMagicByteResyncOverGarbage();
        testOversizePayloadDisconnectsAndClosesSocket();
        testShortFrameDoesNotStallAndBatchesOneReadPerFlush();
        testEofTeardownEmptyAndTruncatedHeader();
        testWatchdogArmedOnlyByHeartbeatAndLegacyClientsStayConnected();
        System.out.println("StreamControlReaderTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static AudioBridgeService createActiveService(int gen, Mode mode) {
        AudioBridgeService service = new AudioBridgeService();
        ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
        ((AtomicInteger) TestSupport.getField(service, "sessionGen")).set(gen);
        TestSupport.setField(service, "currentMode", mode);
        return service;
    }

    private static void destroyService(AudioBridgeService service) {
        if (service != null) {
            service.onDestroy();
        }
    }

    private static byte[] buildFrame(byte type, int flags, byte[] payload) {
        int len = (payload == null) ? 0 : payload.length;
        byte[] out = new byte[8 + len];
        out[0] = Protocol.MAGIC_0;
        out[1] = Protocol.MAGIC_1;
        out[2] = type;
        out[3] = (byte) (flags & 0xFF);
        out[4] = 0;
        out[5] = 0;
        out[6] = (byte) ((len >>> 8) & 0xFF);
        out[7] = (byte) (len & 0xFF);
        if (len > 0) {
            System.arraycopy(payload, 0, out, 8, len);
        }
        return out;
    }

    private static byte[] buildHeaderOnly(byte type, int flags, int declaredLen) {
        return new byte[]{
                Protocol.MAGIC_0,
                Protocol.MAGIC_1,
                type,
                (byte) (flags & 0xFF),
                0,
                0,
                (byte) ((declaredLen >>> 8) & 0xFF),
                (byte) (declaredLen & 0xFF)
        };
    }

    private static byte[] buildDeskAlertPayload(int kind, String label) {
        byte[] utf8 = label.getBytes(StandardCharsets.UTF_8);
        byte[] payload = new byte[Protocol.DESK_ALERT_HEADER_LEN + utf8.length];
        payload[0] = Protocol.DESK_ALERT_VERSION;
        payload[1] = (byte) (kind & 0xFF);
        payload[2] = (byte) (utf8.length & 0xFF);
        System.arraycopy(utf8, 0, payload, Protocol.DESK_ALERT_HEADER_LEN, utf8.length);
        return payload;
    }

    private static byte[] buildAcousticCmdPayload(int cmd, int arg0, int arg1) {
        return new byte[]{
                Protocol.ACOUSTIC_CMD_VERSION,
                (byte) (cmd & 0xFF),
                (byte) (arg0 & 0xFF),
                (byte) (arg1 & 0xFF)
        };
    }

    private static byte[] concat(byte[]... parts) throws IOException {
        ByteArrayOutputStream baos = new ByteArrayOutputStream();
        for (byte[] p : parts) {
            baos.write(p);
        }
        return baos.toByteArray();
    }

    private static void testDispatchAllFrameTypesAndSingleBatchReadCount() throws Exception {
        final int gen = 7;
        AudioBridgeService service = createActiveService(gen, Mode.USB);
        try {
            final List<Boolean> muteEvents = new ArrayList<>();
            final List<AlertRecord> alertEvents = new ArrayList<>();
            final AtomicReference<String> syncedFingerprint = new AtomicReference<>(null);

            service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
                @Override
                public void onMuteChanged(boolean muted) {
                    muteEvents.add(muted);
                }

                @Override
                public void onDeskAlert(int kind, String label) {
                    alertEvents.add(new AlertRecord(kind, label));
                }

                @Override
                public void onWifiPairingChanged(boolean paired, String keyIdHex) {
                    if (paired) {
                        syncedFingerprint.set(keyIdHex);
                    }
                }
            });

            byte[] psk = new byte[Protocol.WIFI_CRYPTO_KEY_LEN];
            for (int i = 0; i < psk.length; i++) {
                psk[i] = (byte) (0xA0 + i);
            }
            String expectedFp = WifiCrypto.keyFingerprint(psk);

            // Long desk alert followed by a shorter desk alert verifies payloadBuf reuse has no stale tail bytes.
            byte[] streamBytes = concat(
                    buildFrame(Protocol.TYPE_CTRL, Protocol.FLAG_MUTED, null),
                    buildFrame(Protocol.TYPE_DESK_ALERT, 0,
                            buildDeskAlertPayload(Protocol.DESK_ALERT_SUCCESS, "Build succeeded on main branch")),
                    buildFrame(Protocol.TYPE_DESK_ALERT, 0,
                            buildDeskAlertPayload(Protocol.DESK_ALERT_ERROR, "Fail")),
                    buildFrame(Protocol.TYPE_ACOUSTIC_CMD, 0,
                            buildAcousticCmdPayload(Protocol.ACOUSTIC_CMD_SET_SENSOR_LIVE, 1, 0)),
                    buildFrame(Protocol.TYPE_ACOUSTIC_CMD, 0,
                            buildAcousticCmdPayload(Protocol.ACOUSTIC_CMD_SET_DOOR_SENTINEL, 1, 0)),
                    buildFrame(Protocol.TYPE_KEY_SYNC, 0, psk),
                    buildFrame((byte) 0x7F, 0, new byte[]{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}),
                    buildFrame(Protocol.TYPE_CTRL, 0, null));

            CountingInputStream countingIn = new CountingInputStream(new ByteArrayInputStream(streamBytes));
            RecordingCloseable sock = new RecordingCloseable();
            AtomicBoolean sessionAlive = new AtomicBoolean(true);
            AtomicLong lastPeerRxMs = new AtomicLong(0L);

            service.runStreamControlReaderLoop(
                    sock, countingIn, Protocol.SR_USB, gen, true, sessionAlive, lastPeerRxMs);

            TestSupport.assertEquals("EOF should clear sessionAlive", false, sessionAlive.get());
            TestSupport.assertEquals("EOF should close socket once", 1, sock.closeCalls.get());
            TestSupport.assertTrue("lastPeerRxMs should be updated", lastPeerRxMs.get() > 0L);

            TestSupport.assertEquals("Expected two mute transitions (true, false)", 2, muteEvents.size());
            TestSupport.assertEquals("First CTRL should mute", true, muteEvents.get(0).booleanValue());
            TestSupport.assertEquals("Second CTRL should unmute", false, muteEvents.get(1).booleanValue());

            TestSupport.assertEquals("Expected two desk alerts", 2, alertEvents.size());
            TestSupport.assertEquals("First alert kind", Protocol.DESK_ALERT_SUCCESS, alertEvents.get(0).kind);
            TestSupport.assertEquals("First alert label", "Build succeeded on main branch", alertEvents.get(0).label);
            TestSupport.assertEquals("Second alert kind", Protocol.DESK_ALERT_ERROR, alertEvents.get(1).kind);
            TestSupport.assertEquals("Second alert label", "Fail", alertEvents.get(1).label);

            TestSupport.assertEquals("ACOUSTIC_CMD_SET_SENSOR_LIVE should enable sensorLiveStreamEnabled",
                    true, ((Boolean) TestSupport.getField(service, "sensorLiveStreamEnabled")).booleanValue());
            TestSupport.assertEquals("ACOUSTIC_CMD_SET_DOOR_SENTINEL should enable doorSentinelEnabled",
                    true, ((Boolean) TestSupport.getField(service, "doorSentinelEnabled")).booleanValue());
            TestSupport.assertEquals("TYPE_KEY_SYNC should sync PSK fingerprint", expectedFp, syncedFingerprint.get());

            // 8 frames (< 1024 bytes total): buffered stream should do 0 single-byte reads and
            // exactly 2 bulk reads (1 fill for the entire batch + 1 EOF read), vs 64+ reads unbuffered.
            TestSupport.assertEquals("Buffered stream must not issue single-byte read()", 0, countingIn.singleByteReads.get());
            TestSupport.assertEquals("Single batch of 8 frames should issue 1 data read + 1 EOF read", 2, countingIn.bulkReads.get());

            System.out.println("PASS testDispatchAllFrameTypesAndSingleBatchReadCount (reads=" + countingIn.totalReads() + ")");
        } finally {
            destroyService(service);
        }
    }

    private static void testKeySyncSkippedWhenDisallowed() throws Exception {
        final int gen = 8;
        AudioBridgeService service = createActiveService(gen, Mode.BLUETOOTH);
        try {
            final AtomicInteger keySyncCallbacks = new AtomicInteger(0);
            final List<Boolean> muteEvents = new ArrayList<>();
            service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
                @Override
                public void onMuteChanged(boolean muted) {
                    muteEvents.add(muted);
                }

                @Override
                public void onWifiPairingChanged(boolean paired, String keyIdHex) {
                    keySyncCallbacks.incrementAndGet();
                }
            });

            byte[] psk = new byte[Protocol.WIFI_CRYPTO_KEY_LEN];
            for (int i = 0; i < psk.length; i++) {
                psk[i] = (byte) (0x20 + i);
            }

            byte[] streamBytes = concat(
                    buildFrame(Protocol.TYPE_KEY_SYNC, 0, psk),
                    buildFrame(Protocol.TYPE_CTRL, Protocol.FLAG_MUTED, null));

            RecordingCloseable sock = new RecordingCloseable();
            AtomicBoolean sessionAlive = new AtomicBoolean(true);
            AtomicLong lastPeerRxMs = new AtomicLong(0L);

            service.runStreamControlReaderLoop(
                    sock, new ByteArrayInputStream(streamBytes), Protocol.SR_BT, gen, false, sessionAlive, lastPeerRxMs);

            TestSupport.assertEquals("KEY_SYNC must be ignored when allowKeySync=false", 0, keySyncCallbacks.get());
            TestSupport.assertEquals("Subsequent CTRL frame must still be processed after skipped KEY_SYNC", 1, muteEvents.size());
            TestSupport.assertEquals("CTRL mute flag applied", true, muteEvents.get(0).booleanValue());
            TestSupport.assertEquals("Socket closed on EOF", 1, sock.closeCalls.get());

            System.out.println("PASS testKeySyncSkippedWhenDisallowed");
        } finally {
            destroyService(service);
        }
    }

    private static void testMagicByteResyncOverGarbage() throws Exception {
        final int gen = 9;
        AudioBridgeService service = createActiveService(gen, Mode.USB);
        try {
            final List<Boolean> muteEvents = new ArrayList<>();
            final List<AlertRecord> alertEvents = new ArrayList<>();
            service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
                @Override
                public void onMuteChanged(boolean muted) {
                    muteEvents.add(muted);
                }

                @Override
                public void onDeskAlert(int kind, String label) {
                    alertEvents.add(new AlertRecord(kind, label));
                }
            });

            byte[] garbage1 = new byte[]{0x00, (byte) 0xFF, Protocol.MAGIC_0, 0x00, 0x42};
            byte[] garbage2 = new byte[]{0x11, 0x22, Protocol.MAGIC_0, 0x33};
            byte[] streamBytes = concat(
                    garbage1,
                    buildFrame(Protocol.TYPE_CTRL, Protocol.FLAG_MUTED, null),
                    garbage2,
                    buildFrame(Protocol.TYPE_DESK_ALERT, 0,
                            buildDeskAlertPayload(Protocol.DESK_ALERT_INFO, "Resynced")));

            RecordingCloseable sock = new RecordingCloseable();
            AtomicBoolean sessionAlive = new AtomicBoolean(true);
            AtomicLong lastPeerRxMs = new AtomicLong(0L);

            service.runStreamControlReaderLoop(
                    sock, new ByteArrayInputStream(streamBytes), Protocol.SR_USB, gen, true, sessionAlive, lastPeerRxMs);

            TestSupport.assertEquals("Resync should deliver CTRL frame", 1, muteEvents.size());
            TestSupport.assertEquals("CTRL mute flag", true, muteEvents.get(0).booleanValue());
            TestSupport.assertEquals("Resync should deliver DESK_ALERT frame", 1, alertEvents.size());
            TestSupport.assertEquals("Alert label after resync", "Resynced", alertEvents.get(0).label);

            System.out.println("PASS testMagicByteResyncOverGarbage");
        } finally {
            destroyService(service);
        }
    }

    private static void testOversizePayloadDisconnectsAndClosesSocket() throws Exception {
        final int gen = 10;
        AudioBridgeService service = createActiveService(gen, Mode.USB);
        try {
            final List<Boolean> muteEvents = new ArrayList<>();
            service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
                @Override
                public void onMuteChanged(boolean muted) {
                    muteEvents.add(muted);
                }
            });

            byte[] streamBytes = concat(
                    buildFrame(Protocol.TYPE_CTRL, Protocol.FLAG_MUTED, null),
                    buildHeaderOnly(Protocol.TYPE_DESK_ALERT, 0, 4097),
                    buildFrame(Protocol.TYPE_CTRL, 0, null));

            RecordingCloseable sock = new RecordingCloseable();
            AtomicBoolean sessionAlive = new AtomicBoolean(true);
            AtomicLong lastPeerRxMs = new AtomicLong(0L);

            service.runStreamControlReaderLoop(
                    sock, new ByteArrayInputStream(streamBytes), Protocol.SR_USB, gen, true, sessionAlive, lastPeerRxMs);

            TestSupport.assertEquals("Oversize frame (>4096) must clear sessionAlive", false, sessionAlive.get());
            TestSupport.assertEquals("Oversize frame (>4096) must close socket", 1, sock.closeCalls.get());
            TestSupport.assertEquals("Only frame before oversize header should be processed", 1, muteEvents.size());
            TestSupport.assertEquals("First frame mute state", true, muteEvents.get(0).booleanValue());

            System.out.println("PASS testOversizePayloadDisconnectsAndClosesSocket");
        } finally {
            destroyService(service);
        }
    }

    private static void testShortFrameDoesNotStallAndBatchesOneReadPerFlush() throws Exception {
        // Part A: A single 8-byte frame written to a live pipe must be processed immediately without waiting for 1024 bytes.
        final int genPipe = 11;
        AudioBridgeService pipeService = createActiveService(genPipe, Mode.USB);
        final CountDownLatch mutedLatch = new CountDownLatch(1);
        pipeService.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
            @Override
            public void onMuteChanged(boolean muted) {
                if (muted) {
                    mutedLatch.countDown();
                }
            }
        });

        PipedOutputStream pipeOut = new PipedOutputStream();
        PipedInputStream pipeIn = new PipedInputStream(pipeOut, 256);
        CountingInputStream countingPipeIn = new CountingInputStream(pipeIn);
        RecordingCloseable pipeSock = new RecordingCloseable();
        AtomicBoolean pipeAlive = new AtomicBoolean(true);
        AtomicLong pipeRxMs = new AtomicLong(0L);

        Thread readerThread = new Thread(
                () -> pipeService.runStreamControlReaderLoop(
                        pipeSock, countingPipeIn, Protocol.SR_USB, genPipe, true, pipeAlive, pipeRxMs),
                "test-ctrl-pipe");
        readerThread.start();

        pipeOut.write(buildFrame(Protocol.TYPE_CTRL, Protocol.FLAG_MUTED, null));
        pipeOut.flush();

        TestSupport.assertTrue("Single 8-byte CTRL frame must not stall in BufferedInputStream",
                mutedLatch.await(2, TimeUnit.SECONDS));

        pipeOut.close();
        readerThread.join(2000);
        TestSupport.assertEquals("Pipe reader thread should exit cleanly on EOF", false, readerThread.isAlive());
        TestSupport.assertEquals("Pipe sessionAlive cleared on EOF", false, pipeAlive.get());
        TestSupport.assertEquals("Pipe socket closed on EOF", 1, pipeSock.closeCalls.get());
        TestSupport.assertEquals("Pipe buffered reader must use 0 single-byte reads", 0, countingPipeIn.singleByteReads.get());
        destroyService(pipeService);

        // Part B: 3 discrete flushed batches of 2 frames each (6 frames total) => 1 read per batch + 1 EOF = 4 reads.
        final int genBatch = 12;
        AudioBridgeService batchService = createActiveService(genBatch, Mode.BLUETOOTH);
        final List<AlertRecord> alerts = new ArrayList<>();
        batchService.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
            @Override
            public void onDeskAlert(int kind, String label) {
                alerts.add(new AlertRecord(kind, label));
            }
        });

        byte[] batch1 = concat(
                buildFrame(Protocol.TYPE_CTRL, Protocol.FLAG_MUTED, null),
                buildFrame(Protocol.TYPE_DESK_ALERT, 0, buildDeskAlertPayload(Protocol.DESK_ALERT_INFO, "B1")));
        byte[] batch2 = concat(
                buildFrame(Protocol.TYPE_CTRL, 0, null),
                buildFrame(Protocol.TYPE_DESK_ALERT, 0, buildDeskAlertPayload(Protocol.DESK_ALERT_INFO, "B2")));
        byte[] batch3 = concat(
                buildFrame(Protocol.TYPE_CTRL, Protocol.FLAG_MUTED, null),
                buildFrame(Protocol.TYPE_DESK_ALERT, 0, buildDeskAlertPayload(Protocol.DESK_ALERT_INFO, "B3")));

        CountingInputStream chunkedCountingIn =
                new CountingInputStream(new ChunkedInputStream(batch1, batch2, batch3));
        RecordingCloseable batchSock = new RecordingCloseable();
        AtomicBoolean batchAlive = new AtomicBoolean(true);
        AtomicLong batchRxMs = new AtomicLong(0L);

        batchService.runStreamControlReaderLoop(
                batchSock, chunkedCountingIn, Protocol.SR_BT, genBatch, false, batchAlive, batchRxMs);

        TestSupport.assertEquals("All 3 batched alerts should be delivered", 3, alerts.size());
        TestSupport.assertEquals("Alert 1 label", "B1", alerts.get(0).label);
        TestSupport.assertEquals("Alert 2 label", "B2", alerts.get(1).label);
        TestSupport.assertEquals("Alert 3 label", "B3", alerts.get(2).label);
        TestSupport.assertEquals("Chunked buffered reader must use 0 single-byte reads",
                0, chunkedCountingIn.singleByteReads.get());
        TestSupport.assertEquals("3 flushed batches should trigger 3 data reads + 1 EOF read (vs 48 header reads unbuffered)",
                4, chunkedCountingIn.bulkReads.get());
        destroyService(batchService);

        System.out.println("PASS testShortFrameDoesNotStallAndBatchesOneReadPerFlush (batchReads="
                + chunkedCountingIn.totalReads() + ")");
    }

    private static void testEofTeardownEmptyAndTruncatedHeader() {
        final int gen = 13;
        AudioBridgeService service = createActiveService(gen, Mode.USB);

        // Empty stream (immediate EOF at b0)
        RecordingCloseable emptySock = new RecordingCloseable();
        AtomicBoolean emptyAlive = new AtomicBoolean(true);
        AtomicLong emptyRx = new AtomicLong(0L);
        service.runStreamControlReaderLoop(
                emptySock, new ByteArrayInputStream(new byte[0]), Protocol.SR_USB, gen, true, emptyAlive, emptyRx);
        TestSupport.assertEquals("Empty EOF clears sessionAlive", false, emptyAlive.get());
        TestSupport.assertEquals("Empty EOF closes socket", 1, emptySock.closeCalls.get());
        TestSupport.assertEquals("Empty EOF leaves lastPeerRxMs unchanged", 0L, emptyRx.get());

        // Truncated header (EOF at b1)
        RecordingCloseable truncSock = new RecordingCloseable();
        AtomicBoolean truncAlive = new AtomicBoolean(true);
        AtomicLong truncRx = new AtomicLong(0L);
        service.runStreamControlReaderLoop(
                truncSock,
                new ByteArrayInputStream(new byte[]{Protocol.MAGIC_0}),
                Protocol.SR_USB,
                gen,
                true,
                truncAlive,
                truncRx);
        TestSupport.assertEquals("Truncated EOF clears sessionAlive", false, truncAlive.get());
        TestSupport.assertEquals("Truncated EOF closes socket", 1, truncSock.closeCalls.get());
        TestSupport.assertEquals("Truncated EOF leaves lastPeerRxMs unchanged", 0L, truncRx.get());
        destroyService(service);

        System.out.println("PASS testEofTeardownEmptyAndTruncatedHeader");
    }

    private static void testWatchdogArmedOnlyByHeartbeatAndLegacyClientsStayConnected() throws Exception {
        final int gen = 14;
        AudioBridgeService service = createActiveService(gen, Mode.BLUETOOTH);
        try {
            // 1. Legacy PC client sends TYPE_ACOUSTIC_CMD + TYPE_CTRL without TYPE_HEARTBEAT.
            byte[] nonHeartbeatStream = concat(
                    buildFrame(Protocol.TYPE_ACOUSTIC_CMD, 0,
                            buildAcousticCmdPayload(Protocol.ACOUSTIC_CMD_SET_PRESENCE_WAKE, 0, 0)),
                    buildFrame(Protocol.TYPE_ACOUSTIC_CMD, 0,
                            buildAcousticCmdPayload(Protocol.ACOUSTIC_CMD_SET_DOOR_SENTINEL, 0, 0)),
                    buildFrame(Protocol.TYPE_ACOUSTIC_CMD, 0,
                            buildAcousticCmdPayload(Protocol.ACOUSTIC_CMD_SET_SENSOR_LIVE, 0, 0)),
                    buildFrame(Protocol.TYPE_CTRL, Protocol.FLAG_MUTED, null));

            RecordingCloseable legacySock = new RecordingCloseable();
            AtomicBoolean legacyAlive = new AtomicBoolean(true);
            AtomicLong legacyRxMs = new AtomicLong(0L);
            AtomicBoolean legacyArmed = new AtomicBoolean(false);

            service.runStreamControlReaderLoop(
                    legacySock,
                    new ByteArrayInputStream(nonHeartbeatStream),
                    Protocol.SR_BT,
                    gen,
                    false,
                    legacyAlive,
                    legacyRxMs,
                    legacyArmed);

            TestSupport.assertTrue("Non-heartbeat frames must still update lastPeerRxMs", legacyRxMs.get() > 0L);
            TestSupport.assertEquals("TYPE_ACOUSTIC_CMD and TYPE_CTRL must not arm peerHeartbeatArmed",
                    false, legacyArmed.get());
            TestSupport.assertEquals("Unarmed watchdog must not time out even after >6500ms",
                    false,
                    AudioBridgeService.isPeerHeartbeatTimedOut(
                            legacyArmed.get(), legacyRxMs.get(), legacyRxMs.get() + 20_000L));

            // 2. Patched PC client sends TYPE_HEARTBEAT -> arms peerHeartbeatArmed and updates lastPeerRxMs.
            byte[] heartbeatStream = concat(
                    buildFrame(Protocol.TYPE_HEARTBEAT, 0, null),
                    buildFrame(Protocol.TYPE_ACOUSTIC_CMD, 0,
                            buildAcousticCmdPayload(Protocol.ACOUSTIC_CMD_SET_SENSOR_LIVE, 1, 0)));

            RecordingCloseable hbSock = new RecordingCloseable();
            AtomicBoolean hbAlive = new AtomicBoolean(true);
            AtomicLong hbRxMs = new AtomicLong(0L);
            AtomicBoolean hbArmed = new AtomicBoolean(false);

            service.runStreamControlReaderLoop(
                    hbSock,
                    new ByteArrayInputStream(heartbeatStream),
                    Protocol.SR_BT,
                    gen,
                    false,
                    hbAlive,
                    hbRxMs,
                    hbArmed);

            TestSupport.assertTrue("TYPE_HEARTBEAT must update lastPeerRxMs", hbRxMs.get() > 0L);
            TestSupport.assertEquals("TYPE_HEARTBEAT must arm peerHeartbeatArmed", true, hbArmed.get());
            TestSupport.assertEquals("Armed watchdog must not time out at exactly 6500ms",
                    false,
                    AudioBridgeService.isPeerHeartbeatTimedOut(
                            hbArmed.get(), hbRxMs.get(), hbRxMs.get() + AudioBridgeService.PEER_HEARTBEAT_TIMEOUT_MS));
            TestSupport.assertEquals("Armed watchdog must time out after 6500ms",
                    true,
                    AudioBridgeService.isPeerHeartbeatTimedOut(
                            hbArmed.get(),
                            hbRxMs.get(),
                            hbRxMs.get() + AudioBridgeService.PEER_HEARTBEAT_TIMEOUT_MS + 1L));
            TestSupport.assertEquals("Armed watchdog must not time out when lastPeerRxMs is 0",
                    false, AudioBridgeService.isPeerHeartbeatTimedOut(true, 0L, 20_000L));

            // 3. 7-parameter overload handles TYPE_HEARTBEAT safely with null peerHeartbeatArmed.
            RecordingCloseable overloadSock = new RecordingCloseable();
            AtomicBoolean overloadAlive = new AtomicBoolean(true);
            AtomicLong overloadRxMs = new AtomicLong(0L);
            service.runStreamControlReaderLoop(
                    overloadSock,
                    new ByteArrayInputStream(buildFrame(Protocol.TYPE_HEARTBEAT, 0, null)),
                    Protocol.SR_BT,
                    gen,
                    false,
                    overloadAlive,
                    overloadRxMs);
            TestSupport.assertTrue("7-param overload updates lastPeerRxMs on TYPE_HEARTBEAT", overloadRxMs.get() > 0L);

            System.out.println("PASS testWatchdogArmedOnlyByHeartbeatAndLegacyClientsStayConnected");
        } finally {
            destroyService(service);
        }
    }
}
