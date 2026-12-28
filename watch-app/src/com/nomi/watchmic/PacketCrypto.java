package com.nomi.watchmic;

import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.security.MessageDigest;
import java.security.SecureRandom;
import java.util.Arrays;

import javax.crypto.Cipher;
import javax.crypto.Mac;
import javax.crypto.spec.GCMParameterSpec;
import javax.crypto.spec.SecretKeySpec;

/**
 * Native Java AES-256-GCM packet framing, HKDF-SHA256 session key derivation,
 * authenticated UDP session handshake, and 64-packet sliding-window replay protection.
 *
 * Uses only standard JDK / Android javax.crypto APIs with zero third-party dependencies.
 */
public final class PacketCrypto {
    private static final byte[] INFO_UPLINK = "NOMI_AES256GCM_UPLINK_V1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] INFO_DOWNLINK = "NOMI_AES256GCM_DOWNLINK_V1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] HS_INIT_LABEL = "NOMI_HS_INIT".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] HS_RESP_LABEL = "NOMI_HS_RESP".getBytes(StandardCharsets.US_ASCII);

    private static final SecureRandom RNG = new SecureRandom();

    private PacketCrypto() {}

    public static byte[] randomBytes(int len) {
        byte[] out = new byte[len];
        RNG.nextBytes(out);
        return out;
    }

    public static int randomSessionId() {
        byte[] b = randomBytes(4);
        int id = ((b[0] & 0xFF) << 24)
                | ((b[1] & 0xFF) << 16)
                | ((b[2] & 0xFF) << 8)
                | (b[3] & 0xFF);
        return id == 0 ? 1 : id;
    }

    public static byte[] hmacSha256(byte[] key, byte[]... parts) throws GeneralSecurityException {
        Mac mac = Mac.getInstance("HmacSHA256");
        mac.init(new SecretKeySpec(key, "HmacSHA256"));
        for (byte[] p : parts) {
            if (p != null && p.length > 0) {
                mac.update(p);
            }
        }
        return mac.doFinal();
    }

    /**
     * RFC 5869 HKDF-SHA256.
     */
    public static byte[] hkdfSha256(byte[] salt, byte[] ikm, byte[] info, int outLen)
            throws GeneralSecurityException {
        byte[] actualSalt = (salt != null && salt.length > 0) ? salt : new byte[32];
        byte[] prk = hmacSha256(actualSalt, ikm);
        byte[] okm = new byte[outLen];
        byte[] t = new byte[0];
        int offset = 0;
        byte counter = 1;
        while (offset < outLen) {
            Mac mac = Mac.getInstance("HmacSHA256");
            mac.init(new SecretKeySpec(prk, "HmacSHA256"));
            mac.update(t);
            if (info != null && info.length > 0) {
                mac.update(info);
            }
            mac.update(counter);
            t = mac.doFinal();
            int copy = Math.min(t.length, outLen - offset);
            System.arraycopy(t, 0, okm, offset, copy);
            offset += copy;
            counter++;
        }
        return okm;
    }

    public static final class SessionKeys {
        public final int sessionId;
        public final byte[] uplinkKey;
        public final byte[] downlinkKey;

        public SessionKeys(int sessionId, byte[] uplinkKey, byte[] downlinkKey) {
            this.sessionId = sessionId;
            this.uplinkKey = uplinkKey;
            this.downlinkKey = downlinkKey;
        }
    }

    public static SessionKeys deriveSessionKeys(
            byte[] pairedKey, int sessionId, byte[] watchNonce, byte[] pcNonce)
            throws GeneralSecurityException {
        if (pairedKey == null || pairedKey.length != Protocol.KEY_LEN) {
            throw new IllegalArgumentException("pairedKey must be 32 bytes");
        }
        if (watchNonce == null || watchNonce.length != Protocol.NONCE_CHALLENGE_LEN
                || pcNonce == null || pcNonce.length != Protocol.NONCE_CHALLENGE_LEN) {
            throw new IllegalArgumentException("nonces must be 16 bytes");
        }

        byte[] salt = new byte[Protocol.NONCE_CHALLENGE_LEN * 2];
        System.arraycopy(watchNonce, 0, salt, 0, Protocol.NONCE_CHALLENGE_LEN);
        System.arraycopy(pcNonce, 0, salt, Protocol.NONCE_CHALLENGE_LEN, Protocol.NONCE_CHALLENGE_LEN);

        byte[] sidBytes = new byte[4];
        writeBe32(sidBytes, 0, sessionId);

        byte[] upInfo = new byte[INFO_UPLINK.length + 4];
        System.arraycopy(INFO_UPLINK, 0, upInfo, 0, INFO_UPLINK.length);
        System.arraycopy(sidBytes, 0, upInfo, INFO_UPLINK.length, 4);

        byte[] downInfo = new byte[INFO_DOWNLINK.length + 4];
        System.arraycopy(INFO_DOWNLINK, 0, downInfo, 0, INFO_DOWNLINK.length);
        System.arraycopy(sidBytes, 0, downInfo, INFO_DOWNLINK.length, 4);

        byte[] upKey = hkdfSha256(salt, pairedKey, upInfo, Protocol.KEY_LEN);
        byte[] downKey = hkdfSha256(salt, pairedKey, downInfo, Protocol.KEY_LEN);
        return new SessionKeys(sessionId, upKey, downKey);
    }

    /**
     * Builds a 54-byte authenticated TYPE_HANDSHAKE_INIT packet from watch -> PC.
     */
    public static byte[] buildHandshakeInit(byte[] pairedKey, int sessionId, byte[] watchNonce)
            throws GeneralSecurityException {
        if (pairedKey == null || pairedKey.length != Protocol.KEY_LEN) {
            throw new IllegalArgumentException("pairedKey must be 32 bytes");
        }
        if (watchNonce == null || watchNonce.length != Protocol.NONCE_CHALLENGE_LEN) {
            throw new IllegalArgumentException("watchNonce must be 16 bytes");
        }
        byte[] pkt = new byte[Protocol.HANDSHAKE_PACKET_LEN];
        pkt[0] = Protocol.CRYPTO_VERSION_V1;
        pkt[1] = Protocol.TYPE_HANDSHAKE_INIT;
        writeBe32(pkt, 2, sessionId);
        System.arraycopy(watchNonce, 0, pkt, 6, Protocol.NONCE_CHALLENGE_LEN);

        byte[] headerPart = Arrays.copyOfRange(pkt, 0, 22);
        byte[] mac = hmacSha256(pairedKey, HS_INIT_LABEL, headerPart);
        System.arraycopy(mac, 0, pkt, 22, Protocol.HMAC_LEN);
        return pkt;
    }

    /**
     * Verifies a 54-byte TYPE_HANDSHAKE_RESP packet from PC -> watch and derives session keys.
     * Returns null if authentication fails.
     */
    public static SessionKeys verifyHandshakeResp(
            byte[] pairedKey,
            int expectedSessionId,
            byte[] watchNonce,
            byte[] respPacket,
            int respLen) throws GeneralSecurityException {
        if (pairedKey == null || pairedKey.length != Protocol.KEY_LEN) return null;
        if (respPacket == null || respLen != Protocol.HANDSHAKE_PACKET_LEN) return null;
        if (respPacket[0] != Protocol.CRYPTO_VERSION_V1 || respPacket[1] != Protocol.TYPE_HANDSHAKE_RESP) {
            return null;
        }
        int sid = readBe32(respPacket, 2);
        if (sid == 0 || sid != expectedSessionId) return null;

        byte[] pcNonce = Arrays.copyOfRange(respPacket, 6, 22);
        byte[] prefix = Arrays.copyOfRange(respPacket, 0, 6);
        byte[] expectedMac = hmacSha256(pairedKey, HS_RESP_LABEL, prefix, watchNonce, pcNonce);
        byte[] gotMac = Arrays.copyOfRange(respPacket, 22, 54);
        if (!MessageDigest.isEqual(expectedMac, gotMac)) {
            return null;
        }
        return deriveSessionKeys(pairedKey, sid, watchNonce, pcNonce);
    }

    /**
     * Verifies a 54-byte TYPE_HANDSHAKE_INIT packet (used in tests / responder side)
     * and returns the 54-byte TYPE_HANDSHAKE_RESP + derived SessionKeys, or null on failure.
     */
    public static final class HandshakeAcceptResult {
        public final byte[] respPacket;
        public final SessionKeys keys;

        public HandshakeAcceptResult(byte[] respPacket, SessionKeys keys) {
            this.respPacket = respPacket;
            this.keys = keys;
        }
    }

    public static HandshakeAcceptResult acceptHandshakeInit(
            byte[] pairedKey, byte[] initPacket, int initLen, byte[] pcNonce)
            throws GeneralSecurityException {
        if (pairedKey == null || pairedKey.length != Protocol.KEY_LEN) return null;
        if (initPacket == null || initLen != Protocol.HANDSHAKE_PACKET_LEN) return null;
        if (initPacket[0] != Protocol.CRYPTO_VERSION_V1 || initPacket[1] != Protocol.TYPE_HANDSHAKE_INIT) {
            return null;
        }
        int sid = readBe32(initPacket, 2);
        if (sid == 0) return null;

        byte[] headerPart = Arrays.copyOfRange(initPacket, 0, 22);
        byte[] expectedMac = hmacSha256(pairedKey, HS_INIT_LABEL, headerPart);
        byte[] gotMac = Arrays.copyOfRange(initPacket, 22, 54);
        if (!MessageDigest.isEqual(expectedMac, gotMac)) {
            return null;
        }

        byte[] watchNonce = Arrays.copyOfRange(initPacket, 6, 22);
        byte[] resp = new byte[Protocol.HANDSHAKE_PACKET_LEN];
        resp[0] = Protocol.CRYPTO_VERSION_V1;
        resp[1] = Protocol.TYPE_HANDSHAKE_RESP;
        writeBe32(resp, 2, sid);
        System.arraycopy(pcNonce, 0, resp, 6, Protocol.NONCE_CHALLENGE_LEN);

        byte[] respPrefix = Arrays.copyOfRange(resp, 0, 6);
        byte[] respMac = hmacSha256(pairedKey, HS_RESP_LABEL, respPrefix, watchNonce, pcNonce);
        System.arraycopy(respMac, 0, resp, 22, Protocol.HMAC_LEN);

        SessionKeys keys = deriveSessionKeys(pairedKey, sid, watchNonce, pcNonce);
        return new HandshakeAcceptResult(resp, keys);
    }

    /**
     * 64-packet sliding-window replay detector.
     * Call {@link #isAcceptable(long)} before GCM verification and {@link #accept(long)}
     * ONLY after GCM authentication succeeds.
     */
    public static final class ReplayWindow {
        private long maxCounter = 0L;
        private long windowBits = 0L;

        public void reset() {
            maxCounter = 0L;
            windowBits = 0L;
        }

        public boolean isAcceptable(long counter) {
            if (counter <= 0L || counter >= Protocol.MAX_PACKET_COUNTER) {
                return false;
            }
            if (counter > maxCounter) {
                return true;
            }
            long delta = maxCounter - counter;
            if (delta >= 64L) {
                return false;
            }
            return (windowBits & (1L << delta)) == 0L;
        }

        public void accept(long counter) {
            if (counter <= 0L || counter >= Protocol.MAX_PACKET_COUNTER) {
                return;
            }
            if (counter > maxCounter) {
                long shift = counter - maxCounter;
                if (shift >= 64L) {
                    windowBits = 1L;
                } else {
                    windowBits = (windowBits << shift) | 1L;
                }
                maxCounter = counter;
            } else {
                long delta = maxCounter - counter;
                if (delta < 64L) {
                    windowBits |= (1L << delta);
                }
            }
        }
    }

    /**
     * Reusable single-direction AES-256-GCM packet cipher.
     * Pre-allocates Cipher, SecretKeySpec, and 12-byte nonce array to avoid per-frame
     * heap allocations on the Android watch audio loop. Not thread-safe across threads;
     * use one instance on the TX thread and one on the RX thread.
     */
    public static final class DirectionalCipher {
        private final Cipher cipher;
        private final SecretKeySpec keySpec;
        private final byte direction;
        private final int sessionId;
        private final byte[] nonce = new byte[Protocol.GCM_NONCE_LEN];
        private final ReplayWindow replayWindow = new ReplayWindow();
        private long txCounter = 0L;

        public DirectionalCipher(byte[] key, int sessionId, byte direction)
                throws GeneralSecurityException {
            if (key == null || key.length != Protocol.KEY_LEN) {
                throw new IllegalArgumentException("AES-256 key must be 32 bytes");
            }
            this.cipher = Cipher.getInstance("AES/GCM/NoPadding");
            this.keySpec = new SecretKeySpec(key, "AES");
            this.direction = direction;
            this.sessionId = sessionId;
            this.nonce[0] = direction;
            writeBe32(this.nonce, 1, sessionId);
        }

        public int getSessionId() {
            return sessionId;
        }

        public boolean needsRekey() {
            return txCounter >= Protocol.MAX_PACKET_COUNTER - 1L;
        }

        /**
         * Encrypts plaintext[plainOffset..plainOffset+plainLen) into dst[0..18+plainLen+16)
         * using the next monotonic counter. Returns total packet length, or -1 if rekey is required.
         */
        public int encryptInto(
                byte type,
                byte flags,
                byte battery,
                byte srKhz,
                byte[] plain,
                int plainOffset,
                int plainLen,
                byte[] dst) throws GeneralSecurityException {
            if (txCounter >= Protocol.MAX_PACKET_COUNTER - 1L) {
                return -1;
            }
            long counter = ++txCounter;
            return encryptWithCounterInto(type, flags, battery, srKhz, counter, plain, plainOffset, plainLen, dst);
        }

        /**
         * Deterministic encrypt with explicit counter (for test vectors and internal use).
         */
        public int encryptWithCounterInto(
                byte type,
                byte flags,
                byte battery,
                byte srKhz,
                long counter,
                byte[] plain,
                int plainOffset,
                int plainLen,
                byte[] dst) throws GeneralSecurityException {
            if (counter <= 0L || counter >= Protocol.MAX_PACKET_COUNTER) {
                return -1;
            }
            int totalLen = Protocol.UDP_ENC_HEADER_LEN + plainLen + Protocol.GCM_TAG_LEN;
            if (dst.length < totalLen) {
                throw new IllegalArgumentException("dst buffer too small");
            }

            dst[0] = Protocol.CRYPTO_VERSION_V1;
            dst[1] = type;
            dst[2] = flags;
            dst[3] = battery;
            dst[4] = srKhz;
            dst[5] = 0;
            writeBe32(dst, 6, sessionId);
            writeBe64(dst, 10, counter);

            writeBe56(nonce, 5, counter);
            cipher.init(Cipher.ENCRYPT_MODE, keySpec, new GCMParameterSpec(Protocol.GCM_TAG_BITS, nonce));
            cipher.updateAAD(dst, 0, Protocol.UDP_ENC_HEADER_LEN);

            int written;
            if (plainLen > 0) {
                written = cipher.doFinal(plain, plainOffset, plainLen, dst, Protocol.UDP_ENC_HEADER_LEN);
            } else {
                written = cipher.doFinal(dst, Protocol.UDP_ENC_HEADER_LEN);
            }
            return Protocol.UDP_ENC_HEADER_LEN + written;
        }

        /**
         * Validates header, checks replay window, verifies GCM tag, decrypts payload into plainOut[0..),
         * and commits the counter to the replay window ONLY on authentication success.
         *
         * @return decrypted payload length (>= 0) on success, or -1 if packet is invalid/unauthenticated/replayed.
         */
        public int decryptInto(byte[] packet, int packetLen, byte[] plainOut) {
            if (packet == null || packetLen < Protocol.UDP_ENC_HEADER_LEN + Protocol.GCM_TAG_LEN) {
                return -1;
            }
            if (packet[0] != Protocol.CRYPTO_VERSION_V1 || packet[5] != 0) {
                return -1;
            }
            int pktSid = readBe32(packet, 6);
            if (pktSid != sessionId) {
                return -1;
            }
            long counter = readBe64(packet, 10);
            if (!replayWindow.isAcceptable(counter)) {
                return -1;
            }
            int ctAndTagLen = packetLen - Protocol.UDP_ENC_HEADER_LEN;
            int expectedPlainLen = ctAndTagLen - Protocol.GCM_TAG_LEN;
            if (plainOut.length < expectedPlainLen) {
                return -1;
            }

            try {
                writeBe56(nonce, 5, counter);
                cipher.init(Cipher.DECRYPT_MODE, keySpec, new GCMParameterSpec(Protocol.GCM_TAG_BITS, nonce));
                cipher.updateAAD(packet, 0, Protocol.UDP_ENC_HEADER_LEN);
                int plainLen = cipher.doFinal(
                        packet, Protocol.UDP_ENC_HEADER_LEN, ctAndTagLen, plainOut, 0);
                replayWindow.accept(counter);
                return plainLen;
            } catch (GeneralSecurityException e) {
                return -1;
            }
        }
    }

    public static String bytesToHex(byte[] data) {
        char[] hex = new char[data.length * 2];
        final char[] digits = "0123456789abcdef".toCharArray();
        for (int i = 0; i < data.length; i++) {
            int v = data[i] & 0xFF;
            hex[i * 2] = digits[v >>> 4];
            hex[i * 2 + 1] = digits[v & 0x0F];
        }
        return new String(hex);
    }

    public static byte[] hexToBytes(String hex) {
        if (hex == null) return null;
        String s = hex.trim();
        if ((s.length() & 1) != 0) return null;
        int len = s.length() / 2;
        byte[] out = new byte[len];
        for (int i = 0; i < len; i++) {
            int hi = Character.digit(s.charAt(i * 2), 16);
            int lo = Character.digit(s.charAt(i * 2 + 1), 16);
            if (hi < 0 || lo < 0) return null;
            out[i] = (byte) ((hi << 4) | lo);
        }
        return out;
    }

    public static void writeBe32(byte[] dst, int off, int val) {
        dst[off] = (byte) ((val >>> 24) & 0xFF);
        dst[off + 1] = (byte) ((val >>> 16) & 0xFF);
        dst[off + 2] = (byte) ((val >>> 8) & 0xFF);
        dst[off + 3] = (byte) (val & 0xFF);
    }

    public static int readBe32(byte[] src, int off) {
        return ((src[off] & 0xFF) << 24)
                | ((src[off + 1] & 0xFF) << 16)
                | ((src[off + 2] & 0xFF) << 8)
                | (src[off + 3] & 0xFF);
    }

    public static void writeBe64(byte[] dst, int off, long val) {
        dst[off] = (byte) ((val >>> 56) & 0xFF);
        dst[off + 1] = (byte) ((val >>> 48) & 0xFF);
        dst[off + 2] = (byte) ((val >>> 40) & 0xFF);
        dst[off + 3] = (byte) ((val >>> 32) & 0xFF);
        dst[off + 4] = (byte) ((val >>> 24) & 0xFF);
        dst[off + 5] = (byte) ((val >>> 16) & 0xFF);
        dst[off + 6] = (byte) ((val >>> 8) & 0xFF);
        dst[off + 7] = (byte) (val & 0xFF);
    }

    public static long readBe64(byte[] src, int off) {
        return ((src[off] & 0xFFL) << 56)
                | ((src[off + 1] & 0xFFL) << 48)
                | ((src[off + 2] & 0xFFL) << 40)
                | ((src[off + 3] & 0xFFL) << 32)
                | ((src[off + 4] & 0xFFL) << 24)
                | ((src[off + 5] & 0xFFL) << 16)
                | ((src[off + 6] & 0xFFL) << 8)
                | (src[off + 7] & 0xFFL);
    }

    public static void writeBe56(byte[] dst, int off, long val) {
        dst[off] = (byte) ((val >>> 48) & 0xFF);
        dst[off + 1] = (byte) ((val >>> 40) & 0xFF);
        dst[off + 2] = (byte) ((val >>> 32) & 0xFF);
        dst[off + 3] = (byte) ((val >>> 24) & 0xFF);
        dst[off + 4] = (byte) ((val >>> 16) & 0xFF);
        dst[off + 5] = (byte) ((val >>> 8) & 0xFF);
        dst[off + 6] = (byte) (val & 0xFF);
    }
}
