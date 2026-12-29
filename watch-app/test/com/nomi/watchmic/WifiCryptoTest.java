package com.nomi.watchmic;

import java.nio.charset.StandardCharsets;
import java.util.Arrays;

import javax.crypto.Cipher;

/**
 * JVM unit tests for paired Wi-Fi UDP AES-256-GCM AEAD authentication, replay-window rejection,
 * tampered-packet rejection, unauthenticated legacy packet rejection, and C++ wire parity.
 */
public class WifiCryptoTest {
    private static int passed = 0;

    private static void assertTrue(String name, boolean cond) {
        if (!cond) {
            throw new AssertionError("FAILED: " + name);
        }
        passed++;
    }

    private static void assertEquals(String name, long expected, long actual) {
        if (expected != actual) {
            throw new AssertionError(name + ": expected " + expected + ", got " + actual);
        }
        passed++;
    }

    private static WifiCrypto.KeyMaterial makeDeterministicKey() {
        byte[] keyId = new byte[Protocol.WIFI_KEY_ID_BYTES];
        for (int i = 0; i < keyId.length; i++) {
            keyId[i] = (byte) (0xA0 + i);
        }
        byte[] key = new byte[Protocol.WIFI_KEY_BYTES];
        for (int i = 0; i < key.length; i++) {
            key[i] = (byte) i;
        }
        return new WifiCrypto.KeyMaterial(keyId, key);
    }

    public static void main(String[] args) {
        testRoundTripUplinkDownlinkAndDiscovery();
        testTamperedWrongKeyDirectionAndLegacyRejection();
        testReplayWindowRejectionAndReordering();
        testKeyHexPersistenceRoundTrip();
        testCrossPlatformGoldenVector();
        testServicePairingPersistenceAndUnpair();
        System.out.println("WifiCryptoTest: all " + passed + " assertions passed.");
    }

    private static void testRoundTripUplinkDownlinkAndDiscovery() {
        WifiCrypto.KeyMaterial km = makeDeterministicKey();
        WifiCrypto.ReplayWindow uplinkReplay = new WifiCrypto.ReplayWindow();
        WifiCrypto.ReplayWindow downReplay = new WifiCrypto.ReplayWindow();
        WifiCrypto.ReplayWindow discReplay = new WifiCrypto.ReplayWindow();
        Cipher encCipher = WifiCrypto.newCipher();
        Cipher decCipher = WifiCrypto.newCipher();
        byte[] encNonce = new byte[Protocol.WIFI_AUTH_NONCE_BYTES];
        byte[] decNonce = new byte[Protocol.WIFI_AUTH_NONCE_BYTES];

        // 1. 20ms PCM uplink frame (6-byte header + 640-byte PCM = 646 bytes -> 682 bytes on wire <= 1200 MTU)
        byte[] plain = new byte[6 + 640];
        plain[0] = Protocol.TYPE_MIC_AUDIO;
        plain[1] = Protocol.FLAG_DUPLEX;
        plain[2] = 88;
        plain[3] = 16;
        plain[4] = 0x00;
        plain[5] = 0x01;
        for (int i = 6; i < plain.length; i++) {
            plain[i] = (byte) ((i * 37) & 0xFF);
        }

        byte[] wire = new byte[2048];
        int wireLen = WifiCrypto.seal(
                km, Protocol.WIFI_DIR_WATCH_TO_PC, 1L, plain, 0, plain.length, wire, encCipher, encNonce);
        assertEquals("uplink wire length", 682, wireLen);
        assertTrue("wire length within 1200B MTU", wireLen <= Protocol.WIFI_MAX_UDP_PACKET_BYTES);

        byte[] decrypted = new byte[2048];
        int decLen = WifiCrypto.open(
                km, Protocol.WIFI_DIR_WATCH_TO_PC, uplinkReplay, wire, 0, wireLen, decrypted, decCipher, decNonce);
        assertEquals("uplink decrypted length", plain.length, decLen);
        assertTrue("uplink decrypted payload matches", Arrays.equals(plain, Arrays.copyOf(decrypted, decLen)));

        // 2. Downlink speaker audio
        byte[] downPlain = new byte[6 + 640];
        Arrays.fill(downPlain, (byte) 0x5A);
        downPlain[0] = Protocol.TYPE_SPK_AUDIO;
        int downWireLen = WifiCrypto.seal(
                km, Protocol.WIFI_DIR_PC_TO_WATCH, 10L, downPlain, 0, downPlain.length, wire, encCipher, encNonce);
        assertEquals("downlink wire length", 682, downWireLen);
        int downDecLen = WifiCrypto.open(
                km, Protocol.WIFI_DIR_PC_TO_WATCH, downReplay, wire, 0, downWireLen, decrypted, decCipher, decNonce);
        assertEquals("downlink decrypted length", downPlain.length, downDecLen);
        assertTrue("downlink decrypted payload matches",
                Arrays.equals(downPlain, Arrays.copyOf(decrypted, downDecLen)));

        // 3. Discovery handshake
        byte[] hello = (Protocol.DISCOVER_PC_PREFIX + "19679:19680").getBytes(StandardCharsets.UTF_8);
        int discWireLen = WifiCrypto.seal(
                km, Protocol.WIFI_DIR_DISCOVERY_PC, 1L, hello, 0, hello.length, wire, encCipher, encNonce);
        assertEquals("discovery wire length", Protocol.WIFI_AUTH_OVERHEAD_BYTES + hello.length, discWireLen);
        int discDecLen = WifiCrypto.open(
                km, Protocol.WIFI_DIR_DISCOVERY_PC, discReplay, wire, 0, discWireLen, decrypted, decCipher, decNonce);
        assertEquals("discovery decrypted length", hello.length, discDecLen);
        assertTrue("discovery string matches",
                Arrays.equals(hello, Arrays.copyOf(decrypted, discDecLen)));
    }

