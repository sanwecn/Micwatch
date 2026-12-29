package com.nomi.watchmic;

import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.security.MessageDigest;
import java.security.SecureRandom;
import java.util.Arrays;

import javax.crypto.Cipher;
import javax.crypto.Mac;
import javax.crypto.SecretKeyFactory;
import javax.crypto.spec.GCMParameterSpec;
import javax.crypto.spec.PBEKeySpec;
import javax.crypto.spec.SecretKeySpec;

/**
 * Zero-dependency cryptographic helper for authenticated and encrypted Wi-Fi UDP transport.
 * Uses standard JDK / Android API 26+ JCA primitives (HmacSHA256, AES/GCM/NoPadding, PBKDF2WithHmacSHA256).
 */
final class WifiCrypto {
    private static final String HMAC_ALG = "HmacSHA256";
    private static final String AES_GCM_ALG = "AES/GCM/NoPadding";
    private static final String PBKDF2_ALG = "PBKDF2WithHmacSHA256";
    private static final byte[] PAIR_KDF_SALT = "NOMI-WIFI-PAIR-V1".getBytes(StandardCharsets.UTF_8);
    private static final int PAIR_KDF_ITERATIONS = 10_000;
    private static final byte[] SESS_AUTH_LABEL = "NOMI_SESS_AUTH_V1|".getBytes(StandardCharsets.UTF_8);
    private static final byte[] SESS_ENC_LABEL = "NOMI_SESS_ENC_V1|".getBytes(StandardCharsets.UTF_8);
    private static final char[] HEX_CHARS = "0123456789abcdef".toCharArray();
    private static final SecureRandom RNG = new SecureRandom();

    static final class SessionKeys {
        final int sessionId;
        final byte[] authKey; // 32 bytes for HMAC-SHA256
        final byte[] encKey;  // 16 bytes for AES-128-GCM

        SessionKeys(int sessionId, byte[] authKey, byte[] encKey) {
            this.sessionId = sessionId;
            this.authKey = authKey;
            this.encKey = encKey;
        }
    }

    static final class HandshakeOffer {
        final int uplinkPort;
        final int downlinkPort;
        final int sessionId;
        final byte[] watchNonce;
        final byte[] pcNonce;
        final byte[] tag;

        HandshakeOffer(int uplinkPort, int downlinkPort, int sessionId,
                       byte[] watchNonce, byte[] pcNonce, byte[] tag) {
            this.uplinkPort = uplinkPort;
            this.downlinkPort = downlinkPort;
            this.sessionId = sessionId;
            this.watchNonce = watchNonce;
            this.pcNonce = pcNonce;
            this.tag = tag;
        }
    }

    /**
     * 64-packet sliding anti-replay window for strictly monotonic 48-bit sequence numbers (>= 1).
     */
    static final class ReplayWindow {
        private long highestSeq = 0L;
        private long seenMask = 0L;

        synchronized void reset() {
            highestSeq = 0L;
            seenMask = 0L;
        }

        synchronized boolean isAcceptable(long seq) {
            if (seq <= 0L || seq > 0xFFFFFFFFFFFFL) {
                return false;
            }
            if (highestSeq == 0L) {
                return true;
            }
            if (seq > highestSeq) {
                return true;
            }
            long delta = highestSeq - seq;
            if (delta >= 64L) {
                return false;
            }
            return (seenMask & (1L << delta)) == 0L;
        }

        synchronized boolean accept(long seq) {
            if (!isAcceptable(seq)) {
                return false;
            }
            if (highestSeq == 0L) {
                highestSeq = seq;
                seenMask = 1L;
                return true;
            }
            if (seq > highestSeq) {
                long shift = seq - highestSeq;
                if (shift >= 64L) {
                    seenMask = 1L;
                } else {
                    seenMask = (seenMask << shift) | 1L;
                }
                highestSeq = seq;
                return true;
            }
            long delta = highestSeq - seq;
            seenMask |= (1L << delta);
            return true;
        }
    }

    static final class DecodedPacket {
        byte type;
        byte flags;
        byte battery;
        byte srKhz;
        int sessionId;
        long seq;
        int payloadLen;
    }

