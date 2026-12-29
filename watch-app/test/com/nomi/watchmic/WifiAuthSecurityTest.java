package com.nomi.watchmic;

import android.app.Notification;
import android.content.SharedPreferences;
import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.media.AudioTrack;
import android.net.wifi.WifiManager;
import android.os.PowerManager;

import java.io.IOException;
import java.lang.reflect.Field;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.SocketTimeoutException;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;
import java.util.concurrent.atomic.AtomicReference;

/**
 * Security & regression tests for authenticated Wi-Fi UDP peer binding,
 * HMAC-SHA256 + AES-128-GCM packet verification, anti-replay, and PSK storage.
 */
public class WifiAuthSecurityTest {
    private static int passed = 0;

    private static void assertTrue(String msg, boolean cond) {
        if (!cond) {
            throw new AssertionError("Assertion failed: " + msg);
        }
        passed++;
    }

    private static void assertEquals(String msg, long expected, long actual) {
        if (expected != actual) {
            throw new AssertionError(msg + ": expected " + expected + ", got " + actual);
        }
        passed++;
    }

    private static void assertEquals(String msg, Object expected, Object actual) {
        if (expected == null ? actual != null : !expected.equals(actual)) {
            throw new AssertionError(msg + ": expected " + expected + ", got " + actual);
        }
        passed++;
    }

    private static void setField(Object target, String name, Object val) throws Exception {
        Field f = AudioBridgeService.class.getDeclaredField(name);
        f.setAccessible(true);
        f.set(target, val);
    }

    private static Object getField(Object target, String name) throws Exception {
        Field f = AudioBridgeService.class.getDeclaredField(name);
        f.setAccessible(true);
        return f.get(target);
    }

    public static void main(String[] args) throws Exception {
        testCrossLanguageCryptoVectors();
        testHandshakeVerificationNegativeCases();
        testReplayWindow();
        testSharedPreferencesPersistenceAndReset();
        testProofScenarioBlocksUnauthHijackMuteAndSpeakerInjection();
        System.out.println("WifiAuthSecurityTest: all " + passed + " assertions passed.");
    }

