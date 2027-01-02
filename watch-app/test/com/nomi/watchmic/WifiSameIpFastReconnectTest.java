package com.nomi.watchmic;

import android.media.AudioManager;
import android.media.AudioRecord;

import java.io.IOException;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.net.SocketException;
import java.net.SocketTimeoutException;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.concurrent.BlockingQueue;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;
import java.util.concurrent.atomic.AtomicReference;

/**
 * JVM unit tests verifying watch-side Wi-Fi fast reconnect on same-IP authenticated probes:
 * 1. Locked connected peer receiving a same-IP authenticated 5-part NOMI_PC_HERE with a new
 *    pcNonce receives a unicast NOMI_WATCH_HELLO, does not replace wifiCryptoSession until
 *    7-part pairAuth arrives, rotates wifiCryptoSession in-place, and continues streaming
 *    encrypted uplink audio on the rotated session without tearing down AudioRecord or disconnecting.
 * 2. Controllable thread interleaving: audio thread acquires the old session snapshot at the top
 *    of runWifiLoop, pauses while discovery rotates to the new session and closes the old session,
 *    then resumes and continues uplink on the new session without releasing/recreating AudioRecord.
 * 3. Recovery branch (desktop.needsReopen): in-place session rotation while callOwnsRoute() holds
 *    the route does not tear down peer audio state (Wi-Fi lock / connection); once the call ends,
 *    the recorder reopens and resumes encrypted uplink on the rotated session.
 * 4. Genuine disconnect (peer timeout) still releases AudioRecord, clears session/lock, and
 *    fires disconnect notification.
 * 5. Locked connected peer receiving a same-IP 5-part probe with the active session's pcNonce
 *    drops it without sending NOMI_WATCH_HELLO.
 * 6. Repeated same-IP probes with distinct new pcNonces within WIFI_CONNECTED_PROBE_REPLY_COOLDOWN_MS
 *    are rate-limited until cooldown expires.
 * 7. Security guardrails: probes from a non-locked IP or with invalid PSK HMAC are rejected
 *    without reply and do not disturb the active encrypted session.
 */
public class WifiSameIpFastReconnectTest {

    private static final int PC_DISCOVERY_PORT = 43123;
    private static final int PC_UPLINK_PORT = 19876;

    private static final class PacketRecord {
        final InetAddress address;
        final int port;
        final String payload;

        PacketRecord(InetAddress address, int port, String payload) {
            this.address = address;
            this.port = port;
            this.payload = payload;
        }
    }

    private static final class UplinkPacketRecord {
        final InetAddress address;
        final int port;
        final byte[] data;

        UplinkPacketRecord(InetAddress address, int port, byte[] data) {
            this.address = address;
            this.port = port;
            this.data = data;
        }
    }

    private static class FakeUplinkSocket extends DatagramSocket {
        final BlockingQueue<UplinkPacketRecord> sent = new LinkedBlockingQueue<>();
        final AtomicBoolean closedFlag = new AtomicBoolean(false);

        FakeUplinkSocket() throws IOException {
            super(0);
        }

        @Override
        public void send(DatagramPacket p) throws IOException {
            if (closedFlag.get()) {
                throw new SocketException("Socket closed");
            }
            byte[] copy = Arrays.copyOfRange(p.getData(), p.getOffset(), p.getOffset() + p.getLength());
            sent.add(new UplinkPacketRecord(p.getAddress(), p.getPort(), copy));
        }

        @Override
        public void close() {
            closedFlag.set(true);
            super.close();
        }
    }

    private static final class FakeDiscoverySocket extends DatagramSocket {
        final BlockingQueue<PacketRecord> incoming = new LinkedBlockingQueue<>();
        final BlockingQueue<PacketRecord> sent = new LinkedBlockingQueue<>();
        final AtomicInteger receiveCalls = new AtomicInteger(0);
        final AtomicBoolean closedFlag = new AtomicBoolean(false);
        private volatile int soTimeoutMs = 50;

        FakeDiscoverySocket() throws IOException {
            super(0);
        }

        @Override
        public synchronized void setSoTimeout(int timeout) throws SocketException {
            this.soTimeoutMs = timeout;
            super.setSoTimeout(timeout);
        }

        @Override
        public synchronized int getSoTimeout() {
            return soTimeoutMs;
        }