    private WifiCrypto() {}

    static byte[] generateRandomBytes(int len) {
        byte[] out = new byte[len];
        RNG.nextBytes(out);
        return out;
    }

    static byte[] generatePsk() {
        return generateRandomBytes(Protocol.UDP_PSK_LEN);
    }

    static byte[] generateNonce() {
        return generateRandomBytes(Protocol.UDP_NONCE_LEN);
    }

    static int generateSessionId() {
        int id = 0;
        while (id == 0) {
            byte[] b = generateRandomBytes(4);
            id = readIntBE(b, 0);
        }
        return id;
    }

    static byte[] derivePskFromPairingCode(String code) {
        if (code == null || code.trim().isEmpty()) {
            return null;
        }
        char[] chars = code.trim().toCharArray();
        PBEKeySpec spec = new PBEKeySpec(chars, PAIR_KDF_SALT, PAIR_KDF_ITERATIONS, Protocol.UDP_PSK_LEN * 8);
        try {
            SecretKeyFactory skf = SecretKeyFactory.getInstance(PBKDF2_ALG);
            return skf.generateSecret(spec).getEncoded();
        } catch (GeneralSecurityException e) {
            throw new IllegalStateException("PBKDF2 unavailable", e);
        } finally {
            spec.clearPassword();
            Arrays.fill(chars, '\0');
        }
    }

    static String toHex(byte[] data) {
        if (data == null) return "";
        char[] out = new char[data.length * 2];
        for (int i = 0; i < data.length; i++) {
            int v = data[i] & 0xFF;
            out[i * 2] = HEX_CHARS[v >>> 4];
            out[i * 2 + 1] = HEX_CHARS[v & 0x0F];
        }
        return new String(out);
    }

    static byte[] fromHex(String hex, int expectedBytes) {
        if (hex == null) return null;
        String trimmed = hex.trim();
        if (trimmed.length() != expectedBytes * 2) return null;
        byte[] out = new byte[expectedBytes];
        for (int i = 0; i < expectedBytes; i++) {
            int hi = Character.digit(trimmed.charAt(i * 2), 16);
            int lo = Character.digit(trimmed.charAt(i * 2 + 1), 16);
            if (hi < 0 || lo < 0) return null;
            out[i] = (byte) ((hi << 4) | lo);
        }
        return out;
    }

    static String intToHex8(int val) {
        byte[] b = new byte[4];
        writeIntBE(b, 0, val);
        return toHex(b);
    }

    static byte[] hmacSha256(byte[] key, byte[]... parts) {
        try {
            Mac mac = Mac.getInstance(HMAC_ALG);
            mac.init(new SecretKeySpec(key, HMAC_ALG));
            for (byte[] p : parts) {
                if (p != null && p.length > 0) {
                    mac.update(p);
                }
            }
            return mac.doFinal();
        } catch (GeneralSecurityException e) {
            throw new IllegalStateException("HMAC-SHA256 failed", e);
        }
    }

    static byte[] hmacSha256Trunc16(byte[] key, byte dirByte, byte[] data, int offset, int len) {
        try {
            Mac mac = Mac.getInstance(HMAC_ALG);
            mac.init(new SecretKeySpec(key, HMAC_ALG));
            mac.update(dirByte);
            mac.update(data, offset, len);
            byte[] full = mac.doFinal();
            return Arrays.copyOf(full, Protocol.UDP_HMAC_TAG_LEN);
        } catch (GeneralSecurityException e) {
            throw new IllegalStateException("HMAC-SHA256 failed", e);
        }
    }

    static byte[] computeHandshakeTag(
            byte[] psk, int uplinkPort, int downlinkPort, int sessionId, byte[] watchNonce, byte[] pcNonce) {
        String transcript = "NOMI_HANDSHAKE_V1|"
                + uplinkPort + "|"
                + downlinkPort + "|"
                + intToHex8(sessionId) + "|"
                + toHex(watchNonce) + "|"
                + toHex(pcNonce);
        byte[] full = hmacSha256(psk, transcript.getBytes(StandardCharsets.UTF_8));
        return Arrays.copyOf(full, Protocol.UDP_HMAC_TAG_LEN);
    }

