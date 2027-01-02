package com.nomi.watchmic;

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
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;

/**
 * JVM unit tests verifying watch-side Wi-Fi fast reconnect on same-IP authenticated probes:
 * 1. Locked connected peer receiving a same-IP authenticated 5-part NOMI_PC_HERE with a new
 *    pcNonce receives a unicast NOMI_WATCH_HELLO, does not replace wifiCryptoSession until
 *    7-part pairAuth arrives, and then rotates wifiCryptoSession in-place without tearing down
 *    AudioRecord or disconnecting.
 * 2. Locked connected peer receiving a same-IP 5-part probe with the active session's pcNonce
 *    drops it without sending NOMI_WATCH_HELLO.
 * 3. Repeated same-IP probes with distinct new pcNonces within WIFI_CONNECTED_PROBE_REPLY_COOLDOWN_MS
 *    are rate-limited until cooldown expires.
 * 4. Security guardrails: probes from a non-locked IP or with invalid PSK HMAC are rejected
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

    private static final class FastReconnectHarness {
        final byte[] psk = WifiCrypto.randomBytes(Protocol.WIFI_CRYPTO_KEY_LEN);
        final InetAddress lockedPcAddr;
        final InetAddress otherHostAddr;
        final FakeDiscoverySocket discSock;
        final DatagramSocket downSock;
        final AtomicInteger audioRecordCreates = new AtomicInteger(0);
        final AtomicInteger audioRecordReleases = new AtomicInteger(0);
        final AtomicInteger disconnectCallbacks = new AtomicInteger(0);
        final ServiceTestSupport.BaseTestableAudioBridgeService service;

        FastReconnectHarness() throws Exception {
            this.lockedPcAddr = InetAddress.getByName("192.168.1.10");
            this.otherHostAddr = InetAddress.getByName("192.168.1.99");
            this.discSock = new FakeDiscoverySocket();
            this.downSock = new DatagramSocket(0, InetAddress.getByName("127.0.0.1"));
            this.downSock.setSoTimeout(50);

            this.service = new ServiceTestSupport.BaseTestableAudioBridgeService(10L) {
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
                AudioRecord createWifiAudioRecord(int sampleRate, int frameBytes, int gen) {
                    audioRecordCreates.incrementAndGet();
                    return new AudioRecord(0, AudioRecord.STATE_INITIALIZED) {
                        @Override
                        public int read(short[] audioData, int offsetInShorts, int sizeInShorts) {
                            Arrays.fill(audioData, offsetInShorts, offsetInShorts + sizeInShorts, (short) 0);
                            try {
                                Thread.sleep(10);
                            } catch (InterruptedException e) {
                                return 0;
                            }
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

        byte[] establishInitialSession(byte[] pcNonce1) throws Exception {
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
            return watchNonce;
        }

        void deliverAndWaitProcessed(String payload, InetAddress fromAddr, int fromPort) throws Exception {
            int callsBefore = discSock.receiveCalls.get();
            discSock.deliver(payload, fromAddr, fromPort);
            TestSupport.waitUntil(
                    () -> discSock.receiveCalls.get() >= callsBefore + 1 && discSock.incoming.isEmpty(),
                    2000, "Discovery loop should consume packet and return to receive()");
        }

        void close() {
            service.stopBridge();
            service.onDestroy();
            discSock.close();
            downSock.close();
        }
    }

    public static void main(String[] args) throws Exception {
        TestSupport.resetPassed();
        testSameIpNewNonceProbeTriggersUnicastHelloAndInPlaceSessionRotation();
        testSameIpDuplicateActiveNonceProbeIsDroppedWithoutReply();
        testConnectedProbeReplyCooldownRateLimitsUntilWindowExpires();
        testNonLockedIpAndInvalidHmacProbesAreRejectedWithoutDisturbingSession();
        System.out.println("WifiSameIpFastReconnectTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static void testSameIpNewNonceProbeTriggersUnicastHelloAndInPlaceSessionRotation() throws Exception {
        FastReconnectHarness h = new FastReconnectHarness();
        try {
            byte[] pcNonce1 = WifiCrypto.generateHandshakeNonce();
            h.establishInitialSession(pcNonce1);

            WifiCrypto.Session session1 = (WifiCrypto.Session) TestSupport.getField(h.service, "wifiCryptoSession");
            long epochBefore = ((AtomicLong) TestSupport.getField(h.service, "wifiDownlinkSeqEpoch")).get();
            int handshakesBefore = ((AtomicInteger) TestSupport.getField(h.service, "wifiHandshakeCount")).get();
            int createsBefore = h.audioRecordCreates.get();
            int disconnectsBefore = h.disconnectCallbacks.get();

            // Simulate PC pausing 2s (< 6.5s timeout) and resuming with a fresh pcNonce2.
            h.service.fakeClockMs.set(3000L);
            byte[] pcNonce2 = WifiCrypto.generateHandshakeNonce();
            String probe2 = ServiceTestSupport.buildPcHelloForTest(
                    h.psk, PC_UPLINK_PORT, Protocol.UDP_DOWNLINK_PORT, pcNonce2, null);
            h.discSock.deliver(probe2, h.lockedPcAddr, PC_DISCOVERY_PORT);

            PacketRecord hello2 = h.discSock.sent.poll(2000, TimeUnit.MILLISECONDS);
            TestSupport.assertTrue("Connected same-IP new-nonce probe must elicit unicast NOMI_WATCH_HELLO",
                    hello2 != null);
            TestSupport.assertEquals("Unicast reply must target locked PC IP", h.lockedPcAddr, hello2.address);
            TestSupport.assertEquals("Unicast reply must target PC discovery port", PC_DISCOVERY_PORT, hello2.port);

            byte[] watchNonce2 = ServiceTestSupport.parseAndVerifyWatchHelloForTest(hello2.payload, h.psk);
            TestSupport.assertTrue("Unicast NOMI_WATCH_HELLO must authenticate with PSK", watchNonce2 != null);

            // 5-part probe alone must NOT replace wifiCryptoSession before 7-part pairAuth arrives.
            TestSupport.assertSame("5-part probe must not replace wifiCryptoSession prematurely",
                    session1, TestSupport.getField(h.service, "wifiCryptoSession"));
            TestSupport.assertTrue("Old session must remain open until 7-part pairAuth completes", !session1.isClosed());

            // Now PC sends 7-part pairAuth to complete fast reconnect.
            String pairAuth2 = ServiceTestSupport.buildPcHelloForTest(
                    h.psk, PC_UPLINK_PORT, Protocol.UDP_DOWNLINK_PORT, pcNonce2, watchNonce2);
            h.discSock.deliver(pairAuth2, h.lockedPcAddr, PC_DISCOVERY_PORT);

            TestSupport.waitUntil(
                    () -> TestSupport.getField(h.service, "wifiCryptoSession") != session1,
                    2000, "7-part pairAuth must rotate wifiCryptoSession in-place");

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
            h.close();
        }
    }

    private static void testSameIpDuplicateActiveNonceProbeIsDroppedWithoutReply() throws Exception {
        FastReconnectHarness h = new FastReconnectHarness();
        try {
            byte[] pcNonce1 = WifiCrypto.generateHandshakeNonce();
            h.establishInitialSession(pcNonce1);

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
            h.close();
        }
    }

    private static void testConnectedProbeReplyCooldownRateLimitsUntilWindowExpires() throws Exception {
        FastReconnectHarness h = new FastReconnectHarness();
        try {
            byte[] pcNonce1 = WifiCrypto.generateHandshakeNonce();
            h.establishInitialSession(pcNonce1);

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
            h.close();
        }
    }

    private static void testNonLockedIpAndInvalidHmacProbesAreRejectedWithoutDisturbingSession() throws Exception {
        FastReconnectHarness h = new FastReconnectHarness();
        try {
            byte[] pcNonce1 = WifiCrypto.generateHandshakeNonce();
            h.establishInitialSession(pcNonce1);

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
            h.close();
        }
    }
}