    private static void testCrossLanguageCryptoVectors() {
        byte[] psk = WifiCrypto.fromHex(
                "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f",
                Protocol.UDP_PSK_LEN);
        byte[] watchNonce = WifiCrypto.fromHex("a0a1a2a3a4a5a6a7a8a9aaabacadaeaf", Protocol.UDP_NONCE_LEN);
        byte[] pcNonce = WifiCrypto.fromHex("b0b1b2b3b4b5b6b7b8b9babbbcbdbebf", Protocol.UDP_NONCE_LEN);
        int sessionId = 0x11223344;

        String pcHere = WifiCrypto.formatPcHere(psk, 19679, 19680, sessionId, watchNonce, pcNonce);
        assertEquals("cross-language NOMI_PC_HERE vector",
                "NOMI_PC_HERE:19679:19680:11223344:a0a1a2a3a4a5a6a7a8a9aaabacadaeaf:b0b1b2b3b4b5b6b7b8b9babbbcbdbebf:a39676079efa02a3bcf7aeb0276d6ce2",
                pcHere);
        WifiCrypto.HandshakeOffer offer = WifiCrypto.parseAndVerifyPcHere(pcHere, psk, watchNonce);
        assertTrue("valid handshake offer parsed", offer != null);
        assertEquals("offer uplinkPort", 19679, offer.uplinkPort);
        assertEquals("offer sessionId", sessionId, offer.sessionId);

        WifiCrypto.SessionKeys keys = WifiCrypto.deriveSessionKeys(psk, sessionId, watchNonce, pcNonce);
        assertEquals("cross-language AUTH_KEY vector",
                "bd37d214c50ccb7a50620ed2f509eafe5027764d4afd3fbee6cb004bb89ef6b1",
                WifiCrypto.toHex(keys.authKey));
        assertEquals("cross-language ENC_KEY vector",
                "bcdde91c7431e0236191bace99ff19f9",
                WifiCrypto.toHex(keys.encKey));
        byte[] plain = new byte[640];
        for (int i = 0; i < plain.length; i++) {
            plain[i] = (byte) ((i * 37) & 0xFF);
        }
        byte[] pkt = new byte[Protocol.UDP_HEADER_LEN + plain.length
                + Protocol.UDP_GCM_TAG_LEN + Protocol.UDP_HMAC_TAG_LEN];
        int len = WifiCrypto.buildAuthenticatedAudioPacket(
                keys, Protocol.UDP_DIR_WATCH_TO_PC, Protocol.TYPE_MIC_AUDIO,
                Protocol.FLAG_DUPLEX, (byte) 88, (byte) 16, 1L, plain, 0, plain.length, pkt);
        assertEquals("authenticated audio packet length", 686, len);
        assertTrue("encrypted audio payload differs from raw PCM",
                !Arrays.equals(plain, Arrays.copyOfRange(pkt, Protocol.UDP_HEADER_LEN,
                        Protocol.UDP_HEADER_LEN + plain.length)));

        WifiCrypto.ReplayWindow rw = new WifiCrypto.ReplayWindow();
        WifiCrypto.DecodedPacket dec = new WifiCrypto.DecodedPacket();
        byte[] outPlain = new byte[640];
        assertTrue("valid audio packet verifies and decrypts",
                WifiCrypto.verifyAndOpenPacket(keys, rw, Protocol.UDP_DIR_WATCH_TO_PC, pkt, len, outPlain, dec));
        assertTrue("decrypted PCM matches original", Arrays.equals(plain, outPlain));
        assertEquals("decoded type", Protocol.TYPE_MIC_AUDIO, dec.type);
        assertEquals("decoded seq", 1L, dec.seq);

        // Wrong direction (reflection) rejected
        WifiCrypto.ReplayWindow rw2 = new WifiCrypto.ReplayWindow();
        assertTrue("wrong direction rejected",
                !WifiCrypto.verifyAndOpenPacket(keys, rw2, Protocol.UDP_DIR_PC_TO_WATCH, pkt, len, outPlain, dec));

        // Tampered ciphertext rejected
        byte[] tampered = Arrays.copyOf(pkt, len);
        tampered[Protocol.UDP_HEADER_LEN + 10] ^= 0x01;
        assertTrue("tampered ciphertext rejected",
                !WifiCrypto.verifyAndOpenPacket(keys, rw2, Protocol.UDP_DIR_WATCH_TO_PC, tampered, len, outPlain, dec));

        // PBKDF2 deterministic pairing code derivation
        byte[] k1 = WifiCrypto.derivePskFromPairingCode("123456");
        byte[] k2 = WifiCrypto.derivePskFromPairingCode(" 123456 ");
        assertTrue("PBKDF2 returns 32 bytes", k1 != null && k1.length == 32);
        assertTrue("PBKDF2 trims whitespace identically", Arrays.equals(k1, k2));
    }

    private static void testHandshakeVerificationNegativeCases() {
        byte[] psk = WifiCrypto.generatePsk();
        byte[] wrongPsk = WifiCrypto.generatePsk();
        byte[] watchNonce = WifiCrypto.generateNonce();
        byte[] wrongNonce = WifiCrypto.generateNonce();
        byte[] pcNonce = WifiCrypto.generateNonce();
        int sid = WifiCrypto.generateSessionId();

        String valid = WifiCrypto.formatPcHere(psk, 19679, 19680, sid, watchNonce, pcNonce);
        assertTrue("legacy unauthenticated NOMI_PC_HERE rejected",
                WifiCrypto.parseAndVerifyPcHere("NOMI_PC_HERE:19679:19680", psk, watchNonce) == null);
        assertTrue("wrong PSK rejected",
                WifiCrypto.parseAndVerifyPcHere(valid, wrongPsk, watchNonce) == null);
        assertTrue("replayed/wrong watchNonce rejected",
                WifiCrypto.parseAndVerifyPcHere(valid, psk, wrongNonce) == null);
        String tamperedPort = valid.replace("NOMI_PC_HERE:19679:", "NOMI_PC_HERE:19688:");
        assertTrue("tampered uplink port rejected",
                WifiCrypto.parseAndVerifyPcHere(tamperedPort, psk, watchNonce) == null);
    }