    static String formatWatchHello(int batteryPct, int sampleRateKhz, byte[] watchNonce) {
        return Protocol.DISCOVER_WATCH_PREFIX + batteryPct + ":" + sampleRateKhz + ":" + toHex(watchNonce);
    }

    static String formatPcHere(
            byte[] psk, int uplinkPort, int downlinkPort, int sessionId, byte[] watchNonce, byte[] pcNonce) {
        byte[] tag = computeHandshakeTag(psk, uplinkPort, downlinkPort, sessionId, watchNonce, pcNonce);
        return Protocol.DISCOVER_PC_PREFIX
                + uplinkPort + ":"
                + downlinkPort + ":"
                + intToHex8(sessionId) + ":"
                + toHex(watchNonce) + ":"
                + toHex(pcNonce) + ":"
                + toHex(tag);
    }

    /**
     * Parses and authenticates a NOMI_PC_HERE challenge-response packet.
     * Format: NOMI_PC_HERE:<uplinkPort>:<downlinkPort>:<sessionIdHex8>:<watchNonceHex32>:<pcNonceHex32>:<tagHex32>
     */
    static HandshakeOffer parseAndVerifyPcHere(String msg, byte[] psk, byte[] expectedWatchNonce) {
        if (msg == null || psk == null || psk.length != Protocol.UDP_PSK_LEN
                || expectedWatchNonce == null || expectedWatchNonce.length != Protocol.UDP_NONCE_LEN) {
            return null;
        }
        if (!msg.startsWith(Protocol.DISCOVER_PC_PREFIX)) {
            return null;
        }
        String rest = msg.substring(Protocol.DISCOVER_PC_PREFIX.length()).trim();
        String[] parts = rest.split(":");
        if (parts.length != 6) {
            return null;
        }
        int uplinkPort;
        int downlinkPort;
        try {
            uplinkPort = Integer.parseInt(parts[0].trim());
            downlinkPort = Integer.parseInt(parts[1].trim());
        } catch (NumberFormatException e) {
            return null;
        }
        if (uplinkPort < 1024 || uplinkPort > 65535 || downlinkPort < 1024 || downlinkPort > 65535) {
            return null;
        }
        byte[] sidBytes = fromHex(parts[2], 4);
        byte[] watchNonce = fromHex(parts[3], Protocol.UDP_NONCE_LEN);
        byte[] pcNonce = fromHex(parts[4], Protocol.UDP_NONCE_LEN);
        byte[] tag = fromHex(parts[5], Protocol.UDP_HMAC_TAG_LEN);
        if (sidBytes == null || watchNonce == null || pcNonce == null || tag == null) {
            return null;
        }
        int sessionId = readIntBE(sidBytes, 0);
        if (sessionId == 0) {
            return null;
        }
        if (!MessageDigest.isEqual(watchNonce, expectedWatchNonce)) {
            return null;
        }
        byte[] expectedTag = computeHandshakeTag(psk, uplinkPort, downlinkPort, sessionId, watchNonce, pcNonce);
        if (!MessageDigest.isEqual(tag, expectedTag)) {
            return null;
        }
        return new HandshakeOffer(uplinkPort, downlinkPort, sessionId, watchNonce, pcNonce, tag);
    }

    static SessionKeys deriveSessionKeys(byte[] psk, int sessionId, byte[] watchNonce, byte[] pcNonce) {
        byte[] sidBytes = new byte[4];
        writeIntBE(sidBytes, 0, sessionId);
        byte[] authKey = hmacSha256(psk, SESS_AUTH_LABEL, sidBytes, watchNonce, pcNonce);
        byte[] encFull = hmacSha256(psk, SESS_ENC_LABEL, sidBytes, watchNonce, pcNonce);
        byte[] encKey = Arrays.copyOf(encFull, 16);
        return new SessionKeys(sessionId, authKey, encKey);
    }

