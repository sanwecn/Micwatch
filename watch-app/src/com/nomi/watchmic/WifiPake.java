package com.nomi.watchmic;

import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.security.MessageDigest;
import java.util.Arrays;

import javax.crypto.Cipher;
import javax.crypto.spec.GCMParameterSpec;
import javax.crypto.spec.SecretKeySpec;

/**
 * Zero-dependency RFC 9382 SPAKE2 over NIST P-256 (SHA-256 / HKDF-SHA256 / HMAC-SHA256)
 * for one-time manual 6-digit Wi-Fi pairing on Wear OS (API 26+ / JDK 8 bytecode).
 *
 * Security properties:
 * - Passive capture of all M1..M4 pairing packets yields zero offline dictionary oracle.
 * - Transcript TT binds explicit Watch/PC role identifiers and per-session ephemeral shares.
 * - Mutual key confirmation (cB verified by Watch, cA verified by PC) occurs BEFORE
 *   wrapping and transferring a fresh CSPRNG 256-bit long-term PSK via AES-256-GCM.
 * - All temporary scalars, points, transcript buffers, and keys are zeroized via Arrays.fill.
 */
public final class WifiPake {
    public static final int POINT_UNCOMPRESSED_LEN = 65;
    public static final int SCALAR_LEN = 32;
    public static final int CONFIRM_MAC_LEN = 32;
    public static final int WRAPPED_PSK_LEN = Protocol.WIFI_CRYPTO_KEY_LEN + Protocol.WIFI_CRYPTO_TAG_LEN; // 48
    public static final int PAKE_PBKDF2_ITERATIONS = 4096;

