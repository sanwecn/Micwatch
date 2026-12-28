package com.nomi.watchmic;

import android.content.Context;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.security.KeyStore;
import java.util.Arrays;

import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

/**
 * Stores the 256-bit Wi-Fi pre-shared key (PSK) encrypted under an Android Keystore
 * AES-256-GCM wrapping key in private app storage.
 */
public final class WifiKeyStore {
    private static final String TAG = "NomiWifiKeyStore";
    private static final String ANDROID_KEYSTORE = "AndroidKeyStore";
    private static final String KEY_ALIAS = "NomiWifiPskMasterKey";
    private static final String PSK_FILE = "wifi_psk.enc";
    private static final int GCM_IV_LEN = 12;
    private static final int GCM_TAG_BITS = 128;

    private WifiKeyStore() {}

    private static SecretKey getOrCreateMasterKey() throws Exception {
        KeyStore ks = KeyStore.getInstance(ANDROID_KEYSTORE);
        ks.load(null);
        if (ks.containsAlias(KEY_ALIAS)) {
            KeyStore.Entry entry = ks.getEntry(KEY_ALIAS, null);
            if (entry instanceof KeyStore.SecretKeyEntry) {
                return ((KeyStore.SecretKeyEntry) entry).getSecretKey();
            }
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

    public static synchronized boolean savePsk(Context ctx, byte[] psk) {
        if (ctx == null || psk == null || psk.length != Protocol.WIFI_PSK_LEN) {
            return false;
        }
        try {
            SecretKey masterKey = getOrCreateMasterKey();
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.ENCRYPT_MODE, masterKey);
            byte[] iv = cipher.getIV();
            if (iv == null || iv.length != GCM_IV_LEN) {
                return false;
            }
            byte[] ct = cipher.doFinal(psk);
            File target = new File(ctx.getFilesDir(), PSK_FILE);
            File tmp = new File(ctx.getFilesDir(), PSK_FILE + ".tmp");
            try (FileOutputStream fos = new FileOutputStream(tmp)) {
                fos.write(iv);
                fos.write(ct);
                fos.getFD().sync();
            }
            if (!tmp.renameTo(target)) {
                try (FileOutputStream fos = new FileOutputStream(target)) {
                    fos.write(iv);
                    fos.write(ct);
                    fos.getFD().sync();
                }
                tmp.delete();
            }
            return true;
        } catch (Exception e) {
            Log.e(TAG, "Failed to save PSK in Android Keystore: " + e.getMessage());
            return false;
        }
    }

    public static synchronized byte[] loadPsk(Context ctx) {
        if (ctx == null) return null;
        File file = new File(ctx.getFilesDir(), PSK_FILE);
        if (!file.exists()) return null;
        long len = file.length();
        if (len < GCM_IV_LEN + Protocol.WIFI_PSK_LEN + 16 || len > 512) {
            return null;
        }
        try {
            byte[] blob = new byte[(int) len];
            int off = 0;
            try (FileInputStream fis = new FileInputStream(file)) {
                while (off < blob.length) {
                    int r = fis.read(blob, off, blob.length - off);
                    if (r < 0) break;
                    off += r;
                }
            }
            if (off != blob.length) return null;

            SecretKey masterKey = getOrCreateMasterKey();
            byte[] iv = Arrays.copyOfRange(blob, 0, GCM_IV_LEN);
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.DECRYPT_MODE, masterKey, new GCMParameterSpec(GCM_TAG_BITS, iv));
            byte[] psk = cipher.doFinal(blob, GCM_IV_LEN, blob.length - GCM_IV_LEN);
            if (psk.length != Protocol.WIFI_PSK_LEN) {
                Arrays.fill(psk, (byte) 0);
                return null;
            }
            return psk;
        } catch (Exception e) {
            Log.w(TAG, "Failed to load PSK from Android Keystore: " + e.getMessage());
            return null;
        }
    }
}
