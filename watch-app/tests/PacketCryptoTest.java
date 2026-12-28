package com.nomi.watchmic;

import java.util.Arrays;

/**
 * Standalone Java unit test suite for PacketCrypto and Protocol v1 AES-256-GCM framing.
 * Uses shared deterministic test vectors matching pc-companion-native/tests/crypto_test.cpp
 * and pc-companion/tests/test_crypto.py.
 */
public final class PacketCryptoTest {
    // Shared deterministic test vectors
    private static final String VEC_PAIRED_KEY =
            "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    private static final int VEC_SESSION_ID = 0x11223344;
    private static final String VEC_WATCH_NONCE = "a0a1a2a3a4a5a6a7a8a9aaabacadaeaf";
    private static final String VEC_PC_NONCE = "b0b1b2b3b4b5b6b7b8b9babbbcbdbebf";
    private static final String VEC_INIT_PKT =
            "011011223344a0a1a2a3a4a5a6a7a8a9aaabacadaeaf56d220466b3b73ff909367c0cb68d284f4a3516c79b0bebd2732635265908409";
    private static final String VEC_RESP_PKT =
            "011111223344b0b1b2b3b4b5b6b7b8b9babbbcbdbebf6b419d4db6e7a31e70102aeb657ce61902da2806f85018150d997a72f677fa27";
    private static final String VEC_UPLINK_KEY =
            "362525e38383e38b73580da62cc787fa758501b50d5e78c1785f07d527b5bbaf";
    private static final String VEC_DOWNLINK_KEY =
            "0efbfda4a4b928353259e80b796b2cf79535355640d69ed21e887dbcbd6191a7";
    private static final String VEC_PLAINTEXT = "0102030405060708090a0b0c0d0e0f10";
    private static final String VEC_ENC_PKT =
            "0101025510001122334400000000000000014f89563ecff875e135e34f6801bc16c30d97745053401b763bf6de2ce90c3215";

    private static void assertTrue(boolean cond, String msg) {
        if (!cond) throw new AssertionError("FAIL: " + msg);
    }

    private static void assertEquals(String expected, String actual, String msg) {
        if (!expected.equals(actual)) {
            throw new AssertionError("FAIL: " + msg + "\n  expected: " + expected + "\n  actual:   " + actual);
        }
    }

    private static void testSharedVectors() throws Exception {
        byte[] pairedKey = PacketCrypto.hexToBytes(VEC_PAIRED_KEY);
        byte[] watchNonce = PacketCrypto.hexToBytes(VEC_WATCH_NONCE);
        byte[] pcNonce = PacketCrypto.hexToBytes(VEC_PC_NONCE);
        byte[] plaintext = PacketCrypto.hexToBytes(VEC_PLAINTEXT);

        byte[] initPkt = PacketCrypto.buildHandshakeInit(pairedKey, VEC_SESSION_ID, watchNonce);
        assertEquals(VEC_INIT_PKT, PacketCrypto.bytesToHex(initPkt), "handshake init vector mismatch");

        PacketCrypto.HandshakeAcceptResult accepted =
                PacketCrypto.acceptHandshakeInit(pairedKey, initPkt, initPkt.length, pcNonce);
        assertTrue(accepted != null, "acceptHandshakeInit failed");
        assertEquals(VEC_RESP_PKT, PacketCrypto.bytesToHex(accepted.respPacket), "handshake resp vector mismatch");
        assertEquals(VEC_UPLINK_KEY, PacketCrypto.bytesToHex(accepted.keys.uplinkKey), "uplink key mismatch");
        assertEquals(VEC_DOWNLINK_KEY, PacketCrypto.bytesToHex(accepted.keys.downlinkKey), "downlink key mismatch");

        PacketCrypto.SessionKeys watchKeys = PacketCrypto.verifyHandshakeResp(
                pairedKey, VEC_SESSION_ID, watchNonce, accepted.respPacket, accepted.respPacket.length);
        assertTrue(watchKeys != null, "verifyHandshakeResp failed");
        assertEquals(VEC_UPLINK_KEY, PacketCrypto.bytesToHex(watchKeys.uplinkKey), "watch uplink key mismatch");
        assertEquals(VEC_DOWNLINK_KEY, PacketCrypto.bytesToHex(watchKeys.downlinkKey), "watch downlink key mismatch");

        // Wrong paired key must reject handshake
        byte[] wrongKey = Arrays.copyOf(pairedKey, pairedKey.length);
        wrongKey[0] ^= 0x01;
        assertTrue(
                PacketCrypto.acceptHandshakeInit(wrongKey, initPkt, initPkt.length, pcNonce) == null,
                "wrong key accepted handshake init");
        assertTrue(
                PacketCrypto.verifyHandshakeResp(wrongKey, VEC_SESSION_ID, watchNonce,
                        accepted.respPacket, accepted.respPacket.length) == null,
                "wrong key accepted handshake resp");

        // Deterministic encrypt matches shared vector
        PacketCrypto.DirectionalCipher tx = new PacketCrypto.DirectionalCipher(
                watchKeys.uplinkKey, VEC_SESSION_ID, Protocol.DIR_UPLINK);
        byte[] pkt = new byte[Protocol.UDP_ENC_HEADER_LEN + plaintext.length + Protocol.GCM_TAG_LEN];
        int encLen = tx.encryptWithCounterInto(
                Protocol.TYPE_MIC_AUDIO, Protocol.FLAG_DUPLEX, (byte) 85, (byte) 16,
                1L, plaintext, 0, plaintext.length, pkt);
        assertTrue(encLen == pkt.length, "unexpected encrypted length");
        assertEquals(VEC_ENC_PKT, PacketCrypto.bytesToHex(pkt), "encrypted packet vector mismatch");

        // Decrypt vector
        PacketCrypto.DirectionalCipher rx = new PacketCrypto.DirectionalCipher(
                accepted.keys.uplinkKey, VEC_SESSION_ID, Protocol.DIR_UPLINK);
        byte[] dec = new byte[64];
        int decLen = rx.decryptInto(pkt, encLen, dec);
        assertTrue(decLen == plaintext.length, "unexpected decrypted length");
        assertTrue(Arrays.equals(plaintext, Arrays.copyOf(dec, decLen)), "decrypted payload mismatch");
    }