    private static void testReplayWindow() {
        WifiCrypto.ReplayWindow rw = new WifiCrypto.ReplayWindow();
        assertTrue("seq 0 rejected", !rw.accept(0));
        assertTrue("seq 1 accepted", rw.accept(1));
        assertTrue("seq 1 replay rejected", !rw.accept(1));
        assertTrue("seq 5 accepted", rw.accept(5));
        assertTrue("seq 3 out-of-order within window accepted", rw.accept(3));
        assertTrue("seq 3 duplicate rejected", !rw.accept(3));
        assertTrue("seq 100 advances window", rw.accept(100));
        assertTrue("seq 36 (>63 behind 100) rejected", !rw.accept(36));
        assertTrue("seq 37 (63 behind 100) accepted", rw.accept(37));
        assertTrue("seq 37 duplicate rejected", !rw.accept(37));
    }

    private static void testSharedPreferencesPersistenceAndReset() throws Exception {
        TestableWifiAuthService svc = new TestableWifiAuthService();
        try {
            assertTrue("initially no PSK", !svc.hasWifiSharedSecret());
            byte[] psk = WifiCrypto.generatePsk();
            svc.setWifiSharedSecret(psk);
            assertTrue("PSK present after set", svc.hasWifiSharedSecret());
            SharedPreferences prefs = svc.getSharedPreferences(
                    AudioBridgeService.PREFS_NAME, android.content.Context.MODE_PRIVATE);
            assertEquals("PSK hex persisted in SharedPreferences",
                    WifiCrypto.toHex(psk), prefs.getString(AudioBridgeService.PREF_WIFI_PSK, null));

            assertTrue("pairWithCode succeeds", svc.pairWithCode("842916"));
            assertTrue("PSK present after pairWithCode", svc.hasWifiSharedSecret());

            svc.resetWifiSharedSecret();
            assertTrue("PSK cleared after reset", !svc.hasWifiSharedSecret());
            assertTrue("SharedPreferences entry removed",
                    prefs.getString(AudioBridgeService.PREF_WIFI_PSK, null) == null);
        } finally {
            svc.onDestroy();
        }
    }

