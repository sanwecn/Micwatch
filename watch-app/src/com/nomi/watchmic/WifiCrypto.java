package com.nomi.watchmic;

import java.nio.ByteBuffer;
import java.nio.CharBuffer;
import java.nio.charset.CharacterCodingException;
import java.nio.charset.CharsetDecoder;
import java.nio.charset.CodingErrorAction;
import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.security.SecureRandom;
import java.util.Arrays;
import java.util.Locale;

import javax.crypto.Cipher;
import javax.crypto.Mac;
import javax.crypto.SecretKey;
import javax.crypto.SecretKeyFactory;
import javax.crypto.spec.GCMParameterSpec;
import javax.crypto.spec.PBEKeySpec;
import javax.crypto.spec.SecretKeySpec;

/**
 * Zero-dependency Wi-Fi transport cryptography for Wear OS (API 26+):
 * - Mutually authenticated UDP discovery handshake (v2) with 128-bit random nonces
 * - HKDF-SHA256 (RFC 5869) directional AES-256-GCM key & 4-byte nonce salt derivation
 * - Per-packet AES-256-GCM encryption/authentication binding version, packet type, and 64-bit counter
 * - 64-packet sliding-window anti-replay protection (unsigned 64-bit counter comparison)
 * - PBKDF2-HMAC-SHA256 pairing code -> 256-bit PSK derivation
 */
public final class WifiCrypto {
    private static final String HMAC_ALG = "HmacSHA256";
    private static final String PBKDF2_ALG = "PBKDF2WithHmacSHA256";
    private static final String CIPHER_ALG = "AES/GCM/NoPadding";
    private static final String HANDSHAKE_VERSION = "v2";

