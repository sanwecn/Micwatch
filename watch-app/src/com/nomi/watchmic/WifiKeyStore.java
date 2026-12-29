package com.nomi.watchmic;

import android.content.Context;
import android.content.SharedPreferences;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.security.GeneralSecurityException;
import java.security.KeyStore;
import java.util.Arrays;

import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

/**
 * Persists the 256-bit Wi-Fi pairing PSK on Wear OS (API 26+) by wrapping it with an
 * Android Keystore AES-256-GCM master key. If the Wear OS Keymaster HAL fails or
 * invalidates an alias, retries once after recreating the alias and falls back cleanly
 * to app-private SharedPreferences (MODE_PRIVATE, allowBackup="false").
 */
public class WifiKeyStore {
    private static final String TAG = "NomiWifiKeyStore";
    private static final String ANDROID_KEYSTORE = "AndroidKeyStore";
    private static final String KEY_ALIAS = "nomi_wifi_psk_wrap_v1";
    private static final String FILE_NAME = "wifi_psk.enc";
    private static final String FALLBACK_PREFS = "nomi_wifi_psk_store";
    private static final String PREF_FALLBACK_PSK_HEX = "psk_hex";
    private static final int GCM_IV_LEN = 12;
    private static final int GCM_TAG_BITS = 128;

    private final Context appContext;
    private final File storageFile;

    public WifiKeyStore(Context context) {
        this.appContext = (context != null) ? context.getApplicationContext() : null;
        File dir = (this.appContext != null) ? this.appContext.getFilesDir() : null;
        this.storageFile = (dir != null) ? new File(dir, FILE_NAME) : null;
    }

    /** Loads the 32-byte PSK unwrapped via Android Keystore (or fallback MODE_PRIVATE prefs), or null if unpaired. */
    public synchronized byte[] loadPsk() {
        byte[] wrapped = loadWrappedPsk();
        if (wrapped != null) {
            return wrapped;
        }
        return loadFallbackPrefsPsk();
    }

    /**
     * Wraps and persists the 32-byte PSK using Android Keystore AES-256-GCM.
     * Retries once after recreating the alias on Keystore failure, then falls back to MODE_PRIVATE prefs.
     */
    public synchronized boolean savePsk(byte[] psk) {
        if (psk == null || psk.length != Protocol.WIFI_CRYPTO_KEY_LEN) {
            return false;
        }
        if (storageFile != null) {
            if (trySaveWrappedPsk(psk, false) || trySaveWrappedPsk(psk, true)) {
                clearFallbackPrefsPsk();
                return true;
            }
        }
        if (saveFallbackPrefsPsk(psk)) {
            if (storageFile != null && storageFile.exists()) {
                //noinspection ResultOfMethodCallIgnored
                storageFile.delete();
            }
            return true;
        }
        return false;
    }

    public synchronized void clearPsk() {
        if (storageFile != null && storageFile.exists()) {
            //noinspection ResultOfMethodCallIgnored
            storageFile.delete();
        }
        clearFallbackPrefsPsk();
    }