    private static void testProofScenarioBlocksUnauthHijackMuteAndSpeakerInjection() throws Exception {
        byte[] sharedPsk = WifiCrypto.generatePsk();
        TestableWifiAuthService service = new TestableWifiAuthService();
        service.setWifiSharedSecret(sharedPsk);
        service.wifiDiscoverySocketTimeoutMs = 30;
        service.wifiIdlePollMs = 20;

        DatagramSocket legitPcDisc = new DatagramSocket(new InetSocketAddress("127.0.0.1", 0));
        DatagramSocket legitPcUplink = new DatagramSocket(new InetSocketAddress("127.0.0.1", 0));
        DatagramSocket legitPcDown = new DatagramSocket(new InetSocketAddress("127.0.0.1", 0));
        DatagramSocket attackerSock = new DatagramSocket(new InetSocketAddress("127.0.0.2", 0));
        DatagramSocket attackerUplink = new DatagramSocket(new InetSocketAddress("127.0.0.2", 0));

        try {
            legitPcDisc.setSoTimeout(2000);
            legitPcUplink.setSoTimeout(2000);
            attackerUplink.setSoTimeout(400);

            service.startMode(Mode.WIFI);
            waitUntil(() -> service.boundDiscPort > 0 && service.boundDownPort > 0, 2000,
                    "Watch UDP discovery and downlink sockets must bind");

            // 1. Legitimate PC on 127.0.0.1 performs challenge-response handshake
            byte[] probe = (Protocol.DISCOVER_PC_PROBE_PREFIX + "00112233445566778899aabbccddeeff")
                    .getBytes(StandardCharsets.UTF_8);
            legitPcDisc.send(new DatagramPacket(
                    probe, probe.length, InetAddress.getByName("127.0.0.1"), service.boundDiscPort));

            byte[] helloBuf = new byte[256];
            DatagramPacket helloDp = new DatagramPacket(helloBuf, helloBuf.length);
            legitPcDisc.receive(helloDp);
            String helloMsg = new String(helloDp.getData(), 0, helloDp.getLength(), StandardCharsets.UTF_8);
            assertTrue("watch replied with NOMI_WATCH_HELLO", helloMsg.startsWith(Protocol.DISCOVER_WATCH_PREFIX));
            String[] helloParts = helloMsg.substring(Protocol.DISCOVER_WATCH_PREFIX.length()).trim().split(":");
            assertEquals("watch hello has 3 fields (batt:sr:nonce)", 3, helloParts.length);
            byte[] watchNonce = WifiCrypto.fromHex(helloParts[2], Protocol.UDP_NONCE_LEN);
            assertTrue("watchNonce is 16 bytes", watchNonce != null);

            byte[] pcNonce = WifiCrypto.generateNonce();
            int sessionId = WifiCrypto.generateSessionId();
            int legitUplinkPort = legitPcUplink.getLocalPort();
            String pcHere = WifiCrypto.formatPcHere(
                    sharedPsk, legitUplinkPort, service.boundDownPort, sessionId, watchNonce, pcNonce);
            byte[] pcHereBytes = pcHere.getBytes(StandardCharsets.UTF_8);
            legitPcDisc.send(new DatagramPacket(
                    pcHereBytes, pcHereBytes.length, InetAddress.getByName("127.0.0.1"), service.boundDiscPort));

            // 2. Confirm legitimate PC receives authenticated+encrypted TYPE_MIC_AUDIO
            WifiCrypto.SessionKeys pcKeys = WifiCrypto.deriveSessionKeys(sharedPsk, sessionId, watchNonce, pcNonce);
            WifiCrypto.ReplayWindow pcUplinkReplay = new WifiCrypto.ReplayWindow();
            byte[] rxBuf = new byte[2048];
            byte[] decPcm = new byte[1024];
            WifiCrypto.DecodedPacket decoded = new WifiCrypto.DecodedPacket();
            boolean gotMicAudio = false;
            long deadline = System.currentTimeMillis() + 3000L;
            while (System.currentTimeMillis() < deadline) {
                DatagramPacket dp = new DatagramPacket(rxBuf, rxBuf.length);
                legitPcUplink.receive(dp);
                assertTrue("authenticated uplink verifies on PC",
                        WifiCrypto.verifyAndOpenPacket(pcKeys, pcUplinkReplay, Protocol.UDP_DIR_WATCH_TO_PC,
                                dp.getData(), dp.getLength(), decPcm, decoded));
                if (decoded.type == Protocol.TYPE_MIC_AUDIO) {
                    assertEquals("decrypted PCM frame length", 640, decoded.payloadLen);
                    gotMicAudio = true;
                    break;
                }
            }
            assertTrue("legitimate PC received authenticated TYPE_MIC_AUDIO", gotMicAudio);

            InetAddress peerBefore = (InetAddress) getField(service, "wifiPeerAddress");
            int portBefore = (Integer) getField(service, "wifiPeerUplinkPort");
            assertEquals("peer address is 127.0.0.1", "127.0.0.1", peerBefore.getHostAddress());
            assertEquals("peer uplink port matches legit PC", legitUplinkPort, portBefore);

            // 3. Mute watch locally
            service.setMuted(true);
            assertTrue("service is muted before attack", service.isMuted());

            // 4. Attacker on 127.0.0.2 launches exact proof-script attack:
            //    (a) unauthenticated NOMI_PC_HERE to discovery
            String spoofDisc = Protocol.DISCOVER_PC_PREFIX + attackerUplink.getLocalPort() + ":" + service.boundDownPort;
            byte[] spoofDiscBytes = spoofDisc.getBytes(StandardCharsets.UTF_8);
            attackerSock.send(new DatagramPacket(
                    spoofDiscBytes, spoofDiscBytes.length, InetAddress.getByName("127.0.0.1"), service.boundDiscPort));

            //    (b) unauthenticated TYPE_CTRL (flags=0x00 to force-unmute) to downlink
            byte[] spoofCtrlLegacy = new byte[]{Protocol.TYPE_CTRL, 0x00, 0x00, 16, 0x00, 0x01};
            attackerSock.send(new DatagramPacket(
                    spoofCtrlLegacy, spoofCtrlLegacy.length, InetAddress.getByName("127.0.0.1"), service.boundDownPort));

            //    (c) unauthenticated 646-byte TYPE_SPK_AUDIO tone packet to downlink
            byte[] spoofSpkLegacy = new byte[646];
            spoofSpkLegacy[0] = Protocol.TYPE_SPK_AUDIO;
            spoofSpkLegacy[3] = 16;
            spoofSpkLegacy[5] = 2;
            for (int i = 6; i < spoofSpkLegacy.length; i += 2) {
                spoofSpkLegacy[i] = (byte) 0x00;
                spoofSpkLegacy[i + 1] = (byte) 0x40;
            }
            attackerSock.send(new DatagramPacket(
                    spoofSpkLegacy, spoofSpkLegacy.length, InetAddress.getByName("127.0.0.1"), service.boundDownPort));

            //    (d) forged-tag 30-byte TYPE_CTRL and 686-byte TYPE_SPK_AUDIO with valid sessionId from 127.0.0.2
            byte[] forgedCtrl = new byte[Protocol.UDP_MIN_AUTH_PACKET_LEN];
            WifiCrypto.buildAuthenticatedHeaderOnlyPacket(
                    pcKeys, Protocol.UDP_DIR_PC_TO_WATCH, Protocol.TYPE_CTRL, (byte) 0x00,
                    (byte) 0, (byte) 16, 1L, forgedCtrl);
            // Even with valid keys, wrong source IP (127.0.0.2) must be dropped!
            attackerSock.send(new DatagramPacket(
                    forgedCtrl, forgedCtrl.length, InetAddress.getByName("127.0.0.1"), service.boundDownPort));
            // Also send corrupted tag from 127.0.0.1 (spoofed/tampered on-path)
            byte[] badTagCtrl = Arrays.copyOf(forgedCtrl, forgedCtrl.length);
            badTagCtrl[badTagCtrl.length - 1] ^= 0xFF;
            legitPcDown.send(new DatagramPacket(
                    badTagCtrl, badTagCtrl.length, InetAddress.getByName("127.0.0.1"), service.boundDownPort));

            // Wait briefly and verify attacker receives ZERO packets
            boolean attackerGotPacket = false;
            try {
                byte[] atkBuf = new byte[2048];
                attackerUplink.receive(new DatagramPacket(atkBuf, atkBuf.length));
                attackerGotPacket = true;
            } catch (SocketTimeoutException expected) {}

            InetAddress peerAfter = (InetAddress) getField(service, "wifiPeerAddress");
            int portAfter = (Integer) getField(service, "wifiPeerUplinkPort");
            long lastSpkActiveMs = (Long) getField(service, "lastSpkActiveMs");

            assertEquals("wifiPeerAddress stays 127.0.0.1", "127.0.0.1", peerAfter.getHostAddress());
            assertEquals("wifiPeerUplinkPort unchanged", legitUplinkPort, portAfter);
            assertTrue("service.isMuted() stays true", service.isMuted());
            assertTrue("attacker received zero TYPE_MIC_AUDIO packets", !attackerGotPacket);
            assertEquals("AudioTrack.write not called by attacker", 0, service.spyTrack.writeCalls.get());
            assertEquals("lastSpkActiveMs stays 0", 0L, lastSpkActiveMs);

            // 5. Legitimate PC on 127.0.0.1 sends authenticated TYPE_CTRL (seq=1, unmute) -> accepted!
            legitPcDown.send(new DatagramPacket(
                    forgedCtrl, forgedCtrl.length, InetAddress.getByName("127.0.0.1"), service.boundDownPort));
            waitUntil(() -> !service.isMuted(), 1500, "Authenticated TYPE_CTRL from 127.0.0.1 must unmute");

            // 6. Replaying seq=1 TYPE_CTRL after re-muting must be rejected by anti-replay window!
            service.setMuted(true);
            legitPcDown.send(new DatagramPacket(
                    forgedCtrl, forgedCtrl.length, InetAddress.getByName("127.0.0.1"), service.boundDownPort));
            Thread.sleep(150);
            assertTrue("replayed TYPE_CTRL must not flip muted back to false", service.isMuted());

            // 7. Legitimate PC sends authenticated+encrypted TYPE_SPK_AUDIO (seq=2) -> played!
            byte[] tonePcm = new byte[640];
            for (int i = 0; i < tonePcm.length; i += 2) {
                tonePcm[i] = 0x00;
                tonePcm[i + 1] = 0x30;
            }
            byte[] authSpk = new byte[Protocol.UDP_HEADER_LEN + 640
                    + Protocol.UDP_GCM_TAG_LEN + Protocol.UDP_HMAC_TAG_LEN];
            int authSpkLen = WifiCrypto.buildAuthenticatedAudioPacket(
                    pcKeys, Protocol.UDP_DIR_PC_TO_WATCH, Protocol.TYPE_SPK_AUDIO,
                    (byte) 0, (byte) 0, (byte) 16, 2L, tonePcm, 0, tonePcm.length, authSpk);
            legitPcDown.send(new DatagramPacket(
                    authSpk, authSpkLen, InetAddress.getByName("127.0.0.1"), service.boundDownPort));
            waitUntil(() -> service.spyTrack.writeCalls.get() == 1, 1500,
                    "Authenticated TYPE_SPK_AUDIO must play via AudioTrack.write");
            assertTrue("decrypted speaker PCM matches tone",
                    Arrays.equals(tonePcm, service.spyTrack.lastWritten.get()));
            assertTrue("lastSpkActiveMs updated by authenticated tone",
                    ((Long) getField(service, "lastSpkActiveMs")) > 0L);

            // 8. Replaying seq=2 TYPE_SPK_AUDIO must be dropped!
            legitPcDown.send(new DatagramPacket(
                    authSpk, authSpkLen, InetAddress.getByName("127.0.0.1"), service.boundDownPort));
            Thread.sleep(150);
            assertEquals("replayed TYPE_SPK_AUDIO must not invoke AudioTrack.write again",
                    1, service.spyTrack.writeCalls.get());
        } finally {
            legitPcDisc.close();
            legitPcUplink.close();
            legitPcDown.close();
            attackerSock.close();
            attackerUplink.close();
            service.onDestroy();
        }
    }