    private static void testTamperedWrongKeyDirectionAndLegacyRejection() {
        WifiCrypto.KeyMaterial km = makeDeterministicKey();
        WifiCrypto.ReplayWindow replay = new WifiCrypto.ReplayWindow();
        byte[] plain = new byte[]{Protocol.TYPE_MIC_AUDIO, Protocol.FLAG_DUPLEX, 90, 16, 0, 1, 0x11, 0x22, 0x33, 0x44};
        byte[] wire = new byte[256];
        int wireLen = WifiCrypto.seal(
                km, Protocol.WIFI_DIR_WATCH_TO_PC, 5L, plain, 0, plain.length, wire, null, null);
        assertEquals("sealed length", Protocol.WIFI_AUTH_OVERHEAD_BYTES + plain.length, wireLen);

        byte[] out = new byte[256];

        // 1. Legacy 6-byte unauthenticated packet rejected
        byte[] legacy = new byte[]{Protocol.TYPE_MIC_AUDIO, Protocol.FLAG_DUPLEX, 100, 16, 0, 1};
        assertEquals("legacy 6-byte packet rejected", -1,
                WifiCrypto.open(km, Protocol.WIFI_DIR_WATCH_TO_PC, replay, legacy, 0, legacy.length, out, null, null));
        assertEquals("replay window unchanged after legacy drop", 0L, replay.getMaxCounter());

        // 2. Legacy cleartext discovery packet rejected
        byte[] legacyDisc = "NOMI_PC_HERE:19679:19680".getBytes(StandardCharsets.UTF_8);
        assertEquals("legacy discovery rejected", -1,
                WifiCrypto.open(km, Protocol.WIFI_DIR_DISCOVERY_PC, replay,
                        legacyDisc, 0, legacyDisc.length, out, null, null));

        // 3. Tampered header / ciphertext / tag rejected without poisoning replay window
        int[] flipIndices = new int[]{2, 19, 20, wireLen - 1};
        for (int idx : flipIndices) {
            byte[] tampered = Arrays.copyOf(wire, wireLen);
            tampered[idx] ^= 0x01;
            assertEquals("tampered byte at " + idx + " rejected", -1,
                    WifiCrypto.open(km, Protocol.WIFI_DIR_WATCH_TO_PC, replay, tampered, 0, wireLen, out, null, null));
            assertEquals("replay window unchanged after tamper at " + idx, 0L, replay.getMaxCounter());
        }

        // 4. Wrong direction rejected
        assertEquals("wrong direction rejected", -1,
                WifiCrypto.open(km, Protocol.WIFI_DIR_PC_TO_WATCH, replay, wire, 0, wireLen, out, null, null));

        // 5. Wrong key rejected
        byte[] badKeyBytes = km.getKeyCopy();
        badKeyBytes[0] ^= (byte) 0xFF;
        WifiCrypto.KeyMaterial wrongKey = new WifiCrypto.KeyMaterial(km.getKeyIdCopy(), badKeyBytes);
        assertEquals("wrong key rejected", -1,
                WifiCrypto.open(wrongKey, Protocol.WIFI_DIR_WATCH_TO_PC, replay, wire, 0, wireLen, out, null, null));

        // 6. Original unmodified packet still succeeds
        assertEquals("valid packet accepted after failed probes", plain.length,
                WifiCrypto.open(km, Protocol.WIFI_DIR_WATCH_TO_PC, replay, wire, 0, wireLen, out, null, null));
        assertEquals("replay window updated to 5", 5L, replay.getMaxCounter());
    }

