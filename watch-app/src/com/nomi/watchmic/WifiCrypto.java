package com.nomi.watchmic;

import java.security.GeneralSecurityException;
import java.security.SecureRandom;
import java.util.Arrays;

import javax.crypto.Cipher;
import javax.crypto.spec.GCMParameterSpec;
import javax.crypto.spec.SecretKeySpec;

/**
 * Paired AES-256-GCM AEAD authentication and 64-packet sliding replay window for Wi-Fi UDP traffic.
 * Uses built-in Android API 26+ javax.crypto.Cipher ("AES/GCM/NoPadding") with zero third-party deps.
 *
 * Wire format (v1):
 *   [0..1]   Magic ('N', 'M')
 *   [2]      Version (Protocol.WIFI_AUTH_VERSION = 0x01)
 *   [3]      Direction/Channel domain (Protocol.WIFI_DIR_*)
 *   [4..11]  Key ID (8 bytes)
 *   [12..19] Strictly increasing 64-bit unsigned big-endian counter (>= 1)
 *   [20..20+N-1]   Ciphertext (N bytes)
 *   [20+N..36+N-1] AES-256-GCM authentication tag (16 bytes)
 */
public final class WifiCrypto {

    private static final String CIPHER_ALGO = "AES/GCM/NoPadding";
    private static final int GCM_TAG_BITS = Protocol.WIFI_AUTH_TAG_BYTES * 8;
    private static final char[] HEX = "0123456789ABCDEF".toCharArray();

    private WifiCrypto() {}

    public static final class KeyMaterial {
        private final byte[] keyId;
        private final byte[] key;
        private final SecretKeySpec keySpec;
        private final String keyIdHex;

        public KeyMaterial(byte[] keyId, byte[] key) {
            if (keyId == null || keyId.length != Protocol.WIFI_KEY_ID_BYTES) {
                throw new IllegalArgumentException("keyId must be 8 bytes");
            }
            if (key == null || key.length != Protocol.WIFI_KEY_BYTES) {
                throw new IllegalArgumentException("key must be 32 bytes");
            }
            this.keyId = Arrays.copyOf(keyId, keyId.length);
            this.key = Arrays.copyOf(key, key.length);
            this.keySpec = new SecretKeySpec(this.key, "AES");
            this.keyIdHex = toHex(this.keyId);
        }

        public byte[] getKeyIdCopy() {
            return Arrays.copyOf(keyId, keyId.length);
        }

        public byte[] getKeyCopy() {
            return Arrays.copyOf(key, key.length);
        }

        public String getKeyIdHex() {
            return keyIdHex;
        }

        public String getKeyHex() {
            return toHex(key);
        }

        SecretKeySpec getSecretKeySpec() {
            return keySpec;
        }

        boolean matchesKeyId(byte[] buf, int offset) {
            int diff = 0;
            for (int i = 0; i < Protocol.WIFI_KEY_ID_BYTES; i++) {
                diff |= (buf[offset + i] ^ keyId[i]) & 0xFF;
            }
            return diff == 0;
        }

        void copyKeyIdTo(byte[] dst, int offset) {
            System.arraycopy(keyId, 0, dst, offset, Protocol.WIFI_KEY_ID_BYTES);
        }

        public static KeyMaterial generateRandom() {
            SecureRandom rng = new SecureRandom();
            byte[] id = new byte[Protocol.WIFI_KEY_ID_BYTES];
            byte[] k = new byte[Protocol.WIFI_KEY_BYTES];
            rng.nextBytes(id);
            rng.nextBytes(k);
            return new KeyMaterial(id, k);
        }

        public static KeyMaterial fromHex(String keyIdHex, String keyHex) {
            byte[] id = fromHexBytes(keyIdHex);
            byte[] k = fromHexBytes(keyHex);
            if (id == null || k == null
                    || id.length != Protocol.WIFI_KEY_ID_BYTES
                    || k.length != Protocol.WIFI_KEY_BYTES) {
                return null;
            }
            return new KeyMaterial(id, k);
        }
    }

    /**
     * 64-packet sliding replay window for strictly monotonic 64-bit unsigned counters (>= 1).
     * Mirrors C++ nomi::ReplayWindow exactly.
     */
    public static final class ReplayWindow {
        public static final long WINDOW_SIZE = 64L;
        private long maxCounter = 0L;
        private long bitmap = 0L;

        public synchronized void reset() {
            maxCounter = 0L;
            bitmap = 0L;
        }