    private interface Check {
        boolean ok() throws Exception;
    }

    private static void waitUntil(Check check, long timeoutMs, String msg) throws Exception {
        long deadline = System.currentTimeMillis() + timeoutMs;
        while (System.currentTimeMillis() < deadline) {
            if (check.ok()) return;
            Thread.sleep(15);
        }
        throw new AssertionError("Timed out: " + msg);
    }

    private static final class SpyAudioTrack extends AudioTrack {
        final AtomicInteger writeCalls = new AtomicInteger(0);
        final AtomicReference<byte[]> lastWritten = new AtomicReference<>();

        @Override
        public int write(byte[] audioData, int offsetInBytes, int sizeInBytes, int writeMode) {
            writeCalls.incrementAndGet();
            lastWritten.set(Arrays.copyOfRange(audioData, offsetInBytes, offsetInBytes + sizeInBytes));
            return sizeInBytes;
        }
    }

    private static final class ToneAudioRecord extends AudioRecord {
        ToneAudioRecord() {
            super(1, STATE_INITIALIZED);
        }

        @Override
        public int read(short[] audioData, int offsetInShorts, int sizeInShorts) {
            try {
                Thread.sleep(15);
            } catch (InterruptedException e) {
                return -1;
            }
            for (int i = 0; i < sizeInShorts; i++) {
                audioData[offsetInShorts + i] = (short) ((i % 2 == 0) ? 1200 : -1200);
            }
            return sizeInShorts;
        }
    }