    private static void testReplayWindowRejectionAndReordering() {
        WifiCrypto.KeyMaterial km = makeDeterministicKey();
        WifiCrypto.ReplayWindow replay = new WifiCrypto.ReplayWindow();
        byte[] payload = new byte[]{Protocol.TYPE_HEARTBEAT, 0, 80, 16, 0, 1};
        byte[] wire = new byte[128];
        byte[] out = new byte[128];

        assertEquals("counter 0 rejected at seal", -1,
                WifiCrypto.seal(km, Protocol.WIFI_DIR_WATCH_TO_PC, 0L, payload, 0, payload.length, wire, null, null));

        int n10 = WifiCrypto.seal(km, Protocol.WIFI_DIR_WATCH_TO_PC, 10L, payload, 0, payload.length, wire, null, null);
        assertEquals("counter 10 accepted", payload.length,
                WifiCrypto.open(km, Protocol.WIFI_DIR_WATCH_TO_PC, replay, wire, 0, n10, out, null, null));
        assertEquals("replayed counter 10 rejected", -1,
                WifiCrypto.open(km, Protocol.WIFI_DIR_WATCH_TO_PC, replay, wire, 0, n10, out, null, null));

        int n8 = WifiCrypto.seal(km, Protocol.WIFI_DIR_WATCH_TO_PC, 8L, payload, 0, payload.length, wire, null, null);
        assertEquals("out-of-order counter 8 accepted once", payload.length,
                WifiCrypto.open(km, Protocol.WIFI_DIR_WATCH_TO_PC, replay, wire, 0, n8, out, null, null));
        assertEquals("replayed counter 8 rejected", -1,
                WifiCrypto.open(km, Protocol.WIFI_DIR_WATCH_TO_PC, replay, wire, 0, n8, out, null, null));

        int n100 = WifiCrypto.seal(km, Protocol.WIFI_DIR_WATCH_TO_PC, 100L, payload, 0, payload.length, wire, null, null);
        assertEquals("counter 100 accepted", payload.length,
                WifiCrypto.open(km, Protocol.WIFI_DIR_WATCH_TO_PC, replay, wire, 0, n100, out, null, null));

        int n36 = WifiCrypto.seal(km, Protocol.WIFI_DIR_WATCH_TO_PC, 36L, payload, 0, payload.length, wire, null, null);
        assertEquals("out-of-window counter 36 rejected", -1,
                WifiCrypto.open(km, Protocol.WIFI_DIR_WATCH_TO_PC, replay, wire, 0, n36, out, null, null));

        int n37 = WifiCrypto.seal(km, Protocol.WIFI_DIR_WATCH_TO_PC, 37L, payload, 0, payload.length, wire, null, null);
        assertEquals("in-window counter 37 accepted once", payload.length,
                WifiCrypto.open(km, Protocol.WIFI_DIR_WATCH_TO_PC, replay, wire, 0, n37, out, null, null));
        assertEquals("replayed counter 37 rejected", -1,
                WifiCrypto.open(km, Protocol.WIFI_DIR_WATCH_TO_PC, replay, wire, 0, n37, out, null, null));
    }