        public synchronized boolean check(long counter) {
            if (counter == 0L) return false;
            if (maxCounter == 0L) return true;
            if (Long.compareUnsigned(counter, maxCounter) > 0) return true;
            long diff = maxCounter - counter;
            if (Long.compareUnsigned(diff, WINDOW_SIZE) >= 0) return false;
            return (bitmap & (1L << (int) diff)) == 0L;
        }

        public synchronized boolean accept(long counter) {
            if (!check(counter)) return false;
            if (maxCounter == 0L) {
                maxCounter = counter;
                bitmap = 1L;
                return true;
            }
            if (Long.compareUnsigned(counter, maxCounter) > 0) {
                long shift = counter - maxCounter;
                if (Long.compareUnsigned(shift, WINDOW_SIZE) >= 0) {
                    bitmap = 1L;
                } else {
                    bitmap = (bitmap << (int) shift) | 1L;
                }
                maxCounter = counter;
                return true;
            }
            long diff = maxCounter - counter;
            bitmap |= (1L << (int) diff);
            return true;
        }

        public synchronized long getMaxCounter() {
            return maxCounter;
        }
    }

    public static long seedInitialCounter() {
        long nowMs = System.currentTimeMillis();
        if (nowMs <= 0L) return 1L;
        long base = (nowMs & 0x0000FFFFFFFFFFFFL) << 16;
        return (base != 0L) ? base : 1L;
    }

    public static Cipher newCipher() {
        try {
            return Cipher.getInstance(CIPHER_ALGO);
        } catch (GeneralSecurityException e) {
            throw new IllegalStateException("AES/GCM/NoPadding unavailable", e);
        }
    }

    static void writeBe64(byte[] dst, int offset, long v) {
        for (int i = 7; i >= 0; i--) {
            dst[offset + i] = (byte) (v & 0xFFL);
            v >>>= 8;
        }
    }

    static long readBe64(byte[] src, int offset) {
        long v = 0L;
        for (int i = 0; i < 8; i++) {
            v = (v << 8) | (src[offset + i] & 0xFFL);
        }
        return v;
    }

    static void buildNonce(byte version, byte direction, long counter, byte[] nonceOut) {
        nonceOut[0] = version;
        nonceOut[1] = direction;
        nonceOut[2] = 0;
        nonceOut[3] = 0;
        writeBe64(nonceOut, 4, counter);
    }

    /**
     * Seals plaintext into outBuf using the reusable Cipher and 12-byte nonce scratch buffer.
     * Returns total sealed byte length, or -1 on error.
     */
    public static int seal(
            KeyMaterial keyMat,
            byte direction,
            long counter,
            byte[] plaintext,
            int plaintextOffset,
            int plaintextLen,
            byte[] outBuf,
            Cipher reusableCipher,
            byte[] nonceScratch) {
        if (keyMat == null || counter == 0L || outBuf == null || plaintextLen < 0) return -1;
        if (plaintextLen > 0 && plaintext == null) return -1;
        int totalLen = Protocol.WIFI_AUTH_HEADER_BYTES + plaintextLen + Protocol.WIFI_AUTH_TAG_BYTES;
        if (totalLen > outBuf.length || totalLen > Protocol.WIFI_MAX_UDP_PACKET_BYTES) return -1;

        outBuf[0] = Protocol.MAGIC_0;
        outBuf[1] = Protocol.MAGIC_1;
        outBuf[2] = Protocol.WIFI_AUTH_VERSION;
        outBuf[3] = direction;
        keyMat.copyKeyIdTo(outBuf, 4);
        writeBe64(outBuf, 12, counter);

        byte[] nonce = (nonceScratch != null && nonceScratch.length >= Protocol.WIFI_AUTH_NONCE_BYTES)
                ? nonceScratch
                : new byte[Protocol.WIFI_AUTH_NONCE_BYTES];
        buildNonce(Protocol.WIFI_AUTH_VERSION, direction, counter, nonce);

        try {
            Cipher cipher = (reusableCipher != null) ? reusableCipher : Cipher.getInstance(CIPHER_ALGO);
            GCMParameterSpec spec = new GCMParameterSpec(GCM_TAG_BITS, nonce, 0, Protocol.WIFI_AUTH_NONCE_BYTES);
            cipher.init(Cipher.ENCRYPT_MODE, keyMat.getSecretKeySpec(), spec);
            cipher.updateAAD(outBuf, 0, Protocol.WIFI_AUTH_HEADER_BYTES);
            int written;
            if (plaintextLen > 0) {
                written = cipher.doFinal(plaintext, plaintextOffset, plaintextLen, outBuf, Protocol.WIFI_AUTH_HEADER_BYTES);
            } else {
                written = cipher.doFinal(new byte[0], 0, 0, outBuf, Protocol.WIFI_AUTH_HEADER_BYTES);
            }
            if (written != plaintextLen + Protocol.WIFI_AUTH_TAG_BYTES) {
                return -1;
            }
            return Protocol.WIFI_AUTH_HEADER_BYTES + written;
        } catch (GeneralSecurityException e) {
            return -1;
        }
    }