    private byte[] loadWrappedPsk() {
        if (storageFile == null || !storageFile.isFile()) {
            return null;
        }
        try {
            byte[] blob = readFile(storageFile);
            if (blob == null || blob.length < GCM_IV_LEN + Protocol.WIFI_CRYPTO_KEY_LEN + 16) {
                return null;
            }
            SecretKey wrapKey = getExistingWrappingKey();
            if (wrapKey == null) {
                return null;
            }
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.DECRYPT_MODE, wrapKey, new GCMParameterSpec(GCM_TAG_BITS, blob, 0, GCM_IV_LEN));
            byte[] psk = cipher.doFinal(blob, GCM_IV_LEN, blob.length - GCM_IV_LEN);
            if (psk.length != Protocol.WIFI_CRYPTO_KEY_LEN) {
                Arrays.fill(psk, (byte) 0);
                return null;
            }
            return psk;
        } catch (Exception e) {
            Log.w(TAG, "Failed to load wrapped Wi-Fi PSK: " + e.getClass().getSimpleName());
            return null;
        }
    }

    private boolean trySaveWrappedPsk(byte[] psk, boolean recreateAlias) {
        try {
            if (recreateAlias) {
                deleteWrappingKeyQuietly();
            }
            SecretKey wrapKey = getOrCreateWrappingKey();
            if (wrapKey == null) {
                return false;
            }
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.ENCRYPT_MODE, wrapKey);
            byte[] iv = cipher.getIV();
            if (iv == null || iv.length != GCM_IV_LEN) {
                return false;
            }
            byte[] ct = cipher.doFinal(psk);
            byte[] blob = new byte[iv.length + ct.length];
            System.arraycopy(iv, 0, blob, 0, iv.length);
            System.arraycopy(ct, 0, blob, iv.length, ct.length);
            writeFileAtomic(storageFile, blob);
            return true;
        } catch (Exception e) {
            Log.w(TAG, "AndroidKeyStore PSK save failed (recreate=" + recreateAlias + "): "
                    + e.getClass().getSimpleName());
            return false;
        }
    }

    private byte[] loadFallbackPrefsPsk() {
        if (appContext == null) return null;
        try {
            SharedPreferences prefs = appContext.getSharedPreferences(FALLBACK_PREFS, Context.MODE_PRIVATE);
            if (prefs == null) return null;
            String hex = prefs.getString(PREF_FALLBACK_PSK_HEX, null);
            return WifiCrypto.fromHex(hex, Protocol.WIFI_CRYPTO_KEY_LEN);
        } catch (Exception e) {
            Log.w(TAG, "Fallback PSK load failed: " + e.getClass().getSimpleName());
            return null;
        }
    }

    private boolean saveFallbackPrefsPsk(byte[] psk) {
        if (appContext == null) return false;
        try {
            SharedPreferences prefs = appContext.getSharedPreferences(FALLBACK_PREFS, Context.MODE_PRIVATE);
            if (prefs == null) return false;
            prefs.edit().putString(PREF_FALLBACK_PSK_HEX, WifiCrypto.toHex(psk)).apply();
            return true;
        } catch (Exception e) {
            Log.w(TAG, "Fallback PSK save failed: " + e.getClass().getSimpleName());
            return false;
        }
    }

    private void clearFallbackPrefsPsk() {
        if (appContext == null) return;
        try {
            SharedPreferences prefs = appContext.getSharedPreferences(FALLBACK_PREFS, Context.MODE_PRIVATE);
            if (prefs == null) return;
            prefs.edit().remove(PREF_FALLBACK_PSK_HEX).apply();
        } catch (Exception ignored) {}
    }

    private void deleteWrappingKeyQuietly() {
        try {
            KeyStore ks = KeyStore.getInstance(ANDROID_KEYSTORE);
            ks.load(null);
            if (ks.containsAlias(KEY_ALIAS)) {
                ks.deleteEntry(KEY_ALIAS);
            }
        } catch (Exception ignored) {}
    }

    private SecretKey getExistingWrappingKey() throws GeneralSecurityException, IOException {
        KeyStore ks = KeyStore.getInstance(ANDROID_KEYSTORE);
        ks.load(null);
        KeyStore.Entry entry = ks.getEntry(KEY_ALIAS, null);
        if (entry instanceof KeyStore.SecretKeyEntry) {
            return ((KeyStore.SecretKeyEntry) entry).getSecretKey();
        }
        return null;
    }

    private SecretKey getOrCreateWrappingKey() throws GeneralSecurityException, IOException {
        SecretKey existing = getExistingWrappingKey();
        if (existing != null) {
            return existing;
        }
        KeyGenerator keyGen = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, ANDROID_KEYSTORE);
        KeyGenParameterSpec spec = new KeyGenParameterSpec.Builder(
                KEY_ALIAS,
                KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .setKeySize(256)
                .build();
        keyGen.init(spec);
        return keyGen.generateKey();
    }

    private static byte[] readFile(File file) throws IOException {
        long len = file.length();
        if (len <= 0 || len > 4096) {
            return null;
        }
        byte[] buf = new byte[(int) len];
        try (FileInputStream fis = new FileInputStream(file)) {
            int off = 0;
            while (off < buf.length) {
                int r = fis.read(buf, off, buf.length - off);
                if (r <= 0) break;
                off += r;
            }
            return (off == buf.length) ? buf : null;
        }
    }

    private static void writeFileAtomic(File target, byte[] data) throws IOException {
        File parent = target.getParentFile();
        if (parent != null && !parent.exists()) {
            //noinspection ResultOfMethodCallIgnored
            parent.mkdirs();
        }
        File tmp = new File(target.getPath() + ".tmp");
        try (FileOutputStream fos = new FileOutputStream(tmp)) {
            fos.write(data);
            fos.getFD().sync();
        }
        if (!tmp.renameTo(target)) {
            try (FileOutputStream fos = new FileOutputStream(target)) {
                fos.write(data);
                fos.getFD().sync();
            }
            //noinspection ResultOfMethodCallIgnored
            tmp.delete();
        }
    }
}