        @Override
        public void send(DatagramPacket p) throws IOException {
            if (closedFlag.get()) {
                throw new SocketException("Socket closed");
            }
            String payload = new String(p.getData(), p.getOffset(), p.getLength(), StandardCharsets.UTF_8);
            sent.add(new PacketRecord(p.getAddress(), p.getPort(), payload));
        }

        @Override
        public void receive(DatagramPacket p) throws IOException {
            receiveCalls.incrementAndGet();
            long deadlineNs = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(Math.max(10, soTimeoutMs));
            while (!closedFlag.get()) {
                long remainingMs = TimeUnit.NANOSECONDS.toMillis(deadlineNs - System.nanoTime());
                if (remainingMs <= 0L) {
                    throw new SocketTimeoutException("fake timeout");
                }
                try {
                    PacketRecord rec = incoming.poll(Math.min(15L, remainingMs), TimeUnit.MILLISECONDS);
                    if (rec != null) {
                        byte[] bytes = rec.payload.getBytes(StandardCharsets.UTF_8);
                        System.arraycopy(bytes, 0, p.getData(), 0, bytes.length);
                        p.setLength(bytes.length);
                        p.setAddress(rec.address);
                        p.setPort(rec.port);
                        return;
                    }
                } catch (InterruptedException e) {
                    Thread.currentThread().interrupt();
                    throw new SocketException("Interrupted");
                }
            }
            throw new SocketException("Socket closed");
        }

        @Override
        public void close() {
            closedFlag.set(true);
            super.close();
        }

        void deliver(String payload, InetAddress fromAddr, int fromPort) {
            incoming.add(new PacketRecord(fromAddr, fromPort, payload));
        }
    }

    private interface ReadActiveSessionHook {
        void onSessionRead(WifiCrypto.Session session);
    }

    private static final class FastReconnectHarness {
        final byte[] psk = WifiCrypto.randomBytes(Protocol.WIFI_CRYPTO_KEY_LEN);
        final InetAddress lockedPcAddr;
        final InetAddress otherHostAddr;
        final FakeUplinkSocket uplinkSock;
        final FakeDiscoverySocket discSock;
        final DatagramSocket downSock;
        final AtomicInteger audioRecordCreates = new AtomicInteger(0);
        final AtomicInteger audioRecordReleases = new AtomicInteger(0);
        final AtomicInteger disconnectCallbacks = new AtomicInteger(0);
        final AtomicInteger injectReadErrors = new AtomicInteger(0);
        final AtomicReference<ReadActiveSessionHook> sessionReadHook = new AtomicReference<>(null);
        volatile boolean afterAudioRead = false;
        final ServiceTestSupport.BaseTestableAudioBridgeService service;

