package com.nomi.watchmic;

import android.app.Notification;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.net.wifi.WifiManager;
import android.os.PowerManager;

import java.io.IOException;
import java.lang.reflect.Field;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.net.SocketTimeoutException;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * JVM unit & loopback integration tests for Wi-Fi per-packet AES-256-GCM encryption:
 * 1. RFC 5869 HKDF-SHA256 test vector
 * 2. Pairing code PBKDF2-HMAC-SHA256 determinism & normalization + PSK fingerprint parity with C++
 * 3. Handshake v2 authentication & rejection of unpaired/legacy discovery messages
 * 4. Per-packet AES-256-GCM encrypt/decrypt, AAD/ciphertext/tag tamper rejection,
 *    64-packet sliding-window anti-replay, direction isolation, and counter-wrap guard
 * 5. Service pairing persistence, fallback storage, callback dispatch, and unpair cleanup
 * 6. End-to-end loopback AudioBridgeService test with 1000 Hz tone AudioRecord
 */
public class WifiCryptoTest {
    private static int passed = 0;

    public static void main(String[] args) throws Exception {
        testHkdfRfc5869Vector1();
        testPairingCodeDerivationAndFingerprintParity();
        testHandshakeAuthentication();
        testPacketEncryptionTamperAndReplay();
        testCounterExhaustionGuard();
        testServicePairingPersistenceAndUnpair();
        testVerifyPcHelloClassificationAndDiscoveryMismatchRecovery();
        testLoopbackAudioBridgeEncryptionAndControlAuth();
        testWifiDuplexControlSyncAndModeIsolation();
        testProtocolVersionMismatchAndVersionHello();
        System.out.println("WifiCryptoTest: all " + passed + " assertions passed.");
    }

    private static void testHkdfRfc5869Vector1() {
        byte[] ikm = hex("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b");
        byte[] salt = hex("000102030405060708090a0b0c");
        byte[] info = hex("f0f1f2f3f4f5f6f7f8f9");
        byte[] expectedPrk = hex("077709362c2e32df0ddc3f0dc47bba6390b6c73bb50f9c3122ec844ad7c2b3e5");
        byte[] expectedOkm = hex("3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865");

        byte[] prk = WifiCrypto.hkdfExtract(salt, ikm);
        byte[] okm = WifiCrypto.hkdfExpand(prk, info, 42);
        assertBytesEquals("RFC 5869 PRK", expectedPrk, prk);
        assertBytesEquals("RFC 5869 OKM", expectedOkm, okm);
    }

    private static void testPairingCodeDerivationAndFingerprintParity() {
        byte[] k1 = WifiCrypto.derivePskFromPairingCode("AB12-CD34");
        byte[] k2 = WifiCrypto.derivePskFromPairingCode("  ab12 cd34 ");
        assertTrue("PSK length 32", k1.length == Protocol.WIFI_CRYPTO_KEY_LEN);
        assertBytesEquals("normalized pairing codes match", k1, k2);
        assertBytesEquals("cross-language PBKDF2 golden vector",
                hex("3996a8e26a0fda531a5072bd75bac0b8a8d95693fd76ac61c50662296e3f513c"), k1);

        byte[] seqPsk = hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
        assertTrue("PSK fingerprint matches C++ golden vector",
                "630DCD29".equals(WifiCrypto.keyFingerprint(seqPsk)));

        boolean threw = false;
        try {
            WifiCrypto.derivePskFromPairingCode("12345");
        } catch (IllegalArgumentException e) {
            threw = true;
        }
        assertTrue("short pairing code rejected", threw);
    }