    static void buildGcmIv(byte dirByte, int sessionId, long seq, byte[] ivOut) {
        ivOut[0] = dirByte;
        ivOut[1] = 0;
        writeIntBE(ivOut, 2, sessionId);
        writeSeq48BE(ivOut, 6, seq);
    }

    static void writeHeader(
            byte[] dst, byte type, byte flags, byte battery, byte srKhz, int sessionId, long seq) {
        dst[0] = type;
        dst[1] = flags;
        dst[2] = battery;
        dst[3] = srKhz;
        writeIntBE(dst, 4, sessionId);
        writeSeq48BE(dst, 8, seq);
    }

    /**
     * Builds an authenticated control or heartbeat datagram (30 bytes total: 14B header + 16B HMAC-SHA256 tag).
     */
    static int buildAuthenticatedHeaderOnlyPacket(
            SessionKeys keys,
            byte dirByte,
            byte type,
            byte flags,
            byte battery,
            byte srKhz,
            long seq,
            byte[] dst) {
        writeHeader(dst, type, flags, battery, srKhz, keys.sessionId, seq);
        byte[] tag = hmacSha256Trunc16(keys.authKey, dirByte, dst, 0, Protocol.UDP_HEADER_LEN);
        System.arraycopy(tag, 0, dst, Protocol.UDP_HEADER_LEN, Protocol.UDP_HMAC_TAG_LEN);
        return Protocol.UDP_MIN_AUTH_PACKET_LEN;
    }

    /**
     * Builds an authenticated + AES-128-GCM encrypted audio datagram (Encrypt-then-MAC):
     * 14B header + pcmLen ciphertext + 16B GCM tag + 16B truncated HMAC-SHA256 tag.
     */
    static int buildAuthenticatedAudioPacket(
            SessionKeys keys,
            byte dirByte,
            byte type,
            byte flags,
            byte battery,
            byte srKhz,
            long seq,
            byte[] pcmPlain,
            int pcmOffset,
            int pcmLen,
            byte[] dst) {
        byte effectiveFlags = (byte) (flags | Protocol.FLAG_ENCRYPTED);
        writeHeader(dst, type, effectiveFlags, battery, srKhz, keys.sessionId, seq);

        byte[] iv = new byte[Protocol.UDP_GCM_IV_LEN];
        buildGcmIv(dirByte, keys.sessionId, seq, iv);
        int ctWithGcmTagLen;
        try {
            Cipher cipher = Cipher.getInstance(AES_GCM_ALG);
            cipher.init(Cipher.ENCRYPT_MODE,
                    new SecretKeySpec(keys.encKey, "AES"),
                    new GCMParameterSpec(Protocol.UDP_GCM_TAG_LEN * 8, iv));
            cipher.updateAAD(dst, 0, Protocol.UDP_HEADER_LEN);
            ctWithGcmTagLen = cipher.doFinal(pcmPlain, pcmOffset, pcmLen, dst, Protocol.UDP_HEADER_LEN);
        } catch (GeneralSecurityException e) {
            throw new IllegalStateException("AES-GCM encrypt failed", e);
        }

        int macInputLen = Protocol.UDP_HEADER_LEN + ctWithGcmTagLen;
        byte[] hmacTag = hmacSha256Trunc16(keys.authKey, dirByte, dst, 0, macInputLen);
        System.arraycopy(hmacTag, 0, dst, macInputLen, Protocol.UDP_HMAC_TAG_LEN);
        return macInputLen + Protocol.UDP_HMAC_TAG_LEN;
    }

