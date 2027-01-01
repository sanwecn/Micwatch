package com.nomi.watchmic;

import android.media.AudioRecord;

import java.io.IOException;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.net.SocketTimeoutException;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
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
    private static final String TEST_HANDSHAKE_VERSION = "v2";
    private static final byte[] TEST_HS_LABEL_W2P = "NOMI_HS_W2P_V1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] TEST_HS_LABEL_P2W = "NOMI_HS_P2W_V1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] TEST_HS_LABEL_PAIR = "NOMI_HS_PAIR_V1".getBytes(StandardCharsets.US_ASCII);

    public static void main(String[] args) throws Exception {
        TestSupport.resetPassed();
        testHkdfRfc5869Vector1();
        testPairingCodeDerivationAndFingerprintParity();
        testPbkdf2EdgeCasesAndFallbackParity();
        testHandshakeAuthentication();
        testPacketEncryptionTamperAndReplay();
        testCounterExhaustionGuard();
        testServicePairingPersistenceAndUnpair();
        testVerifyPcHelloClassificationAndDiscoveryMismatchRecovery();
        testLoopbackAudioBridgeEncryptionAndControlAuth();
        testWifiDuplexControlSyncAndModeIsolation();
        System.out.println("WifiCryptoTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static void testHkdfRfc5869Vector1() {
        byte[] ikm = hex("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b");
        byte[] salt = hex("000102030405060708090a0b0c");
        byte[] info = hex("f0f1f2f3f4f5f6f7f8f9");
        byte[] expectedPrk = hex("077709362c2e32df0ddc3f0dc47bba6390b6c73bb50f9c3122ec844ad7c2b3e5");
        byte[] expectedOkm = hex("3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865");

        byte[] prk = WifiCrypto.hkdfExtract(salt, ikm);
        byte[] okm = WifiCrypto.hkdfExpand(prk, info, 42);
        TestSupport.assertBytesEquals("RFC 5869 PRK", expectedPrk, prk);
        TestSupport.assertBytesEquals("RFC 5869 OKM", expectedOkm, okm);
    }

    private static void testPairingCodeDerivationAndFingerprintParity() {
        byte[] k1 = WifiCrypto.derivePskFromPairingCode("AB12-CD34");
        byte[] k2 = WifiCrypto.derivePskFromPairingCode("  ab12 cd34 ");
        TestSupport.assertTrue("PSK length 32", k1.length == Protocol.WIFI_CRYPTO_KEY_LEN);
        TestSupport.assertBytesEquals("normalized pairing codes match", k1, k2);
        TestSupport.assertBytesEquals("cross-language PBKDF2 golden vector",
                hex("3996a8e26a0fda531a5072bd75bac0b8a8d95693fd76ac61c50662296e3f513c"), k1);

        byte[] seqPsk = hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
        TestSupport.assertTrue("PSK fingerprint matches C++ golden vector",
                "630DCD29".equals(WifiCrypto.keyFingerprint(seqPsk)));

        boolean threw = false;
        try {
            WifiCrypto.derivePskFromPairingCode("12345");
        } catch (IllegalArgumentException e) {
            threw = true;
        }
        TestSupport.assertTrue("short pairing code rejected", threw);

        boolean nullThrew = false;
        try {
            WifiCrypto.derivePskFromPairingCode(null);
        } catch (IllegalArgumentException e) {
            nullThrew = true;
        }
        TestSupport.assertTrue("null pairing code rejected", nullThrew);
    }

    private static void testPbkdf2EdgeCasesAndFallbackParity() throws Exception {
        // 1. Multi-block output (keyLen > 32) parity between pbkdf2HmacSha256Chars, SecretKeyFactory, and Mac fallback
        char[] asciiPassChars = "password".toCharArray();
        byte[] asciiPass = "password".getBytes(StandardCharsets.US_ASCII);
        byte[] salt = "salt".getBytes(StandardCharsets.US_ASCII);
        for (int keyLen : new int[]{16, 32, 48, 64, 75}) {
            byte[] viaChars = WifiCrypto.pbkdf2HmacSha256Chars(asciiPassChars, salt, 2048, keyLen);
            byte[] viaSkf = WifiCrypto.pbkdf2WithSecretKeyFactory(asciiPassChars, salt, 2048, keyLen);
            byte[] viaMac = WifiCrypto.pbkdf2HmacSha256Mac(asciiPass, salt, 2048, keyLen);
            TestSupport.assertTrue("PBKDF2 output length " + keyLen, viaChars.length == keyLen);
            TestSupport.assertBytesEquals("PBKDF2 chars vs SecretKeyFactory parity (len=" + keyLen + ")",
                    viaSkf, viaChars);
            TestSupport.assertBytesEquals("PBKDF2 SecretKeyFactory vs Mac fallback parity (len=" + keyLen + ")",
                    viaMac, viaSkf);
        }

        // 2. Valid multibyte UTF-8 password parity between pbkdf2HmacSha256Chars, SecretKeyFactory, and Mac fallback
        String utf8Str = "pass-\u00e9-\u4e2d\u6587-\ud83d\ude80";
        char[] utf8Chars = utf8Str.toCharArray();
        byte[] utf8Bytes = utf8Str.getBytes(StandardCharsets.UTF_8);
        byte[] utf8ViaChars = WifiCrypto.pbkdf2HmacSha256Chars(utf8Chars, salt, 1000, 48);
        byte[] utf8Skf = WifiCrypto.pbkdf2WithSecretKeyFactory(utf8Chars, salt, 1000, 48);
        byte[] utf8Mac = WifiCrypto.pbkdf2HmacSha256Mac(utf8Bytes, salt, 1000, 48);
        TestSupport.assertBytesEquals("PBKDF2 UTF-8 chars vs SecretKeyFactory parity", utf8Skf, utf8ViaChars);
        TestSupport.assertBytesEquals("PBKDF2 UTF-8 SecretKeyFactory vs Mac fallback parity", utf8Mac, utf8Skf);

        // 3. Non-UTF-8 raw byte passwords in Mac fallback remain distinct without UTF-8 replacement corruption
        byte[] nonUtf8A = new byte[]{(byte) 0xFF, (byte) 0xFE, (byte) 0x80, 0x01};
        byte[] nonUtf8B = new byte[]{(byte) 0xFF, (byte) 0xFD, (byte) 0x80, 0x01};
        byte[] rawMacA = WifiCrypto.pbkdf2HmacSha256Mac(nonUtf8A, salt, 100, 40);
        byte[] rawMacB = WifiCrypto.pbkdf2HmacSha256Mac(nonUtf8B, salt, 100, 40);
        TestSupport.assertTrue("non-UTF-8 Mac fallback output length 40", rawMacA.length == 40);
        TestSupport.assertTrue("distinct non-UTF-8 raw passwords do not collide via replacement char",
                !Arrays.equals(rawMacA, rawMacB));

        // 4. Empty salt must route cleanly to Mac fallback (PBEKeySpec rejects empty salt)
        byte[] emptySalt = new byte[0];
        byte[] emptySaltChars = WifiCrypto.pbkdf2HmacSha256Chars(asciiPassChars, emptySalt, 100, 40);
        byte[] emptySaltMac = WifiCrypto.pbkdf2HmacSha256Mac(asciiPass, emptySalt, 100, 40);
        TestSupport.assertBytesEquals("empty salt matches Mac fallback", emptySaltMac, emptySaltChars);

        // 5. Golden vector parity between derivePskFromPairingCode and Mac fallback
        byte[] pairSalt = "NomiWatchMic-WiFi-PairCode-v1".getBytes(StandardCharsets.US_ASCII);
        byte[] goldenViaDerive = WifiCrypto.derivePskFromPairingCode("AB12-CD34");
        byte[] goldenViaMac = WifiCrypto.pbkdf2HmacSha256Mac(
                "AB12CD34".getBytes(StandardCharsets.US_ASCII), pairSalt, 100_000, Protocol.WIFI_CRYPTO_KEY_LEN);
        TestSupport.assertBytesEquals("derivePskFromPairingCode matches Mac fallback", goldenViaMac, goldenViaDerive);

        // 6. Invalid parameter rejection on both pbkdf2HmacSha256Chars and pbkdf2HmacSha256Mac
        assertPbkdf2CharsRejects("null password", null, salt, 100, 32);
        assertPbkdf2CharsRejects("null salt", asciiPassChars, null, 100, 32);
        assertPbkdf2CharsRejects("zero iterations", asciiPassChars, salt, 0, 32);
        assertPbkdf2CharsRejects("negative iterations", asciiPassChars, salt, -1, 32);
        assertPbkdf2CharsRejects("zero keyLen", asciiPassChars, salt, 100, 0);
        assertPbkdf2CharsRejects("negative keyLen", asciiPassChars, salt, 100, -16);
        assertPbkdf2CharsRejects("oversized keyLen", asciiPassChars, salt, 100, 255 * 32 + 1);

        assertPbkdf2MacRejects("null password", null, salt, 100, 32);
        assertPbkdf2MacRejects("null salt", asciiPass, null, 100, 32);
        assertPbkdf2MacRejects("zero iterations", asciiPass, salt, 0, 32);
        assertPbkdf2MacRejects("negative iterations", asciiPass, salt, -1, 32);
        assertPbkdf2MacRejects("zero keyLen", asciiPass, salt, 100, 0);
        assertPbkdf2MacRejects("negative keyLen", asciiPass, salt, 100, -16);
        assertPbkdf2MacRejects("oversized keyLen", asciiPass, salt, 100, 255 * 32 + 1);
    }

    private static void assertPbkdf2CharsRejects(String label, char[] password, byte[] salt, int iterations, int keyLen) {
        boolean threw = false;
        try {
            WifiCrypto.pbkdf2HmacSha256Chars(password, salt, iterations, keyLen);
        } catch (IllegalArgumentException e) {
            threw = true;
        }
        TestSupport.assertTrue("pbkdf2HmacSha256Chars rejects " + label, threw);
    }

    private static void assertPbkdf2MacRejects(String label, byte[] password, byte[] salt, int iterations, int keyLen) {
        boolean threw = false;
        try {
            WifiCrypto.pbkdf2HmacSha256Mac(password, salt, iterations, keyLen);
        } catch (IllegalArgumentException e) {
            threw = true;
        }
        TestSupport.assertTrue("pbkdf2HmacSha256Mac rejects " + label, threw);
    }

    private static void testHandshakeAuthentication() {
        byte[] psk = hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
        byte[] wrongPsk = hex("ff0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
        byte[] watchNonce = hex("112233445566778899aabbccddeeff00");
        byte[] pcNonce = hex("a0b1c2d3e4f5061728394a5b6c7d8e9f");

        String watchHello = WifiCrypto.buildWatchHello(psk, 88, watchNonce);
        byte[] parsedWatchNonce = parseAndVerifyWatchHelloForTest(watchHello, psk);
        TestSupport.assertBytesEquals("watch hello verified", watchNonce, parsedWatchNonce);
        TestSupport.assertTrue("watch hello rejected with wrong PSK",
                parseAndVerifyWatchHelloForTest(watchHello, wrongPsk) == null);
        TestSupport.assertTrue("legacy cleartext watch hello rejected",
                parseAndVerifyWatchHelloForTest("NOMI_WATCH_HELLO:88:16", psk) == null);

        // Unsolicited PC hello (no pairAuth yet)
        String pcBroadcast = buildPcHelloForTest(psk, 19679, 19680, pcNonce, null);
        WifiCrypto.PcHelloVerification verBroadcast = WifiCrypto.verifyPcHello(pcBroadcast, psk, watchNonce);
        TestSupport.assertTrue("unsolicited PC hello verified",
                verBroadcast.status == WifiCrypto.PcHelloStatus.OK && verBroadcast.result != null);
        TestSupport.assertTrue("unsolicited PC hello hasPairAuth=false", !verBroadcast.result.hasPairAuth);
        TestSupport.assertTrue("unsolicited PC hello port", verBroadcast.result.uplinkPort == 19679);

        // Full paired PC hello
        String pcReply = buildPcHelloForTest(psk, 24500, 19680, pcNonce, watchNonce);
        WifiCrypto.PcHelloVerification verReply = WifiCrypto.verifyPcHello(pcReply, psk, watchNonce);
        TestSupport.assertTrue("paired PC hello verified",
                verReply.status == WifiCrypto.PcHelloStatus.OK && verReply.result != null);
        TestSupport.assertTrue("paired PC hello hasPairAuth=true", verReply.result.hasPairAuth);
        TestSupport.assertTrue("paired PC hello port", verReply.result.uplinkPort == 24500);
        TestSupport.assertBytesEquals("paired PC nonce", pcNonce, verReply.result.pcNonce);

        // Legacy cleartext PC hello must be rejected as MALFORMED
        WifiCrypto.PcHelloVerification verLegacy =
                WifiCrypto.verifyPcHello("NOMI_PC_HERE:19679:19680", psk, watchNonce);
        TestSupport.assertTrue("legacy cleartext PC hello rejected",
                verLegacy.status == WifiCrypto.PcHelloStatus.MALFORMED && verLegacy.result == null);
        // Wrong PSK must be rejected as HMAC_MISMATCH
        WifiCrypto.PcHelloVerification verWrongPsk = WifiCrypto.verifyPcHello(pcReply, wrongPsk, watchNonce);
        TestSupport.assertTrue("paired PC hello rejected with wrong PSK",
                verWrongPsk.status == WifiCrypto.PcHelloStatus.HMAC_MISMATCH && verWrongPsk.result == null);
        // Wrong expected watchNonce must be rejected as MALFORMED
        byte[] otherWatchNonce = hex("00000000000000000000000000000001");
        WifiCrypto.PcHelloVerification verWrongNonce = WifiCrypto.verifyPcHello(pcReply, psk, otherWatchNonce);
        TestSupport.assertTrue("paired PC hello rejected with wrong watchNonce",
                verWrongNonce.status == WifiCrypto.PcHelloStatus.MALFORMED && verWrongNonce.result == null);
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
        TestSupport.assertTrue("wireLen matches header+inner+payload+tag",
                wireLen == Protocol.WIFI_CRYPTO_MIN_PACKET_LEN + pcm.length);
        // Direction isolation: downlink decryptor must reject uplink packet
        TestSupport.assertTrue("downlink decrypt rejects uplink key", !watchSession.decryptDownlink(wire, wireLen, dec));
        // Uplink decrypt succeeds
        TestSupport.assertTrue("uplink decrypt succeeds", pcSession.decryptUplinkForTest(wire, wireLen, dec));
        TestSupport.assertTrue("type matches", dec.type == Protocol.TYPE_MIC_AUDIO);
        TestSupport.assertTrue("flags match", dec.flags == Protocol.FLAG_DUPLEX);
        TestSupport.assertTrue("battery matches", dec.battery == 91);
        TestSupport.assertTrue("srKhz matches", dec.srKhz == 16);
        TestSupport.assertTrue("seq matches", dec.seq == 42);
        TestSupport.assertTrue("payloadLen matches", dec.payloadLen == pcm.length);
        TestSupport.assertBytesEquals("decrypted PCM matches", pcm, Arrays.copyOf(dec.payload, dec.payloadLen));

        // 2. Replay rejection (exact same packet replayed)
        TestSupport.assertTrue("replayed packet rejected", !pcSession.decryptUplinkForTest(wire, wireLen, dec));

        // 3. Tamper AAD (header byte 1 = type)
        byte[] wire2 = new byte[1024];
        int wire2Len = watchSession.encryptUplink(
                Protocol.TYPE_HEARTBEAT, (byte) 0, (byte) 90, (byte) 16, 43, null, 0, 0, wire2);
        byte[] tamperedAad = Arrays.copyOf(wire2, wire2Len);
        tamperedAad[1] = Protocol.TYPE_CTRL;
        TestSupport.assertTrue("tampered AAD rejected", !pcSession.decryptUplinkForTest(tamperedAad, wire2Len, dec));

        // 4. Tamper ciphertext / tag
        byte[] tamperedCt = Arrays.copyOf(wire2, wire2Len);
        tamperedCt[wire2Len - 1] ^= 0x01;
        TestSupport.assertTrue("tampered tag rejected", !pcSession.decryptUplinkForTest(tamperedCt, wire2Len, dec));

        // Original untampered packet #2 MUST still succeed (forgeries must not advance replay window!)
        TestSupport.assertTrue("untampered packet #2 still accepted after failed forgeries",
                pcSession.decryptUplinkForTest(wire2, wire2Len, dec));
        TestSupport.assertTrue("packet #2 type", dec.type == Protocol.TYPE_HEARTBEAT);

        // 5. Out-of-order within 64-packet window accepted once, then rejected on replay
        byte[] pkt3 = new byte[128];
        byte[] pkt4 = new byte[128];
        int len3 = watchSession.encryptUplink(Protocol.TYPE_CTRL, Protocol.FLAG_MUTED, (byte) 0, (byte) 16, 44, null, 0, 0, pkt3);
        int len4 = watchSession.encryptUplink(Protocol.TYPE_CTRL, (byte) 0, (byte) 0, (byte) 16, 45, null, 0, 0, pkt4);
        TestSupport.assertTrue("pkt4 arrives first and accepted", pcSession.decryptUplinkForTest(pkt4, len4, dec));
        TestSupport.assertTrue("pkt3 arrives out-of-order and accepted", pcSession.decryptUplinkForTest(pkt3, len3, dec));
        TestSupport.assertTrue("pkt3 replay rejected", !pcSession.decryptUplinkForTest(pkt3, len3, dec));

        // 6. Legacy 6-byte cleartext packet rejected
        byte[] cleartextCtrl = new byte[]{Protocol.TYPE_CTRL, Protocol.FLAG_MUTED, 0, 16, 0, 1};
        TestSupport.assertTrue("cleartext 6-byte packet rejected", !pcSession.decryptUplinkForTest(cleartextCtrl, cleartextCtrl.length, dec));

        // The PC synchronizes sensor settings as soon as Wi-Fi connects.
        byte[] cmd = new byte[Protocol.ACOUSTIC_CMD_PAYLOAD_LEN];
        Protocol.encodeAcousticCmdPayload(cmd, 0, Protocol.ACOUSTIC_CMD_SET_SENSOR_LIVE, 1, 0);
        for (byte type : new byte[]{Protocol.TYPE_ACOUSTIC_CMD, Protocol.TYPE_DESK_ALERT}) {
            int n = pcSession.encryptDownlinkForTest(type, (byte) 0, (byte) 0, (byte) 16, 8, cmd, 0, cmd.length, wire);
            TestSupport.assertTrue("downlink command round trip", n == Protocol.WIFI_CRYPTO_MIN_PACKET_LEN + cmd.length
                    && watchSession.decryptDownlink(wire, n, dec) && dec.type == type
                    && dec.payloadLen == cmd.length && Arrays.equals(cmd, Arrays.copyOf(dec.payload, dec.payloadLen)));
        }
        for (byte type : new byte[]{Protocol.TYPE_SENSOR_LIVE, Protocol.TYPE_PRESENCE_WAKE,
                Protocol.TYPE_DOOR_EVENT, Protocol.TYPE_TELEMETRY}) {
            int n = watchSession.encryptUplink(type, (byte) 0, (byte) 91, (byte) 16, 46,
                    pcm, 0, Protocol.SENSOR_LIVE_PAYLOAD_LEN, wire);
            TestSupport.assertTrue("sensor uplink round trip", n > 0
                    && pcSession.decryptUplinkForTest(wire, n, dec) && dec.type == type);
        }
        TestSupport.assertTrue("key sync stays USB-only", watchSession.encryptUplink(
                Protocol.TYPE_KEY_SYNC, (byte) 0, (byte) 0, (byte) 16, 0, null, 0, 0, wire) == -1
                && pcSession.encryptDownlinkForTest(
                Protocol.TYPE_KEY_SYNC, (byte) 0, (byte) 0, (byte) 16, 0, null, 0, 0, wire) == -1);

        watchSession.close();
        pcSession.close();
    }

    private static void testCounterExhaustionGuard() {
        byte[] psk = WifiCrypto.randomBytes(Protocol.WIFI_CRYPTO_KEY_LEN);
        byte[] wn = WifiCrypto.generateHandshakeNonce();
        byte[] pn = WifiCrypto.generateHandshakeNonce();
        WifiCrypto.Session s = new WifiCrypto.Session(psk, wn, pn);
        s.setTxCounterForTest(Protocol.WIFI_CRYPTO_MAX_COUNTER);
        byte[] out = new byte[128];
        int len = s.encryptUplink(Protocol.TYPE_HEARTBEAT, (byte) 0, (byte) 50, (byte) 16, 1, null, 0, 0, out);
        TestSupport.assertTrue("encryptUplink refuses to wrap nonce past MAX_COUNTER", len == -1);
        s.close();
    }

    private static void testServicePairingPersistenceAndUnpair() throws Exception {
        AudioBridgeService svc = new AudioBridgeService();
        try {
            TestSupport.assertTrue("initially unpaired", !svc.isWifiPaired());
            TestSupport.assertTrue("initial keyId hex empty", svc.getWifiKeyIdHex().isEmpty());

            final int[] callbackCount = new int[]{0};
            final boolean[] lastPaired = new boolean[]{false};
            final String[] lastKeyId = new String[]{""};
            svc.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
                @Override
                public void onWifiPairingChanged(boolean paired, String keyIdHex) {
                    callbackCount[0]++;
                    lastPaired[0] = paired;
                    lastKeyId[0] = keyIdHex;
                }
            });

            byte[] psk = hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
            TestSupport.assertTrue("setWifiPsk returns true", svc.setWifiPsk(psk));
            TestSupport.assertTrue("paired after setWifiPsk", svc.isWifiPaired());
            TestSupport.assertTrue("keyId matches SHA-256 fingerprint", "630DCD29".equals(svc.getWifiKeyIdHex()));
            TestSupport.assertTrue("pairing callback fired once", callbackCount[0] == 1);
            TestSupport.assertTrue("callback reported paired", lastPaired[0]);
            TestSupport.assertTrue("callback reported fingerprint", "630DCD29".equals(lastKeyId[0]));
            TestSupport.assertTrue("storageExecutor persists setWifiPsk", svc.awaitStorageIdleForTest(5000L));

            // Reload via WifiKeyStore verifies fallback MODE_PRIVATE persistence in JVM stub
            WifiKeyStore store = new WifiKeyStore(svc);
            TestSupport.assertBytesEquals("reloaded PSK matches persisted PSK", psk, store.loadPsk());

            // Unpair clears memory & storage and notifies callback
            svc.unpairWifi();
            TestSupport.assertTrue("unpaired after unpairWifi", !svc.isWifiPaired());
            TestSupport.assertTrue("keyId empty after unpair", svc.getWifiKeyIdHex().isEmpty());
            TestSupport.assertTrue("storageExecutor finishes unpairWifi", svc.awaitStorageIdleForTest(5000L));
            TestSupport.assertTrue("pairing callback fired on unpair", callbackCount[0] == 2);
            TestSupport.assertTrue("callback reported unpaired", !lastPaired[0]);
            TestSupport.assertTrue("store returns null after clear", store.loadPsk() == null);
        } finally {
            svc.onDestroy();
        }
    }

    private static void testVerifyPcHelloClassificationAndDiscoveryMismatchRecovery() throws Exception {
        byte[] pskA = WifiCrypto.randomBytes(Protocol.WIFI_CRYPTO_KEY_LEN);
        byte[] pskB = WifiCrypto.randomBytes(Protocol.WIFI_CRYPTO_KEY_LEN);
        byte[] pcNonce = WifiCrypto.generateHandshakeNonce();
        byte[] watchNonce = WifiCrypto.generateHandshakeNonce();

        String pcHelloA = buildPcHelloForTest(pskA, 19679, 19680, pcNonce, null);
        WifiCrypto.PcHelloVerification okVer = WifiCrypto.verifyPcHello(pcHelloA, pskA, watchNonce);
        TestSupport.assertTrue("matching PSK returns OK", okVer.status == WifiCrypto.PcHelloStatus.OK && okVer.result != null);

        WifiCrypto.PcHelloVerification mismatchVer = WifiCrypto.verifyPcHello(pcHelloA, pskB, watchNonce);
        TestSupport.assertTrue("mismatched PSK returns HMAC_MISMATCH",
                mismatchVer.status == WifiCrypto.PcHelloStatus.HMAC_MISMATCH && mismatchVer.result == null);

        WifiCrypto.PcHelloVerification legacyVer = WifiCrypto.verifyPcHello("NOMI_PC_HERE:19679:19680", pskB, watchNonce);
        TestSupport.assertTrue("legacy packet returns MALFORMED",
                legacyVer.status == WifiCrypto.PcHelloStatus.MALFORMED && legacyVer.result == null);

        WifiCrypto.PcHelloVerification badHexVer =
                WifiCrypto.verifyPcHello("NOMI_PC_HERE:19679:19680:v2:zzzz:yyyy", pskB, watchNonce);
        TestSupport.assertTrue("malformed hex returns MALFORMED",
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
        TestSupport.assertTrue("1st mismatch from peer A does not trigger", !service.recordWifiHmacMismatch("192.168.1.10", 1000L));
        TestSupport.assertTrue("1st mismatch from different peer B does not aggregate with peer A",
                !service.recordWifiHmacMismatch("192.168.1.11", 2000L));
        TestSupport.assertTrue("2nd mismatch from peer A within 5s activates hint",
                service.recordWifiHmacMismatch("192.168.1.10", 3000L));
        service.resetWifiHmacMismatch();

        service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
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
            TestSupport.waitUntil(() -> service.getCurrentMode() == Mode.WIFI, 2000, "Mode.WIFI should start");

            InetAddress loopback = InetAddress.getByName("127.0.0.1");
            // Two malformed packets must NOT trigger mismatch hint or error
            byte[] malformed = "NOMI_PC_HERE:19679:19680:v2:bad:bad".getBytes(StandardCharsets.UTF_8);
            pcDiscSock.send(new DatagramPacket(malformed, malformed.length, loopback, watchDiscPort));
            pcDiscSock.send(new DatagramPacket(malformed, malformed.length, loopback, watchDiscPort));

            // One mismatched packet must NOT trigger mismatch hint
            byte[] wrongHello = buildPcHelloForTest(pskB, 19679, watchDownPort, pcNonce, null)
                    .getBytes(StandardCharsets.UTF_8);
            pcDiscSock.send(new DatagramPacket(wrongHello, wrongHello.length, loopback, watchDiscPort));
            Thread.sleep(100);
            TestSupport.assertTrue("single mismatch must not trigger hint", !hintActive[0]);
            TestSupport.assertTrue("unauthenticated mismatch must never dispatch BridgeError", observedError[0] == null);

            // Second mismatched packet from SAME source IP within 5s triggers non-blocking hint WITHOUT failing session
            pcDiscSock.send(new DatagramPacket(wrongHello, wrongHello.length, loopback, watchDiscPort));
            TestSupport.waitUntil(() -> hintActive[0], 2000,
                    "2nd HMAC mismatch within 5s should emit non-blocking mismatch hint");
            TestSupport.assertTrue("watch MUST remain in Mode.WIFI (no UDP DoS)", service.getCurrentMode() == Mode.WIFI);
            TestSupport.assertTrue("unauthenticated mismatch must never call failSession/onBridgeError", observedError[0] == null);

            // After quiet window (250ms in test), hint auto-expires cleanly
            TestSupport.waitUntil(() -> !service.isWifiKeyMismatchHintActive() && hintFalseCount[0] > 0, 2000,
                    "mismatch hint should auto-expire after quiet window");
            TestSupport.assertTrue("watch still listening in Mode.WIFI after hint expiry", service.getCurrentMode() == Mode.WIFI);

            // Legitimate PC with matching pskA can still complete handshake immediately even after spoofed mismatches
            pcDiscSock.send(new DatagramPacket(wrongHello, wrongHello.length, loopback, watchDiscPort));
            pcDiscSock.send(new DatagramPacket(wrongHello, wrongHello.length, loopback, watchDiscPort));
            TestSupport.waitUntil(service::isWifiKeyMismatchHintActive, 2000, "mismatch hint should re-activate");

            String legitUnsolicited = buildPcHelloForTest(pskA, 19679, watchDownPort, pcNonce, null);
            byte[] legitBytes = legitUnsolicited.getBytes(StandardCharsets.UTF_8);
            pcDiscSock.send(new DatagramPacket(legitBytes, legitBytes.length, loopback, watchDiscPort));

            byte[] discRxBuf = new byte[512];
            DatagramPacket discRx = new DatagramPacket(discRxBuf, discRxBuf.length);
            pcDiscSock.receive(discRx);
            String watchHello = new String(discRx.getData(), 0, discRx.getLength(), StandardCharsets.UTF_8);
            byte[] watchNonceReply = parseAndVerifyWatchHelloForTest(watchHello, pskA);
            TestSupport.assertTrue("watch still responds to legitimate PC after mismatched broadcasts", watchNonceReply != null);
            TestSupport.assertTrue("valid authenticated PC hello clears mismatch hint", !service.isWifiKeyMismatchHintActive());
        } finally {
            service.onDestroy();
            pcDiscSock.close();
            watchDiscSock.close();
            watchDownSock.close();
        }
    }

    private static void testLoopbackAudioBridgeEncryptionAndControlAuth() throws Exception {
        final byte[] psk = WifiCrypto.randomBytes(Protocol.WIFI_CRYPTO_KEY_LEN);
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
            TestSupport.waitUntil(() -> service.getCurrentMode() == Mode.WIFI, 2000, "Mode.WIFI should start");

            InetAddress loopback = InetAddress.getByName("127.0.0.1");

            // Step A: Unpaired/legacy cleartext discovery packet MUST NOT establish a session
            byte[] legacyDisc = ("NOMI_PC_HERE:" + pcUplinkPort + ":" + watchDownPort).getBytes(StandardCharsets.UTF_8);
            pcDiscSock.send(new DatagramPacket(legacyDisc, legacyDisc.length, loopback, watchDiscPort));

            // Also send unencrypted TYPE_CTRL mute packet -> MUST be dropped!
            byte[] cleartextMute = new byte[]{Protocol.TYPE_CTRL, Protocol.FLAG_MUTED, 0, 16, 0, 1};
            pcDiscSock.send(new DatagramPacket(cleartextMute, cleartextMute.length, loopback, watchDownPort));
            Thread.sleep(150);
            TestSupport.assertTrue("unpaired peer must not connect", !service.isConnected());
            TestSupport.assertTrue("unencrypted TYPE_CTRL must be dropped (isMuted stays false)", !service.isMuted());

            // Step B: Complete authenticated v2 handshake
            byte[] pcNonce = WifiCrypto.generateHandshakeNonce();
            String unsolicitedPcHello = buildPcHelloForTest(psk, pcUplinkPort, watchDownPort, pcNonce, null);
            byte[] pcHelloBytes = unsolicitedPcHello.getBytes(StandardCharsets.UTF_8);
            pcDiscSock.send(new DatagramPacket(pcHelloBytes, pcHelloBytes.length, loopback, watchDiscPort));

            // Watch unicasts its authenticated NOMI_WATCH_HELLO back to pcDiscSock
            byte[] discRxBuf = new byte[512];
            DatagramPacket discRx = new DatagramPacket(discRxBuf, discRxBuf.length);
            pcDiscSock.receive(discRx);
            String watchHello = new String(discRx.getData(), 0, discRx.getLength(), StandardCharsets.UTF_8);
            byte[] watchNonce = parseAndVerifyWatchHelloForTest(watchHello, psk);
            TestSupport.assertTrue("watch replied with authenticated NOMI_WATCH_HELLO", watchNonce != null);

            // PC sends paired reply with pairAuth
            String pairedPcReply = buildPcHelloForTest(psk, pcUplinkPort, watchDownPort, pcNonce, watchNonce);
            byte[] pairedReplyBytes = pairedPcReply.getBytes(StandardCharsets.UTF_8);
            pcDiscSock.send(new DatagramPacket(pairedReplyBytes, pairedReplyBytes.length, loopback, watchDiscPort));

            TestSupport.waitUntil(service::isConnected, 2000, "paired watch should connect");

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
                TestSupport.assertTrue("encrypted packet length >= min", len >= Protocol.WIFI_CRYPTO_MIN_PACKET_LEN);
                TestSupport.assertTrue("paired PC decrypts uplink packet", pcSession.decryptUplinkForTest(rxBuf, len, dec));
                if (dec.type == Protocol.TYPE_MIC_AUDIO && dec.payloadLen == 640) {
                    double rawRatio = toneEnergyRatio(rxBuf, 6, len - 6, Protocol.SR_WIFI, 1000.0);
                    double decRatio = toneEnergyRatio(dec.payload, 0, dec.payloadLen, Protocol.SR_WIFI, 1000.0);
                    if (rawRatio > maxRawRatio) maxRawRatio = rawRatio;
                    if (decRatio > maxDecryptedRatio) maxDecryptedRatio = decRatio;
                    audioPacketsVerified++;
                }
            }
            TestSupport.assertTrue("captured at least 5 encrypted audio packets", audioPacketsVerified >= 5);
            TestSupport.assertTrue("encrypted wire bytes must not leak 1000 Hz tone (maxRawRatio=" + maxRawRatio + ")",
                    maxRawRatio < 0.25);
            TestSupport.assertTrue("decrypted PCM must recover 1000 Hz tone (maxDecryptedRatio=" + maxDecryptedRatio + ")",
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
            TestSupport.assertTrue("unencrypted & tampered TYPE_CTRL must be dropped (isMuted stays false)", !service.isMuted());

            // Step E: Valid encrypted TYPE_CTRL mute flips isMuted() false -> true
            pcDiscSock.send(new DatagramPacket(validCtrlWire, validCtrlLen, loopback, watchDownPort));
            TestSupport.waitUntil(service::isMuted, 2000, "valid encrypted TYPE_CTRL should mute service");

            // Step F: Replaying the exact same encrypted TYPE_CTRL after unmuting MUST be dropped
            service.setMuted(false);
            pcDiscSock.send(new DatagramPacket(validCtrlWire, validCtrlLen, loopback, watchDownPort));
            Thread.sleep(150);
            TestSupport.assertTrue("replayed encrypted TYPE_CTRL must be dropped (isMuted stays false)", !service.isMuted());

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
            service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
                @Override
                public void onWifiDuplexChanged(boolean duplexActive) {
                    duplexCallbacks.add(duplexActive);
                }
            });

            try {
                service.startMode(Mode.WIFI);
                TestSupport.waitUntil(() -> service.getCurrentMode() == Mode.WIFI, 2000, "Mode.WIFI should start");
                TestSupport.assertTrue("Mode.WIFI starts with wifiDuplexActive=true", service.isWifiDuplexActive());

                WifiCrypto.Session pcSession = completeLoopbackHandshake(
                        psk, loopback, pcDiscSock, watchDiscPort, pcUplinkPort, watchDownPort);
                TestSupport.waitUntil(service::isConnected, 2000, "Mode.WIFI should connect");
                TestSupport.waitUntil(() -> TestSupport.getField(service, "wifiPlayer") != null, 2000,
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
                TestSupport.waitUntil(service::isMuted, 2000, "TYPE_CTRL mute+duplex should mute service");
                TestSupport.assertTrue("mute toggle with FLAG_DUPLEX preserves wifiDuplexActive", service.isWifiDuplexActive());
                TestSupport.assertTrue("mute toggle with FLAG_DUPLEX preserves wifiPlayer",
                        TestSupport.getField(service, "wifiPlayer") != null);

                // Seed speaker activity fields to confirm clearing on duplex disable
                TestSupport.setField(service, "lastSpkVis", 0.75f);
                TestSupport.setField(service, "lastSpkActiveMs", 123456L);

                // Disable duplex via TYPE_CTRL (flags = 0 -> unmute + duplex off)
                ctrlLen = pcSession.encryptDownlinkForTest(
                        Protocol.TYPE_CTRL, (byte) 0, (byte) 0, (byte) 16, seq++, null, 0, 0, ctrlWire);
                pcDiscSock.send(new DatagramPacket(ctrlWire, ctrlLen, loopback, watchDownPort));
                TestSupport.waitUntil(() -> !service.isWifiDuplexActive(), 2000, "TYPE_CTRL without FLAG_DUPLEX disables duplex");
                TestSupport.waitUntil(() -> !service.isMuted(), 2000, "TYPE_CTRL without FLAG_MUTED unmutes");
                TestSupport.waitUntil(() -> TestSupport.getField(service, "wifiPlayer") == null, 2000,
                        "disabling duplex releases wifiPlayer");
                TestSupport.assertTrue("disabling duplex clears lastSpkVis",
                        ((Float) TestSupport.getField(service, "lastSpkVis")) == 0f);
                TestSupport.assertTrue("disabling duplex clears lastSpkActiveMs",
                        ((Long) TestSupport.getField(service, "lastSpkActiveMs")) == 0L);
                TestSupport.assertTrue("onWifiDuplexChanged(false) callback fired", duplexCallbacks.contains(Boolean.FALSE));

                waitForUplinkFlagState(pcUplinkRx, rxDp, rxBuf, pcSession, dec, false,
                        "uplink packets after duplex disable should clear FLAG_DUPLEX");

                // Re-enable duplex via TYPE_CTRL (flags = FLAG_DUPLEX)
                duplexCallbacks.clear();
                ctrlLen = pcSession.encryptDownlinkForTest(
                        Protocol.TYPE_CTRL, Protocol.FLAG_DUPLEX, (byte) 0, (byte) 16, seq++, null, 0, 0, ctrlWire);
                pcDiscSock.send(new DatagramPacket(ctrlWire, ctrlLen, loopback, watchDownPort));
                TestSupport.waitUntil(service::isWifiDuplexActive, 2000, "TYPE_CTRL with FLAG_DUPLEX re-enables duplex");
                TestSupport.waitUntil(() -> TestSupport.getField(service, "wifiPlayer") != null, 2000,
                        "re-enabling duplex recreates wifiPlayer");
                TestSupport.assertTrue("onWifiDuplexChanged(true) callback fired", duplexCallbacks.contains(Boolean.TRUE));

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
            service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
                @Override
                public void onWifiDuplexChanged(boolean duplexActive) {
                    if (duplexActive) {
                        duplexEnabledCount.incrementAndGet();
                    }
                }
            });

            try {
                service.startMode(Mode.WIFI_MIC);
                TestSupport.waitUntil(() -> service.getCurrentMode() == Mode.WIFI_MIC, 2000, "Mode.WIFI_MIC should start");
                TestSupport.assertTrue("Mode.WIFI_MIC starts with wifiDuplexActive=false", !service.isWifiDuplexActive());

                WifiCrypto.Session pcSession = completeLoopbackHandshake(
                        psk, loopback, pcDiscSock, watchDiscPort, pcUplinkPort, watchDownPort);
                TestSupport.waitUntil(service::isConnected, 2000, "Mode.WIFI_MIC should connect");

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
                TestSupport.waitUntil(service::isMuted, 2000, "Mode.WIFI_MIC still honors FLAG_MUTED");
                Thread.sleep(100);
                TestSupport.assertTrue("Mode.WIFI_MIC ignores incoming FLAG_DUPLEX", !service.isWifiDuplexActive());
                TestSupport.assertTrue("Mode.WIFI_MIC never allocates wifiPlayer",
                        TestSupport.getField(service, "wifiPlayer") == null);
                TestSupport.assertTrue("Mode.WIFI_MIC never fires onWifiDuplexChanged(true)", duplexEnabledCount.get() == 0);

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
        String unsolicitedPcHello = buildPcHelloForTest(psk, pcUplinkPort, watchDownPort, pcNonce, null);
        byte[] pcHelloBytes = unsolicitedPcHello.getBytes(StandardCharsets.UTF_8);
        pcDiscSock.send(new DatagramPacket(pcHelloBytes, pcHelloBytes.length, loopback, watchDiscPort));

        byte[] discRxBuf = new byte[512];
        DatagramPacket discRx = new DatagramPacket(discRxBuf, discRxBuf.length);
        pcDiscSock.receive(discRx);
        String watchHello = new String(discRx.getData(), 0, discRx.getLength(), StandardCharsets.UTF_8);
        byte[] watchNonce = parseAndVerifyWatchHelloForTest(watchHello, psk);
        TestSupport.assertTrue("watch replied with authenticated NOMI_WATCH_HELLO", watchNonce != null);

        String pairedPcReply = buildPcHelloForTest(psk, pcUplinkPort, watchDownPort, pcNonce, watchNonce);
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
                    TestSupport.assertTrue(msg, true);
                    return;
                }
            }
        }
        throw new AssertionError("Timed out: " + msg);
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

        LoopbackToneAudioBridgeService(DatagramSocket downSock, DatagramSocket discSock) {
            this.fixedDownSock = downSock;
            this.fixedDiscSock = discSock;
            ServiceTestSupport.wireServiceHandles(this);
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

    private static String buildPcHelloForTest(
            byte[] psk, int uplinkPort, int downlinkPort, byte[] pcNonce, byte[] watchNonce) {
        if (psk == null || psk.length != Protocol.WIFI_CRYPTO_KEY_LEN
                || pcNonce == null || pcNonce.length != Protocol.WIFI_CRYPTO_HS_NONCE_LEN) {
            throw new IllegalArgumentException("Invalid PSK or pcNonce length");
        }
        byte[] portBytes = new byte[]{(byte) ((uplinkPort >>> 8) & 0xFF), (byte) (uplinkPort & 0xFF)};
        byte[] pcAuth = Arrays.copyOf(
                WifiCrypto.hmacSha256(psk, TEST_HS_LABEL_P2W, pcNonce, portBytes), Protocol.WIFI_CRYPTO_HS_AUTH_LEN);
        StringBuilder sb = new StringBuilder();
        sb.append(Protocol.DISCOVER_PC_PREFIX)
                .append(uplinkPort).append(':').append(downlinkPort)
                .append(':').append(TEST_HANDSHAKE_VERSION)
                .append(':').append(WifiCrypto.toHex(pcNonce))
                .append(':').append(WifiCrypto.toHex(pcAuth));
        if (watchNonce != null) {
            if (watchNonce.length != Protocol.WIFI_CRYPTO_HS_NONCE_LEN) {
                throw new IllegalArgumentException("Invalid watchNonce length");
            }
            byte[] pairAuth = Arrays.copyOf(
                    WifiCrypto.hmacSha256(psk, TEST_HS_LABEL_PAIR, watchNonce, pcNonce, portBytes),
                    Protocol.WIFI_CRYPTO_HS_AUTH_LEN);
            sb.append(':').append(WifiCrypto.toHex(watchNonce)).append(':').append(WifiCrypto.toHex(pairAuth));
        }
        return sb.toString();
    }

    private static byte[] parseAndVerifyWatchHelloForTest(String msg, byte[] psk) {
        if (msg == null || psk == null || psk.length != Protocol.WIFI_CRYPTO_KEY_LEN) {
            return null;
        }
        if (!msg.startsWith(Protocol.DISCOVER_WATCH_PREFIX)) {
            return null;
        }
        String rest = msg.substring(Protocol.DISCOVER_WATCH_PREFIX.length()).trim();
        String[] parts = rest.split(":");
        if (parts.length != 5 || !TEST_HANDSHAKE_VERSION.equals(parts[2])) {
            return null;
        }
        byte[] watchNonce = WifiCrypto.fromHex(parts[3], Protocol.WIFI_CRYPTO_HS_NONCE_LEN);
        byte[] watchAuth = WifiCrypto.fromHex(parts[4], Protocol.WIFI_CRYPTO_HS_AUTH_LEN);
        if (watchNonce == null || watchAuth == null) {
            return null;
        }
        byte[] expectedAuth = Arrays.copyOf(
                WifiCrypto.hmacSha256(psk, TEST_HS_LABEL_W2P, watchNonce), Protocol.WIFI_CRYPTO_HS_AUTH_LEN);
        if (!MessageDigest.isEqual(watchAuth, expectedAuth)) {
            return null;
        }
        return watchNonce;
    }

    private static byte[] hex(String s) {
        byte[] out = WifiCrypto.fromHex(s, s.length() / 2);
        if (out == null) throw new IllegalArgumentException("Bad hex: " + s);
        return out;
    }

}