    private static void testHandshakeAuthentication() {
        byte[] psk = hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
        byte[] wrongPsk = hex("ff0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
        byte[] watchNonce = hex("112233445566778899aabbccddeeff00");
        byte[] pcNonce = hex("a0b1c2d3e4f5061728394a5b6c7d8e9f");

        String watchHello = WifiCrypto.buildWatchHello(psk, 88, watchNonce);
        byte[] parsedWatchNonce = WifiCrypto.parseAndVerifyWatchHello(watchHello, psk);
        assertBytesEquals("watch hello verified", watchNonce, parsedWatchNonce);
        assertTrue("watch hello rejected with wrong PSK",
                WifiCrypto.parseAndVerifyWatchHello(watchHello, wrongPsk) == null);
        assertTrue("legacy cleartext watch hello rejected",
                WifiCrypto.parseAndVerifyWatchHello("NOMI_WATCH_HELLO:88:16", psk) == null);

        // Unsolicited PC hello (no pairAuth yet)
        String pcBroadcast = WifiCrypto.buildPcHello(psk, 19679, 19680, pcNonce, null);
        WifiCrypto.PcHelloResult resBroadcast = WifiCrypto.parseAndVerifyPcHello(pcBroadcast, psk, watchNonce);
        assertTrue("unsolicited PC hello verified", resBroadcast != null);
        assertTrue("unsolicited PC hello hasPairAuth=false", !resBroadcast.hasPairAuth);
        assertTrue("unsolicited PC hello port", resBroadcast.uplinkPort == 19679);

        // Full paired PC hello
        String pcReply = WifiCrypto.buildPcHello(psk, 24500, 19680, pcNonce, watchNonce);
        WifiCrypto.PcHelloResult resReply = WifiCrypto.parseAndVerifyPcHello(pcReply, psk, watchNonce);
        assertTrue("paired PC hello verified", resReply != null);
        assertTrue("paired PC hello hasPairAuth=true", resReply.hasPairAuth);
        assertTrue("paired PC hello port", resReply.uplinkPort == 24500);
        assertBytesEquals("paired PC nonce", pcNonce, resReply.pcNonce);

        // Legacy cleartext PC hello must be rejected
        assertTrue("legacy cleartext PC hello rejected",
                WifiCrypto.parseAndVerifyPcHello("NOMI_PC_HERE:19679:19680", psk, watchNonce) == null);
        // Wrong PSK must be rejected
        assertTrue("paired PC hello rejected with wrong PSK",
                WifiCrypto.parseAndVerifyPcHello(pcReply, wrongPsk, watchNonce) == null);
        // Wrong expected watchNonce must be rejected
        byte[] otherWatchNonce = hex("00000000000000000000000000000001");
        assertTrue("paired PC hello rejected with wrong watchNonce",
                WifiCrypto.parseAndVerifyPcHello(pcReply, psk, otherWatchNonce) == null);
    }

    private static void testPacketEncryptionTamperAndReplay() {
        byte[] psk = hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
        byte[] watchNonce = hex("112233445566778899aabbccddeeff00");
        byte[] pcNonce = hex("a0b1c2d3e4f5061728394a5b6c7d8e9f");

        WifiCrypto.Session watchSession = new WifiCrypto.Session(psk, watchNonce, pcNonce);
        WifiCrypto.Session pcSession = new WifiCrypto.Session(psk, watchNonce, pcNonce);
        WifiCrypto.DecryptedPacket dec = new WifiCrypto.DecryptedPacket(2048);

        byte[] pcm = new byte[640];
        for (int i = 0; i < pcm.length; i++) {
            pcm[i] = (byte) (i * 37 + 13);
        }
        byte[] wire = new byte[1024];

        // 1. Uplink audio roundtrip
        int wireLen = watchSession.encryptUplink(
                Protocol.TYPE_MIC_AUDIO, Protocol.FLAG_DUPLEX, (byte) 91, (byte) 16, 42, pcm, 0, pcm.length, wire);
        assertTrue("wireLen matches header+inner+payload+tag",
                wireLen == Protocol.WIFI_CRYPTO_MIN_PACKET_LEN + pcm.length);
        // Direction isolation: downlink decryptor must reject uplink packet
        assertTrue("downlink decrypt rejects uplink key", !watchSession.decryptDownlink(wire, wireLen, dec));
        // Uplink decrypt succeeds
        assertTrue("uplink decrypt succeeds", pcSession.decryptUplinkForTest(wire, wireLen, dec));
        assertTrue("type matches", dec.type == Protocol.TYPE_MIC_AUDIO);
        assertTrue("flags match", dec.flags == Protocol.FLAG_DUPLEX);
        assertTrue("battery matches", dec.battery == 91);
        assertTrue("srKhz matches", dec.srKhz == 16);
        assertTrue("seq matches", dec.seq == 42);
        assertTrue("payloadLen matches", dec.payloadLen == pcm.length);
        assertBytesEquals("decrypted PCM matches", pcm, Arrays.copyOf(dec.payload, dec.payloadLen));

        // 2. Replay rejection (exact same packet replayed)
        assertTrue("replayed packet rejected", !pcSession.decryptUplinkForTest(wire, wireLen, dec));

        // 3. Tamper AAD (header byte 1 = type)
        byte[] wire2 = new byte[1024];
        int wire2Len = watchSession.encryptUplink(
                Protocol.TYPE_HEARTBEAT, (byte) 0, (byte) 90, (byte) 16, 43, null, 0, 0, wire2);
        byte[] tamperedAad = Arrays.copyOf(wire2, wire2Len);
        tamperedAad[1] = Protocol.TYPE_CTRL;
        assertTrue("tampered AAD rejected", !pcSession.decryptUplinkForTest(tamperedAad, wire2Len, dec));

        // 4. Tamper ciphertext / tag
        byte[] tamperedCt = Arrays.copyOf(wire2, wire2Len);
        tamperedCt[wire2Len - 1] ^= 0x01;
        assertTrue("tampered tag rejected", !pcSession.decryptUplinkForTest(tamperedCt, wire2Len, dec));

        // Original untampered packet #2 MUST still succeed (forgeries must not advance replay window!)
        assertTrue("untampered packet #2 still accepted after failed forgeries",
                pcSession.decryptUplinkForTest(wire2, wire2Len, dec));
        assertTrue("packet #2 type", dec.type == Protocol.TYPE_HEARTBEAT);

        // 5. Out-of-order within 64-packet window accepted once, then rejected on replay
        byte[] pkt3 = new byte[128];
        byte[] pkt4 = new byte[128];
        int len3 = watchSession.encryptUplink(Protocol.TYPE_CTRL, Protocol.FLAG_MUTED, (byte) 0, (byte) 16, 44, null, 0, 0, pkt3);
        int len4 = watchSession.encryptUplink(Protocol.TYPE_CTRL, (byte) 0, (byte) 0, (byte) 16, 45, null, 0, 0, pkt4);
        assertTrue("pkt4 arrives first and accepted", pcSession.decryptUplinkForTest(pkt4, len4, dec));
        assertTrue("pkt3 arrives out-of-order and accepted", pcSession.decryptUplinkForTest(pkt3, len3, dec));
        assertTrue("pkt3 replay rejected", !pcSession.decryptUplinkForTest(pkt3, len3, dec));

        // 6. Legacy 6-byte cleartext packet rejected
        byte[] cleartextCtrl = new byte[]{Protocol.TYPE_CTRL, Protocol.FLAG_MUTED, 0, 16, 0, 1};
        assertTrue("cleartext 6-byte packet rejected", !pcSession.decryptUplinkForTest(cleartextCtrl, cleartextCtrl.length, dec));

        watchSession.close();
        pcSession.close();
    }

    private static void testCounterExhaustionGuard() {
        byte[] psk = WifiCrypto.generatePsk();
        byte[] wn = WifiCrypto.generateHandshakeNonce();
        byte[] pn = WifiCrypto.generateHandshakeNonce();
        WifiCrypto.Session s = new WifiCrypto.Session(psk, wn, pn);
        s.setTxCounterForTest(Protocol.WIFI_CRYPTO_MAX_COUNTER);
        byte[] out = new byte[128];
        int len = s.encryptUplink(Protocol.TYPE_HEARTBEAT, (byte) 0, (byte) 50, (byte) 16, 1, null, 0, 0, out);
        assertTrue("encryptUplink refuses to wrap nonce past MAX_COUNTER", len == -1);
        s.close();
    }

    private static void testServicePairingPersistenceAndUnpair() {
        AudioBridgeService svc = new AudioBridgeService();
        assertTrue("initially unpaired", !svc.isWifiPaired());
        assertTrue("initial keyId hex empty", svc.getWifiKeyIdHex().isEmpty());

        final int[] callbackCount = new int[]{0};
        final boolean[] lastPaired = new boolean[]{false};
        final String[] lastKeyId = new String[]{""};
        svc.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override public void onConnectionChanged(boolean connected) {}
            @Override public void onAudioLevel(float level) {}
            @Override public void onMuteChanged(boolean muted) {}
            @Override
            public void onWifiPairingChanged(boolean paired, String keyIdHex) {
                callbackCount[0]++;
                lastPaired[0] = paired;
                lastKeyId[0] = keyIdHex;
            }
        });

        byte[] psk = hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
        assertTrue("setWifiPsk returns true", svc.setWifiPsk(psk));
        assertTrue("paired after setWifiPsk", svc.isWifiPaired());
        assertTrue("keyId matches SHA-256 fingerprint", "630DCD29".equals(svc.getWifiKeyIdHex()));
        assertTrue("pairing callback fired once", callbackCount[0] == 1);
        assertTrue("callback reported paired", lastPaired[0]);
        assertTrue("callback reported fingerprint", "630DCD29".equals(lastKeyId[0]));

        // Reload via WifiKeyStore verifies fallback MODE_PRIVATE persistence in JVM stub
        WifiKeyStore store = new WifiKeyStore(svc);
        assertBytesEquals("reloaded PSK matches persisted PSK", psk, store.loadPsk());