    private static final class TestableWifiAuthService extends AudioBridgeService {
        final PowerManager.WakeLock testWakeLock = new PowerManager().createTestWakeLock();
        final WifiManager.WifiLock testWifiLock = new WifiManager().createTestWifiLock();
        final AudioManager testAudioManager = new AudioManager();
        final SpyAudioTrack spyTrack = new SpyAudioTrack();
        volatile int boundDiscPort = 0;
        volatile int boundDownPort = 0;

        TestableWifiAuthService() throws Exception {
            setField(this, "wakeLock", testWakeLock);
            setField(this, "wifiLock", testWifiLock);
            setField(this, "audioManager", testAudioManager);
        }

        @Override
        Notification buildNotification(String text) {
            return new Notification();
        }

        @Override
        DatagramSocket createUdpBoundSocket(int port, boolean broadcast, int timeoutMs, int gen) throws IOException {
            DatagramSocket sock = new DatagramSocket(new InetSocketAddress("0.0.0.0", 0));
            if (broadcast) {
                sock.setBroadcast(true);
            }
            sock.setSoTimeout(timeoutMs);
            if (port == Protocol.UDP_DISCOVERY_PORT) {
                boundDiscPort = sock.getLocalPort();
            } else if (port == Protocol.UDP_DOWNLINK_PORT) {
                boundDownPort = sock.getLocalPort();
            }
            return sock;
        }

        @Override
        AudioRecord createWifiAudioRecord(int sampleRate, int frameBytes, int gen) {
            return new ToneAudioRecord();
        }

        @Override
        AudioTrack createWifiAudioTrack(AudioAttributes attrs, AudioFormat format, int bufferSizeInBytes) {
            return spyTrack;
        }

        @Override
        void sendDiscoveryBroadcast() {
            // Avoid broadcasting on host LAN during unit tests
        }
    }
}