    private static void testRoundTripAndEmptyControlFrames() throws Exception {
        byte[] key = PacketCrypto.hexToBytes(VEC_UPLINK_KEY);
        PacketCrypto.DirectionalCipher tx = new PacketCrypto.DirectionalCipher(key, 0xCAFEBABE, Protocol.DIR_UPLINK);
        PacketCrypto.DirectionalCipher rx = new PacketCrypto.DirectionalCipher(key, 0xCAFEBABE, Protocol.DIR_UPLINK);

        // 20ms 16kHz PCM frame = 640 bytes
        byte[] pcm = new byte[640];
        for (int i = 0; i < pcm.length; i++) pcm[i] = (byte) ((i * 37) & 0xFF);

        byte[] wire = new byte[Protocol.UDP_ENC_HEADER_LEN + pcm.length + Protocol.GCM_TAG_LEN];
        byte[] out = new byte[1024];
        int encLen = tx.encryptInto(Protocol.TYPE_MIC_AUDIO, Protocol.FLAG_DUPLEX, (byte) 92, (byte) 16, pcm, 0, pcm.length, wire);
        assertTrue(encLen == Protocol.UDP_ENC_HEADER_LEN + 640 + Protocol.GCM_TAG_LEN, "640B encLen");
        // Verify plaintext is NOT present in ciphertext
        assertTrue(!Arrays.equals(pcm, Arrays.copyOfRange(wire, Protocol.UDP_ENC_HEADER_LEN, Protocol.UDP_ENC_HEADER_LEN + 640)),
                "ciphertext equals plaintext");

        int decLen = rx.decryptInto(wire, encLen, out);
        assertTrue(decLen == 640, "640B decLen");
        assertTrue(Arrays.equals(pcm, Arrays.copyOf(out, decLen)), "640B roundtrip mismatch");

        // Empty payload control frame (TYPE_CTRL with FLAG_MUTED)
        byte[] ctrlWire = new byte[Protocol.UDP_ENC_HEADER_LEN + Protocol.GCM_TAG_LEN];
        int ctrlLen = tx.encryptInto(Protocol.TYPE_CTRL, Protocol.FLAG_MUTED, (byte) 0, (byte) 16, null, 0, 0, ctrlWire);
        assertTrue(ctrlLen == Protocol.UDP_ENC_HEADER_LEN + Protocol.GCM_TAG_LEN, "ctrl encLen");
        int ctrlDecLen = rx.decryptInto(ctrlWire, ctrlLen, out);
        assertTrue(ctrlDecLen == 0, "ctrl decLen");
        assertTrue(ctrlWire[1] == Protocol.TYPE_CTRL && ctrlWire[2] == Protocol.FLAG_MUTED, "ctrl header");
    }