        // Unpair clears memory & storage and notifies callback
        svc.unpairWifi();
        assertTrue("unpaired after unpairWifi", !svc.isWifiPaired());
        assertTrue("keyId empty after unpair", svc.getWifiKeyIdHex().isEmpty());
        assertTrue("pairing callback fired on unpair", callbackCount[0] == 2);
        assertTrue("callback reported unpaired", !lastPaired[0]);
        assertTrue("store returns null after clear", store.loadPsk() == null);
    }

    private static void testVerifyPcHelloClassificationAndDiscoveryMismatchRecovery() throws Exception {
        byte[] pskA = WifiCrypto.generatePsk();
        byte[] pskB = WifiCrypto.generatePsk();
        byte[] pcNonce = WifiCrypto.generateHandshakeNonce();
        byte[] watchNonce = WifiCrypto.generateHandshakeNonce();

        String pcHelloA = WifiCrypto.buildPcHello(pskA, 19679, 19680, pcNonce, null);
        WifiCrypto.PcHelloVerification okVer = WifiCrypto.verifyPcHello(pcHelloA, pskA, watchNonce);
        assertTrue("matching PSK returns OK", okVer.status == WifiCrypto.PcHelloStatus.OK && okVer.result != null);

        WifiCrypto.PcHelloVerification mismatchVer = WifiCrypto.verifyPcHello(pcHelloA, pskB, watchNonce);
        assertTrue("mismatched PSK returns HMAC_MISMATCH",
                mismatchVer.status == WifiCrypto.PcHelloStatus.HMAC_MISMATCH && mismatchVer.result == null);

        WifiCrypto.PcHelloVerification legacyVer = WifiCrypto.verifyPcHello("NOMI_PC_HERE:19679:19680", pskB, watchNonce);
        assertTrue("legacy packet returns VERSION_MISMATCH",
                legacyVer.status == WifiCrypto.PcHelloStatus.VERSION_MISMATCH && legacyVer.result == null
                        && "v1".equals(legacyVer.peerVersion));

        WifiCrypto.PcHelloVerification futureVer = WifiCrypto.verifyPcHello(
                "NOMI_PC_HERE:19679:19680:v3:00112233445566778899aabbccddeeff:00112233445566778899aabbccddeeff",
                pskB, watchNonce);
        assertTrue("unknown future version returns VERSION_MISMATCH",
                futureVer.status == WifiCrypto.PcHelloStatus.VERSION_MISMATCH && futureVer.result == null
                        && "v3".equals(futureVer.peerVersion));

        WifiCrypto.PcHelloVerification badHexVer =
                WifiCrypto.verifyPcHello("NOMI_PC_HERE:19679:19680:v2:zzzz:yyyy", pskB, watchNonce);
        assertTrue("malformed hex returns MALFORMED",
                badHexVer.status == WifiCrypto.PcHelloStatus.MALFORMED && badHexVer.result == null);

        // Live loopback test: 2 HMAC mismatches from same source IP within 5s emit a non-blocking
        // diagnostic hint that auto-expires after a quiet window, NEVER fails the session, and
        // still allows the legitimate PC to connect immediately.
        final DatagramSocket watchDownSock = new DatagramSocket(0, InetAddress.getByName("127.0.0.1"));
        watchDownSock.setSoTimeout(100);
        final int watchDownPort = watchDownSock.getLocalPort();

        final DatagramSocket watchDiscSock = new DatagramSocket(0, InetAddress.getByName("127.0.0.1"));
        watchDiscSock.setSoTimeout(50);
        final int watchDiscPort = watchDiscSock.getLocalPort();

        final DatagramSocket pcDiscSock = new DatagramSocket(0, InetAddress.getByName("127.0.0.1"));
        pcDiscSock.setSoTimeout(1000);
        final BridgeError[] observedError = new BridgeError[]{null};
        final boolean[] hintActive = new boolean[]{false};
        final int[] hintFalseCount = new int[]{0};

        LoopbackToneAudioBridgeService service = new LoopbackToneAudioBridgeService(watchDownSock, watchDiscSock);
        service.wifiIdleTimeoutMs = 30_000L;
        service.wifiIdlePollMs = 20L;
        service.wifiDiscoverySocketTimeoutMs = 50;
        service.wifiKeyMismatchExpireMs = 250L;
        service.setWifiPsk(pskA);

        // Source-IP scoping: 1 mismatch from peer A + 1 mismatch from peer B must NOT activate hint
        assertTrue("1st mismatch from peer A does not trigger", !service.recordWifiHmacMismatch("192.168.1.10", 1000L));
        assertTrue("1st mismatch from different peer B does not aggregate with peer A",
                !service.recordWifiHmacMismatch("192.168.1.11", 2000L));
        assertTrue("2nd mismatch from peer A within 5s activates hint",
                service.recordWifiHmacMismatch("192.168.1.10", 3000L));
        service.resetWifiHmacMismatch();

        service.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override
            public void onConnectionChanged(boolean connected) {}
            @Override
            public void onAudioLevel(float level) {}
            @Override
            public void onMuteChanged(boolean muted) {}
            @Override
            public void onBridgeError(BridgeError error, boolean recoverable) {
                observedError[0] = error;
            }
            @Override
            public void onWifiKeyMismatchHint(boolean active) {
                hintActive[0] = active;
                if (!active) {
                    hintFalseCount[0]++;
                }
            }
        });

        try {
            service.startMode(Mode.WIFI);
            waitUntil(() -> service.getCurrentMode() == Mode.WIFI, 2000, "Mode.WIFI should start");

            InetAddress loopback = InetAddress.getByName("127.0.0.1");
            // Two malformed packets must NOT trigger mismatch hint or error
            byte[] malformed = "NOMI_PC_HERE:19679:19680:v2:bad:bad".getBytes(StandardCharsets.UTF_8);
            pcDiscSock.send(new DatagramPacket(malformed, malformed.length, loopback, watchDiscPort));
            pcDiscSock.send(new DatagramPacket(malformed, malformed.length, loopback, watchDiscPort));

            // One mismatched packet must NOT trigger mismatch hint
            byte[] wrongHello = WifiCrypto.buildPcHello(pskB, 19679, watchDownPort, pcNonce, null)
                    .getBytes(StandardCharsets.UTF_8);
            pcDiscSock.send(new DatagramPacket(wrongHello, wrongHello.length, loopback, watchDiscPort));
            Thread.sleep(100);
            assertTrue("single mismatch must not trigger hint", !hintActive[0]);
            assertTrue("unauthenticated mismatch must never dispatch BridgeError", observedError[0] == null);

            // Second mismatched packet from SAME source IP within 5s triggers non-blocking hint WITHOUT failing session
            pcDiscSock.send(new DatagramPacket(wrongHello, wrongHello.length, loopback, watchDiscPort));
            waitUntil(() -> hintActive[0], 2000,
                    "2nd HMAC mismatch within 5s should emit non-blocking mismatch hint");
            assertTrue("watch MUST remain in Mode.WIFI (no UDP DoS)", service.getCurrentMode() == Mode.WIFI);
            assertTrue("unauthenticated mismatch must never call failSession/onBridgeError", observedError[0] == null);

            // After quiet window (250ms in test), hint auto-expires cleanly
            waitUntil(() -> !service.isWifiKeyMismatchHintActive() && hintFalseCount[0] > 0, 2000,
                    "mismatch hint should auto-expire after quiet window");
            assertTrue("watch still listening in Mode.WIFI after hint expiry", service.getCurrentMode() == Mode.WIFI);

            // Legitimate PC with matching pskA can still complete handshake immediately even after spoofed mismatches
            pcDiscSock.send(new DatagramPacket(wrongHello, wrongHello.length, loopback, watchDiscPort));
            pcDiscSock.send(new DatagramPacket(wrongHello, wrongHello.length, loopback, watchDiscPort));
            waitUntil(service::isWifiKeyMismatchHintActive, 2000, "mismatch hint should re-activate");

            String legitUnsolicited = WifiCrypto.buildPcHello(pskA, 19679, watchDownPort, pcNonce, null);
            byte[] legitBytes = legitUnsolicited.getBytes(StandardCharsets.UTF_8);
            pcDiscSock.send(new DatagramPacket(legitBytes, legitBytes.length, loopback, watchDiscPort));

            byte[] discRxBuf = new byte[512];
            DatagramPacket discRx = new DatagramPacket(discRxBuf, discRxBuf.length);
            pcDiscSock.receive(discRx);
            String watchHello = new String(discRx.getData(), 0, discRx.getLength(), StandardCharsets.UTF_8);
            byte[] watchNonceReply = WifiCrypto.parseAndVerifyWatchHello(watchHello, pskA);
            assertTrue("watch still responds to legitimate PC after mismatched broadcasts", watchNonceReply != null);
            assertTrue("valid authenticated PC hello clears mismatch hint", !service.isWifiKeyMismatchHintActive());
        } finally {
            service.onDestroy();
            pcDiscSock.close();
            watchDiscSock.close();
            watchDownSock.close();
        }
    }

    private static void testLoopbackAudioBridgeEncryptionAndControlAuth() throws Exception {
        final byte[] psk = WifiCrypto.generatePsk();
        final DatagramSocket pcUplinkRx = new DatagramSocket(0, InetAddress.getByName("127.0.0.1"));
        pcUplinkRx.setSoTimeout(300);
        final int pcUplinkPort = pcUplinkRx.getLocalPort();

        final DatagramSocket watchDownSock = new DatagramSocket(0, InetAddress.getByName("127.0.0.1"));
        watchDownSock.setSoTimeout(100);
        final int watchDownPort = watchDownSock.getLocalPort();

        final DatagramSocket watchDiscSock = new DatagramSocket(0, InetAddress.getByName("127.0.0.1"));
        watchDiscSock.setSoTimeout(50);
        final int watchDiscPort = watchDiscSock.getLocalPort();

        final DatagramSocket pcDiscSock = new DatagramSocket(0, InetAddress.getByName("127.0.0.1"));
        pcDiscSock.setSoTimeout(500);

        LoopbackToneAudioBridgeService service = new LoopbackToneAudioBridgeService(watchDownSock, watchDiscSock);
        service.wifiIdleTimeoutMs = 30_000L;
        service.wifiIdlePollMs = 20L;
        service.wifiDiscoverySocketTimeoutMs = 50;
        service.setWifiPsk(psk);

        try {
            service.startMode(Mode.WIFI);
            waitUntil(() -> service.getCurrentMode() == Mode.WIFI, 2000, "Mode.WIFI should start");

            InetAddress loopback = InetAddress.getByName("127.0.0.1");

            // Step A: Unpaired/legacy cleartext discovery packet MUST NOT establish a session
            byte[] legacyDisc = ("NOMI_PC_HERE:" + pcUplinkPort + ":" + watchDownPort).getBytes(StandardCharsets.UTF_8);
            pcDiscSock.send(new DatagramPacket(legacyDisc, legacyDisc.length, loopback, watchDiscPort));

            // Also send unencrypted TYPE_CTRL mute packet -> MUST be dropped!
            byte[] cleartextMute = new byte[]{Protocol.TYPE_CTRL, Protocol.FLAG_MUTED, 0, 16, 0, 1};
            pcDiscSock.send(new DatagramPacket(cleartextMute, cleartextMute.length, loopback, watchDownPort));
            Thread.sleep(150);
            assertTrue("unpaired peer must not connect", !service.isConnected());
            assertTrue("unencrypted TYPE_CTRL must be dropped (isMuted stays false)", !service.isMuted());

            // Step B: Complete authenticated v2 handshake
            byte[] pcNonce = WifiCrypto.generateHandshakeNonce();
            String unsolicitedPcHello = WifiCrypto.buildPcHello(psk, pcUplinkPort, watchDownPort, pcNonce, null);
            byte[] pcHelloBytes = unsolicitedPcHello.getBytes(StandardCharsets.UTF_8);
            pcDiscSock.send(new DatagramPacket(pcHelloBytes, pcHelloBytes.length, loopback, watchDiscPort));

            // Watch unicasts its authenticated NOMI_WATCH_HELLO back to pcDiscSock
            byte[] discRxBuf = new byte[512];
            DatagramPacket discRx = new DatagramPacket(discRxBuf, discRxBuf.length);
            pcDiscSock.receive(discRx);
            String watchHello = new String(discRx.getData(), 0, discRx.getLength(), StandardCharsets.UTF_8);
            byte[] watchNonce = WifiCrypto.parseAndVerifyWatchHello(watchHello, psk);
            assertTrue("watch replied with authenticated NOMI_WATCH_HELLO", watchNonce != null);

            // PC sends paired reply with pairAuth
            String pairedPcReply = WifiCrypto.buildPcHello(psk, pcUplinkPort, watchDownPort, pcNonce, watchNonce);
            byte[] pairedReplyBytes = pairedPcReply.getBytes(StandardCharsets.UTF_8);
            pcDiscSock.send(new DatagramPacket(pairedReplyBytes, pairedReplyBytes.length, loopback, watchDiscPort));

            waitUntil(service::isConnected, 2000, "paired watch should connect");

            // Step C: Capture encrypted uplink UDP datagrams and verify confidentiality + recoverability
            WifiCrypto.Session pcSession = new WifiCrypto.Session(psk, watchNonce, pcNonce);
            WifiCrypto.DecryptedPacket dec = new WifiCrypto.DecryptedPacket(2048);
            byte[] rxBuf = new byte[2048];
            DatagramPacket rxDp = new DatagramPacket(rxBuf, rxBuf.length);

            int audioPacketsVerified = 0;
            double maxRawRatio = 0.0;
            double maxDecryptedRatio = 0.0;
            long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(3);
            while (audioPacketsVerified < 5 && System.nanoTime() < deadline) {
                try {
                    rxDp.setLength(rxBuf.length);
                    pcUplinkRx.receive(rxDp);
                } catch (SocketTimeoutException e) {
                    continue;
                }
                int len = rxDp.getLength();
                assertTrue("encrypted packet length >= min", len >= Protocol.WIFI_CRYPTO_MIN_PACKET_LEN);
                assertTrue("paired PC decrypts uplink packet", pcSession.decryptUplinkForTest(rxBuf, len, dec));
                if (dec.type == Protocol.TYPE_MIC_AUDIO && dec.payloadLen == 640) {
                    double rawRatio = toneEnergyRatio(rxBuf, 6, len - 6, Protocol.SR_WIFI, 1000.0);
                    double decRatio = toneEnergyRatio(dec.payload, 0, dec.payloadLen, Protocol.SR_WIFI, 1000.0);
                    if (rawRatio > maxRawRatio) maxRawRatio = rawRatio;
                    if (decRatio > maxDecryptedRatio) maxDecryptedRatio = decRatio;
                    audioPacketsVerified++;
                }
            }
            assertTrue("captured at least 5 encrypted audio packets", audioPacketsVerified >= 5);
            assertTrue("encrypted wire bytes must not leak 1000 Hz tone (maxRawRatio=" + maxRawRatio + ")",
                    maxRawRatio < 0.25);
            assertTrue("decrypted PCM must recover 1000 Hz tone (maxDecryptedRatio=" + maxDecryptedRatio + ")",
                    maxDecryptedRatio >= 0.85);

            // Step D: Even while connected, unencrypted or tampered TYPE_CTRL MUST be dropped
            pcDiscSock.send(new DatagramPacket(cleartextMute, cleartextMute.length, loopback, watchDownPort));
            byte[] validCtrlWire = new byte[128];
            int validCtrlLen = pcSession.encryptDownlinkForTest(
                    Protocol.TYPE_CTRL, Protocol.FLAG_MUTED, (byte) 0, (byte) 16, 1, null, 0, 0, validCtrlWire);
            byte[] tamperedCtrlWire = Arrays.copyOf(validCtrlWire, validCtrlLen);
            tamperedCtrlWire[validCtrlLen - 1] ^= 0x40;
            pcDiscSock.send(new DatagramPacket(tamperedCtrlWire, validCtrlLen, loopback, watchDownPort));
            Thread.sleep(150);
            assertTrue("unencrypted & tampered TYPE_CTRL must be dropped (isMuted stays false)", !service.isMuted());

            // Step E: Valid encrypted TYPE_CTRL mute flips isMuted() false -> true
            pcDiscSock.send(new DatagramPacket(validCtrlWire, validCtrlLen, loopback, watchDownPort));
            waitUntil(service::isMuted, 2000, "valid encrypted TYPE_CTRL should mute service");

            // Step F: Replaying the exact same encrypted TYPE_CTRL after unmuting MUST be dropped
            service.setMuted(false);
            pcDiscSock.send(new DatagramPacket(validCtrlWire, validCtrlLen, loopback, watchDownPort));
            Thread.sleep(150);
            assertTrue("replayed encrypted TYPE_CTRL must be dropped (isMuted stays false)", !service.isMuted());

            pcSession.close();
        } finally {
            service.onDestroy();
            pcUplinkRx.close();
            pcDiscSock.close();
            watchDownSock.close();
            watchDiscSock.close();
        }
    }

    private static void testWifiDuplexControlSyncAndModeIsolation() throws Exception {
        byte[] psk = WifiCrypto.derivePskFromPairingCode("DPLX-9988");
        InetAddress loopback = InetAddress.getByName("127.0.0.1");

        // Part 1: Mode.WIFI dynamically toggles duplex via TYPE_CTRL while preserving mute state
        {
            final DatagramSocket pcUplinkRx = new DatagramSocket(0, loopback);
            pcUplinkRx.setSoTimeout(300);
            final int pcUplinkPort = pcUplinkRx.getLocalPort();

            final DatagramSocket watchDownSock = new DatagramSocket(0, loopback);
            watchDownSock.setSoTimeout(100);
            final int watchDownPort = watchDownSock.getLocalPort();

            final DatagramSocket watchDiscSock = new DatagramSocket(0, loopback);
            watchDiscSock.setSoTimeout(50);
            final int watchDiscPort = watchDiscSock.getLocalPort();

            final DatagramSocket pcDiscSock = new DatagramSocket(0, loopback);
            pcDiscSock.setSoTimeout(500);

            LoopbackToneAudioBridgeService service = new LoopbackToneAudioBridgeService(watchDownSock, watchDiscSock);
            service.wifiIdleTimeoutMs = 30_000L;
            service.wifiIdlePollMs = 20L;
            service.wifiDiscoverySocketTimeoutMs = 50;
            service.setWifiPsk(psk);

            final java.util.List<Boolean> duplexCallbacks =
                    java.util.Collections.synchronizedList(new java.util.ArrayList<>());
            service.setCallback(new AudioBridgeService.BridgeCallback() {
                @Override
                public void onConnectionChanged(boolean connected) {}

                @Override
                public void onAudioLevel(float level) {}

                @Override
                public void onMuteChanged(boolean muted) {}

                @Override
                public void onWifiDuplexChanged(boolean duplexActive) {
                    duplexCallbacks.add(duplexActive);
                }
            });

            try {
                service.startMode(Mode.WIFI);
                waitUntil(() -> service.getCurrentMode() == Mode.WIFI, 2000, "Mode.WIFI should start");
                assertTrue("Mode.WIFI starts with wifiDuplexActive=true", service.isWifiDuplexActive());

                WifiCrypto.Session pcSession = completeLoopbackHandshake(
                        psk, loopback, pcDiscSock, watchDiscPort, pcUplinkPort, watchDownPort);
                waitUntil(service::isConnected, 2000, "Mode.WIFI should connect");
                waitUntil(() -> getFieldValue(service, "wifiPlayer") != null, 2000,
                        "Mode.WIFI should allocate wifiPlayer");

                // Verify initial uplink packet sets FLAG_DUPLEX
                byte[] rxBuf = new byte[2048];
                DatagramPacket rxDp = new DatagramPacket(rxBuf, rxBuf.length);
                WifiCrypto.DecryptedPacket dec = new WifiCrypto.DecryptedPacket(2048);
                waitForUplinkFlagState(pcUplinkRx, rxDp, rxBuf, pcSession, dec, true,
                        "initial Mode.WIFI uplink should set FLAG_DUPLEX");

                // Mute toggle with FLAG_MUTED | FLAG_DUPLEX must preserve duplex and wifiPlayer
                byte[] ctrlWire = new byte[128];
                int seq = 1;
                int ctrlLen = pcSession.encryptDownlinkForTest(
                        Protocol.TYPE_CTRL,
                        (byte) (Protocol.FLAG_MUTED | Protocol.FLAG_DUPLEX),
                        (byte) 0,
                        (byte) 16,
                        seq++,
                        null,
                        0,
                        0,
                        ctrlWire);
                pcDiscSock.send(new DatagramPacket(ctrlWire, ctrlLen, loopback, watchDownPort));
                waitUntil(service::isMuted, 2000, "TYPE_CTRL mute+duplex should mute service");
                assertTrue("mute toggle with FLAG_DUPLEX preserves wifiDuplexActive", service.isWifiDuplexActive());
                assertTrue("mute toggle with FLAG_DUPLEX preserves wifiPlayer",
                        getFieldValue(service, "wifiPlayer") != null);

                // Seed speaker activity fields to confirm clearing on duplex disable
                setField(service, "lastSpkVis", 0.75f);
                setField(service, "lastSpkActiveMs", 123456L);

                // Disable duplex via TYPE_CTRL (flags = 0 -> unmute + duplex off)
                ctrlLen = pcSession.encryptDownlinkForTest(
                        Protocol.TYPE_CTRL, (byte) 0, (byte) 0, (byte) 16, seq++, null, 0, 0, ctrlWire);
                pcDiscSock.send(new DatagramPacket(ctrlWire, ctrlLen, loopback, watchDownPort));
                waitUntil(() -> !service.isWifiDuplexActive(), 2000, "TYPE_CTRL without FLAG_DUPLEX disables duplex");
                waitUntil(() -> !service.isMuted(), 2000, "TYPE_CTRL without FLAG_MUTED unmutes");
                waitUntil(() -> getFieldValue(service, "wifiPlayer") == null, 2000,
                        "disabling duplex releases wifiPlayer");
                assertTrue("disabling duplex clears lastSpkVis",
                        ((Float) getFieldValue(service, "lastSpkVis")) == 0f);
                assertTrue("disabling duplex clears lastSpkActiveMs",
                        ((Long) getFieldValue(service, "lastSpkActiveMs")) == 0L);
                assertTrue("onWifiDuplexChanged(false) callback fired", duplexCallbacks.contains(Boolean.FALSE));

                waitForUplinkFlagState(pcUplinkRx, rxDp, rxBuf, pcSession, dec, false,
                        "uplink packets after duplex disable should clear FLAG_DUPLEX");

                // Re-enable duplex via TYPE_CTRL (flags = FLAG_DUPLEX)
                duplexCallbacks.clear();
                ctrlLen = pcSession.encryptDownlinkForTest(
                        Protocol.TYPE_CTRL, Protocol.FLAG_DUPLEX, (byte) 0, (byte) 16, seq++, null, 0, 0, ctrlWire);
                pcDiscSock.send(new DatagramPacket(ctrlWire, ctrlLen, loopback, watchDownPort));
                waitUntil(service::isWifiDuplexActive, 2000, "TYPE_CTRL with FLAG_DUPLEX re-enables duplex");
                waitUntil(() -> getFieldValue(service, "wifiPlayer") != null, 2000,
                        "re-enabling duplex recreates wifiPlayer");
                assertTrue("onWifiDuplexChanged(true) callback fired", duplexCallbacks.contains(Boolean.TRUE));

                waitForUplinkFlagState(pcUplinkRx, rxDp, rxBuf, pcSession, dec, true,
                        "uplink packets after duplex re-enable should set FLAG_DUPLEX");

                pcSession.close();
            } finally {
                service.onDestroy();
                pcUplinkRx.close();
                pcDiscSock.close();
                watchDownSock.close();
                watchDiscSock.close();
            }
        }

        // Part 2: Mode.WIFI_MIC ignores incoming FLAG_DUPLEX bits
        {
            final DatagramSocket pcUplinkRx = new DatagramSocket(0, loopback);
            pcUplinkRx.setSoTimeout(300);
            final int pcUplinkPort = pcUplinkRx.getLocalPort();

            final DatagramSocket watchDownSock = new DatagramSocket(0, loopback);
            watchDownSock.setSoTimeout(100);
            final int watchDownPort = watchDownSock.getLocalPort();

            final DatagramSocket watchDiscSock = new DatagramSocket(0, loopback);
            watchDiscSock.setSoTimeout(50);
            final int watchDiscPort = watchDiscSock.getLocalPort();

            final DatagramSocket pcDiscSock = new DatagramSocket(0, loopback);
            pcDiscSock.setSoTimeout(500);

            LoopbackToneAudioBridgeService service = new LoopbackToneAudioBridgeService(watchDownSock, watchDiscSock);
            service.wifiIdleTimeoutMs = 30_000L;
            service.wifiIdlePollMs = 20L;
            service.wifiDiscoverySocketTimeoutMs = 50;
            service.setWifiPsk(psk);

            final AtomicInteger duplexEnabledCount = new AtomicInteger(0);
            service.setCallback(new AudioBridgeService.BridgeCallback() {
                @Override
                public void onConnectionChanged(boolean connected) {}

                @Override
                public void onAudioLevel(float level) {}

                @Override
                public void onMuteChanged(boolean muted) {}

                @Override
                public void onWifiDuplexChanged(boolean duplexActive) {
                    if (duplexActive) {
                        duplexEnabledCount.incrementAndGet();
                    }
                }
            });

            try {
                service.startMode(Mode.WIFI_MIC);
                waitUntil(() -> service.getCurrentMode() == Mode.WIFI_MIC, 2000, "Mode.WIFI_MIC should start");
                assertTrue("Mode.WIFI_MIC starts with wifiDuplexActive=false", !service.isWifiDuplexActive());

                WifiCrypto.Session pcSession = completeLoopbackHandshake(
                        psk, loopback, pcDiscSock, watchDiscPort, pcUplinkPort, watchDownPort);
                waitUntil(service::isConnected, 2000, "Mode.WIFI_MIC should connect");

                byte[] ctrlWire = new byte[128];
                int ctrlLen = pcSession.encryptDownlinkForTest(
                        Protocol.TYPE_CTRL,
                        (byte) (Protocol.FLAG_MUTED | Protocol.FLAG_DUPLEX),
                        (byte) 0,
                        (byte) 16,
                        1,
                        null,
                        0,
                        0,
                        ctrlWire);
                pcDiscSock.send(new DatagramPacket(ctrlWire, ctrlLen, loopback, watchDownPort));
                waitUntil(service::isMuted, 2000, "Mode.WIFI_MIC still honors FLAG_MUTED");
                Thread.sleep(100);
                assertTrue("Mode.WIFI_MIC ignores incoming FLAG_DUPLEX", !service.isWifiDuplexActive());
                assertTrue("Mode.WIFI_MIC never allocates wifiPlayer",
                        getFieldValue(service, "wifiPlayer") == null);
                assertTrue("Mode.WIFI_MIC never fires onWifiDuplexChanged(true)", duplexEnabledCount.get() == 0);

                pcSession.close();
            } finally {
                service.onDestroy();
                pcUplinkRx.close();
                pcDiscSock.close();
                watchDownSock.close();
                watchDiscSock.close();
            }
        }
    }

    private static WifiCrypto.Session completeLoopbackHandshake(
            byte[] psk,
            InetAddress loopback,
            DatagramSocket pcDiscSock,
            int watchDiscPort,
            int pcUplinkPort,
            int watchDownPort) throws Exception {
        byte[] pcNonce = WifiCrypto.generateHandshakeNonce();
        String unsolicitedPcHello = WifiCrypto.buildPcHello(psk, pcUplinkPort, watchDownPort, pcNonce, null);
        byte[] pcHelloBytes = unsolicitedPcHello.getBytes(StandardCharsets.UTF_8);
        pcDiscSock.send(new DatagramPacket(pcHelloBytes, pcHelloBytes.length, loopback, watchDiscPort));

        byte[] discRxBuf = new byte[512];
        DatagramPacket discRx = new DatagramPacket(discRxBuf, discRxBuf.length);
        pcDiscSock.receive(discRx);
        String watchHello = new String(discRx.getData(), 0, discRx.getLength(), StandardCharsets.UTF_8);
        byte[] watchNonce = WifiCrypto.parseAndVerifyWatchHello(watchHello, psk);
        assertTrue("watch replied with authenticated NOMI_WATCH_HELLO", watchNonce != null);

        String pairedPcReply = WifiCrypto.buildPcHello(psk, pcUplinkPort, watchDownPort, pcNonce, watchNonce);
        byte[] pairedReplyBytes = pairedPcReply.getBytes(StandardCharsets.UTF_8);
        pcDiscSock.send(new DatagramPacket(pairedReplyBytes, pairedReplyBytes.length, loopback, watchDiscPort));
        return new WifiCrypto.Session(psk, watchNonce, pcNonce);
    }

    private static void waitForUplinkFlagState(
            DatagramSocket pcUplinkRx,
            DatagramPacket rxDp,
            byte[] rxBuf,
            WifiCrypto.Session pcSession,
            WifiCrypto.DecryptedPacket dec,
            boolean expectDuplex,
            String msg) throws Exception {
        long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(3);
        while (System.nanoTime() < deadline) {
            try {
                rxDp.setLength(rxBuf.length);
                pcUplinkRx.receive(rxDp);
            } catch (SocketTimeoutException e) {
                continue;
            }
            if (pcSession.decryptUplinkForTest(rxBuf, rxDp.getLength(), dec)) {
                boolean hasDuplex = (dec.flags & Protocol.FLAG_DUPLEX) != 0;
                if (hasDuplex == expectDuplex) {
                    passed++;
                    return;
                }
            }
        }
        throw new AssertionError("Timed out: " + msg);
    }

    private static Object getFieldValue(Object target, String name) {
        Class<?> cls = target.getClass();
        while (cls != null) {
            try {
                Field f = cls.getDeclaredField(name);
                f.setAccessible(true);
                return f.get(target);
            } catch (NoSuchFieldException ignored) {
                cls = cls.getSuperclass();
            } catch (IllegalAccessException e) {
                throw new RuntimeException(e);
            }
        }
        throw new RuntimeException("Field not found: " + name);
    }

    private static double toneEnergyRatio(byte[] pcmLe, int offset, int lenBytes, int sampleRate, double targetHz) {
        int n = lenBytes / 2;
        if (n <= 0) return 0.0;
        double sumSq = 0.0;
        double re = 0.0;
        double im = 0.0;
        double omega = 2.0 * Math.PI * targetHz / sampleRate;
        for (int i = 0; i < n; i++) {
            int lo = pcmLe[offset + i * 2] & 0xFF;
            int hi = pcmLe[offset + i * 2 + 1];
            double s = ((hi << 8) | lo) / 32768.0;
            sumSq += s * s;
            re += s * Math.cos(omega * i);
            im += s * Math.sin(omega * i);
        }
        if (sumSq < 1e-12) return 0.0;
        double tonePower = (2.0 * (re * re + im * im)) / n;
        return Math.min(1.0, tonePower / sumSq);
    }

    private static final class ToneAudioRecord extends AudioRecord {
        private long sampleIndex = 0;

        ToneAudioRecord() {
            super(0, Protocol.SR_WIFI, 0, 0, 1280);
        }

        @Override
        public int read(short[] audioData, int offsetInShorts, int sizeInShorts) {
            double omega = 2.0 * Math.PI * 1000.0 / Protocol.SR_WIFI;
            for (int i = 0; i < sizeInShorts; i++) {
                audioData[offsetInShorts + i] = (short) Math.round(12000.0 * Math.sin(omega * (sampleIndex++)));
            }
            try {
                Thread.sleep(5);
            } catch (InterruptedException ignored) {}
            return sizeInShorts;
        }
    }

    private static final class LoopbackToneAudioBridgeService extends AudioBridgeService {
        private final DatagramSocket fixedDownSock;
        private final DatagramSocket fixedDiscSock;
        private final AtomicInteger bindCall = new AtomicInteger(0);

        LoopbackToneAudioBridgeService(DatagramSocket downSock, DatagramSocket discSock) throws Exception {
            this.fixedDownSock = downSock;
            this.fixedDiscSock = discSock;
            setField(this, "wakeLock", new PowerManager().createTestWakeLock());
            setField(this, "wifiLock", new WifiManager().createTestWifiLock());
            setField(this, "audioManager", new AudioManager());
        }

        @Override
        Notification buildNotification(String text) {
            return new Notification();
        }

        @Override
        DatagramSocket createUdpBoundSocket(int port, boolean broadcast, int timeoutMs, int gen) throws IOException {
            return (bindCall.getAndIncrement() == 0) ? fixedDownSock : fixedDiscSock;
        }

        @Override
        AudioRecord createWifiAudioRecord(int sampleRate, int frameBytes, int gen) {
            return new ToneAudioRecord();
        }
    }

    private static void testProtocolVersionMismatchAndVersionHello() throws Exception {
        // 1. TYPE_VERSION_HELLO encode/decode & compatibility
        byte[] vhPayload = Protocol.buildVersionHelloPayload(2, 1, Protocol.APP_VERSION);
        Protocol.VersionHelloInfo vh = Protocol.parseVersionHelloPayload(vhPayload, 0, vhPayload.length);
        assertTrue("VersionHelloInfo parsed", vh != null);
        assertTrue("VersionHello protocol version", vh.protocolVersion == 2 && vh.minProtocolVersion == 1);
        assertTrue("VersionHello app version", Protocol.APP_VERSION.equals(vh.appVersion));
        assertTrue("compatible peer range", Protocol.isStreamProtocolCompatible(2, 1, 3, 2));
        assertTrue("incompatible peer range", !Protocol.isStreamProtocolCompatible(2, 1, 3, 3));
        assertTrue("malformed short payload rejected", Protocol.parseVersionHelloPayload(new byte[]{2, 1}, 0, 2) == null);

        // 2. DecryptStatus.VERSION_MISMATCH distinguished from auth failure
        byte[] psk = WifiCrypto.generatePsk();
        byte[] wn = WifiCrypto.generateHandshakeNonce();
        byte[] pn = WifiCrypto.generateHandshakeNonce();
        WifiCrypto.Session pcSide = new WifiCrypto.Session(psk, wn, pn);
        WifiCrypto.Session watchSide = new WifiCrypto.Session(psk, wn, pn);
        byte[] dl = new byte[128];
        int dlLen = pcSide.encryptDownlinkForTest(
                Protocol.TYPE_HEARTBEAT, (byte) 0, (byte) 0, (byte) 16, 1, null, 0, 0, dl);
        assertTrue("downlink encrypted", dlLen >= Protocol.WIFI_CRYPTO_MIN_PACKET_LEN);
        dl[0] = 0x09; // unsupported wire crypto version
        WifiCrypto.DecryptedPacket dec = new WifiCrypto.DecryptedPacket(256);
        assertTrue("unsupported wire version returns VERSION_MISMATCH",
                watchSide.decryptDownlinkDetailed(dl, dlLen, dec) == WifiCrypto.Session.DecryptStatus.VERSION_MISMATCH);

        // 3. Discovery version-mismatch tracker requires 2 packets from same IP in 5s, dispatches
        //    PROTOCOL_VERSION_MISMATCH, and clears cleanly once a valid v2 PC handshake arrives.
        final DatagramSocket watchDownSock = new DatagramSocket(0, InetAddress.getByName("127.0.0.1"));
        watchDownSock.setSoTimeout(100);
        final int watchDownPort = watchDownSock.getLocalPort();
        final DatagramSocket watchDiscSock = new DatagramSocket(0, InetAddress.getByName("127.0.0.1"));
        watchDiscSock.setSoTimeout(50);
        final int watchDiscPort = watchDiscSock.getLocalPort();
        final DatagramSocket pcDiscSock = new DatagramSocket(0, InetAddress.getByName("127.0.0.1"));
        pcDiscSock.setSoTimeout(1000);

        final BridgeError[] lastError = new BridgeError[]{null};
        final boolean[] errorCleared = new boolean[]{false};
        final boolean[] connected = new boolean[]{false};

        LoopbackToneAudioBridgeService service = new LoopbackToneAudioBridgeService(watchDownSock, watchDiscSock);
        service.wifiIdleTimeoutMs = 30_000L;
        service.wifiIdlePollMs = 20L;
        service.wifiDiscoverySocketTimeoutMs = 50;
        service.setWifiPsk(psk);

        // Source-IP scoping unit check
        assertTrue("1st version mismatch from peer A does not trigger",
                !service.recordWifiVersionMismatch("10.0.0.1", 1000L));
        assertTrue("1st version mismatch from peer B does not aggregate with peer A",
                !service.recordWifiVersionMismatch("10.0.0.2", 2000L));
        assertTrue("2nd version mismatch from peer A within 5s triggers",
                service.recordWifiVersionMismatch("10.0.0.1", 3000L));
        service.resetWifiVersionMismatch();

        service.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override
            public void onConnectionChanged(boolean c) {
                connected[0] = c;
            }
            @Override
            public void onAudioLevel(float level) {}
            @Override
            public void onMuteChanged(boolean muted) {}
            @Override
            public void onBridgeError(BridgeError error, boolean recoverable) {
                lastError[0] = error;
            }
            @Override
            public void onBridgeErrorCleared() {
                errorCleared[0] = true;
            }
        });

        try {
            service.startMode(Mode.WIFI);
            waitUntil(() -> service.getCurrentMode() == Mode.WIFI, 2000, "Mode.WIFI should start");

            InetAddress loopback = InetAddress.getByName("127.0.0.1");
            byte[] legacyHello = ("NOMI_PC_HERE:19679:" + watchDownPort).getBytes(StandardCharsets.UTF_8);
            pcDiscSock.send(new DatagramPacket(legacyHello, legacyHello.length, loopback, watchDiscPort));
            Thread.sleep(80);
            assertTrue("single legacy packet does not trigger error", lastError[0] == null);

            pcDiscSock.send(new DatagramPacket(legacyHello, legacyHello.length, loopback, watchDiscPort));
            waitUntil(() -> lastError[0] == BridgeError.PROTOCOL_VERSION_MISMATCH, 2000,
                    "2nd legacy packet within 5s should dispatch PROTOCOL_VERSION_MISMATCH");

            // Now send a valid v2 PC_HERE handshake and verify error clears & watch responds with v2 hello
            byte[] validPcHello = WifiCrypto.buildPcHello(psk, 19679, watchDownPort, pn, null)
                    .getBytes(StandardCharsets.UTF_8);
            pcDiscSock.send(new DatagramPacket(validPcHello, validPcHello.length, loopback, watchDiscPort));
            byte[] discRxBuf = new byte[512];
            DatagramPacket discRx = new DatagramPacket(discRxBuf, discRxBuf.length);
            pcDiscSock.receive(discRx);
            String watchHello = new String(discRx.getData(), 0, discRx.getLength(), StandardCharsets.UTF_8);
            byte[] watchNonceReply = WifiCrypto.parseAndVerifyWatchHello(watchHello, psk);
            assertTrue("watch responds with valid v2 hello after version mismatch", watchNonceReply != null);
            waitUntil(() -> errorCleared[0], 2000,
                    "valid v2 handshake should clear PROTOCOL_VERSION_MISMATCH");
        } finally {
            service.onDestroy();
            watchDownSock.close();
            watchDiscSock.close();
            pcDiscSock.close();
        }
    }

    private interface Condition {
        boolean check();
    }

    private static void waitUntil(Condition cond, long timeoutMs, String msg) throws InterruptedException {
        long deadline = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(timeoutMs);
        while (!cond.check()) {
            if (System.nanoTime() >= deadline) {
                throw new AssertionError("Timed out: " + msg);
            }
            Thread.sleep(10);
        }
    }

    private static void setField(Object target, String name, Object value) throws Exception {
        Class<?> cls = target.getClass();
        while (cls != null) {
            try {
                Field f = cls.getDeclaredField(name);
                f.setAccessible(true);
                f.set(target, value);
                return;
            } catch (NoSuchFieldException ignored) {
                cls = cls.getSuperclass();
            }
        }
        throw new NoSuchFieldException(name);
    }

    private static byte[] hex(String s) {
        byte[] out = WifiCrypto.fromHex(s, s.length() / 2);
        if (out == null) throw new IllegalArgumentException("Bad hex: " + s);
        return out;
    }

    private static void assertTrue(String name, boolean cond) {
        if (!cond) throw new AssertionError("Assertion failed: " + name);
        passed++;
    }

    private static void assertBytesEquals(String name, byte[] expected, byte[] actual) {
        if (!Arrays.equals(expected, actual)) {
            throw new AssertionError(name + ": expected "
                    + (expected == null ? "null" : WifiCrypto.toHex(expected))
                    + ", got " + (actual == null ? "null" : WifiCrypto.toHex(actual)));
        }
        passed++;
    }
}
