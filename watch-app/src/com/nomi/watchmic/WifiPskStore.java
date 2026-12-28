package com.nomi.watchmic;

import android.content.Context;
import android.content.SharedPreferences;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Base64;
import android.util.Log;

import java.nio.charset.StandardCharsets;
import java.security.KeyStore;
import java.security.MessageDigest;
import java.security.SecureRandom;
import java.util.Arrays;

import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.Mac;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;
import javax.crypto.spec.SecretKeySpec;

/**
 * Persists the 256-bit Wi-Fi DTLS pre-shared key (PSK) encrypted with an Android Keystore
 * AES-256-GCM key, and provides constant-time HMAC-SHA256 discovery beacon signing/verification.
 */
public final class WifiPskStore {
    private static final String TAG = "NomiWifiPskStore";
    private static final String ANDROID_KEYSTORE = "AndroidKeyStore";
    private static final String KEY_ALIAS = "nomi_wifi_psk_wrap_v1";
    private static final String PREFS_NAME = "nomi_wifi_psk_store";
    private static final String PREF_IV = "psk_iv";
    private static final String PREF_CT = "psk_ct";
    private static final int GCM_TAG_BITS = 128;

    private static final char[] HEX_CHARS = "0123456789abcdef".toCharArray();

    private final SharedPreferences prefs;
    private final SecureRandom secureRandom = new SecureRandom();
    private volatile byte[] cachedPsk;

    public WifiPskStore(Context context) {
        this.prefs = context.getApplicationContext().getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
    }

    public synchronized boolean hasPsk() {
        return loadPsk() != null;
    }

    public synchronized byte[] loadPsk() {
        if (cachedPsk != null && cachedPsk.length == Protocol.PSK_LENGTH) {
            return Arrays.copyOf(cachedPsk, cachedPsk.length);
        }
        String ivB64 = prefs.getString(PREF_IV, null);
        String ctB64 = prefs.getString(PREF_CT, null);
        if (ivB64 == null || ctB64 == null) {
            return null;
        }
        try {
            SecretKey wrapKey = getOrCreateWrapKey(false);
            if (wrapKey == null) {
                return null;
            }
            byte[] iv = Base64.decode(ivB64, Base64.NO_WRAP);
            byte[] ct = Base64.decode(ctB64, Base64.NO_WRAP);
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.DECRYPT_MODE, wrapKey, new GCMParameterSpec(GCM_TAG_BITS, iv));
            byte[] psk = cipher.doFinal(ct);
            if (psk == null || psk.length != Protocol.PSK_LENGTH) {
                return null;
            }
            cachedPsk = Arrays.copyOf(psk, psk.length);
            return psk;
        } catch (Exception e) {
            Log.w(TAG, "Failed to decrypt Wi-Fi PSK from Android Keystore: " + e.getMessage());
            return null;
        }
    }

    public synchronized boolean savePsk(byte[] psk) {
        if (psk == null || psk.length != Protocol.PSK_LENGTH) {
            return false;
        }
        try {
            SecretKey wrapKey = getOrCreateWrapKey(true);
            if (wrapKey == null) {
                return false;
            }
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.ENCRYPT_MODE, wrapKey);
            byte[] iv = cipher.getIV();
            byte[] ct = cipher.doFinal(psk);
            boolean ok = prefs.edit()
                    .putString(PREF_IV, Base64.encodeToString(iv, Base64.NO_WRAP))
                    .putString(PREF_CT, Base64.encodeToString(ct, Base64.NO_WRAP))
                    .commit();
            if (ok) {
                cachedPsk = Arrays.copyOf(psk, psk.length);
            }
            return ok;
        } catch (Exception e) {
            Log.e(TAG, "Failed to persist Wi-Fi PSK in Android Keystore: " + e.getMessage());
            return false;
        }
    }

    private SecretKey getOrCreateWrapKey(boolean createIfMissing) throws Exception {
        KeyStore ks = KeyStore.getInstance(ANDROID_KEYSTORE);
        ks.load(null);
        if (ks.containsAlias(KEY_ALIAS)) {
            return (SecretKey) ks.getKey(KEY_ALIAS, null);
        }
        if (!createIfMissing) {
            return null;
        }
        KeyGenerator kg = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, ANDROID_KEYSTORE);
        KeyGenParameterSpec spec = new KeyGenParameterSpec.Builder(
                KEY_ALIAS,
                KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .setKeySize(256)
                .build();
        kg.init(spec);
        return kg.generateKey();
    }

    public byte[] buildSignedBeacon(String prefix, String payload, byte[] psk) {
        if (psk == null || psk.length != Protocol.PSK_LENGTH) {
            return null;
        }
        try {
            byte[] nonce = new byte[8];
            secureRandom.nextBytes(nonce);
            String body = prefix + payload + ":" + bytesToHexLower(nonce);
            byte[] mac = computeHmacSha256(psk, body.getBytes(StandardCharsets.UTF_8));
            return (body + ":" + bytesToHexLower(mac)).getBytes(StandardCharsets.UTF_8);
        } catch (Exception e) {
            Log.w(TAG, "Failed to sign discovery beacon: " + e.getMessage());
            return null;
        }
    }

    /**
     * Verifies an HMAC-SHA256 signed discovery beacon in constant time.
     * Returns the authenticated body (without trailing :mac_hex), or null if invalid.
     */
    public static String verifySignedBeacon(byte[] data, int len, String expectedPrefix, byte[] psk) {
        if (data == null || len <= 0 || expectedPrefix == null
                || psk == null || psk.length != Protocol.PSK_LENGTH) {
            return null;
        }
        String msg = new String(data, 0, len, StandardCharsets.UTF_8);
        int sep = msg.lastIndexOf(':');
        if (sep <= 0 || sep >= msg.length() - 1) {
            return null;
        }
        String body = msg.substring(0, sep);
        String macHex = msg.substring(sep + 1);
        if (!body.startsWith(expectedPrefix) || macHex.length() != 64) {
            return null;
        }
        byte[] providedMac = hexToBytes(macHex);
        if (providedMac == null || providedMac.length != 32) {
            return null;
        }
        try {
            byte[] expectedMac = computeHmacSha256(psk, body.getBytes(StandardCharsets.UTF_8));
            return MessageDigest.isEqual(providedMac, expectedMac) ? body : null;
        } catch (Exception e) {
            return null;
        }
    }

    private static byte[] computeHmacSha256(byte[] key, byte[] message) throws Exception {
        Mac mac = Mac.getInstance("HmacSHA256");
        mac.init(new SecretKeySpec(key, "HmacSHA256"));
        return mac.doFinal(message);
    }

    private static String bytesToHexLower(byte[] bytes) {
        char[] out = new char[bytes.length * 2];
        for (int i = 0; i < bytes.length; i++) {
            int v = bytes[i] & 0xFF;
            out[i * 2] = HEX_CHARS[v >>> 4];
            out[i * 2 + 1] = HEX_CHARS[v & 0x0F];
        }
        return new String(out);
    }

    private static byte[] hexToBytes(String hex) {
        if ((hex.length() & 1) != 0) return null;
        byte[] out = new byte[hex.length() / 2];
        for (int i = 0; i < out.length; i++) {
            int hi = Character.digit(hex.charAt(i * 2), 16);
            int lo = Character.digit(hex.charAt(i * 2 + 1), 16);
            if (hi < 0 || lo < 0) return null;
            out[i] = (byte) ((hi << 4) | lo);
        }
        return out;
    }
}