    private static void testKeyHexPersistenceRoundTrip() {
        WifiCrypto.KeyMaterial original = WifiCrypto.KeyMaterial.generateRandom();
        WifiCrypto.KeyMaterial restored = WifiCrypto.KeyMaterial.fromHex(original.getKeyIdHex(), original.getKeyHex());
        assertTrue("restored key is non-null", restored != null);
        assertTrue("restored keyId matches", Arrays.equals(original.getKeyIdCopy(), restored.getKeyIdCopy()));
        assertTrue("restored key matches", Arrays.equals(original.getKeyCopy(), restored.getKeyCopy()));
        assertTrue("invalid hex returns null", WifiCrypto.KeyMaterial.fromHex("ZZ", "00") == null);
    }

    private static void testCrossPlatformGoldenVector() {
        WifiCrypto.KeyMaterial km = makeDeterministicKey();
        byte[] pt = new byte[]{Protocol.TYPE_HEARTBEAT, Protocol.FLAG_DUPLEX, 75, 16, 0x00, 0x2A};
        byte[] wire = new byte[128];
        int wireLen = WifiCrypto.seal(km, Protocol.WIFI_DIR_WATCH_TO_PC, 42L, pt, 0, pt.length, wire, null, null);
        assertEquals("golden wire length", 42, wireLen);
        String actualHex = WifiCrypto.toHex(Arrays.copyOf(wire, wireLen));
        String expectedHex = "4E4D0101A0A1A2A3A4A5A6A7000000000000002A0E59B894F9E54373F4FEC955BE93A7543D93658F7295";
        assertTrue("golden wire hex matches C++", expectedHex.equals(actualHex));
        System.out.println("  Java golden wire vector (" + wireLen + " bytes): " + actualHex);
    }

    private static void testServicePairingPersistenceAndUnpair() {
        AudioBridgeService svc = new AudioBridgeService();
        assertTrue("initially unpaired", !svc.isWifiPaired());
        assertTrue("initial keyId hex empty", svc.getWifiKeyIdHex().isEmpty());

        final int[] callbackCount = new int[]{0};
        final boolean[] lastPaired = new boolean[]{false};
        final String[] lastKeyId = new String[]{""};
        svc.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override
            public void onConnectionChanged(boolean connected) {
            }

            @Override
            public void onAudioLevel(float level) {
            }

            @Override
            public void onMuteChanged(boolean muted) {
            }

            @Override
            public void onWifiPairingChanged(boolean paired, String keyIdHex) {
                callbackCount[0]++;
                lastPaired[0] = paired;
                lastKeyId[0] = keyIdHex;
            }
        });

        WifiCrypto.KeyMaterial km = makeDeterministicKey();
        svc.setWifiKeyMaterial(km.getKeyIdCopy(), km.getKeyCopy());
        assertTrue("paired after setWifiKeyMaterial", svc.isWifiPaired());
        assertTrue("keyId hex matches", km.getKeyIdHex().equals(svc.getWifiKeyIdHex()));
        assertEquals("pairing callback fired once", 1, callbackCount[0]);
        assertTrue("callback reported paired", lastPaired[0]);
        assertTrue("callback keyId matches", km.getKeyIdHex().equals(lastKeyId[0]));

        // Verify persisted in SharedPreferences
        android.content.SharedPreferences prefs = svc.getSharedPreferences("nomi_wifi_auth", 0);
        assertTrue("prefs stored keyId", km.getKeyIdHex().equals(prefs.getString("key_id_hex", "")));
        assertTrue("prefs stored key", km.getKeyHex().equals(prefs.getString("key_hex", "")));

        // Unpair clears memory + SharedPreferences and notifies listener
        svc.unpairWifi();
        assertTrue("unpaired after unpairWifi", !svc.isWifiPaired());
        assertTrue("keyId hex empty after unpair", svc.getWifiKeyIdHex().isEmpty());
        assertEquals("pairing callback fired on unpair", 2, callbackCount[0]);
        assertTrue("callback reported unpaired", !lastPaired[0]);
        assertTrue("prefs cleared keyId", prefs.getString("key_id_hex", "").isEmpty());
        assertTrue("prefs cleared key", prefs.getString("key_hex", "").isEmpty());
    }
}