    private static void testTamperRejection() throws Exception {
        byte[] key = PacketCrypto.hexToBytes(VEC_UPLINK_KEY);
        byte[] pcm = new byte[640];
        Arrays.fill(pcm, (byte) 0x5A);

        PacketCrypto.DirectionalCipher tx = new PacketCrypto.DirectionalCipher(key, 0x01020304, Protocol.DIR_UPLINK);
        byte[] valid = new byte[Protocol.UDP_ENC_HEADER_LEN + pcm.length + Protocol.GCM_TAG_LEN];
        int len = tx.encryptInto(Protocol.TYPE_MIC_AUDIO, Protocol.FLAG_DUPLEX, (byte) 77, (byte) 16, pcm, 0, pcm.length, valid);

        byte[] out = new byte[1024];

        // Flip every byte of the 18-byte AAD header -> must be rejected
        for (int i = 0; i < Protocol.UDP_ENC_HEADER_LEN; i++) {
            PacketCrypto.DirectionalCipher rx = new PacketCrypto.DirectionalCipher(key, 0x01020304, Protocol.DIR_UPLINK);
            byte[] tampered = Arrays.copyOf(valid, len);
            tampered[i] ^= 0x01;
            assertTrue(rx.decryptInto(tampered, len, out) == -1, "AAD tamper not rejected at byte " + i);
        }

        // Flip ciphertext byte -> must be rejected
        {
            PacketCrypto.DirectionalCipher rx = new PacketCrypto.DirectionalCipher(key, 0x01020304, Protocol.DIR_UPLINK);
            byte[] tampered = Arrays.copyOf(valid, len);
            tampered[Protocol.UDP_ENC_HEADER_LEN + 10] ^= 0x80;
            assertTrue(rx.decryptInto(tampered, len, out) == -1, "ciphertext tamper not rejected");
        }

        // Flip GCM tag byte -> must be rejected
        {
            PacketCrypto.DirectionalCipher rx = new PacketCrypto.DirectionalCipher(key, 0x01020304, Protocol.DIR_UPLINK);
            byte[] tampered = Arrays.copyOf(valid, len);
            tampered[len - 1] ^= 0x01;
            assertTrue(rx.decryptInto(tampered, len, out) == -1, "tag tamper not rejected");
        }

        // Legacy 6-byte cleartext packet -> must be rejected
        {
            PacketCrypto.DirectionalCipher rx = new PacketCrypto.DirectionalCipher(key, 0x01020304, Protocol.DIR_UPLINK);
            byte[] cleartext = new byte[6 + 640];
            cleartext[0] = Protocol.TYPE_MIC_AUDIO;
            assertTrue(rx.decryptInto(cleartext, cleartext.length, out) == -1, "cleartext packet not rejected");
        }

        // Cross-direction nonce separation: uplink ciphertext must fail on downlink cipher even with same key
        {
            PacketCrypto.DirectionalCipher rxWrongDir = new PacketCrypto.DirectionalCipher(key, 0x01020304, Protocol.DIR_DOWNLINK);
            assertTrue(rxWrongDir.decryptInto(valid, len, out) == -1, "wrong direction not rejected");
        }
    }

    private static void testReplayProtection() throws Exception {
        byte[] key = PacketCrypto.hexToBytes(VEC_DOWNLINK_KEY);
        byte[] pcm = new byte[32];
        PacketCrypto.DirectionalCipher tx = new PacketCrypto.DirectionalCipher(key, 0x55667788, Protocol.DIR_DOWNLINK);
        PacketCrypto.DirectionalCipher rx = new PacketCrypto.DirectionalCipher(key, 0x55667788, Protocol.DIR_DOWNLINK);
        byte[] out = new byte[64];

        // Encrypt packets with counters 1, 2, 3, 4, 70
        byte[][] pkts = new byte[5][Protocol.UDP_ENC_HEADER_LEN + pcm.length + Protocol.GCM_TAG_LEN];
        long[] counters = new long[]{1L, 2L, 3L, 4L, 70L};
        for (int i = 0; i < counters.length; i++) {
            tx.encryptWithCounterInto(Protocol.TYPE_SPK_AUDIO, (byte) 0, (byte) 0, (byte) 16, counters[i], pcm, 0, pcm.length, pkts[i]);
        }

        // Accept counter 3 first, then out-of-order counter 2 -> both succeed
        assertTrue(rx.decryptInto(pkts[2], pkts[2].length, out) == pcm.length, "counter 3 should pass");
        assertTrue(rx.decryptInto(pkts[1], pkts[1].length, out) == pcm.length, "out-of-order counter 2 should pass");

        // Replay of counter 2 and counter 3 -> must fail
        assertTrue(rx.decryptInto(pkts[1], pkts[1].length, out) == -1, "replay counter 2 must fail");
        assertTrue(rx.decryptInto(pkts[2], pkts[2].length, out) == -1, "replay counter 3 must fail");

        // Forged high-counter packet (counter=100000) with invalid tag must NOT advance replay window
        byte[] forged = Arrays.copyOf(pkts[3], pkts[3].length);
        PacketCrypto.writeBe64(forged, 10, 100000L);
        assertTrue(rx.decryptInto(forged, forged.length, out) == -1, "forged high counter must fail");

        // Counter 1 must still be accepted because forged packet did not poison window
        assertTrue(rx.decryptInto(pkts[0], pkts[0].length, out) == pcm.length, "counter 1 should still pass after forged packet");

        // Advance to counter 70; now counter 4 is outside 64-packet window (70 - 4 = 66 >= 64)
        assertTrue(rx.decryptInto(pkts[4], pkts[4].length, out) == pcm.length, "counter 70 should pass");
        assertTrue(rx.decryptInto(pkts[3], pkts[3].length, out) == -1, "stale counter 4 outside window must fail");
    }

    public static void main(String[] args) throws Exception {
        testSharedVectors();
        testRoundTripAndEmptyControlFrames();
        testTamperRejection();
        testReplayProtection();
        System.out.println("JAVA_CRYPTO_TESTS_PASSED");
    }
}