    /**
     * Verifies HMAC-SHA256, sessionId, anti-replay window, and (for audio packets) decrypts AES-128-GCM payload.
     * Replay window is ONLY updated after full verification & decryption succeed.
     */
    static boolean verifyAndOpenPacket(
            SessionKeys keys,
            ReplayWindow replayWindow,
            byte expectedDirByte,
            byte[] pkt,
            int pktLen,
            byte[] plainOut,
            DecodedPacket out) {
        if (keys == null || replayWindow == null || pkt == null || pktLen < Protocol.UDP_MIN_AUTH_PACKET_LEN) {
            return false;
        }
        int sessionId = readIntBE(pkt, 4);
        if (sessionId != keys.sessionId) {
            return false;
        }
        long seq = readSeq48BE(pkt, 8);
        if (!replayWindow.isAcceptable(seq)) {
            return false;
        }

        int macInputLen = pktLen - Protocol.UDP_HMAC_TAG_LEN;
        byte[] expectedTag = hmacSha256Trunc16(keys.authKey, expectedDirByte, pkt, 0, macInputLen);
        byte[] receivedTag = Arrays.copyOfRange(pkt, macInputLen, pktLen);
        if (!MessageDigest.isEqual(expectedTag, receivedTag)) {
            return false;
        }

        byte type = pkt[0];
        byte flags = pkt[1];
        int bodyLen = macInputLen - Protocol.UDP_HEADER_LEN;
        int plainLen = 0;

        if (type == Protocol.TYPE_MIC_AUDIO || type == Protocol.TYPE_SPK_AUDIO) {
            if ((flags & Protocol.FLAG_ENCRYPTED) == 0 || bodyLen <= Protocol.UDP_GCM_TAG_LEN) {
                return false;
            }
            if (plainOut == null || plainOut.length < bodyLen - Protocol.UDP_GCM_TAG_LEN) {
                return false;
            }
            byte[] iv = new byte[Protocol.UDP_GCM_IV_LEN];
            buildGcmIv(expectedDirByte, sessionId, seq, iv);
            try {
                Cipher cipher = Cipher.getInstance(AES_GCM_ALG);
                cipher.init(Cipher.DECRYPT_MODE,
                        new SecretKeySpec(keys.encKey, "AES"),
                        new GCMParameterSpec(Protocol.UDP_GCM_TAG_LEN * 8, iv));
                cipher.updateAAD(pkt, 0, Protocol.UDP_HEADER_LEN);
                plainLen = cipher.doFinal(pkt, Protocol.UDP_HEADER_LEN, bodyLen, plainOut, 0);
            } catch (GeneralSecurityException e) {
                return false;
            }
        } else if (type == Protocol.TYPE_CTRL || type == Protocol.TYPE_HEARTBEAT) {
            if (bodyLen != 0) {
                return false;
            }
        } else {
            return false;
        }

        if (!replayWindow.accept(seq)) {
            return false;
        }

        out.type = type;
        out.flags = flags;
        out.battery = pkt[2];
        out.srKhz = pkt[3];
        out.sessionId = sessionId;
        out.seq = seq;
        out.payloadLen = plainLen;
        return true;
    }

    static int readIntBE(byte[] b, int off) {
        return ((b[off] & 0xFF) << 24)
                | ((b[off + 1] & 0xFF) << 16)
                | ((b[off + 2] & 0xFF) << 8)
                | (b[off + 3] & 0xFF);
    }

    static void writeIntBE(byte[] b, int off, int v) {
        b[off] = (byte) ((v >>> 24) & 0xFF);
        b[off + 1] = (byte) ((v >>> 16) & 0xFF);
        b[off + 2] = (byte) ((v >>> 8) & 0xFF);
        b[off + 3] = (byte) (v & 0xFF);
    }

    static long readSeq48BE(byte[] b, int off) {
        return ((long) (b[off] & 0xFF) << 40)
                | ((long) (b[off + 1] & 0xFF) << 32)
                | ((long) (b[off + 2] & 0xFF) << 24)
                | ((long) (b[off + 3] & 0xFF) << 16)
                | ((long) (b[off + 4] & 0xFF) << 8)
                | (long) (b[off + 5] & 0xFF);
    }

    static void writeSeq48BE(byte[] b, int off, long v) {
        b[off] = (byte) ((v >>> 40) & 0xFF);
        b[off + 1] = (byte) ((v >>> 32) & 0xFF);
        b[off + 2] = (byte) ((v >>> 24) & 0xFF);
        b[off + 3] = (byte) ((v >>> 16) & 0xFF);
        b[off + 4] = (byte) ((v >>> 8) & 0xFF);
        b[off + 5] = (byte) (v & 0xFF);
    }
}
