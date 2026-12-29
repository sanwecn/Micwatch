package com.nomi.watchmic;

import android.content.Context;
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
 * Android Keystore AES-256-GCM master key (never storing raw PSK bytes on disk).
 */
public class WifiKeyStore {
    private static final String TAG = "NomiWifiKeyStore";
    private static final String ANDROID_KEYSTORE = "AndroidKeyStore";
    private static final String KEY_ALIAS = "nomi_wifi_psk_wrap_v1";
    private static final String FILE_NAME = "wifi_psk.enc";
    private static final int GCM_IV_LEN = 12;
    private static final int GCM_TAG_BITS = 128;

    private final File storageFile;

    public WifiKeyStore(Context context) {
        File dir = (context != null) ? context.getFilesDir() : null;
        this.storageFile = (dir != null) ? new File(dir, FILE_NAME) : null;
    }

    /** Loads the 32-byte PSK unwrapped via Android Keystore, or returns null if unpaired. */
    public synchronized byte[] loadPsk() {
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

    /** Wraps and persists the 32-byte PSK using Android Keystore AES-256-GCM. */
    public synchronized boolean savePsk(byte[] psk) {
        if (psk == null || psk.length != Protocol.WIFI_CRYPTO_KEY_LEN || storageFile == null) {
            return false;
        }
        try {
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
            Log.w(TAG, "Failed to save wrapped Wi-Fi PSK: " + e.getClass().getSimpleName());
            return false;
        }
    }

    public synchronized void clearPsk() {
        if (storageFile != null && storageFile.exists()) {
            //noinspection ResultOfMethodCallIgnored
            storageFile.delete();
        }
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