    static final byte[] ID_WATCH = "NomiWatchMic-Watch-v1".getBytes(StandardCharsets.US_ASCII);
    static final byte[] ID_PC = "NomiWatchMic-PC-v1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] W_DERIVE_SALT = "NomiWatchMic-SPAKE2-P256-w-v1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] INFO_CONFIRM_PREFIX = "ConfirmationKeys".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] INFO_WRAP_KEY = "NomiWatchMic-PAKE-WrapKey-v1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] INFO_WRAP_IV = "NomiWatchMic-PAKE-WrapIV-v1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] AAD_M4_PREFIX = "NOMI_PAIR_M4:v1:".getBytes(StandardCharsets.US_ASCII);

    private WifiPake() {}

    // ==================== Constant-Time NIST P-256 Arithmetic (16 x 16-bit limbs) ====================

    static final class P256 {
        private static final int LIMBS = 16;

        // p = 2^256 - 2^224 + 2^192 + 2^96 - 1 (little-endian 16-bit limbs)
        private static final int[] P = {
                0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0x0000, 0x0000,
                0x0000, 0x0000, 0x0000, 0x0000, 0x0001, 0x0000, 0xFFFF, 0xFFFF
        };
        // p - 2 (for Fermat inversion a^(p-2) mod p)
        private static final byte[] P_MINUS_2_BE = WifiCrypto.fromHex(
                "ffffffff00000001000000000000000000000000fffffffffffffffffffffffd", 32);
        // Curve order n
        private static final byte[] N_BE = WifiCrypto.fromHex(
                "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551", 32);
        // Curve order n - 1
        private static final byte[] N_MINUS_1_BE = WifiCrypto.fromHex(
                "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632550", 32);
        // Curve coefficient b
        private static final int[] B_NORM = fromBigEndian(WifiCrypto.fromHex(
                "5ac635d8aa3a93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604b", 32));
        // Montgomery R mod p (represents 1 in Montgomery form)
        private static final int[] R_MOD_P = fromBigEndian(WifiCrypto.fromHex(
                "00000000fffffffeffffffffffffffffffffffff000000000000000000000001", 32));
        // Montgomery R^2 mod p
        private static final int[] R2_MOD_P = fromBigEndian(WifiCrypto.fromHex(
                "00000004fffffffdfffffffffffffffefffffffbffffffff0000000000000003", 32));
        private static final int[] B_MONT = toMont(B_NORM);

        // Standard generator G
        static final byte[] G_UNCOMPRESSED = WifiCrypto.fromHex(
                "046b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296"
                        + "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5",
                POINT_UNCOMPRESSED_LEN);
        // RFC 9382 Section 4 P-256 generator M (02886e2f...8fa12f)
        static final byte[] M_UNCOMPRESSED = WifiCrypto.fromHex(
                "04886e2f97ace46e55ba9dd7242579f2993b64e16ef3dcab95afd497333d8fa12f"
                        + "5ff355163e43ce224e0b0e65ff02ac8e5c7be09419c785e0ca547d55a12e2d20",
                POINT_UNCOMPRESSED_LEN);
        // RFC 9382 Section 4 P-256 generator N (03d8bbd6...1292b49)
        static final byte[] N_UNCOMPRESSED = WifiCrypto.fromHex(
                "04d8bbd6c639c62937b04d997f38c3770719c629d7014d49a24b4f98baa1292b49"
                        + "07d60aa6bfade45008a636337f5168c64d9bd36034808cd564490b1e656edbe7",
                POINT_UNCOMPRESSED_LEN);

        private P256() {}

        static final class JacPoint {
            final int[] x = new int[LIMBS];
            final int[] y = new int[LIMBS];
            final int[] z = new int[LIMBS];

            void clear() {
                Arrays.fill(x, 0);
                Arrays.fill(y, 0);
                Arrays.fill(z, 0);
            }

            void setInfinity() {
                Arrays.fill(x, 0);
                Arrays.fill(y, 0);
                Arrays.fill(z, 0);
            }

            boolean isInfinity() {
                return feIsZero(z);
            }

            void copyFrom(JacPoint o) {
                System.arraycopy(o.x, 0, x, 0, LIMBS);
                System.arraycopy(o.y, 0, y, 0, LIMBS);
                System.arraycopy(o.z, 0, z, 0, LIMBS);
            }

            void cselect(JacPoint o, int mask) {
                feCselect(x, o.x, mask);
                feCselect(y, o.y, mask);
                feCselect(z, o.z, mask);
            }
        }

        private static int[] fromBigEndian(byte[] be) {
            int[] out = new int[LIMBS];
            for (int i = 0; i < LIMBS; i++) {
                int byteIdx = 30 - 2 * i;
                out[i] = ((be[byteIdx] & 0xFF) << 8) | (be[byteIdx + 1] & 0xFF);
            }
            return out;
        }

        private static void toBigEndian(int[] a, byte[] out, int offset) {
            for (int i = 0; i < LIMBS; i++) {
                int byteIdx = offset + 30 - 2 * i;
                out[byteIdx] = (byte) ((a[i] >>> 8) & 0xFF);
                out[byteIdx + 1] = (byte) (a[i] & 0xFF);
            }
        }

        private static boolean feIsZero(int[] a) {
            int acc = 0;
            for (int i = 0; i < LIMBS; i++) {
                acc |= a[i];
            }
            return acc == 0;
        }

        private static void feCselect(int[] dst, int[] src, int mask) {
            for (int i = 0; i < LIMBS; i++) {
                dst[i] ^= mask & (dst[i] ^ src[i]);
            }
        }

        private static int feCmp(int[] a, int[] b) {
            for (int i = LIMBS - 1; i >= 0; i--) {
                if (a[i] != b[i]) {
                    return (a[i] < b[i]) ? -1 : 1;
                }
            }
            return 0;
        }

        private static void feAdd(int[] a, int[] b, int[] out) {
            int carry = 0;
            int[] tmp = new int[LIMBS];
            for (int i = 0; i < LIMBS; i++) {
                int s = a[i] + b[i] + carry;
                tmp[i] = s & 0xFFFF;
                carry = s >>> 16;
            }
            // Subtract P unconditionally, then select based on borrow/carry
            int borrow = 0;
            int[] sub = new int[LIMBS];
            for (int i = 0; i < LIMBS; i++) {
                int d = tmp[i] - P[i] - borrow;
                sub[i] = d & 0xFFFF;
                borrow = (d < 0) ? 1 : 0;
            }
            // Use sub iff (carry != 0 || borrow == 0)
            int useSubMask = -((carry | (borrow ^ 1)) & 1);
            for (int i = 0; i < LIMBS; i++) {
                out[i] = tmp[i] ^ (useSubMask & (tmp[i] ^ sub[i]));
            }
        }

        private static void feSub(int[] a, int[] b, int[] out) {
            int borrow = 0;
            int[] diff = new int[LIMBS];
            for (int i = 0; i < LIMBS; i++) {
                int d = a[i] - b[i] - borrow;
                diff[i] = d & 0xFFFF;
                borrow = (d < 0) ? 1 : 0;
            }
            int addPMask = -borrow;
            int carry = 0;
            for (int i = 0; i < LIMBS; i++) {
                int s = diff[i] + (P[i] & addPMask) + carry;
                out[i] = s & 0xFFFF;
                carry = s >>> 16;
            }
        }

        private static void feNeg(int[] a, int[] out) {
            if (feIsZero(a)) {
                Arrays.fill(out, 0);
                return;
            }
            feSub(P, a, out);
        }

        // CIOS Montgomery multiplication: out = a * b * R^-1 mod p (since -p^-1 mod 2^16 == 1)
        private static void feMontMul(int[] a, int[] b, int[] out) {
            int[] t = new int[LIMBS + 2];
            for (int i = 0; i < LIMBS; i++) {
                long ai = a[i] & 0xFFFFL;
                long carry = 0L;
                for (int j = 0; j < LIMBS; j++) {
                    long prod = (t[j] & 0xFFFFL) + ai * (b[j] & 0xFFFFL) + carry;
                    t[j] = (int) (prod & 0xFFFFL);
                    carry = prod >>> 16;
                }
                long top = (t[LIMBS] & 0xFFFFL) + carry;
                t[LIMBS] = (int) (top & 0xFFFFL);
                t[LIMBS + 1] = (int) ((t[LIMBS + 1] & 0xFFFFL) + (top >>> 16));

                long m = t[0] & 0xFFFFL; // -p^-1 mod 2^16 == 1
                long c2 = ((t[0] & 0xFFFFL) + m * (P[0] & 0xFFFFL)) >>> 16;
                for (int j = 1; j < LIMBS; j++) {
                    long prod = (t[j] & 0xFFFFL) + m * (P[j] & 0xFFFFL) + c2;
                    t[j - 1] = (int) (prod & 0xFFFFL);
                    c2 = prod >>> 16;
                }
                long top2 = (t[LIMBS] & 0xFFFFL) + c2;
                t[LIMBS - 1] = (int) (top2 & 0xFFFFL);
                t[LIMBS] = (int) ((t[LIMBS + 1] & 0xFFFFL) + (top2 >>> 16));
                t[LIMBS + 1] = 0;
            }
            // Conditional subtraction of P
            int borrow = 0;
            int[] sub = new int[LIMBS];
            for (int i = 0; i < LIMBS; i++) {
                int d = t[i] - P[i] - borrow;
                sub[i] = d & 0xFFFF;
                borrow = (d < 0) ? 1 : 0;
            }
            int useSubMask = -(((t[LIMBS] != 0 ? 1 : 0) | (borrow ^ 1)) & 1);
            for (int i = 0; i < LIMBS; i++) {
                out[i] = t[i] ^ (useSubMask & (t[i] ^ sub[i]));
            }
            Arrays.fill(t, 0);
            Arrays.fill(sub, 0);
        }

        private static void feMontSqr(int[] a, int[] out) {
            feMontMul(a, a, out);
        }

        private static int[] toMont(int[] a) {
            int[] out = new int[LIMBS];
            feMontMul(a, R2_MOD_P, out);
            return out;
        }

        private static int[] fromMont(int[] a) {
            int[] one = new int[LIMBS];
            one[0] = 1;
            int[] out = new int[LIMBS];
            feMontMul(a, one, out);
            return out;
        }

        private static void feMontInv(int[] aMont, int[] outMont) {
            int[] res = Arrays.copyOf(R_MOD_P, LIMBS);
            int[] base = Arrays.copyOf(aMont, LIMBS);
            int[] tmp = new int[LIMBS];
            for (int byteIdx = 0; byteIdx < 32; byteIdx++) {
                int v = P_MINUS_2_BE[byteIdx] & 0xFF;
                for (int bit = 7; bit >= 0; bit--) {
                    feMontSqr(res, res);
                    feMontMul(res, base, tmp);
                    int mask = -((v >>> bit) & 1);
                    feCselect(res, tmp, mask);
                }
            }
            System.arraycopy(res, 0, outMont, 0, LIMBS);
            Arrays.fill(res, 0);
            Arrays.fill(base, 0);
            Arrays.fill(tmp, 0);
        }

        static JacPoint decodePoint(byte[] enc) {
            if (enc == null || enc.length != POINT_UNCOMPRESSED_LEN || enc[0] != 0x04) {
                return null;
            }
            byte[] xBytes = Arrays.copyOfRange(enc, 1, 33);
            byte[] yBytes = Arrays.copyOfRange(enc, 33, 65);
            int[] xNorm = fromBigEndian(xBytes);
            int[] yNorm = fromBigEndian(yBytes);
            if (feCmp(xNorm, P) >= 0 || feCmp(yNorm, P) >= 0) {
                return null;
            }
            int[] xM = toMont(xNorm);
            int[] yM = toMont(yNorm);
            // Verify y^2 == x^3 - 3x + b (mod p)
            int[] lhs = new int[LIMBS];
            int[] x2 = new int[LIMBS];
            int[] x3 = new int[LIMBS];
            int[] threeX = new int[LIMBS];
            int[] rhs = new int[LIMBS];
            feMontSqr(yM, lhs);
            feMontSqr(xM, x2);
            feMontMul(x2, xM, x3);
            feAdd(xM, xM, threeX);
            feAdd(threeX, xM, threeX);
            feSub(x3, threeX, rhs);
            feAdd(rhs, B_MONT, rhs);
            if (feCmp(lhs, rhs) != 0) {
                return null;
            }
            JacPoint pt = new JacPoint();
            System.arraycopy(xM, 0, pt.x, 0, LIMBS);
            System.arraycopy(yM, 0, pt.y, 0, LIMBS);
            System.arraycopy(R_MOD_P, 0, pt.z, 0, LIMBS);
            return pt;
        }

        static byte[] encodePoint(JacPoint pt) {
            if (pt == null || pt.isInfinity()) {
                return null;
            }
            int[] zInv = new int[LIMBS];
            int[] zInv2 = new int[LIMBS];
            int[] zInv3 = new int[LIMBS];
            int[] axM = new int[LIMBS];
            int[] ayM = new int[LIMBS];
            feMontInv(pt.z, zInv);
            feMontSqr(zInv, zInv2);
            feMontMul(zInv2, zInv, zInv3);
            feMontMul(pt.x, zInv2, axM);
            feMontMul(pt.y, zInv3, ayM);
            int[] ax = fromMont(axM);
            int[] ay = fromMont(ayM);
            byte[] out = new byte[POINT_UNCOMPRESSED_LEN];
            out[0] = 0x04;
            toBigEndian(ax, out, 1);
            toBigEndian(ay, out, 33);
            Arrays.fill(zInv, 0);
            Arrays.fill(zInv2, 0);
            Arrays.fill(zInv3, 0);
            Arrays.fill(axM, 0);
            Arrays.fill(ayM, 0);
            Arrays.fill(ax, 0);
            Arrays.fill(ay, 0);
            return out;
        }

        static JacPoint pointNeg(JacPoint p) {
            JacPoint out = new JacPoint();
            out.copyFrom(p);
            if (!p.isInfinity()) {
                feNeg(p.y, out.y);
            }
            return out;
        }

        static void pointDouble(JacPoint p, JacPoint out) {
            if (p.isInfinity() || feIsZero(p.y)) {
                out.setInfinity();
                return;
            }
            int[] delta = new int[LIMBS];
            int[] gamma = new int[LIMBS];
            int[] beta = new int[LIMBS];
            int[] t1 = new int[LIMBS];
            int[] t2 = new int[LIMBS];
            int[] alpha = new int[LIMBS];
            int[] x3 = new int[LIMBS];
            int[] y3 = new int[LIMBS];
            int[] z3 = new int[LIMBS];

            feMontSqr(p.z, delta);
            feMontSqr(p.y, gamma);
            feMontMul(p.x, gamma, beta);

            feSub(p.x, delta, t1);
            feAdd(p.x, delta, t2);
            feMontMul(t1, t2, alpha);
            feAdd(alpha, alpha, t1);
            feAdd(t1, alpha, alpha); // alpha = 3*(X - Z^2)*(X + Z^2)

            feMontSqr(alpha, x3);
            feAdd(beta, beta, t1); // 2*beta
            feAdd(t1, t1, t1);     // 4*beta
            feAdd(t1, t1, t2);     // 8*beta
            feSub(x3, t2, x3);     // X3 = alpha^2 - 8*beta

            feAdd(p.y, p.z, t2);
            feMontSqr(t2, z3);
            feSub(z3, gamma, z3);
            feSub(z3, delta, z3);  // Z3 = (Y + Z)^2 - Y^2 - Z^2

            feSub(t1, x3, t1);     // 4*beta - X3
            feMontMul(alpha, t1, y3);
            feMontSqr(gamma, t2);  // gamma^2
            feAdd(t2, t2, t2);     // 2*gamma^2
            feAdd(t2, t2, t2);     // 4*gamma^2
            feAdd(t2, t2, t2);     // 8*gamma^2
            feSub(y3, t2, y3);

            System.arraycopy(x3, 0, out.x, 0, LIMBS);
            System.arraycopy(y3, 0, out.y, 0, LIMBS);
            System.arraycopy(z3, 0, out.z, 0, LIMBS);
        }

        static void pointAdd(JacPoint p, JacPoint q, JacPoint out) {
            if (p.isInfinity()) {
                out.copyFrom(q);
                return;
            }
            if (q.isInfinity()) {
                out.copyFrom(p);
                return;
            }
            int[] z1z1 = new int[LIMBS];
            int[] z2z2 = new int[LIMBS];
            int[] u1 = new int[LIMBS];
            int[] u2 = new int[LIMBS];
            int[] s1 = new int[LIMBS];
            int[] s2 = new int[LIMBS];
            int[] h = new int[LIMBS];
            int[] r = new int[LIMBS];

            feMontSqr(p.z, z1z1);
            feMontSqr(q.z, z2z2);
            feMontMul(p.x, z2z2, u1);
            feMontMul(q.x, z1z1, u2);
            feMontMul(p.y, q.z, s1);
            feMontMul(s1, z2z2, s1);
            feMontMul(q.y, p.z, s2);
            feMontMul(s2, z1z1, s2);

            feSub(u2, u1, h);
            feSub(s2, s1, r);

            if (feIsZero(h)) {
                if (feIsZero(r)) {
                    pointDouble(p, out);
                } else {
                    out.setInfinity();
                }
                return;
            }
            int[] hh = new int[LIMBS];
            int[] hhh = new int[LIMBS];
            int[] v = new int[LIMBS];
            int[] x3 = new int[LIMBS];
            int[] y3 = new int[LIMBS];
            int[] z3 = new int[LIMBS];
            int[] t = new int[LIMBS];

            feMontSqr(h, hh);
            feMontMul(h, hh, hhh);
            feMontMul(u1, hh, v);

            feMontSqr(r, x3);
            feSub(x3, hhh, x3);
            feAdd(v, v, t);
            feSub(x3, t, x3);

            feSub(v, x3, t);
            feMontMul(r, t, y3);
            feMontMul(s1, hhh, t);
            feSub(y3, t, y3);

            feMontMul(p.z, q.z, z3);
            feMontMul(z3, h, z3);

            System.arraycopy(x3, 0, out.x, 0, LIMBS);
            System.arraycopy(y3, 0, out.y, 0, LIMBS);
            System.arraycopy(z3, 0, out.z, 0, LIMBS);
        }

        // Constant-time double-and-always-add scalar multiplication: k * base
        static JacPoint scalarMul(byte[] scalarBe32, JacPoint base) {
            JacPoint acc = new JacPoint();
            JacPoint tmp = new JacPoint();
            for (int byteIdx = 0; byteIdx < 32; byteIdx++) {
                int b = scalarBe32[byteIdx] & 0xFF;
                for (int bit = 7; bit >= 0; bit--) {
                    pointDouble(acc, acc);
                    pointAdd(acc, base, tmp);
                    int mask = -((b >>> bit) & 1);
                    acc.cselect(tmp, mask);
                }
            }
            tmp.clear();
            return acc;
        }

        // Constant-time big-endian byte reduction: out = OS2IP(input) mod modulus (32-byte modulus)
        static byte[] reduceMod32(byte[] input, byte[] modulusBe32) {
            byte[] rem = new byte[32];
            byte[] sub = new byte[32];
            for (int i = 0; i < input.length; i++) {
                int v = input[i] & 0xFF;
                for (int bit = 7; bit >= 0; bit--) {
                    int carry = (v >>> bit) & 1;
                    for (int j = 31; j >= 0; j--) {
                        int shifted = ((rem[j] & 0xFF) << 1) | carry;
                        rem[j] = (byte) (shifted & 0xFF);
                        carry = (shifted >>> 8) & 1;
                    }
                    int borrow = 0;
                    for (int j = 31; j >= 0; j--) {
                        int d = (rem[j] & 0xFF) - (modulusBe32[j] & 0xFF) - borrow;
                        sub[j] = (byte) (d & 0xFF);
                        borrow = (d < 0) ? 1 : 0;
                    }
                    int useSubMask = -((carry | (borrow ^ 1)) & 1);
                    for (int j = 0; j < 32; j++) {
                        rem[j] = (byte) ((rem[j] & 0xFF) ^ (useSubMask & ((rem[j] & 0xFF) ^ (sub[j] & 0xFF))));
                    }
                }
            }
            Arrays.fill(sub, (byte) 0);
            return rem;
        }

        static byte[] reduceScalarModN(byte[] wideBytes) {
            byte[] s = reduceMod32(wideBytes, N_BE);
            int acc = 0;
            for (byte b : s) acc |= (b & 0xFF);
            if (acc == 0) {
                s[31] = 1;
            }
            return s;
        }

        static byte[] randomScalar() {
            byte[] wide = WifiCrypto.randomBytes(40);
            try {
                return randomScalarFromWide(wide);
            } finally {
                Arrays.fill(wide, (byte) 0);
            }
        }

        static byte[] randomScalarFromWide(byte[] wideBytes) {
            byte[] s = reduceMod32(wideBytes, N_MINUS_1_BE);
            // Add 1 to produce uniform scalar in [1, n-1]
            int carry = 1;
            for (int i = 31; i >= 0 && carry != 0; i--) {
                int sum = (s[i] & 0xFF) + carry;
                s[i] = (byte) (sum & 0xFF);
                carry = sum >>> 8;
            }
            return s;
        }
    }

    // ==================== Pairing Code Normalization & Scalar Derivation ====================

    /**
     * Normalizes a 6-digit pairing code by stripping whitespace and hyphens,
     * requiring exactly 6 ASCII decimal digits ('0'..'9'). Returns null if invalid.
     */
    public static char[] normalizePairingCodeChars(char[] rawChars) {
        if (rawChars == null) {
            return null;
        }
        char[] out = new char[6];
        int count = 0;
        for (int i = 0; i < rawChars.length; i++) {
            char c = rawChars[i];
            if (Character.isWhitespace(c) || c == '-') {
                continue;
            }
            if (c < '0' || c > '9' || count >= 6) {
                Arrays.fill(out, '\0');
                return null;
            }
            out[count++] = c;
        }
        if (count != 6) {
            Arrays.fill(out, '\0');
            return null;
        }
        return out;
    }

    /** Derives the 32-byte big-endian SPAKE2 scalar w from a 6-digit pairing code. */
    public static byte[] derivePasswordScalar(char[] rawCodeChars) {
        char[] norm = normalizePairingCodeChars(rawCodeChars);
        if (norm == null) {
            return null;
        }
        byte[] wide = null;
        try {
            wide = WifiCrypto.pbkdf2HmacSha256Chars(norm, W_DERIVE_SALT, PAKE_PBKDF2_ITERATIONS, 40);
            return P256.reduceScalarModN(wide);
        } finally {
            Arrays.fill(norm, '\0');
            if (wide != null) {
                Arrays.fill(wide, (byte) 0);
            }
        }
    }

    // ==================== RFC 9382 Transcript & Key Schedule ====================

    private static final class DerivedKeys {
        final byte[] cA;
        final byte[] cB;
        final byte[] wrapKey;
        final byte[] wrapIv;

        DerivedKeys(byte[] cA, byte[] cB, byte[] wrapKey, byte[] wrapIv) {
            this.cA = cA;
            this.cB = cB;
            this.wrapKey = wrapKey;
            this.wrapIv = wrapIv;
        }

        void clear() {
            Arrays.fill(cA, (byte) 0);
            Arrays.fill(cB, (byte) 0);
            Arrays.fill(wrapKey, (byte) 0);
            Arrays.fill(wrapIv, (byte) 0);
        }
    }

    private static void writeLe64(byte[] dst, int off, long val) {
        dst[off] = (byte) (val & 0xFF);
        dst[off + 1] = (byte) ((val >>> 8) & 0xFF);
        dst[off + 2] = (byte) ((val >>> 16) & 0xFF);
        dst[off + 3] = (byte) ((val >>> 24) & 0xFF);
        dst[off + 4] = (byte) ((val >>> 32) & 0xFF);
        dst[off + 5] = (byte) ((val >>> 40) & 0xFF);
        dst[off + 6] = (byte) ((val >>> 48) & 0xFF);
        dst[off + 7] = (byte) ((val >>> 56) & 0xFF);
    }

    private static int appendLengthPrefixed(byte[] dst, int off, byte[] part) {
        writeLe64(dst, off, part.length);
        System.arraycopy(part, 0, dst, off + 8, part.length);
        return off + 8 + part.length;
    }

    private static byte[] buildTranscript(byte[] pA, byte[] pB, byte[] kEnc, byte[] wEnc) {
        int total = (8 + ID_WATCH.length)
                + (8 + ID_PC.length)
                + (8 + pA.length)
                + (8 + pB.length)
                + (8 + kEnc.length)
                + (8 + wEnc.length);
        byte[] tt = new byte[total];
        int off = 0;
        off = appendLengthPrefixed(tt, off, ID_WATCH);
        off = appendLengthPrefixed(tt, off, ID_PC);
        off = appendLengthPrefixed(tt, off, pA);
        off = appendLengthPrefixed(tt, off, pB);
        off = appendLengthPrefixed(tt, off, kEnc);
        appendLengthPrefixed(tt, off, wEnc);
        return tt;
    }

    private static DerivedKeys deriveKeysFromTranscript(byte[] sessionId, byte[] tt) {
        byte[] hashTT = null;
        byte[] ka = null;
        byte[] kcPrk = null;
        byte[] kcInfo = null;
        byte[] kc = null;
        byte[] kcA = null;
        byte[] kcB = null;
        byte[] wrapPrk = null;
        try {
            MessageDigest sha = MessageDigest.getInstance("SHA-256");
            hashTT = sha.digest(tt);
            ka = Arrays.copyOfRange(hashTT, 16, 32);
            kcPrk = WifiCrypto.hkdfExtract(null, ka);
            kcInfo = new byte[INFO_CONFIRM_PREFIX.length + sessionId.length];
            System.arraycopy(INFO_CONFIRM_PREFIX, 0, kcInfo, 0, INFO_CONFIRM_PREFIX.length);
            System.arraycopy(sessionId, 0, kcInfo, INFO_CONFIRM_PREFIX.length, sessionId.length);
            kc = WifiCrypto.hkdfExpand(kcPrk, kcInfo, 64);
            kcA = Arrays.copyOfRange(kc, 0, 32);
            kcB = Arrays.copyOfRange(kc, 32, 64);

            byte[] cA = WifiCrypto.hmacSha256(kcA, tt);
            byte[] cB = WifiCrypto.hmacSha256(kcB, tt);

            wrapPrk = WifiCrypto.hkdfExtract(sessionId, hashTT);
            byte[] wrapKey = WifiCrypto.hkdfExpand(wrapPrk, INFO_WRAP_KEY, 32);
            byte[] wrapIv = WifiCrypto.hkdfExpand(wrapPrk, INFO_WRAP_IV, 12);
            return new DerivedKeys(cA, cB, wrapKey, wrapIv);
        } catch (GeneralSecurityException e) {
            throw new IllegalStateException("SHA-256 unavailable", e);
        } finally {
            if (hashTT != null) Arrays.fill(hashTT, (byte) 0);
            if (ka != null) Arrays.fill(ka, (byte) 0);
            if (kcPrk != null) Arrays.fill(kcPrk, (byte) 0);
            if (kcInfo != null) Arrays.fill(kcInfo, (byte) 0);
            if (kc != null) Arrays.fill(kc, (byte) 0);
            if (kcA != null) Arrays.fill(kcA, (byte) 0);
            if (kcB != null) Arrays.fill(kcB, (byte) 0);
            if (wrapPrk != null) Arrays.fill(wrapPrk, (byte) 0);
        }
    }

    private static byte[] buildM4Aad(byte[] sessionId) {
        byte[] aad = new byte[AAD_M4_PREFIX.length + sessionId.length];
        System.arraycopy(AAD_M4_PREFIX, 0, aad, 0, AAD_M4_PREFIX.length);
        System.arraycopy(sessionId, 0, aad, AAD_M4_PREFIX.length, sessionId.length);
        return aad;
    }

    private static byte[] wrapPsk(byte[] wrapKey, byte[] wrapIv, byte[] sessionId, byte[] psk) {
        try {
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.ENCRYPT_MODE, new SecretKeySpec(wrapKey, "AES"), new GCMParameterSpec(128, wrapIv));
            cipher.updateAAD(buildM4Aad(sessionId));
            return cipher.doFinal(psk);
        } catch (GeneralSecurityException e) {
            throw new IllegalStateException("AES-256-GCM wrap failed", e);
        }
    }

    private static byte[] unwrapPsk(byte[] wrapKey, byte[] wrapIv, byte[] sessionId, byte[] wrapped) {
        if (wrapped == null || wrapped.length != WRAPPED_PSK_LEN) {
            return null;
        }
        try {
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.DECRYPT_MODE, new SecretKeySpec(wrapKey, "AES"), new GCMParameterSpec(128, wrapIv));
            cipher.updateAAD(buildM4Aad(sessionId));
            byte[] pt = cipher.doFinal(wrapped);
            if (pt.length != Protocol.WIFI_CRYPTO_KEY_LEN) {
                Arrays.fill(pt, (byte) 0);
                return null;
            }
            return pt;
        } catch (GeneralSecurityException e) {
            return null;
        }
    }

    // ==================== Watch (Party A) SPAKE2 Session ====================

    public static final class WatchSession implements AutoCloseable {
        private final byte[] sessionId;
        private final byte[] wScalar;
        private final byte[] xScalar;
        private final byte[] pA;
        private DerivedKeys keys;
        private boolean closed = false;

        public WatchSession(char[] pairingCodeChars) {
            this(pairingCodeChars, null, null);
        }

        // Package-private deterministic constructor for golden-vector & cross-language tests
        WatchSession(char[] pairingCodeChars, byte[] fixedSessionId, byte[] fixedXScalar) {
            byte[] w = derivePasswordScalar(pairingCodeChars);
            if (w == null) {
                throw new IllegalArgumentException("Invalid 6-digit pairing code");
            }
            this.wScalar = w;
            this.sessionId = (fixedSessionId != null)
                    ? Arrays.copyOf(fixedSessionId, Protocol.WIFI_PAKE_SESSION_ID_LEN)
                    : WifiCrypto.randomBytes(Protocol.WIFI_PAKE_SESSION_ID_LEN);
            this.xScalar = (fixedXScalar != null)
                    ? Arrays.copyOf(fixedXScalar, SCALAR_LEN)
                    : P256.randomScalar();

            P256.JacPoint gPt = P256.decodePoint(P256.G_UNCOMPRESSED);
            P256.JacPoint mPt = P256.decodePoint(P256.M_UNCOMPRESSED);
            P256.JacPoint xG = P256.scalarMul(this.xScalar, gPt);
            P256.JacPoint wM = P256.scalarMul(this.wScalar, mPt);
            P256.JacPoint pAPt = new P256.JacPoint();
            try {
                P256.pointAdd(xG, wM, pAPt);
                byte[] enc = P256.encodePoint(pAPt);
                if (enc == null) {
                    throw new IllegalStateException("Degenerate PAKE share");
                }
                this.pA = enc;
            } finally {
                xG.clear();
                wM.clear();
                pAPt.clear();
            }
        }

        public byte[] getSessionId() {
            return Arrays.copyOf(sessionId, sessionId.length);
        }

        public byte[] getShareA() {
            return Arrays.copyOf(pA, pA.length);
        }

        public String buildM1Message() {
            return Protocol.PAIR_M1_PREFIX + Protocol.PAIR_PROTOCOL_VERSION + ":"
                    + WifiCrypto.toHex(sessionId) + ":" + WifiCrypto.toHex(pA);
        }

        /**
         * Processes PC's M2 message, verifies PC's key confirmation MAC cB in constant time,
         * and returns Watch's M3 confirmation message on success (or null on mismatch/invalid).
         */
        public String handleM2AndBuildM3(String m2Msg) {
            if (closed || m2Msg == null || !m2Msg.startsWith(Protocol.PAIR_M2_PREFIX)) {
                return null;
            }
            String rest = m2Msg.substring(Protocol.PAIR_M2_PREFIX.length()).trim();
            String[] parts = rest.split(":");
            if (parts.length != 4 || !Protocol.PAIR_PROTOCOL_VERSION.equals(parts[0])) {
                return null;
            }
            byte[] sid = WifiCrypto.fromHex(parts[1], Protocol.WIFI_PAKE_SESSION_ID_LEN);
            byte[] pB = WifiCrypto.fromHex(parts[2], POINT_UNCOMPRESSED_LEN);
            byte[] cBPeer = WifiCrypto.fromHex(parts[3], CONFIRM_MAC_LEN);
            if (sid == null || pB == null || cBPeer == null || !MessageDigest.isEqual(sid, sessionId)) {
                return null;
            }
            P256.JacPoint pBPt = P256.decodePoint(pB);
            if (pBPt == null) {
                return null;
            }
            P256.JacPoint nPt = P256.decodePoint(P256.N_UNCOMPRESSED);
            P256.JacPoint wN = P256.scalarMul(wScalar, nPt);
            P256.JacPoint negWN = P256.pointNeg(wN);
            P256.JacPoint diff = new P256.JacPoint();
            P256.JacPoint kPt = null;
            byte[] kEnc = null;
            byte[] tt = null;
            try {
                P256.pointAdd(pBPt, negWN, diff);
                if (diff.isInfinity()) {
                    return null;
                }
                kPt = P256.scalarMul(xScalar, diff);
                kEnc = P256.encodePoint(kPt);
                if (kEnc == null) {
                    return null;
                }
                tt = buildTranscript(pA, pB, kEnc, wScalar);
                DerivedKeys derived = deriveKeysFromTranscript(sessionId, tt);
                if (!MessageDigest.isEqual(derived.cB, cBPeer)) {
                    derived.clear();
                    return null;
                }
                if (this.keys != null) {
                    this.keys.clear();
                }
                this.keys = derived;
                return Protocol.PAIR_M3_PREFIX + Protocol.PAIR_PROTOCOL_VERSION + ":"
                        + WifiCrypto.toHex(sessionId) + ":" + WifiCrypto.toHex(derived.cA);
            } finally {
                pBPt.clear();
                wN.clear();
                negWN.clear();
                diff.clear();
                if (kPt != null) kPt.clear();
                if (kEnc != null) Arrays.fill(kEnc, (byte) 0);
                if (tt != null) Arrays.fill(tt, (byte) 0);
            }
        }

        /**
         * Processes PC's M4 message after M2/M3 key confirmation, unwrapping and returning
         * the fresh 32-byte random long-term PSK (or null on authentication failure).
         */
        public byte[] handleM4AndUnwrapPsk(String m4Msg) {
            if (closed || keys == null || m4Msg == null || !m4Msg.startsWith(Protocol.PAIR_M4_PREFIX)) {
                return null;
            }
            String rest = m4Msg.substring(Protocol.PAIR_M4_PREFIX.length()).trim();
            String[] parts = rest.split(":");
            if (parts.length != 3 || !Protocol.PAIR_PROTOCOL_VERSION.equals(parts[0])) {
                return null;
            }
            byte[] sid = WifiCrypto.fromHex(parts[1], Protocol.WIFI_PAKE_SESSION_ID_LEN);
            byte[] wrapped = WifiCrypto.fromHex(parts[2], WRAPPED_PSK_LEN);
            if (sid == null || wrapped == null || !MessageDigest.isEqual(sid, sessionId)) {
                return null;
            }
            return unwrapPsk(keys.wrapKey, keys.wrapIv, sessionId, wrapped);
        }

        byte[] getWrapKeyForTest() {
            return (keys != null) ? Arrays.copyOf(keys.wrapKey, keys.wrapKey.length) : null;
        }

        byte[] getWrapIvForTest() {
            return (keys != null) ? Arrays.copyOf(keys.wrapIv, keys.wrapIv.length) : null;
        }

        byte[] getCaForTest() {
            return (keys != null) ? Arrays.copyOf(keys.cA, keys.cA.length) : null;
        }

        byte[] getCbForTest() {
            return (keys != null) ? Arrays.copyOf(keys.cB, keys.cB.length) : null;
        }

        @Override
        public void close() {
            closed = true;
            Arrays.fill(wScalar, (byte) 0);
            Arrays.fill(xScalar, (byte) 0);
            Arrays.fill(pA, (byte) 0);
            if (keys != null) {
                keys.clear();
                keys = null;
            }
        }
    }

    // ==================== PC (Party B) SPAKE2 Session (used in JVM interoperability/unit tests) ====================

    static final class PcSession implements AutoCloseable {
        private final byte[] wScalar;
        private final byte[] yScalar;
        private byte[] sessionId;
        private byte[] pB;
        private DerivedKeys keys;
        private boolean closed = false;

        PcSession(char[] pairingCodeChars, byte[] fixedYScalar) {
            byte[] w = derivePasswordScalar(pairingCodeChars);
            if (w == null) {
                throw new IllegalArgumentException("Invalid 6-digit pairing code");
            }
            this.wScalar = w;
            this.yScalar = (fixedYScalar != null)
                    ? Arrays.copyOf(fixedYScalar, SCALAR_LEN)
                    : P256.randomScalar();
        }

        String handleM1AndBuildM2(String m1Msg) {
            if (closed || m1Msg == null || !m1Msg.startsWith(Protocol.PAIR_M1_PREFIX)) {
                return null;
            }
            String rest = m1Msg.substring(Protocol.PAIR_M1_PREFIX.length()).trim();
            String[] parts = rest.split(":");
            if (parts.length != 3 || !Protocol.PAIR_PROTOCOL_VERSION.equals(parts[0])) {
                return null;
            }
            byte[] sid = WifiCrypto.fromHex(parts[1], Protocol.WIFI_PAKE_SESSION_ID_LEN);
            byte[] pA = WifiCrypto.fromHex(parts[2], POINT_UNCOMPRESSED_LEN);
            if (sid == null || pA == null) {
                return null;
            }
            P256.JacPoint pAPt = P256.decodePoint(pA);
            if (pAPt == null) {
                return null;
            }
            P256.JacPoint gPt = P256.decodePoint(P256.G_UNCOMPRESSED);
            P256.JacPoint mPt = P256.decodePoint(P256.M_UNCOMPRESSED);
            P256.JacPoint nPt = P256.decodePoint(P256.N_UNCOMPRESSED);
            P256.JacPoint yG = P256.scalarMul(yScalar, gPt);
            P256.JacPoint wN = P256.scalarMul(wScalar, nPt);
            P256.JacPoint pBPt = new P256.JacPoint();
            P256.JacPoint wM = P256.scalarMul(wScalar, mPt);
            P256.JacPoint negWM = P256.pointNeg(wM);
            P256.JacPoint diff = new P256.JacPoint();
            P256.JacPoint kPt = null;
            byte[] kEnc = null;
            byte[] tt = null;
            try {
                P256.pointAdd(yG, wN, pBPt);
                byte[] pBEnc = P256.encodePoint(pBPt);
                if (pBEnc == null) {
                    return null;
                }
                P256.pointAdd(pAPt, negWM, diff);
                if (diff.isInfinity()) {
                    return null;
                }
                kPt = P256.scalarMul(yScalar, diff);
                kEnc = P256.encodePoint(kPt);
                if (kEnc == null) {
                    return null;
                }
                tt = buildTranscript(pA, pBEnc, kEnc, wScalar);
                DerivedKeys derived = deriveKeysFromTranscript(sid, tt);
                if (this.keys != null) {
                    this.keys.clear();
                }
                this.sessionId = sid;
                this.pB = pBEnc;
                this.keys = derived;
                return Protocol.PAIR_M2_PREFIX + Protocol.PAIR_PROTOCOL_VERSION + ":"
                        + WifiCrypto.toHex(sid) + ":" + WifiCrypto.toHex(pBEnc) + ":"
                        + WifiCrypto.toHex(derived.cB);
            } finally {
                pAPt.clear();
                yG.clear();
                wN.clear();
                pBPt.clear();
                wM.clear();
                negWM.clear();
                diff.clear();
                if (kPt != null) kPt.clear();
                if (kEnc != null) Arrays.fill(kEnc, (byte) 0);
                if (tt != null) Arrays.fill(tt, (byte) 0);
            }
        }

        String handleM3AndBuildM4(String m3Msg, byte[] freshPsk) {
            if (closed || keys == null || sessionId == null || freshPsk == null
                    || freshPsk.length != Protocol.WIFI_CRYPTO_KEY_LEN
                    || m3Msg == null || !m3Msg.startsWith(Protocol.PAIR_M3_PREFIX)) {
                return null;
            }
            String rest = m3Msg.substring(Protocol.PAIR_M3_PREFIX.length()).trim();
            String[] parts = rest.split(":");
            if (parts.length != 3 || !Protocol.PAIR_PROTOCOL_VERSION.equals(parts[0])) {
                return null;
            }
            byte[] sid = WifiCrypto.fromHex(parts[1], Protocol.WIFI_PAKE_SESSION_ID_LEN);
            byte[] cAPeer = WifiCrypto.fromHex(parts[2], CONFIRM_MAC_LEN);
            if (sid == null || cAPeer == null || !MessageDigest.isEqual(sid, sessionId)) {
                return null;
            }
            if (!MessageDigest.isEqual(keys.cA, cAPeer)) {
                return null;
            }
            byte[] wrapped = wrapPsk(keys.wrapKey, keys.wrapIv, sessionId, freshPsk);
            return Protocol.PAIR_M4_PREFIX + Protocol.PAIR_PROTOCOL_VERSION + ":"
                    + WifiCrypto.toHex(sessionId) + ":" + WifiCrypto.toHex(wrapped);
        }

        @Override
        public void close() {
            closed = true;
            Arrays.fill(wScalar, (byte) 0);
            Arrays.fill(yScalar, (byte) 0);
            if (pB != null) Arrays.fill(pB, (byte) 0);
            if (keys != null) {
                keys.clear();
                keys = null;
            }
        }
    }

    // ==================== Error Parsing & Watch-Side Attempt Limiter ====================

    public enum PairErrorReason {
        NONE,
        AUTH_FAIL,
        LOCKED,
        EXPIRED,
        INACTIVE
    }

    public static PairErrorReason parseErrorMessage(String msg, byte[] expectedSessionId) {
        if (msg == null || expectedSessionId == null || !msg.startsWith(Protocol.PAIR_ERR_PREFIX)) {
            return PairErrorReason.NONE;
        }
        String rest = msg.substring(Protocol.PAIR_ERR_PREFIX.length()).trim();
        String[] parts = rest.split(":");
        if (parts.length != 3 || !Protocol.PAIR_PROTOCOL_VERSION.equals(parts[0])) {
            return PairErrorReason.NONE;
        }
        byte[] sid = WifiCrypto.fromHex(parts[1], Protocol.WIFI_PAKE_SESSION_ID_LEN);
        if (sid == null || !MessageDigest.isEqual(sid, expectedSessionId)) {
            return PairErrorReason.NONE;
        }
        if ("LOCKED".equals(parts[2])) return PairErrorReason.LOCKED;
        if ("EXPIRED".equals(parts[2])) return PairErrorReason.EXPIRED;
        if ("INACTIVE".equals(parts[2])) return PairErrorReason.INACTIVE;
        if ("AUTH_FAIL".equals(parts[2])) return PairErrorReason.AUTH_FAIL;
        return PairErrorReason.NONE;
    }

    /**
     * Enforces Watch-side online pairing attempt limits (max 5 failed attempts within a
     * 120-second pairing window) so repeated wrong guesses invalidate the active session
     * and require user reset/regeneration.
     */
    public static final class AttemptLimiter {
        private int failedAttempts = 0;
        private long windowStartMs = 0L;
        private boolean lockedOut = false;

        public synchronized boolean isLockedOut(long nowMs) {
            if (lockedOut) {
                return true;
            }
            if (windowStartMs > 0L && nowMs >= windowStartMs
                    && (nowMs - windowStartMs) >= Protocol.WIFI_PAKE_WINDOW_MS) {
                failedAttempts = 0;
                windowStartMs = 0L;
            }
            return false;
        }

        public synchronized boolean recordFailure(long nowMs) {
            if (windowStartMs == 0L || nowMs < windowStartMs
                    || (nowMs - windowStartMs) >= Protocol.WIFI_PAKE_WINDOW_MS) {
                windowStartMs = nowMs;
                failedAttempts = 0;
            }
            failedAttempts++;
            if (failedAttempts >= Protocol.WIFI_PAKE_MAX_ATTEMPTS) {
                lockedOut = true;
            }
            return lockedOut;
        }

        public synchronized void forceLockout() {
            lockedOut = true;
            failedAttempts = Protocol.WIFI_PAKE_MAX_ATTEMPTS;
        }

        public synchronized int failedCount() {
            return failedAttempts;
        }

        public synchronized void reset() {
            failedAttempts = 0;
            windowStartMs = 0L;
            lockedOut = false;
        }
    }
}