    /**
     * Verifies and decrypts a Wi-Fi UDP packet into plaintextOut.
     * Enforces magic, version, expectedDirection, keyId, replayWindow, and AEAD tag.
     * Mutates replayWindow ONLY after AES-256-GCM tag verification succeeds.
     * Returns decrypted plaintext length (>= 0), or -1 on rejection.
     */
    public static int open(
            KeyMaterial keyMat,
            byte expectedDirection,
            ReplayWindow replayWindow,
            byte[] packet,
            int packetOffset,
            int packetLen,
            byte[] plaintextOut,
            Cipher reusableCipher,
            byte[] nonceScratch) {
        if (keyMat == null || replayWindow == null || packet == null || plaintextOut == null) return -1;
        if (packetLen < Protocol.WIFI_AUTH_OVERHEAD_BYTES) return -1;
        if (packet[packetOffset] != Protocol.MAGIC_0 || packet[packetOffset + 1] != Protocol.MAGIC_1) return -1;
        if (packet[packetOffset + 2] != Protocol.WIFI_AUTH_VERSION) return -1;
        if (packet[packetOffset + 3] != expectedDirection) return -1;
        if (!keyMat.matchesKeyId(packet, packetOffset + 4)) return -1;

        long counter = readBe64(packet, packetOffset + 12);
        if (!replayWindow.check(counter)) return -1;

        int ctAndTagLen = packetLen - Protocol.WIFI_AUTH_HEADER_BYTES;
        int expectedPlainLen = ctAndTagLen - Protocol.WIFI_AUTH_TAG_BYTES;
        if (expectedPlainLen < 0 || expectedPlainLen > plaintextOut.length) return -1;

        byte[] nonce = (nonceScratch != null && nonceScratch.length >= Protocol.WIFI_AUTH_NONCE_BYTES)
                ? nonceScratch
                : new byte[Protocol.WIFI_AUTH_NONCE_BYTES];
        buildNonce(Protocol.WIFI_AUTH_VERSION, expectedDirection, counter, nonce);

        try {
            Cipher cipher = (reusableCipher != null) ? reusableCipher : Cipher.getInstance(CIPHER_ALGO);
            GCMParameterSpec spec = new GCMParameterSpec(GCM_TAG_BITS, nonce, 0, Protocol.WIFI_AUTH_NONCE_BYTES);
            cipher.init(Cipher.DECRYPT_MODE, keyMat.getSecretKeySpec(), spec);
            cipher.updateAAD(packet, packetOffset, Protocol.WIFI_AUTH_HEADER_BYTES);
            int written = cipher.doFinal(
                    packet, packetOffset + Protocol.WIFI_AUTH_HEADER_BYTES, ctAndTagLen, plaintextOut, 0);
            if (written != expectedPlainLen) {
                return -1;
            }
            if (!replayWindow.accept(counter)) {
                return -1;
            }
            return written;
        } catch (GeneralSecurityException e) {
            return -1;
        }
    }

    public static String toHex(byte[] bytes) {
        if (bytes == null) return "";
        char[] out = new char[bytes.length * 2];
        for (int i = 0; i < bytes.length; i++) {
            int v = bytes[i] & 0xFF;
            out[i * 2] = HEX[v >>> 4];
            out[i * 2 + 1] = HEX[v & 0x0F];
        }
        return new String(out);
    }

    public static byte[] fromHexBytes(String hex) {
        if (hex == null || (hex.length() & 1) != 0) return null;
        int len = hex.length() / 2;
        byte[] out = new byte[len];
        for (int i = 0; i < len; i++) {
            int hi = Character.digit(hex.charAt(i * 2), 16);
            int lo = Character.digit(hex.charAt(i * 2 + 1), 16);
            if (hi < 0 || lo < 0) return null;
            out[i] = (byte) ((hi << 4) | lo);
        }
        return out;
    }
}