    private static final byte[] HS_LABEL_W2P = "NOMI_HS_W2P_V1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] HS_LABEL_P2W = "NOMI_HS_P2W_V1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] HS_LABEL_PAIR = "NOMI_HS_PAIR_V1".getBytes(StandardCharsets.US_ASCII);

    private static final byte[] INFO_W2P_KEY = "nomi-wifi-aes256gcm-w2p-key-v1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] INFO_P2W_KEY = "nomi-wifi-aes256gcm-p2w-key-v1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] INFO_W2P_IV = "nomi-wifi-aes256gcm-w2p-iv-v1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] INFO_P2W_IV = "nomi-wifi-aes256gcm-p2w-iv-v1".getBytes(StandardCharsets.US_ASCII);

    private static final byte[] PAIR_CODE_SALT = "NomiWatchMic-WiFi-PairCode-v1".getBytes(StandardCharsets.US_ASCII);
    private static final int PAIR_CODE_ITERATIONS = 100_000;
    private static final int PAIR_CODE_MIN_LEN = 6;
    private static final long REPLAY_WINDOW_SIZE = 64L;

    private static final SecureRandom SECURE_RANDOM = new SecureRandom();
    private static final char[] HEX_CHARS = "0123456789abcdef".toCharArray();

    private WifiCrypto() {}

    public static byte[] randomBytes(int len) {
        byte[] out = new byte[len];
        SECURE_RANDOM.nextBytes(out);
        return out;
    }

    public static byte[] generatePsk() {
        return randomBytes(Protocol.WIFI_CRYPTO_KEY_LEN);
    }

    public static byte[] generateHandshakeNonce() {
        return randomBytes(Protocol.WIFI_CRYPTO_HS_NONCE_LEN);
    }

    /**
     * Derives a 256-bit PSK from a user-entered pairing code using PBKDF2-HMAC-SHA256
     * (100,000 iterations) after stripping whitespace/hyphens and uppercasing.
     */
    public static byte[] derivePskFromPairingCode(String rawCode) {
        if (rawCode == null) {
            throw new IllegalArgumentException("Pairing code must not be null");
        }
        char[] buf = new char[rawCode.length()];
        int len = 0;
        for (int i = 0; i < rawCode.length(); i++) {
            char c = rawCode.charAt(i);
            if (!Character.isWhitespace(c) && c != '-') {
                buf[len++] = Character.toUpperCase(c);
            }
        }
        if (len < PAIR_CODE_MIN_LEN) {
            Arrays.fill(buf, '\0');
            throw new IllegalArgumentException("Pairing code too short (min " + PAIR_CODE_MIN_LEN + " chars)");
        }
        char[] passChars = (len == buf.length) ? buf : Arrays.copyOf(buf, len);
        try {
            return pbkdf2HmacSha256Chars(
                    passChars, PAIR_CODE_SALT, PAIR_CODE_ITERATIONS, Protocol.WIFI_CRYPTO_KEY_LEN);
        } finally {
            Arrays.fill(buf, '\0');
            Arrays.fill(passChars, '\0');
        }
    }

    public static byte[] pbkdf2HmacSha256(byte[] password, byte[] salt, int iterations, int keyLen) {
        if (password == null || salt == null || iterations <= 0 || keyLen <= 0 || keyLen > 255 * 32) {
            throw new IllegalArgumentException("Invalid PBKDF2 parameters");
        }
        if (salt.length > 0) {
            char[] passChars = decodeUtf8IfValid(password);
            if (passChars != null) {
                try {
                    return pbkdf2WithSecretKeyFactory(passChars, salt, iterations, keyLen);
                } catch (NoSuchAlgorithmException e) {
                    // Fall back to manual HMAC-SHA256 loop if PBKDF2WithHmacSHA256 provider is absent.
                } catch (GeneralSecurityException e) {
                    throw new IllegalStateException("PBKDF2-HMAC-SHA256 unavailable", e);
                } finally {
                    Arrays.fill(passChars, '\0');
                }
            }
        }
        return pbkdf2HmacSha256Mac(password, salt, iterations, keyLen);
    }

    private static byte[] pbkdf2HmacSha256Chars(char[] password, byte[] salt, int iterations, int keyLen) {
        if (password == null || salt == null || iterations <= 0 || keyLen <= 0 || keyLen > 255 * 32) {
            throw new IllegalArgumentException("Invalid PBKDF2 parameters");
        }
        if (salt.length > 0) {
            try {
                return pbkdf2WithSecretKeyFactory(password, salt, iterations, keyLen);
            } catch (NoSuchAlgorithmException e) {
                // Fall back to manual HMAC-SHA256 loop if PBKDF2WithHmacSHA256 provider is absent.
            } catch (GeneralSecurityException e) {
                throw new IllegalStateException("PBKDF2-HMAC-SHA256 unavailable", e);
            }
        }
        byte[] passBytes = encodeUtf8(password);
        try {
            return pbkdf2HmacSha256Mac(passBytes, salt, iterations, keyLen);
        } finally {
            Arrays.fill(passBytes, (byte) 0);
        }
    }

    static byte[] pbkdf2WithSecretKeyFactory(char[] password, byte[] salt, int iterations, int keyLen)
            throws GeneralSecurityException {
        SecretKeyFactory skf = SecretKeyFactory.getInstance(PBKDF2_ALG);
        PBEKeySpec spec = new PBEKeySpec(password, salt, iterations, keyLen * 8);
        try {
            SecretKey key = skf.generateSecret(spec);
            return key.getEncoded();
        } finally {
            spec.clearPassword();
        }
    }

    static byte[] pbkdf2HmacSha256Mac(byte[] password, byte[] salt, int iterations, int keyLen) {
        if (password == null || salt == null || iterations <= 0 || keyLen <= 0 || keyLen > 255 * 32) {
            throw new IllegalArgumentException("Invalid PBKDF2 parameters");
        }
        byte[] u = new byte[32];
        byte[] t = new byte[32];
        try {
            Mac mac = Mac.getInstance(HMAC_ALG);
            mac.init(new SecretKeySpec(password, HMAC_ALG));
            int blocks = (keyLen + 31) / 32;
            byte[] out = new byte[keyLen];
            byte[] blockIndex = new byte[4];
            int outOff = 0;
            for (int blk = 1; blk <= blocks; blk++) {
                blockIndex[0] = (byte) ((blk >>> 24) & 0xFF);
                blockIndex[1] = (byte) ((blk >>> 16) & 0xFF);
                blockIndex[2] = (byte) ((blk >>> 8) & 0xFF);
                blockIndex[3] = (byte) (blk & 0xFF);
                mac.update(salt);
                mac.update(blockIndex);
                mac.doFinal(u, 0);
                System.arraycopy(u, 0, t, 0, u.length);
                for (int it = 1; it < iterations; it++) {
                    mac.update(u);
                    mac.doFinal(u, 0);
                    for (int j = 0; j < t.length; j++) {
                        t[j] ^= u[j];
                    }
                }
                int copy = Math.min(32, keyLen - outOff);
                System.arraycopy(t, 0, out, outOff, copy);
                outOff += copy;
            }
            return out;
        } catch (GeneralSecurityException e) {
            throw new IllegalStateException("PBKDF2-HMAC-SHA256 unavailable", e);
        } finally {
            Arrays.fill(u, (byte) 0);
            Arrays.fill(t, (byte) 0);
        }
    }

    private static char[] decodeUtf8IfValid(byte[] bytes) {
        boolean asciiOnly = true;
        for (int i = 0; i < bytes.length; i++) {
            if ((bytes[i] & 0x80) != 0) {
                asciiOnly = false;
                break;
            }
        }
        if (asciiOnly) {
            char[] chars = new char[bytes.length];
            for (int i = 0; i < bytes.length; i++) {
                chars[i] = (char) bytes[i];
            }
            return chars;
        }
        CharsetDecoder decoder = StandardCharsets.UTF_8.newDecoder()
                .onMalformedInput(CodingErrorAction.REPORT)
                .onUnmappableCharacter(CodingErrorAction.REPORT);
        try {
            CharBuffer cb = decoder.decode(ByteBuffer.wrap(bytes));
            char[] chars = new char[cb.remaining()];
            cb.get(chars);
            if (cb.hasArray()) {
                Arrays.fill(cb.array(), '\0');
            }
            return chars;
        } catch (CharacterCodingException e) {
            return null;
        }
    }

    private static byte[] encodeUtf8(char[] chars) {
        ByteBuffer bb = StandardCharsets.UTF_8.encode(CharBuffer.wrap(chars));
        byte[] out = new byte[bb.remaining()];
        bb.get(out);
        if (bb.hasArray()) {
            Arrays.fill(bb.array(), (byte) 0);
        }
        return out;
    }

    public static byte[] hmacSha256(byte[] key, byte[]... parts) {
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
            throw new IllegalStateException("HMAC-SHA256 unavailable", e);
        }
    }

    /** RFC 5869 HKDF-Extract(salt, IKM) using HMAC-SHA256. */
    public static byte[] hkdfExtract(byte[] salt, byte[] ikm) {
        byte[] effectiveSalt = (salt != null && salt.length > 0) ? salt : new byte[32];
        return hmacSha256(effectiveSalt, ikm);
    }

    /** RFC 5869 HKDF-Expand(PRK, info, length) using HMAC-SHA256. */
    public static byte[] hkdfExpand(byte[] prk, byte[] info, int length) {
        if (length < 0 || length > 255 * 32) {
            throw new IllegalArgumentException("Invalid HKDF-Expand length: " + length);
        }
        if (length == 0) {
            return new byte[0];
        }
        byte[] okm = new byte[length];
        byte[] t = new byte[0];
        int offset = 0;
        int counter = 1;
        while (offset < length) {
            byte[] ctr = new byte[]{(byte) counter};
            t = hmacSha256(prk, t, info, ctr);
            int copy = Math.min(t.length, length - offset);
            System.arraycopy(t, 0, okm, offset, copy);
            offset += copy;
            counter++;
        }
        return okm;
    }

    public static String toHex(byte[] bytes) {
        char[] chars = new char[bytes.length * 2];
        for (int i = 0; i < bytes.length; i++) {
            int v = bytes[i] & 0xFF;
            chars[i * 2] = HEX_CHARS[v >>> 4];
            chars[i * 2 + 1] = HEX_CHARS[v & 0x0F];
        }
        return new String(chars);
    }

    public static byte[] fromHex(String hex, int expectedBytes) {
        if (hex == null || hex.length() != expectedBytes * 2) {
            return null;
        }
        byte[] out = new byte[expectedBytes];
        for (int i = 0; i < expectedBytes; i++) {
            int hi = hexDigit(hex.charAt(i * 2));
            int lo = hexDigit(hex.charAt(i * 2 + 1));
            if (hi < 0 || lo < 0) {
                return null;
            }
            out[i] = (byte) ((hi << 4) | lo);
        }
        return out;
    }

    private static int hexDigit(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    }

    private static byte[] portBe16(int port) {
        return new byte[]{(byte) ((port >>> 8) & 0xFF), (byte) (port & 0xFF)};
    }

    private static byte[] trunc16(byte[] full) {
        return Arrays.copyOf(full, Protocol.WIFI_CRYPTO_HS_AUTH_LEN);
    }

    /**
     * Builds an authenticated Watch -> PC discovery hello:
     * NOMI_WATCH_HELLO:<batt>:16:v2:<watchNonceHex32>:<watchAuthHex32>
     */
    public static String buildWatchHello(byte[] psk, int batteryPct, byte[] watchNonce) {
        if (psk == null || psk.length != Protocol.WIFI_CRYPTO_KEY_LEN
                || watchNonce == null || watchNonce.length != Protocol.WIFI_CRYPTO_HS_NONCE_LEN) {
            throw new IllegalArgumentException("Invalid PSK or watchNonce length");
        }
        byte[] auth = trunc16(hmacSha256(psk, HS_LABEL_W2P, watchNonce));
        return Protocol.DISCOVER_WATCH_PREFIX
                + batteryPct + ":16:" + HANDSHAKE_VERSION + ":"
                + toHex(watchNonce) + ":" + toHex(auth);
    }

    /**
     * Builds an authenticated PC -> Watch discovery hello (used in tests and PC-side symmetry):
     * - Unsolicited: NOMI_PC_HERE:<uplinkPort>:<downlinkPort>:v2:<pcNonceHex32>:<pcAuthHex32>
     * - Paired reply: NOMI_PC_HERE:<uplinkPort>:<downlinkPort>:v2:<pcNonceHex32>:<pcAuthHex32>:<watchNonceHex32>:<pairAuthHex32>
     */
    public static String buildPcHello(
            byte[] psk, int uplinkPort, int downlinkPort, byte[] pcNonce, byte[] watchNonce) {
        if (psk == null || psk.length != Protocol.WIFI_CRYPTO_KEY_LEN
                || pcNonce == null || pcNonce.length != Protocol.WIFI_CRYPTO_HS_NONCE_LEN) {
            throw new IllegalArgumentException("Invalid PSK or pcNonce length");
        }
        byte[] portBytes = portBe16(uplinkPort);
        byte[] pcAuth = trunc16(hmacSha256(psk, HS_LABEL_P2W, pcNonce, portBytes));
        StringBuilder sb = new StringBuilder();
        sb.append(Protocol.DISCOVER_PC_PREFIX)
                .append(uplinkPort).append(':').append(downlinkPort)
                .append(':').append(HANDSHAKE_VERSION)
                .append(':').append(toHex(pcNonce))
                .append(':').append(toHex(pcAuth));
        if (watchNonce != null) {
            if (watchNonce.length != Protocol.WIFI_CRYPTO_HS_NONCE_LEN) {
                throw new IllegalArgumentException("Invalid watchNonce length");
            }
            byte[] pairAuth = trunc16(hmacSha256(psk, HS_LABEL_PAIR, watchNonce, pcNonce, portBytes));
            sb.append(':').append(toHex(watchNonce)).append(':').append(toHex(pairAuth));
        }
        return sb.toString();
    }

    public static final class PcHelloResult {
        public final int uplinkPort;
        public final byte[] pcNonce;
        public final boolean hasPairAuth;

        PcHelloResult(int uplinkPort, byte[] pcNonce, boolean hasPairAuth) {
            this.uplinkPort = uplinkPort;
            this.pcNonce = pcNonce;
            this.hasPairAuth = hasPairAuth;
        }
    }

    public enum PcHelloStatus {
        OK,
        MALFORMED,
        HMAC_MISMATCH
    }

    public static final class PcHelloVerification {
        public final PcHelloStatus status;
        public final PcHelloResult result;

        PcHelloVerification(PcHelloStatus status, PcHelloResult result) {
            this.status = status;
            this.result = result;
        }
    }

    /**
     * Parses and authenticates a PC discovery message against the paired PSK, distinguishing
     * structurally valid v2 packets that fail HMAC verification (key mismatch) from malformed/legacy packets.
     */
    public static PcHelloVerification verifyPcHello(String msg, byte[] psk, byte[] expectedWatchNonce) {
        if (msg == null || psk == null || psk.length != Protocol.WIFI_CRYPTO_KEY_LEN) {
            return new PcHelloVerification(PcHelloStatus.MALFORMED, null);
        }
        if (!msg.startsWith(Protocol.DISCOVER_PC_PREFIX)) {
            return new PcHelloVerification(PcHelloStatus.MALFORMED, null);
        }
        String rest = msg.substring(Protocol.DISCOVER_PC_PREFIX.length()).trim();
        String[] parts = rest.split(":");
        // Expected: [0]=uplinkPort, [1]=downlinkPort, [2]=v2, [3]=pcNonce, [4]=pcAuth
        // Optional: [5]=watchNonce, [6]=pairAuth
        if (parts.length != 5 && parts.length != 7) {
            return new PcHelloVerification(PcHelloStatus.MALFORMED, null);
        }
        if (!HANDSHAKE_VERSION.equals(parts[2])) {
            return new PcHelloVerification(PcHelloStatus.MALFORMED, null);
        }
        int uplinkPort;
        try {
            uplinkPort = Integer.parseInt(parts[0].trim());
        } catch (NumberFormatException e) {
            return new PcHelloVerification(PcHelloStatus.MALFORMED, null);
        }
        if (uplinkPort < 1024 || uplinkPort > 65535) {
            return new PcHelloVerification(PcHelloStatus.MALFORMED, null);
        }

        byte[] pcNonce = fromHex(parts[3], Protocol.WIFI_CRYPTO_HS_NONCE_LEN);
        byte[] pcAuth = fromHex(parts[4], Protocol.WIFI_CRYPTO_HS_AUTH_LEN);
        if (pcNonce == null || pcAuth == null) {
            return new PcHelloVerification(PcHelloStatus.MALFORMED, null);
        }
        byte[] echoedWatchNonce = null;
        byte[] pairAuth = null;
        if (parts.length == 7) {
            echoedWatchNonce = fromHex(parts[5], Protocol.WIFI_CRYPTO_HS_NONCE_LEN);
            pairAuth = fromHex(parts[6], Protocol.WIFI_CRYPTO_HS_AUTH_LEN);
            if (echoedWatchNonce == null || pairAuth == null) {
                return new PcHelloVerification(PcHelloStatus.MALFORMED, null);
            }
        }

        byte[] portBytes = portBe16(uplinkPort);
        byte[] expectedPcAuth = trunc16(hmacSha256(psk, HS_LABEL_P2W, pcNonce, portBytes));
        if (!MessageDigest.isEqual(pcAuth, expectedPcAuth)) {
            return new PcHelloVerification(PcHelloStatus.HMAC_MISMATCH, null);
        }

        if (parts.length == 5) {
            return new PcHelloVerification(PcHelloStatus.OK, new PcHelloResult(uplinkPort, pcNonce, false));
        }

        if (expectedWatchNonce == null || expectedWatchNonce.length != Protocol.WIFI_CRYPTO_HS_NONCE_LEN) {
            return new PcHelloVerification(PcHelloStatus.MALFORMED, null);
        }
        if (!MessageDigest.isEqual(echoedWatchNonce, expectedWatchNonce)) {
            return new PcHelloVerification(PcHelloStatus.MALFORMED, null);
        }
        byte[] expectedPairAuth = trunc16(hmacSha256(psk, HS_LABEL_PAIR, expectedWatchNonce, pcNonce, portBytes));
        if (!MessageDigest.isEqual(pairAuth, expectedPairAuth)) {
            return new PcHelloVerification(PcHelloStatus.HMAC_MISMATCH, null);
        }
        return new PcHelloVerification(PcHelloStatus.OK, new PcHelloResult(uplinkPort, pcNonce, true));
    }

    /**
     * Parses and authenticates a PC discovery message against the paired PSK.
     * Rejects unauthenticated/legacy messages, invalid ports, or HMAC mismatches.
     */
    public static PcHelloResult parseAndVerifyPcHello(String msg, byte[] psk, byte[] expectedWatchNonce) {
        PcHelloVerification ver = verifyPcHello(msg, psk, expectedWatchNonce);
        return (ver.status == PcHelloStatus.OK) ? ver.result : null;
    }

    /**
     * Parses and authenticates a Watch discovery message against the paired PSK.
     * Returns the 16-byte watchNonce on success, or null if invalid/unauthenticated.
     */
    public static byte[] parseAndVerifyWatchHello(String msg, byte[] psk) {
        if (msg == null || psk == null || psk.length != Protocol.WIFI_CRYPTO_KEY_LEN) {
            return null;
        }
        if (!msg.startsWith(Protocol.DISCOVER_WATCH_PREFIX)) {
            return null;
        }
        String rest = msg.substring(Protocol.DISCOVER_WATCH_PREFIX.length()).trim();
        String[] parts = rest.split(":");
        // Expected: [0]=batt, [1]=srKhz, [2]=v2, [3]=watchNonce, [4]=watchAuth
        if (parts.length != 5 || !HANDSHAKE_VERSION.equals(parts[2])) {
            return null;
        }
        byte[] watchNonce = fromHex(parts[3], Protocol.WIFI_CRYPTO_HS_NONCE_LEN);
        byte[] watchAuth = fromHex(parts[4], Protocol.WIFI_CRYPTO_HS_AUTH_LEN);
        if (watchNonce == null || watchAuth == null) {
            return null;
        }
        byte[] expectedAuth = trunc16(hmacSha256(psk, HS_LABEL_W2P, watchNonce));
        if (!MessageDigest.isEqual(watchAuth, expectedAuth)) {
            return null;
        }
        return watchNonce;
    }

    // Match the desktop's sensor and alert messages. TYPE_KEY_SYNC stays USB-only.
    private static boolean isValidWifiPacketType(byte type, boolean watchToPc) {
        if (type == Protocol.TYPE_MIC_AUDIO || type == Protocol.TYPE_SPK_AUDIO
                || type == Protocol.TYPE_CTRL || type == Protocol.TYPE_HEARTBEAT) {
            return true;
        }
        if (!watchToPc) return type == Protocol.TYPE_DESK_ALERT || type == Protocol.TYPE_ACOUSTIC_CMD;
        return type == Protocol.TYPE_TELEMETRY || type == Protocol.TYPE_PRESENCE_WAKE
                || type == Protocol.TYPE_DOOR_EVENT || type == Protocol.TYPE_SENSOR_LIVE;
    }

    /**
     * 64-packet sliding-window anti-replay filter with unsigned 64-bit counter semantics.
     * Call wouldAccept(counter) before decryption and accept(counter) ONLY after AEAD verification succeeds.
     */
    public static final class ReplayWindow {
        private long maxCounter = 0L;
        private long windowMask = 0L;

        public boolean wouldAccept(long counter) {
            if (counter == 0L) {
                return false;
            }
            if (maxCounter == 0L || Long.compareUnsigned(counter, maxCounter) > 0) {
                return true;
            }
            long delta = maxCounter - counter;
            if (Long.compareUnsigned(delta, REPLAY_WINDOW_SIZE) >= 0) {
                return false;
            }
            return (windowMask & (1L << (int) delta)) == 0L;
        }

        public void accept(long counter) {
            if (counter == 0L) {
                return;
            }
            if (maxCounter == 0L) {
                maxCounter = counter;
                windowMask = 1L;
            } else if (Long.compareUnsigned(counter, maxCounter) > 0) {
                long shift = counter - maxCounter;
                if (Long.compareUnsigned(shift, REPLAY_WINDOW_SIZE) >= 0) {
                    windowMask = 1L;
                } else {
                    windowMask = (windowMask << (int) shift) | 1L;
                }
                maxCounter = counter;
            } else {
                long delta = maxCounter - counter;
                if (Long.compareUnsigned(delta, REPLAY_WINDOW_SIZE) < 0) {
                    windowMask |= (1L << (int) delta);
                }
            }
        }

        public void reset() {
            maxCounter = 0L;
            windowMask = 0L;
        }
    }

    /** Reusable container for decrypted Wi-Fi datagrams (zero per-packet allocation). */
    public static final class DecryptedPacket {
        public byte type;
        public byte flags;
        public byte battery;
        public byte srKhz;
        public int seq;
        public long counter;
        public final byte[] payload;
        public int payloadLen;

        public DecryptedPacket(int maxPayloadBytes) {
            this.payload = new byte[maxPayloadBytes];
        }
    }

    /**
     * Directional AES-256-GCM session context derived via HKDF-SHA256.
     * Watch encrypts uplink with W2P key/salt and decrypts downlink with P2W key/salt.
     */
    public static final class Session {
        private final byte[] w2pKeyBytes;
        private final byte[] p2wKeyBytes;
        private final byte[] w2pSalt;
        private final byte[] p2wSalt;
        private final SecretKeySpec w2pKeySpec;
        private final SecretKeySpec p2wKeySpec;

        private final Object txLock = new Object();
        private final Object rxLock = new Object();
        private final Cipher txCipher;
        private final Cipher rxCipher;
        private final byte[] txNonce = new byte[Protocol.WIFI_CRYPTO_NONCE_LEN];
        private final byte[] rxNonce = new byte[Protocol.WIFI_CRYPTO_NONCE_LEN];
        private final byte[] txPlainBuf = new byte[Protocol.WIFI_CRYPTO_INNER_HEADER_LEN + 1024];
        private final byte[] rxPlainBuf = new byte[Protocol.WIFI_CRYPTO_INNER_HEADER_LEN + 2048];
        private final ReplayWindow rxReplay = new ReplayWindow();

        private long txCounter = 0L;
        private volatile boolean closed = false;

        public Session(byte[] psk, byte[] watchNonce, byte[] pcNonce) {
            if (psk == null || psk.length != Protocol.WIFI_CRYPTO_KEY_LEN
                    || watchNonce == null || watchNonce.length != Protocol.WIFI_CRYPTO_HS_NONCE_LEN
                    || pcNonce == null || pcNonce.length != Protocol.WIFI_CRYPTO_HS_NONCE_LEN) {
                throw new IllegalArgumentException("Invalid session key/nonce lengths");
            }
            byte[] salt = new byte[watchNonce.length + pcNonce.length];
            System.arraycopy(watchNonce, 0, salt, 0, watchNonce.length);
            System.arraycopy(pcNonce, 0, salt, watchNonce.length, pcNonce.length);
            byte[] prk = hkdfExtract(salt, psk);
            try {
                this.w2pKeyBytes = hkdfExpand(prk, INFO_W2P_KEY, Protocol.WIFI_CRYPTO_KEY_LEN);
                this.p2wKeyBytes = hkdfExpand(prk, INFO_P2W_KEY, Protocol.WIFI_CRYPTO_KEY_LEN);
                this.w2pSalt = hkdfExpand(prk, INFO_W2P_IV, Protocol.WIFI_CRYPTO_SALT_LEN);
                this.p2wSalt = hkdfExpand(prk, INFO_P2W_IV, Protocol.WIFI_CRYPTO_SALT_LEN);
            } finally {
                Arrays.fill(prk, (byte) 0);
            }
            this.w2pKeySpec = new SecretKeySpec(w2pKeyBytes, "AES");
            this.p2wKeySpec = new SecretKeySpec(p2wKeyBytes, "AES");
            try {
                this.txCipher = Cipher.getInstance(CIPHER_ALG);
                this.rxCipher = Cipher.getInstance(CIPHER_ALG);
            } catch (GeneralSecurityException e) {
                throw new IllegalStateException("AES/GCM/NoPadding unavailable", e);
            }
        }

        /** Package-private helper for testing counter exhaustion guard. */
        void setTxCounterForTest(long counter) {
            synchronized (txLock) {
                this.txCounter = counter;
            }
        }

        public boolean isClosed() {
            return closed;
        }

        public void close() {
            closed = true;
            synchronized (txLock) {
                Arrays.fill(w2pKeyBytes, (byte) 0);
                Arrays.fill(w2pSalt, (byte) 0);
                Arrays.fill(txPlainBuf, (byte) 0);
            }
            synchronized (rxLock) {
                Arrays.fill(p2wKeyBytes, (byte) 0);
                Arrays.fill(p2wSalt, (byte) 0);
                Arrays.fill(rxPlainBuf, (byte) 0);
                rxReplay.reset();
            }
        }

        /**
         * Encrypts a Watch -> PC UDP datagram into outWireBuf.
         * Returns the total wire length, or -1 if the session is closed or counter reached MAX_COUNTER.
         */
        public int encryptUplink(
                byte type,
                byte flags,
                byte battery,
                byte srKhz,
                int seq,
                byte[] payload,
                int payloadOff,
                int payloadLen,
                byte[] outWireBuf) {
            return encryptDirectional(
                    true, type, flags, battery, srKhz, seq, payload, payloadOff, payloadLen, outWireBuf);
        }

        /**
         * Encrypts a PC -> Watch UDP datagram (for symmetric testing in JVM).
         */
        public int encryptDownlinkForTest(
                byte type,
                byte flags,
                byte battery,
                byte srKhz,
                int seq,
                byte[] payload,
                int payloadOff,
                int payloadLen,
                byte[] outWireBuf) {
            return encryptDirectional(
                    false, type, flags, battery, srKhz, seq, payload, payloadOff, payloadLen, outWireBuf);
        }

        private int encryptDirectional(
                boolean watchToPc,
                byte type,
                byte flags,
                byte battery,
                byte srKhz,
                int seq,
                byte[] payload,
                int payloadOff,
                int payloadLen,
                byte[] outWireBuf) {
            if (closed || !isValidWifiPacketType(type, watchToPc) || payloadLen < 0) {
                return -1;
            }
            int plainLen = Protocol.WIFI_CRYPTO_INNER_HEADER_LEN + payloadLen;
            int totalWireLen = Protocol.WIFI_CRYPTO_HEADER_LEN + plainLen + Protocol.WIFI_CRYPTO_TAG_LEN;
            if (outWireBuf == null || outWireBuf.length < totalWireLen) {
                return -1;
            }
            synchronized (txLock) {
                if (closed || Long.compareUnsigned(txCounter, Protocol.WIFI_CRYPTO_MAX_COUNTER) >= 0) {
                    return -1;
                }
                long counter = ++txCounter;

                // Build 10-byte AAD header: version(1) + type(1) + counter(8 BE)
                outWireBuf[0] = Protocol.WIFI_CRYPTO_VERSION;
                outWireBuf[1] = type;
                writeBe64(outWireBuf, 2, counter);

                // Build 12-byte GCM nonce: directionSalt(4) + counter(8 BE)
                byte[] salt = watchToPc ? w2pSalt : p2wSalt;
                SecretKeySpec keySpec = watchToPc ? w2pKeySpec : p2wKeySpec;
                System.arraycopy(salt, 0, txNonce, 0, Protocol.WIFI_CRYPTO_SALT_LEN);
                writeBe64(txNonce, Protocol.WIFI_CRYPTO_SALT_LEN, counter);

                // Build plaintext: flags(1) + batt(1) + srKhz(1) + seq(2 BE) + payload
                byte[] plainBuf = (plainLen <= txPlainBuf.length) ? txPlainBuf : new byte[plainLen];
                plainBuf[0] = flags;
                plainBuf[1] = battery;
                plainBuf[2] = srKhz;
                plainBuf[3] = (byte) ((seq >>> 8) & 0xFF);
                plainBuf[4] = (byte) (seq & 0xFF);
                if (payloadLen > 0 && payload != null) {
                    System.arraycopy(payload, payloadOff, plainBuf, Protocol.WIFI_CRYPTO_INNER_HEADER_LEN, payloadLen);
                }

                try {
                    txCipher.init(Cipher.ENCRYPT_MODE, keySpec, new GCMParameterSpec(128, txNonce));
                    txCipher.updateAAD(outWireBuf, 0, Protocol.WIFI_CRYPTO_HEADER_LEN);
                    int written = txCipher.doFinal(plainBuf, 0, plainLen, outWireBuf, Protocol.WIFI_CRYPTO_HEADER_LEN);
                    return Protocol.WIFI_CRYPTO_HEADER_LEN + written;
                } catch (GeneralSecurityException e) {
                    return -1;
                }
            }
        }

        /**
         * Decrypts and authenticates a PC -> Watch UDP datagram.
         * Drops unencrypted, malformed, tampered, or replayed packets.
         */
        public boolean decryptDownlink(byte[] wireBuf, int wireLen, DecryptedPacket out) {
            return decryptDirectional(false, wireBuf, wireLen, out);
        }

        /**
         * Decrypts and authenticates a Watch -> PC UDP datagram (for symmetric testing in JVM).
         */
        public boolean decryptUplinkForTest(byte[] wireBuf, int wireLen, DecryptedPacket out) {
            return decryptDirectional(true, wireBuf, wireLen, out);
        }

        private boolean decryptDirectional(boolean watchToPc, byte[] wireBuf, int wireLen, DecryptedPacket out) {
            if (closed || wireBuf == null || out == null || wireLen < Protocol.WIFI_CRYPTO_MIN_PACKET_LEN
                    || wireLen > wireBuf.length) {
                return false;
            }
            if (wireBuf[0] != Protocol.WIFI_CRYPTO_VERSION) {
                return false;
            }
            byte type = wireBuf[1];
            if (!isValidWifiPacketType(type, watchToPc)) {
                return false;
            }
            int ctAndTagLen = wireLen - Protocol.WIFI_CRYPTO_HEADER_LEN;
            int plainLen = ctAndTagLen - Protocol.WIFI_CRYPTO_TAG_LEN;
            int payloadLen = plainLen - Protocol.WIFI_CRYPTO_INNER_HEADER_LEN;
            if (payloadLen < 0 || payloadLen > out.payload.length) {
                return false;
            }
            long counter = readBe64(wireBuf, 2);

            synchronized (rxLock) {
                if (closed || !rxReplay.wouldAccept(counter)) {
                    return false;
                }

                byte[] salt = watchToPc ? w2pSalt : p2wSalt;
                SecretKeySpec keySpec = watchToPc ? w2pKeySpec : p2wKeySpec;
                System.arraycopy(salt, 0, rxNonce, 0, Protocol.WIFI_CRYPTO_SALT_LEN);
                writeBe64(rxNonce, Protocol.WIFI_CRYPTO_SALT_LEN, counter);

                byte[] plainBuf = (plainLen <= rxPlainBuf.length) ? rxPlainBuf : new byte[plainLen];
                try {
                    rxCipher.init(Cipher.DECRYPT_MODE, keySpec, new GCMParameterSpec(128, rxNonce));
                    rxCipher.updateAAD(wireBuf, 0, Protocol.WIFI_CRYPTO_HEADER_LEN);
                    int decLen = rxCipher.doFinal(wireBuf, Protocol.WIFI_CRYPTO_HEADER_LEN, ctAndTagLen, plainBuf, 0);
                    if (decLen != plainLen) {
                        return false;
                    }
                } catch (GeneralSecurityException e) {
                    return false;
                }

                // Advance anti-replay window ONLY after GCM authentication tag succeeded
                rxReplay.accept(counter);

                out.type = type;
                out.flags = plainBuf[0];
                out.battery = plainBuf[1];
                out.srKhz = plainBuf[2];
                out.seq = ((plainBuf[3] & 0xFF) << 8) | (plainBuf[4] & 0xFF);
                out.counter = counter;
                out.payloadLen = payloadLen;
                if (payloadLen > 0) {
                    System.arraycopy(plainBuf, Protocol.WIFI_CRYPTO_INNER_HEADER_LEN, out.payload, 0, payloadLen);
                }
                return true;
            }
        }
    }

    static void writeBe64(byte[] buf, int off, long val) {
        buf[off] = (byte) ((val >>> 56) & 0xFF);
        buf[off + 1] = (byte) ((val >>> 48) & 0xFF);
        buf[off + 2] = (byte) ((val >>> 40) & 0xFF);
        buf[off + 3] = (byte) ((val >>> 32) & 0xFF);
        buf[off + 4] = (byte) ((val >>> 24) & 0xFF);
        buf[off + 5] = (byte) ((val >>> 16) & 0xFF);
        buf[off + 6] = (byte) ((val >>> 8) & 0xFF);
        buf[off + 7] = (byte) (val & 0xFF);
    }

    static long readBe64(byte[] buf, int off) {
        return ((long) (buf[off] & 0xFF) << 56)
                | ((long) (buf[off + 1] & 0xFF) << 48)
                | ((long) (buf[off + 2] & 0xFF) << 40)
                | ((long) (buf[off + 3] & 0xFF) << 32)
                | ((long) (buf[off + 4] & 0xFF) << 24)
                | ((long) (buf[off + 5] & 0xFF) << 16)
                | ((long) (buf[off + 6] & 0xFF) << 8)
                | ((long) (buf[off + 7] & 0xFF));
    }

    /** Returns a short non-secret fingerprint (first 8 hex chars of SHA-256) for UI/logs; never exposes the key. */
    public static String keyFingerprint(byte[] psk) {
        if (psk == null || psk.length != Protocol.WIFI_CRYPTO_KEY_LEN) {
            return "";
        }
        try {
            MessageDigest md = MessageDigest.getInstance("SHA-256");
            byte[] digest = md.digest(psk);
            return toHex(Arrays.copyOf(digest, 4)).toUpperCase(Locale.US);
        } catch (GeneralSecurityException e) {
            return "PAIRED";
        }
    }
}