        FastReconnectHarness() throws Exception {
            this.lockedPcAddr = InetAddress.getByName("192.168.1.10");
            this.otherHostAddr = InetAddress.getByName("192.168.1.99");
            this.uplinkSock = new FakeUplinkSocket() {
                @Override
                public void send(DatagramPacket p) throws IOException {
                    afterAudioRead = false;
                    super.send(p);
                }
            };
            this.discSock = new FakeDiscoverySocket();
            this.downSock = new DatagramSocket(0, InetAddress.getByName("127.0.0.1"));
            this.downSock.setSoTimeout(50);

            this.service = new ServiceTestSupport.BaseTestableAudioBridgeService(10L) {
                @Override
                DatagramSocket createUdpUplinkSocket() {
                    return uplinkSock;
                }

                @Override
                DatagramSocket createUdpBoundSocket(int port, boolean broadcast, int timeoutMs, int gen)
                        throws IOException {
                    if (port == Protocol.UDP_DISCOVERY_PORT) {
                        discSock.setSoTimeout(timeoutMs);
                        return discSock;
                    }
                    return downSock;
                }

                @Override
                WifiCrypto.Session readActiveWifiSession() {
                    WifiCrypto.Session session = super.readActiveWifiSession();
                    ReadActiveSessionHook hook = sessionReadHook.get();
                    if (hook != null) {
                        hook.onSessionRead(session);
                    }
                    return session;
                }

                @Override
                AudioRecord createWifiAudioRecord(int sampleRate, int frameBytes, int gen) {
                    audioRecordCreates.incrementAndGet();
                    return new AudioRecord(0, AudioRecord.STATE_INITIALIZED) {
                        @Override
                        public int read(short[] audioData, int offsetInShorts, int sizeInShorts) {
                            if (injectReadErrors.getAndUpdate(v -> v > 0 ? v - 1 : 0) > 0) {
                                return AudioRecord.ERROR_INVALID_OPERATION;
                            }
                            Arrays.fill(audioData, offsetInShorts, offsetInShorts + sizeInShorts, (short) 1024);
                            try {
                                Thread.sleep(10);
                            } catch (InterruptedException e) {
                                return 0;
                            }
                            afterAudioRead = true;
                            return sizeInShorts;
                        }

                        @Override
                        public void release() {
                            audioRecordReleases.incrementAndGet();
                            super.release();
                        }
                    };
                }
            };
            this.service.fakeClockMs.set(1000L);
            this.service.wifiIdleTimeoutMs = 30_000L;
            this.service.wifiIdlePollMs = 20L;
            this.service.wifiDiscoverySocketTimeoutMs = 25;
            TestSupport.setField(this.service, "wifiPsk", Arrays.copyOf(psk, psk.length));
            this.service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
                @Override
                public void onConnectionChanged(boolean connected) {
                    if (!connected) {
                        disconnectCallbacks.incrementAndGet();
                    }
                }
            });
        }

        WifiCrypto.Session establishInitialSession(byte[] pcNonce1) throws Exception {
            service.startMode(Mode.WIFI_MIC);
            TestSupport.waitUntil(
                    () -> service.getCurrentMode() == Mode.WIFI_MIC && discSock.receiveCalls.get() >= 1,
                    2000, "Wi-Fi discovery loop should start");

            String probe1 = ServiceTestSupport.buildPcHelloForTest(
                    psk, PC_UPLINK_PORT, Protocol.UDP_DOWNLINK_PORT, pcNonce1, null);
            discSock.deliver(probe1, lockedPcAddr, PC_DISCOVERY_PORT);

            PacketRecord hello1 = discSock.sent.poll(2000, TimeUnit.MILLISECONDS);
            TestSupport.assertTrue("Initial probe must trigger unicast NOMI_WATCH_HELLO", hello1 != null);
            TestSupport.assertEquals("Initial reply must target locked PC IP", lockedPcAddr, hello1.address);
            TestSupport.assertEquals("Initial reply must target PC discovery port", PC_DISCOVERY_PORT, hello1.port);

            byte[] watchNonce = ServiceTestSupport.parseAndVerifyWatchHelloForTest(hello1.payload, psk);
            TestSupport.assertTrue("Initial NOMI_WATCH_HELLO must authenticate with PSK", watchNonce != null);

            String pairAuth1 = ServiceTestSupport.buildPcHelloForTest(
                    psk, PC_UPLINK_PORT, Protocol.UDP_DOWNLINK_PORT, pcNonce1, watchNonce);
            discSock.deliver(pairAuth1, lockedPcAddr, PC_DISCOVERY_PORT);

            TestSupport.waitUntil(
                    () -> service.isConnected()
                            && TestSupport.getField(service, "wifiCryptoSession") != null
                            && audioRecordCreates.get() >= 1,
                    2000, "Initial Wi-Fi session and AudioRecord should become active");
            WifiCrypto.Session pcSession1 = new WifiCrypto.Session(psk, watchNonce, pcNonce1);
            waitForDecryptedUplink(pcSession1, Protocol.TYPE_MIC_AUDIO, 2000L);
            return pcSession1;
        }

        WifiCrypto.Session performSameIpFastReconnect(byte[] pcNonce2, WifiCrypto.Session oldWatchSession)
                throws Exception {
            String probe2 = ServiceTestSupport.buildPcHelloForTest(
                    psk, PC_UPLINK_PORT, Protocol.UDP_DOWNLINK_PORT, pcNonce2, null);
            discSock.deliver(probe2, lockedPcAddr, PC_DISCOVERY_PORT);

            PacketRecord hello2 = discSock.sent.poll(2000, TimeUnit.MILLISECONDS);
            TestSupport.assertTrue("Connected same-IP new-nonce probe must elicit unicast NOMI_WATCH_HELLO",
                    hello2 != null);
            TestSupport.assertEquals("Unicast reply must target locked PC IP", lockedPcAddr, hello2.address);
            TestSupport.assertEquals("Unicast reply must target PC discovery port", PC_DISCOVERY_PORT, hello2.port);

            byte[] watchNonce2 = ServiceTestSupport.parseAndVerifyWatchHelloForTest(hello2.payload, psk);
            TestSupport.assertTrue("Unicast NOMI_WATCH_HELLO must authenticate with PSK", watchNonce2 != null);

            // 5-part probe alone must NOT replace wifiCryptoSession before 7-part pairAuth arrives.
            TestSupport.assertSame("5-part probe must not replace wifiCryptoSession prematurely",
                    oldWatchSession, TestSupport.getField(service, "wifiCryptoSession"));
            TestSupport.assertTrue("Old session must remain open until 7-part pairAuth completes",
                    !oldWatchSession.isClosed());

            String pairAuth2 = ServiceTestSupport.buildPcHelloForTest(
                    psk, PC_UPLINK_PORT, Protocol.UDP_DOWNLINK_PORT, pcNonce2, watchNonce2);
            discSock.deliver(pairAuth2, lockedPcAddr, PC_DISCOVERY_PORT);

            TestSupport.waitUntil(
                    () -> TestSupport.getField(service, "wifiCryptoSession") != oldWatchSession
                            && oldWatchSession.isClosed(),
                    2000, "7-part pairAuth must rotate wifiCryptoSession in-place and close old session");
            return new WifiCrypto.Session(psk, watchNonce2, pcNonce2);
        }

        void waitForDecryptedUplink(WifiCrypto.Session pcSession, byte expectedType, long timeoutMs)
                throws Exception {
            WifiCrypto.DecryptedPacket decrypted = new WifiCrypto.DecryptedPacket(2048);
            long deadlineNs = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(timeoutMs);
            while (System.nanoTime() < deadlineNs) {
                long remainingMs = Math.max(1L, TimeUnit.NANOSECONDS.toMillis(deadlineNs - System.nanoTime()));
                UplinkPacketRecord pkt = uplinkSock.sent.poll(Math.min(50L, remainingMs), TimeUnit.MILLISECONDS);
                if (pkt == null) {
                    continue;
                }
                if (pcSession.decryptUplinkForTest(pkt.data, pkt.data.length, decrypted)
                        && decrypted.type == expectedType) {
                    return;
                }
            }
            throw new AssertionError("Timed out waiting for decrypted uplink packet type=" + expectedType);
        }

        void deliverAndWaitProcessed(String payload, InetAddress fromAddr, int fromPort) throws Exception {
            int callsBefore = discSock.receiveCalls.get();
            discSock.deliver(payload, fromAddr, fromPort);
            TestSupport.waitUntil(
                    () -> discSock.receiveCalls.get() >= callsBefore + 1 && discSock.incoming.isEmpty(),
                    2000, "Discovery loop should consume packet and return to receive()");
        }

        void close() {
            sessionReadHook.set(null);
            service.stopBridge();
            service.onDestroy();
            uplinkSock.close();
            discSock.close();
            downSock.close();
        }
    }

    public static void main(String[] args) throws Exception {
        TestSupport.resetPassed();
        testSameIpNewNonceProbeTriggersUnicastHelloAndInPlaceSessionRotation();
        testControllableInterleavingAtLoopStartPreservesAudioRecordAcrossRotation();
        testRecoveryBranchPreservesSessionAcrossInPlaceRotation();
        testGenuineDisconnectStillCleansUpAudioRecord();
        testSameIpDuplicateActiveNonceProbeIsDroppedWithoutReply();
        testConnectedProbeReplyCooldownRateLimitsUntilWindowExpires();
        testNonLockedIpAndInvalidHmacProbesAreRejectedWithoutDisturbingSession();
        System.out.println("WifiSameIpFastReconnectTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static void testSameIpNewNonceProbeTriggersUnicastHelloAndInPlaceSessionRotation() throws Exception {
        FastReconnectHarness h = new FastReconnectHarness();
        WifiCrypto.Session pcSession1 = null;
        WifiCrypto.Session pcSession2 = null;
        try {
            byte[] pcNonce1 = WifiCrypto.generateHandshakeNonce();
            pcSession1 = h.establishInitialSession(pcNonce1);

            WifiCrypto.Session session1 = (WifiCrypto.Session) TestSupport.getField(h.service, "wifiCryptoSession");
            long epochBefore = ((AtomicLong) TestSupport.getField(h.service, "wifiDownlinkSeqEpoch")).get();
            int handshakesBefore = ((AtomicInteger) TestSupport.getField(h.service, "wifiHandshakeCount")).get();
            int createsBefore = h.audioRecordCreates.get();
            int disconnectsBefore = h.disconnectCallbacks.get();

            // Simulate PC pausing 2s (< 6.5s timeout) and resuming with a fresh pcNonce2.
            h.service.fakeClockMs.set(3000L);
            byte[] pcNonce2 = WifiCrypto.generateHandshakeNonce();
            pcSession2 = h.performSameIpFastReconnect(pcNonce2, session1);

            // Wait until the audio thread actually continues encrypted uplink on the rotated session.
            h.waitForDecryptedUplink(pcSession2, Protocol.TYPE_MIC_AUDIO, 2000L);

            WifiCrypto.Session session2 = (WifiCrypto.Session) TestSupport.getField(h.service, "wifiCryptoSession");
            byte[] activePcNonce = (byte[]) TestSupport.getField(h.service, "wifiActivePcNonce");
            long epochAfter = ((AtomicLong) TestSupport.getField(h.service, "wifiDownlinkSeqEpoch")).get();
            int handshakesAfter = ((AtomicInteger) TestSupport.getField(h.service, "wifiHandshakeCount")).get();

            TestSupport.assertTrue("Rotated wifiCryptoSession must be non-null and open",
                    session2 != null && !session2.isClosed());
            TestSupport.assertTrue("Previous session must be closed after in-place rotation", session1.isClosed());
            TestSupport.assertTrue("wifiActivePcNonce must update to pcNonce2", Arrays.equals(pcNonce2, activePcNonce));
            TestSupport.assertTrue("wifiDownlinkSeqEpoch must increment on rotation", epochAfter > epochBefore);
            TestSupport.assertEquals("wifiHandshakeCount must increment by 1", handshakesBefore + 1, handshakesAfter);
            TestSupport.assertTrue("Watch must remain connected throughout in-place rotation", h.service.isConnected());
            TestSupport.assertEquals("No disconnect callback should fire during in-place rotation",
                    disconnectsBefore, h.disconnectCallbacks.get());
            TestSupport.assertEquals("AudioRecord must not be destroyed/recreated during in-place rotation",
                    createsBefore, h.audioRecordCreates.get());
            TestSupport.assertEquals("AudioRecord must not be released during in-place rotation",
                    0, h.audioRecordReleases.get());
        } finally {
            if (pcSession1 != null) pcSession1.close();
            if (pcSession2 != null) pcSession2.close();
            h.close();
        }
    }

    private static void testControllableInterleavingAtLoopStartPreservesAudioRecordAcrossRotation() throws Exception {
        FastReconnectHarness h = new FastReconnectHarness();
        WifiCrypto.Session pcSession1 = null;
        WifiCrypto.Session pcSession2 = null;
        try {
            byte[] pcNonce1 = WifiCrypto.generateHandshakeNonce();
            pcSession1 = h.establishInitialSession(pcNonce1);

            final WifiCrypto.Session session1 =
                    (WifiCrypto.Session) TestSupport.getField(h.service, "wifiCryptoSession");
            int createsBefore = h.audioRecordCreates.get();
            int disconnectsBefore = h.disconnectCallbacks.get();

            // Pause the audio thread right after it acquires the old session1 snapshot at the top
            // of runWifiLoop, rotate to session2 (closing session1), then resume the audio thread.
            final CountDownLatch audioPausedWithOldSession = new CountDownLatch(1);
            final CountDownLatch allowAudioResume = new CountDownLatch(1);
            final AtomicBoolean pausedOnce = new AtomicBoolean(false);
            h.sessionReadHook.set(session -> {
                if (session == session1
                        && !h.afterAudioRead
                        && Thread.currentThread().getName().startsWith("NomiWiFi")
                        && !Thread.currentThread().getName().startsWith("NomiWiFiDown")
                        && pausedOnce.compareAndSet(false, true)) {
                    audioPausedWithOldSession.countDown();
                    try {
                        allowAudioResume.await(5, TimeUnit.SECONDS);
                    } catch (InterruptedException e) {
                        Thread.currentThread().interrupt();
                    }
                }
            });

            TestSupport.assertTrue("Audio thread must reach loop-start session read with old session1",
                    audioPausedWithOldSession.await(2, TimeUnit.SECONDS));

            // While audio thread is paused holding session1, perform same-IP fast reconnect so
            // discovery publishes session2 and closes session1.
            h.service.fakeClockMs.set(3000L);
            byte[] pcNonce2 = WifiCrypto.generateHandshakeNonce();
            pcSession2 = h.performSameIpFastReconnect(pcNonce2, session1);

            // Release the audio thread and wait for it to actually stream encrypted audio on session2.
            h.sessionReadHook.set(null);
            allowAudioResume.countDown();
            h.waitForDecryptedUplink(pcSession2, Protocol.TYPE_MIC_AUDIO, 2000L);

            WifiCrypto.Session session2 = (WifiCrypto.Session) TestSupport.getField(h.service, "wifiCryptoSession");
            TestSupport.assertTrue("Rotated session2 must be active and open",
                    session2 != null && session2 != session1 && !session2.isClosed());
            TestSupport.assertTrue("Watch must remain connected after interleaved rotation", h.service.isConnected());
            TestSupport.assertEquals("No disconnect callback may fire across interleaved rotation",
                    disconnectsBefore, h.disconnectCallbacks.get());
            TestSupport.assertEquals("AudioRecord must be created only once across interleaved rotation",
                    createsBefore, h.audioRecordCreates.get());
            TestSupport.assertEquals("AudioRecord must never be released across interleaved rotation",
                    0, h.audioRecordReleases.get());
        } finally {
            if (pcSession1 != null) pcSession1.close();
            if (pcSession2 != null) pcSession2.close();
            h.close();
        }
    }

    private static void testRecoveryBranchPreservesSessionAcrossInPlaceRotation() throws Exception {
        FastReconnectHarness h = new FastReconnectHarness();
        WifiCrypto.Session pcSession1 = null;
        WifiCrypto.Session pcSession2 = null;
        try {
            byte[] pcNonce1 = WifiCrypto.generateHandshakeNonce();
            pcSession1 = h.establishInitialSession(pcNonce1);

            final WifiCrypto.Session session1 =
                    (WifiCrypto.Session) TestSupport.getField(h.service, "wifiCryptoSession");
            int disconnectsBefore = h.disconnectCallbacks.get();

            // Simulate an active call owning the audio route + a transient AudioRecord read error
            // so runWifiLoop enters the desktop.needsReopen(...) recovery branch.
            h.service.testAudioManager.mode = AudioManager.MODE_IN_COMMUNICATION;
            h.injectReadErrors.set(1);

            TestSupport.waitUntil(
                    () -> h.audioRecordReleases.get() == 1,
                    2000, "Recovery branch should release recorder while call owns audio route");
            TestSupport.assertTrue("Wi-Fi lock must remain held during call-route recovery wait",
                    h.service.testWifiLock.isHeld());

            // Perform same-IP fast reconnect while the audio thread is waiting in the recovery branch.
            h.service.fakeClockMs.set(3000L);
            byte[] pcNonce2 = WifiCrypto.generateHandshakeNonce();
            pcSession2 = h.performSameIpFastReconnect(pcNonce2, session1);

            // End the call so the recovery branch reopens AudioRecord and resumes streaming.
            h.service.testAudioManager.mode = AudioManager.MODE_NORMAL;
            h.waitForDecryptedUplink(pcSession2, Protocol.TYPE_MIC_AUDIO, 3000L);

            TestSupport.assertTrue("Watch must remain connected after rotation during recovery",
                    h.service.isConnected());
            TestSupport.assertEquals("No disconnect callback should fire on rotation during recovery",
                    disconnectsBefore, h.disconnectCallbacks.get());
            TestSupport.assertTrue("Wi-Fi lock must remain held (no resetWifiPeerAudioState teardown)",
                    h.service.testWifiLock.isHeld());
            TestSupport.assertEquals("AudioRecord should be created twice (initial + 1 recovery reopen)",
                    2, h.audioRecordCreates.get());
            TestSupport.assertEquals("AudioRecord should be released only once (for recovery reopen)",
                    1, h.audioRecordReleases.get());
        } finally {
            if (pcSession1 != null) pcSession1.close();
            if (pcSession2 != null) pcSession2.close();
            h.close();
        }
    }

    private static void testGenuineDisconnectStillCleansUpAudioRecord() throws Exception {
        FastReconnectHarness h = new FastReconnectHarness();
        WifiCrypto.Session pcSession1 = null;
        try {
            byte[] pcNonce1 = WifiCrypto.generateHandshakeNonce();
            pcSession1 = h.establishInitialSession(pcNonce1);

            TestSupport.assertTrue("Watch must be connected before genuine timeout", h.service.isConnected());
            TestSupport.assertEquals("Initial AudioRecord should not be released yet",
                    0, h.audioRecordReleases.get());

            // Advance fake clock past WIFI_PEER_TIMEOUT_MS to trigger a genuine peer timeout disconnect.
            h.service.fakeClockMs.set(1000L + AudioBridgeService.WIFI_PEER_TIMEOUT_MS + 500L);

            TestSupport.waitUntil(
                    () -> !h.service.isConnected() && h.audioRecordReleases.get() == 1,
                    2000, "Genuine peer timeout must disconnect and release AudioRecord");
            TestSupport.assertTrue("Disconnect callback must fire on genuine timeout",
                    h.disconnectCallbacks.get() >= 1);
            TestSupport.assertTrue("wifiCryptoSession must be cleared on genuine timeout",
                    TestSupport.getField(h.service, "wifiCryptoSession") == null);
            TestSupport.assertTrue("Wi-Fi lock must be released on genuine timeout",
                    !h.service.testWifiLock.isHeld());
        } finally {
            if (pcSession1 != null) pcSession1.close();
            h.close();
        }
    }

    private static void testSameIpDuplicateActiveNonceProbeIsDroppedWithoutReply() throws Exception {
        FastReconnectHarness h = new FastReconnectHarness();
        WifiCrypto.Session pcSession1 = null;
        try {
            byte[] pcNonce1 = WifiCrypto.generateHandshakeNonce();
            pcSession1 = h.establishInitialSession(pcNonce1);

            WifiCrypto.Session session1 = (WifiCrypto.Session) TestSupport.getField(h.service, "wifiCryptoSession");
            int handshakesBefore = ((AtomicInteger) TestSupport.getField(h.service, "wifiHandshakeCount")).get();

            h.service.fakeClockMs.set(2500L);
            String duplicateProbe = ServiceTestSupport.buildPcHelloForTest(
                    h.psk, PC_UPLINK_PORT, Protocol.UDP_DOWNLINK_PORT, pcNonce1, null);
            h.deliverAndWaitProcessed(duplicateProbe, h.lockedPcAddr, PC_DISCOVERY_PORT);

            TestSupport.assertTrue("Same-IP probe with active pcNonce must not elicit NOMI_WATCH_HELLO",
                    h.discSock.sent.isEmpty());
            TestSupport.assertSame("Active session must remain unchanged on duplicate probe",
                    session1, TestSupport.getField(h.service, "wifiCryptoSession"));
            TestSupport.assertEquals("Handshake count must remain unchanged",
                    handshakesBefore, ((AtomicInteger) TestSupport.getField(h.service, "wifiHandshakeCount")).get());
        } finally {
            if (pcSession1 != null) pcSession1.close();
            h.close();
        }
    }

    private static void testConnectedProbeReplyCooldownRateLimitsUntilWindowExpires() throws Exception {
        FastReconnectHarness h = new FastReconnectHarness();
        WifiCrypto.Session pcSession1 = null;
        try {
            byte[] pcNonce1 = WifiCrypto.generateHandshakeNonce();
            pcSession1 = h.establishInitialSession(pcNonce1);

            final long cooldownMs = AudioBridgeService.WIFI_CONNECTED_PROBE_REPLY_COOLDOWN_MS;
            TestSupport.assertTrue("Cooldown constant must be within 250ms..500ms guardrail",
                    cooldownMs >= 250L && cooldownMs <= 500L);

            // t = 5000ms: first connected probe with new nonce -> allowed.
            h.service.fakeClockMs.set(5000L);
            String probeA = ServiceTestSupport.buildPcHelloForTest(
                    h.psk, PC_UPLINK_PORT, Protocol.UDP_DOWNLINK_PORT, WifiCrypto.generateHandshakeNonce(), null);
            h.discSock.deliver(probeA, h.lockedPcAddr, PC_DISCOVERY_PORT);
            PacketRecord replyA = h.discSock.sent.poll(2000, TimeUnit.MILLISECONDS);
            TestSupport.assertTrue("First connected probe must receive unicast NOMI_WATCH_HELLO", replyA != null);

            // t = 5000 + 100ms (< cooldown): second probe with distinct nonce -> rate-limited.
            h.service.fakeClockMs.set(5000L + 100L);
            String probeB = ServiceTestSupport.buildPcHelloForTest(
                    h.psk, PC_UPLINK_PORT, Protocol.UDP_DOWNLINK_PORT, WifiCrypto.generateHandshakeNonce(), null);
            h.deliverAndWaitProcessed(probeB, h.lockedPcAddr, PC_DISCOVERY_PORT);
            TestSupport.assertTrue("Probe within cooldown window must be dropped", h.discSock.sent.isEmpty());

            // t = 5000 + cooldown - 1ms: still inside cooldown -> rate-limited.
            h.service.fakeClockMs.set(5000L + cooldownMs - 1L);
            String probeC = ServiceTestSupport.buildPcHelloForTest(
                    h.psk, PC_UPLINK_PORT, Protocol.UDP_DOWNLINK_PORT, WifiCrypto.generateHandshakeNonce(), null);
            h.deliverAndWaitProcessed(probeC, h.lockedPcAddr, PC_DISCOVERY_PORT);
            TestSupport.assertTrue("Probe at cooldown-1ms must still be dropped", h.discSock.sent.isEmpty());

            // t = 5000 + cooldown: cooldown expired -> allowed again.
            h.service.fakeClockMs.set(5000L + cooldownMs);
            String probeD = ServiceTestSupport.buildPcHelloForTest(
                    h.psk, PC_UPLINK_PORT, Protocol.UDP_DOWNLINK_PORT, WifiCrypto.generateHandshakeNonce(), null);
            h.discSock.deliver(probeD, h.lockedPcAddr, PC_DISCOVERY_PORT);
            PacketRecord replyD = h.discSock.sent.poll(2000, TimeUnit.MILLISECONDS);
            TestSupport.assertTrue("Probe once cooldown elapses must receive unicast NOMI_WATCH_HELLO",
                    replyD != null);
            TestSupport.assertTrue("Reply after cooldown must authenticate with PSK",
                    ServiceTestSupport.parseAndVerifyWatchHelloForTest(replyD.payload, h.psk) != null);
        } finally {
            if (pcSession1 != null) pcSession1.close();
            h.close();
        }
    }

    private static void testNonLockedIpAndInvalidHmacProbesAreRejectedWithoutDisturbingSession() throws Exception {
        FastReconnectHarness h = new FastReconnectHarness();
        WifiCrypto.Session pcSession1 = null;
        try {
            byte[] pcNonce1 = WifiCrypto.generateHandshakeNonce();
            pcSession1 = h.establishInitialSession(pcNonce1);

            WifiCrypto.Session session1 = (WifiCrypto.Session) TestSupport.getField(h.service, "wifiCryptoSession");
            int handshakesBefore = ((AtomicInteger) TestSupport.getField(h.service, "wifiHandshakeCount")).get();

            // 1. Authenticated probe with valid PSK & new pcNonce, but from a DIFFERENT IP.
            h.service.fakeClockMs.set(4000L);
            String rogueHostProbe = ServiceTestSupport.buildPcHelloForTest(
                    h.psk, PC_UPLINK_PORT, Protocol.UDP_DOWNLINK_PORT, WifiCrypto.generateHandshakeNonce(), null);
            h.deliverAndWaitProcessed(rogueHostProbe, h.otherHostAddr, PC_DISCOVERY_PORT);
            TestSupport.assertTrue("Authenticated probe from non-locked IP must be rejected without reply",
                    h.discSock.sent.isEmpty());

            // 2. Same-IP probe with new pcNonce, but signed with WRONG PSK (HMAC mismatch).
            byte[] wrongPsk = WifiCrypto.randomBytes(Protocol.WIFI_CRYPTO_KEY_LEN);
            h.service.fakeClockMs.set(4500L);
            String badHmacProbe = ServiceTestSupport.buildPcHelloForTest(
                    wrongPsk, PC_UPLINK_PORT, Protocol.UDP_DOWNLINK_PORT, WifiCrypto.generateHandshakeNonce(), null);
            h.deliverAndWaitProcessed(badHmacProbe, h.lockedPcAddr, PC_DISCOVERY_PORT);
            TestSupport.assertTrue("Same-IP probe with invalid HMAC must be rejected without reply",
                    h.discSock.sent.isEmpty());

            // Active session and connection state must remain completely intact.
            TestSupport.assertSame("Active session must remain untouched after rejected probes",
                    session1, TestSupport.getField(h.service, "wifiCryptoSession"));
            TestSupport.assertTrue("Active session must remain open", !session1.isClosed());
            TestSupport.assertTrue("Watch must remain connected", h.service.isConnected());
            TestSupport.assertEquals("Handshake count must remain unchanged",
                    handshakesBefore, ((AtomicInteger) TestSupport.getField(h.service, "wifiHandshakeCount")).get());
        } finally {
            if (pcSession1 != null) pcSession1.close();
            h.close();
        }
    }
}
