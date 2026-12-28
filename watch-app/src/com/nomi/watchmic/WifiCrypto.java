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
 * Standard javax.crypto implementation of Micwatch Wi-Fi UDP authentication and AEAD framing:
 * - Discovery probe HMAC-SHA256 authentication with 128-bit random nonce
 * - 3-message PSK handshake with HKDF-SHA256 directional key derivation
 * - Per-packet AES-128-GCM with 16-byte header as AAD and 96-bit (session_id || counter) nonce
 * - 64-packet sliding replay window
 */
public final class WifiCrypto {
    private static final String DISC_DOMAIN = "NOMI_DISC_V1|";
    private static final byte[] HS1_DOMAIN = "NOMI_HS1_V1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] HS2_DOMAIN = "NOMI_HS2_V1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] HS3_DOMAIN = "NOMI_HS3_V1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] HKDF_INFO_PREFIX = "NOMI_WIFI_AEAD_V1".getBytes(StandardCharsets.US_ASCII);
    private static final char[] HEX_CHARS = "0123456789abcdef".toCharArray();

    private static final SecureRandom RNG = new SecureRandom();

    private WifiCrypto() {}

    public static byte[] randomBytes(int len) {
        byte[] out = new byte[len];
        RNG.nextBytes(out);
        return out;
    }

    public static int randomSessionId() {
        int id = 0;
        while (id == 0) {
            id = RNG.nextInt();
        }
        return id;
    }

    public static boolean constantTimeEquals(byte[] a, byte[] b) {
        if (a == null || b == null) return false;
        return MessageDigest.isEqual(a, b);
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

    public static byte[] hkdfSha256(byte[] salt, byte[] ikm, byte[] info, int outLen) throws GeneralSecurityException {
        byte[] prk = hmacSha256(salt, ikm);
        byte[] out = new byte[outLen];
        byte[] prev = new byte[0];
        int offset = 0;
        int counter = 1;
        while (offset < outLen) {
            byte[] ctr = new byte[]{(byte) counter};
            prev = hmacSha256(prk, prev, info, ctr);
            int take = Math.min(prev.length, outLen - offset);
            System.arraycopy(prev, 0, out, offset, take);
            offset += take;
            counter++;
        }
        Arrays.fill(prk, (byte) 0);
        return out;
    }

    public static final class SessionKeys {
        public final byte[] watchToPcKey; // 16 bytes AES-128
        public final byte[] pcToWatchKey; // 16 bytes AES-128
        public final byte[] hsAuthKey;    // 32 bytes HMAC-SHA256

        public SessionKeys(byte[] watchToPcKey, byte[] pcToWatchKey, byte[] hsAuthKey) {
            this.watchToPcKey = watchToPcKey;
            this.pcToWatchKey = pcToWatchKey;
            this.hsAuthKey = hsAuthKey;
        }
    }

    public static SessionKeys deriveSessionKeys(byte[] psk, int sessionId, byte[] watchNonce, byte[] pcNonce)
            throws GeneralSecurityException {
        if (psk == null || psk.length != Protocol.WIFI_PSK_LEN
                || watchNonce == null || watchNonce.length != Protocol.WIFI_NONCE_LEN
                || pcNonce == null || pcNonce.length != Protocol.WIFI_NONCE_LEN) {
            throw new IllegalArgumentException("Invalid HKDF input sizes");
        }
        byte[] salt = new byte[Protocol.WIFI_NONCE_LEN * 2];
        System.arraycopy(watchNonce, 0, salt, 0, Protocol.WIFI_NONCE_LEN);
        System.arraycopy(pcNonce, 0, salt, Protocol.WIFI_NONCE_LEN, Protocol.WIFI_NONCE_LEN);

        byte[] info = new byte[HKDF_INFO_PREFIX.length + 4];
        System.arraycopy(HKDF_INFO_PREFIX, 0, info, 0, HKDF_INFO_PREFIX.length);
        putIntBE(info, HKDF_INFO_PREFIX.length, sessionId);

        byte[] okm = hkdfSha256(salt, psk, info, 64);
        byte[] w2p = Arrays.copyOfRange(okm, 0, 16);
        byte[] p2w = Arrays.copyOfRange(okm, 16, 32);
        byte[] hsAuth = Arrays.copyOfRange(okm, 32, 64);
        Arrays.fill(okm, (byte) 0);
        return new SessionKeys(w2p, p2w, hsAuth);
    }

    // ==================== AUTHENTICATED DISCOVERY ====================

    public static byte[] buildAuthenticatedDiscovery(byte[] psk, String bodyWithoutNonce)
            throws GeneralSecurityException {
        byte[] nonce = randomBytes(Protocol.WIFI_NONCE_LEN);
        String msg = bodyWithoutNonce + ":" + toHex(nonce);
        byte[] tag = hmacSha256(psk, (DISC_DOMAIN + msg).getBytes(StandardCharsets.UTF_8));
        String full = msg + ":" + toHex(tag);
        return full.getBytes(StandardCharsets.UTF_8);
    }

    public static boolean verifyAuthenticatedDiscovery(byte[] psk, String message, String expectedPrefix) {
        if (psk == null || psk.length != Protocol.WIFI_PSK_LEN || message == null || !message.startsWith(expectedPrefix)) {
            return false;
        }
        int lastColon = message.lastIndexOf(':');
        if (lastColon <= expectedPrefix.length()) return false;
        String tagHex = message.substring(lastColon + 1);
        if (tagHex.length() != Protocol.WIFI_MAC_LEN * 2) return false;

        String msgWithoutTag = message.substring(0, lastColon);
        int nonceColon = msgWithoutTag.lastIndexOf(':');
        if (nonceColon < expectedPrefix.length() - 1) return false;
        String nonceHex = msgWithoutTag.substring(nonceColon + 1);
        if (nonceHex.length() != Protocol.WIFI_NONCE_LEN * 2 || fromHex(nonceHex) == null) return false;

        byte[] providedTag = fromHex(tagHex);
        if (providedTag == null) return false;
        try {
            byte[] expectedTag = hmacSha256(psk, (DISC_DOMAIN + msgWithoutTag).getBytes(StandardCharsets.UTF_8));
            return constantTimeEquals(expectedTag, providedTag);
        } catch (GeneralSecurityException e) {
            return false;
        }
    }

    // ==================== 3-MESSAGE HANDSHAKE ====================

    public static byte[] buildHsInit(byte[] psk, int sessionId, byte[] watchNonce) throws GeneralSecurityException {
        byte[] pkt = new byte[Protocol.WIFI_HS_INIT_LEN];
        pkt[0] = Protocol.TYPE_HS_INIT;
        pkt[1] = Protocol.WIFI_PROTO_VERSION;
        putIntBE(pkt, 2, sessionId);
        System.arraycopy(watchNonce, 0, pkt, 6, Protocol.WIFI_NONCE_LEN);
        byte[] verAndSid = Arrays.copyOfRange(pkt, 1, 6);
        byte[] mac1 = hmacSha256(psk, HS1_DOMAIN, verAndSid, watchNonce);
        System.arraycopy(mac1, 0, pkt, 22, Protocol.WIFI_MAC_LEN);
        return pkt;
    }

    public static SessionKeys verifyHsRespAndDerive(
            byte[] psk,
            int expectedSessionId,
            byte[] expectedWatchNonce,
            byte[] pkt,
            int len,
            byte[] outPcNonce) {
        if (psk == null || psk.length != Protocol.WIFI_PSK_LEN
                || pkt == null || len != Protocol.WIFI_HS_RESP_LEN
                || pkt[0] != Protocol.TYPE_HS_RESP
                || pkt[1] != Protocol.WIFI_PROTO_VERSION) {
            return null;
        }
        int sid = getIntBE(pkt, 2);
        if (sid == 0 || sid != expectedSessionId) return null;

        byte[] echoedWatchNonce = Arrays.copyOfRange(pkt, 6, 6 + Protocol.WIFI_NONCE_LEN);
        if (!constantTimeEquals(echoedWatchNonce, expectedWatchNonce)) return null;

        byte[] pcNonce = Arrays.copyOfRange(pkt, 22, 22 + Protocol.WIFI_NONCE_LEN);
        byte[] providedMac = Arrays.copyOfRange(pkt, 38, 38 + Protocol.WIFI_MAC_LEN);
        try {
            SessionKeys keys = deriveSessionKeys(psk, sid, expectedWatchNonce, pcNonce);
            byte[] verAndSid = Arrays.copyOfRange(pkt, 1, 6);
            byte[] expectedMac = hmacSha256(keys.hsAuthKey, HS2_DOMAIN, verAndSid, expectedWatchNonce, pcNonce);
            if (!constantTimeEquals(expectedMac, providedMac)) {
                return null;
            }
            if (outPcNonce != null && outPcNonce.length >= Protocol.WIFI_NONCE_LEN) {
                System.arraycopy(pcNonce, 0, outPcNonce, 0, Protocol.WIFI_NONCE_LEN);
            }
            return keys;
        } catch (GeneralSecurityException e) {
            return null;
        }
    }

    public static byte[] buildHsFin(byte[] hsAuthKey, int sessionId, byte[] watchNonce, byte[] pcNonce)
            throws GeneralSecurityException {
        byte[] pkt = new byte[Protocol.WIFI_HS_FIN_LEN];
        pkt[0] = Protocol.TYPE_HS_FIN;
        pkt[1] = Protocol.WIFI_PROTO_VERSION;
        putIntBE(pkt, 2, sessionId);
        byte[] verAndSid = Arrays.copyOfRange(pkt, 1, 6);
        byte[] mac3 = hmacSha256(hsAuthKey, HS3_DOMAIN, verAndSid, watchNonce, pcNonce);
        System.arraycopy(mac3, 0, pkt, 6, Protocol.WIFI_MAC_LEN);
        return pkt;
    }

    // ==================== AEAD PACKET SEAL / OPEN ====================

    public static int sealPacket(
            Cipher cipher,
            byte[] key,
            int sessionId,
            long counter,
            byte type,
            byte flags,
            byte battery,
            byte srKhz,
            byte[] plaintext,
            int ptOffset,
            int ptLen,
            byte[] outBuf) throws GeneralSecurityException {
        outBuf[0] = type;
        outBuf[1] = flags;
        outBuf[2] = battery;
        outBuf[3] = srKhz;
        putIntBE(outBuf, 4, sessionId);
        putLongBE(outBuf, 8, counter);

        byte[] nonce = new byte[Protocol.WIFI_AEAD_NONCE_LEN];
        putIntBE(nonce, 0, sessionId);
        putLongBE(nonce, 4, counter);

        cipher.init(
                Cipher.ENCRYPT_MODE,
                new SecretKeySpec(key, "AES"),
                new GCMParameterSpec(Protocol.WIFI_AEAD_TAG_LEN * 8, nonce));
        cipher.updateAAD(outBuf, 0, Protocol.WIFI_AEAD_HEADER_LEN);
        int written;
        if (ptLen > 0) {
            written = cipher.doFinal(plaintext, ptOffset, ptLen, outBuf, Protocol.WIFI_AEAD_HEADER_LEN);
        } else {
            written = cipher.doFinal(new byte[0], 0, 0, outBuf, Protocol.WIFI_AEAD_HEADER_LEN);
        }
        return Protocol.WIFI_AEAD_HEADER_LEN + written;
    }

    /**
     * Decrypts and authenticates an AEAD packet in-place/into outPlaintext.
     * Returns plaintext length (>= 0) on success, or -1 on authentication failure.
     */
    public static int openPacket(
            Cipher cipher,
            byte[] key,
            byte[] pkt,
            int pktLen,
            byte[] outPlaintext) {
        if (key == null || key.length != Protocol.WIFI_AEAD_KEY_LEN
                || pkt == null || pktLen < Protocol.WIFI_AEAD_MIN_PACKET_LEN) {
            return -1;
        }
        int sessionId = getIntBE(pkt, 4);
        long counter = getLongBE(pkt, 8);
        if (sessionId == 0 || counter == 0L) return -1;

        byte[] nonce = new byte[Protocol.WIFI_AEAD_NONCE_LEN];
        putIntBE(nonce, 0, sessionId);
        putLongBE(nonce, 4, counter);

        try {
            cipher.init(
                    Cipher.DECRYPT_MODE,
                    new SecretKeySpec(key, "AES"),
                    new GCMParameterSpec(Protocol.WIFI_AEAD_TAG_LEN * 8, nonce));
            cipher.updateAAD(pkt, 0, Protocol.WIFI_AEAD_HEADER_LEN);
            return cipher.doFinal(
                    pkt,
                    Protocol.WIFI_AEAD_HEADER_LEN,
                    pktLen - Protocol.WIFI_AEAD_HEADER_LEN,
                    outPlaintext,
                    0);
        } catch (GeneralSecurityException e) {
            return -1;
        }
    }

    // ==================== 64-PACKET SLIDING REPLAY WINDOW ====================

    public static final class ReplayWindow {
        private long maxCounter = 0L;
        private long bitmap = 0L;

        public void reset() {
            maxCounter = 0L;
            bitmap = 0L;
        }

        /** Checks whether counter is acceptable without mutating state. */
        public boolean check(long counter) {
            if (counter == 0L) return false;
            if (maxCounter == 0L) return true;
            if (Long.compareUnsigned(counter, maxCounter) > 0) return true;
            long diff = maxCounter - counter;
            if (Long.compareUnsigned(diff, 64L) >= 0) return false;
            return (bitmap & (1L << (int) diff)) == 0L;
        }

        /** Commits counter into window ONLY after AEAD authentication succeeds. */
        public void accept(long counter) {
            if (maxCounter == 0L) {
                maxCounter = counter;
                bitmap = 1L;
                return;
            }
            if (Long.compareUnsigned(counter, maxCounter) > 0) {
                long shift = counter - maxCounter;
                if (Long.compareUnsigned(shift, 64L) >= 0) {
                    bitmap = 1L;
                } else {
                    bitmap = (bitmap << (int) shift) | 1L;
                }
                maxCounter = counter;
            } else {
                long diff = maxCounter - counter;
                if (Long.compareUnsigned(diff, 64L) < 0) {
                    bitmap |= (1L << (int) diff);
                }
            }
        }
    }

    // ==================== BYTE / HEX HELPERS ====================

    public static int getIntBE(byte[] b, int off) {
        return ((b[off] & 0xFF) << 24)
                | ((b[off + 1] & 0xFF) << 16)
                | ((b[off + 2] & 0xFF) << 8)
                | (b[off + 3] & 0xFF);
    }

    public static void putIntBE(byte[] b, int off, int v) {
        b[off] = (byte) ((v >>> 24) & 0xFF);
        b[off + 1] = (byte) ((v >>> 16) & 0xFF);
        b[off + 2] = (byte) ((v >>> 8) & 0xFF);
        b[off + 3] = (byte) (v & 0xFF);
    }

    public static long getLongBE(byte[] b, int off) {
        return (((long) b[off] & 0xFFL) << 56)
                | (((long) b[off + 1] & 0xFFL) << 48)
                | (((long) b[off + 2] & 0xFFL) << 40)
                | (((long) b[off + 3] & 0xFFL) << 32)
                | (((long) b[off + 4] & 0xFFL) << 24)
                | (((long) b[off + 5] & 0xFFL) << 16)
                | (((long) b[off + 6] & 0xFFL) << 8)
                | ((long) b[off + 7] & 0xFFL);
    }

    public static void putLongBE(byte[] b, int off, long v) {
        b[off] = (byte) ((v >>> 56) & 0xFFL);
        b[off + 1] = (byte) ((v >>> 48) & 0xFFL);
        b[off + 2] = (byte) ((v >>> 40) & 0xFFL);
        b[off + 3] = (byte) ((v >>> 32) & 0xFFL);
        b[off + 4] = (byte) ((v >>> 24) & 0xFFL);
        b[off + 5] = (byte) ((v >>> 16) & 0xFFL);
        b[off + 6] = (byte) ((v >>> 8) & 0xFFL);
        b[off + 7] = (byte) (v & 0xFFL);
    }

    public static String toHex(byte[] data) {
        char[] out = new char[data.length * 2];
        for (int i = 0; i < data.length; i++) {
            int v = data[i] & 0xFF;
            out[i * 2] = HEX_CHARS[v >>> 4];
            out[i * 2 + 1] = HEX_CHARS[v & 0x0F];
        }
        return new String(out);
    }

    public static byte[] fromHex(String hex) {
        if (hex == null || (hex.length() & 1) != 0) return null;
        int n = hex.length() / 2;
        byte[] out = new byte[n];
        for (int i = 0; i < n; i++) {
            int hi = Character.digit(hex.charAt(i * 2), 16);
            int lo = Character.digit(hex.charAt(i * 2 + 1), 16);
            if (hi < 0 || lo < 0) return null;
            out[i] = (byte) ((hi << 4) | lo);
        }
        return out;
    }
}
