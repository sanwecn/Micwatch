package com.nomi.watchmic;

import android.content.Context;
import android.content.SharedPreferences;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Log;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.security.KeyStore;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

/**
 * Persists up to {@link #MAX_PROFILES} encrypted 256-bit Wi-Fi pairing profiles on Wear OS
 * (API 26+) in a versioned binary keyring wrapped with an Android Keystore AES-256-GCM master key.
 * Automatically migrates legacy single-key {@code wifi_psk.enc} or fallback preference entries on
 * first load so existing single-PC users stay paired without re-entering a 6-digit code.
 */
public class WifiKeyStore {
    private static final String TAG = "NomiWifiKeyStore";
    private static final String ANDROID_KEYSTORE = "AndroidKeyStore";
    private static final String KEY_ALIAS = "nomi_wifi_psk_wrap_v1";
    private static final String LEGACY_FILE_NAME = "wifi_psk.enc";
    private static final String KEYRING_FILE_NAME = "wifi_keyring.enc";
    private static final String FALLBACK_PREFS = "nomi_wifi_psk_store";
    private static final String PREF_FALLBACK_PSK_HEX = "psk_hex";
    private static final String PREF_FALLBACK_KEYRING_HEX = "keyring_v1_hex";
    private static final int GCM_IV_LEN = 12;
    private static final int GCM_TAG_BITS = 128;

    private static final byte[] KEYRING_MAGIC = new byte[]{'N', 'M', 'K', 'R'};
    private static final byte KEYRING_VERSION = 0x01;
    private static final int MAX_KEYRING_FILE_BYTES = 4096;

    public static final int MAX_PROFILES = 5;

    /** Immutable-metadata credential entry for a single paired PC. */
    public static final class PcProfile {
        public final String pcId;
        public final String label;
        public final long lastSeenMs;
        private final byte[] psk;

        public PcProfile(String pcId, String label, byte[] psk, long lastSeenMs) {
            if (psk == null || psk.length != Protocol.WIFI_CRYPTO_KEY_LEN) {
                throw new IllegalArgumentException("Invalid PSK length");
            }
            this.psk = Arrays.copyOf(psk, Protocol.WIFI_CRYPTO_KEY_LEN);
            String computedId = (pcId != null && !pcId.isEmpty()) ? pcId : WifiCrypto.keyFingerprint(this.psk);
            this.pcId = computedId;
            String sanitized = Protocol.sanitizePcLabel(label);
            this.label = sanitized.isEmpty() ? computedId : sanitized;
            this.lastSeenMs = Math.max(0L, lastSeenMs);
        }

        public byte[] copyPsk() {
            return Arrays.copyOf(psk, psk.length);
        }

        byte[] pskRef() {
            return psk;
        }

        public void zeroPsk() {
            Arrays.fill(psk, (byte) 0);
        }
    }

    /** Versioned keyring snapshot persisted on disk/prefs. */
    public static final class KeyringData {
        public final List<PcProfile> profiles;
        public final String pinnedPcId;

        public KeyringData(List<PcProfile> profiles, String pinnedPcId) {
            List<PcProfile> copy = (profiles != null)
                    ? new ArrayList<>(profiles)
                    : new ArrayList<PcProfile>();
            String resolvedPin = (pinnedPcId != null) ? pinnedPcId : "";
            if (!resolvedPin.isEmpty()) {
                boolean found = false;
                for (int i = 0; i < copy.size(); i++) {
                    if (resolvedPin.equals(copy.get(i).pcId)) {
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    resolvedPin = "";
                }
            }
            this.profiles = Collections.unmodifiableList(copy);
            this.pinnedPcId = resolvedPin;
        }

        public static KeyringData empty() {
            return new KeyringData(Collections.<PcProfile>emptyList(), "");
        }

        public void zeroAllPsks() {
            for (int i = 0; i < profiles.size(); i++) {
                profiles.get(i).zeroPsk();
            }
        }
    }

    private final Context appContext;
    private final File legacyStorageFile;
    private final File keyringStorageFile;

    public WifiKeyStore(Context context) {
        this.appContext = (context != null) ? context.getApplicationContext() : null;
        File dir = (this.appContext != null) ? this.appContext.getFilesDir() : null;
        this.legacyStorageFile = (dir != null) ? new File(dir, LEGACY_FILE_NAME) : null;
        this.keyringStorageFile = (dir != null) ? new File(dir, KEYRING_FILE_NAME) : null;
    }

    /** Package-private clock hook for deterministic JVM tests. */
    long clockNowMs() {
        return System.currentTimeMillis();
    }

    /**
     * Loads the encrypted multi-PC keyring, automatically migrating any legacy single-key
     * {@code wifi_psk.enc} or fallback {@code psk_hex} entry on first load.
     */
    public synchronized KeyringData loadKeyring() {
        KeyringData wrapped = loadWrappedKeyring();
        if (wrapped != null) {
            return wrapped;
        }
        KeyringData fallback = loadFallbackPrefsKeyring();
        if (fallback != null) {
            return fallback;
        }
        byte[] legacyPsk = loadPsk();
        if (legacyPsk != null) {
            try {
                if (legacyPsk.length == Protocol.WIFI_CRYPTO_KEY_LEN) {
                    String pcId = WifiCrypto.keyFingerprint(legacyPsk);
                    PcProfile migratedProfile = new PcProfile(pcId, pcId, legacyPsk, clockNowMs());
                    KeyringData migrated = new KeyringData(Collections.singletonList(migratedProfile), "");
                    if (saveKeyring(migrated)) {
                        clearLegacyStorage();
                    }
                    return migrated;
                }
            } finally {
                Arrays.fill(legacyPsk, (byte) 0);
            }
        }
        return KeyringData.empty();
    }

    /**
     * Wraps and persists the versioned multi-PC keyring using Android Keystore AES-256-GCM.
     * Retries once after recreating the alias on Keystore failure, then falls back to MODE_PRIVATE prefs.
     * Zeroes all serialized plaintext buffers before returning.
     */
    public synchronized boolean saveKeyring(KeyringData data) {
        if (data == null || data.profiles.isEmpty()) {
            clearPsk();
            return true;
        }
        byte[] plaintext = serializeKeyring(data);
        try {
            if (keyringStorageFile != null) {
                if (trySaveWrappedBlob(keyringStorageFile, plaintext, false)
                        || trySaveWrappedBlob(keyringStorageFile, plaintext, true)) {
                    clearFallbackPrefsKeyring();
                    clearLegacyStorage();
                    return true;
                }
            }
            if (saveFallbackPrefsKeyring(plaintext)) {
                if (keyringStorageFile != null && keyringStorageFile.exists()) {
                    //noinspection ResultOfMethodCallIgnored
                    keyringStorageFile.delete();
                }
                clearLegacyStorage();
                return true;
            }
            return false;
        } finally {
            Arrays.fill(plaintext, (byte) 0);
        }
    }

    /**
     * Upserts a PC profile by key fingerprint into the provided mutable list, enforcing the
     * {@link #MAX_PROFILES} cap by evicting the least recently seen entry and zeroing evicted/replaced PSKs.
     * Returns the upserted {@link PcProfile}.
     */
    public static PcProfile upsertProfile(
            List<PcProfile> mutableProfiles, byte[] psk, String label, long nowMs) {
        if (mutableProfiles == null || psk == null || psk.length != Protocol.WIFI_CRYPTO_KEY_LEN) {
            throw new IllegalArgumentException("Invalid profile upsert arguments");
        }
        String pcId = WifiCrypto.keyFingerprint(psk);
        String sanitized = Protocol.sanitizePcLabel(label);
        for (int i = 0; i < mutableProfiles.size(); i++) {
            PcProfile existing = mutableProfiles.get(i);
            if (pcId.equals(existing.pcId)) {
                String resolvedLabel;
                if (!sanitized.isEmpty() && !sanitized.equals(pcId)) {
                    resolvedLabel = sanitized;
                } else if (existing.label != null && !existing.label.isEmpty()) {
                    resolvedLabel = existing.label;
                } else {
                    resolvedLabel = pcId;
                }
                PcProfile updated = new PcProfile(pcId, resolvedLabel, psk, nowMs);
                mutableProfiles.set(i, updated);
                existing.zeroPsk();
                return updated;
            }
        }
        while (mutableProfiles.size() >= MAX_PROFILES) {
            int evictIdx = 0;
            long minSeen = mutableProfiles.get(0).lastSeenMs;
            for (int i = 1; i < mutableProfiles.size(); i++) {
                long seen = mutableProfiles.get(i).lastSeenMs;
                if (seen < minSeen) {
                    minSeen = seen;
                    evictIdx = i;
                }
            }
            PcProfile evicted = mutableProfiles.remove(evictIdx);
            evicted.zeroPsk();
        }
        PcProfile added = new PcProfile(pcId, sanitized.isEmpty() ? pcId : sanitized, psk, nowMs);
        mutableProfiles.add(added);
        return added;
    }

    /** Removes a profile by pcId and zeroes its PSK in memory. Returns true if removed. */
    public static boolean removeProfile(List<PcProfile> mutableProfiles, String pcId) {
        if (mutableProfiles == null || pcId == null || pcId.isEmpty()) {
            return false;
        }
        for (int i = 0; i < mutableProfiles.size(); i++) {
            PcProfile p = mutableProfiles.get(i);
            if (pcId.equals(p.pcId)) {
                mutableProfiles.remove(i);
                p.zeroPsk();
                return true;
            }
        }
        return false;
    }

    /**
     * Loads the active (pinned or most-recent) 32-byte PSK from the encrypted keyring,
     * falling back to legacy {@code wifi_psk.enc} / {@code psk_hex} if not yet migrated.
     */
    public synchronized byte[] loadPsk() {
        KeyringData keyring = loadWrappedKeyring();
        if (keyring == null) {
            keyring = loadFallbackPrefsKeyring();
        }
        if (keyring != null && !keyring.profiles.isEmpty()) {
            try {
                PcProfile chosen = null;
                if (!keyring.pinnedPcId.isEmpty()) {
                    for (int i = 0; i < keyring.profiles.size(); i++) {
                        PcProfile p = keyring.profiles.get(i);
                        if (keyring.pinnedPcId.equals(p.pcId)) {
                            chosen = p;
                            break;
                        }
                    }
                }
                if (chosen == null) {
                    chosen = keyring.profiles.get(keyring.profiles.size() - 1);
                }
                return chosen.copyPsk();
            } finally {
                keyring.zeroAllPsks();
            }
        }
        byte[] wrapped = loadWrappedLegacyPsk();
        if (wrapped != null) {
            return wrapped;
        }
        return loadFallbackPrefsPsk();
    }

    /**
     * Persists a single 32-byte PSK as a 1-entry encrypted keyring (backward-compatible entry point).
     */
    public synchronized boolean savePsk(byte[] psk) {
        if (psk == null || psk.length != Protocol.WIFI_CRYPTO_KEY_LEN) {
            return false;
        }
        String pcId = WifiCrypto.keyFingerprint(psk);
        PcProfile profile = new PcProfile(pcId, pcId, psk, clockNowMs());
        try {
            return saveKeyring(new KeyringData(Collections.singletonList(profile), ""));
        } finally {
            profile.zeroPsk();
        }
    }

    /** Clears both the v2 multi-PC keyring and any legacy single-key storage. */
    public synchronized void clearPsk() {
        if (keyringStorageFile != null && keyringStorageFile.exists()) {
            //noinspection ResultOfMethodCallIgnored
            keyringStorageFile.delete();
        }
        clearFallbackPrefsKeyring();
        clearLegacyStorage();
    }

    private void clearLegacyStorage() {
        if (legacyStorageFile != null && legacyStorageFile.exists()) {
            //noinspection ResultOfMethodCallIgnored
            legacyStorageFile.delete();
        }
        clearFallbackPrefsPsk();
    }

    static byte[] serializeKeyring(KeyringData data) {
        ByteArrayOutputStream baos = new ByteArrayOutputStream(256);
        baos.write(KEYRING_MAGIC, 0, KEYRING_MAGIC.length);
        baos.write(KEYRING_VERSION);
        List<PcProfile> list = (data != null) ? data.profiles : Collections.<PcProfile>emptyList();
        int count = Math.min(list.size(), MAX_PROFILES);
        baos.write(count & 0xFF);
        byte[] pinBytes = (data != null && data.pinnedPcId != null)
                ? data.pinnedPcId.getBytes(StandardCharsets.UTF_8)
                : new byte[0];
        int pinLen = Math.min(pinBytes.length, 32);
        baos.write(pinLen & 0xFF);
        baos.write(pinBytes, 0, pinLen);

        for (int i = 0; i < count; i++) {
            PcProfile p = list.get(i);
            byte[] idBytes = p.pcId.getBytes(StandardCharsets.UTF_8);
            int idLen = Math.min(idBytes.length, 32);
            baos.write(idLen & 0xFF);
            baos.write(idBytes, 0, idLen);

            byte[] labelBytes = p.label.getBytes(StandardCharsets.UTF_8);
            int labelLen = Math.min(labelBytes.length, Protocol.KEY_SYNC_MAX_LABEL_BYTES);
            baos.write(labelLen & 0xFF);
            baos.write(labelBytes, 0, labelLen);

            long ts = p.lastSeenMs;
            for (int shift = 56; shift >= 0; shift -= 8) {
                baos.write((int) ((ts >>> shift) & 0xFF));
            }
            baos.write(p.pskRef(), 0, Protocol.WIFI_CRYPTO_KEY_LEN);
        }
        return baos.toByteArray();
    }

    static KeyringData deserializeKeyring(byte[] plaintext) {
        if (plaintext == null || plaintext.length < 7) {
            return null;
        }
        for (int i = 0; i < KEYRING_MAGIC.length; i++) {
            if (plaintext[i] != KEYRING_MAGIC[i]) {
                return null;
            }
        }
        if (plaintext[4] != KEYRING_VERSION) {
            return null;
        }
        int count = plaintext[5] & 0xFF;
        if (count > MAX_PROFILES) {
            return null;
        }
        int off = 6;
        int pinLen = plaintext[off++] & 0xFF;
        if (pinLen > 32 || off + pinLen > plaintext.length) {
            return null;
        }
        String pinnedPcId = new String(plaintext, off, pinLen, StandardCharsets.UTF_8);
        off += pinLen;

        List<PcProfile> profiles = new ArrayList<>(count);
        for (int i = 0; i < count; i++) {
            if (off >= plaintext.length) {
                zeroProfiles(profiles);
                return null;
            }
            int idLen = plaintext[off++] & 0xFF;
            if (idLen == 0 || idLen > 32 || off + idLen >= plaintext.length) {
                zeroProfiles(profiles);
                return null;
            }
            String pcId = new String(plaintext, off, idLen, StandardCharsets.UTF_8);
            off += idLen;

            int labelLen = plaintext[off++] & 0xFF;
            if (labelLen > Protocol.KEY_SYNC_MAX_LABEL_BYTES
                    || off + labelLen + 8 + Protocol.WIFI_CRYPTO_KEY_LEN > plaintext.length) {
                zeroProfiles(profiles);
                return null;
            }
            String label = new String(plaintext, off, labelLen, StandardCharsets.UTF_8);
            off += labelLen;

            long ts = 0L;
            for (int b = 0; b < 8; b++) {
                ts = (ts << 8) | (plaintext[off++] & 0xFFL);
            }
            byte[] psk = Arrays.copyOfRange(plaintext, off, off + Protocol.WIFI_CRYPTO_KEY_LEN);
            off += Protocol.WIFI_CRYPTO_KEY_LEN;
            try {
                profiles.add(new PcProfile(pcId, label, psk, ts));
            } finally {
                Arrays.fill(psk, (byte) 0);
            }
        }
        return new KeyringData(profiles, pinnedPcId);
    }

    private static void zeroProfiles(List<PcProfile> profiles) {
        for (int i = 0; i < profiles.size(); i++) {
            profiles.get(i).zeroPsk();
        }
    }

    private KeyringData loadWrappedKeyring() {
        if (keyringStorageFile == null || !keyringStorageFile.isFile()) {
            return null;
        }
        byte[] plaintext = null;
        try {
            byte[] blob = readFile(keyringStorageFile);
            if (blob == null || blob.length < GCM_IV_LEN + 7 + 16) {
                return null;
            }
            SecretKey wrapKey = getExistingWrappingKey();
            if (wrapKey == null) {
                return null;
            }
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.DECRYPT_MODE, wrapKey, new GCMParameterSpec(GCM_TAG_BITS, blob, 0, GCM_IV_LEN));
            plaintext = cipher.doFinal(blob, GCM_IV_LEN, blob.length - GCM_IV_LEN);
            return deserializeKeyring(plaintext);
        } catch (Exception e) {
            Log.w(TAG, "Failed to load wrapped Wi-Fi keyring: " + e.getClass().getSimpleName());
            return null;
        } finally {
            if (plaintext != null) {
                Arrays.fill(plaintext, (byte) 0);
            }
        }
    }

    private byte[] loadWrappedLegacyPsk() {
        if (legacyStorageFile == null || !legacyStorageFile.isFile()) {
            return null;
        }
        try {
            byte[] blob = readFile(legacyStorageFile);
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
            Log.w(TAG, "Failed to load wrapped legacy Wi-Fi PSK: " + e.getClass().getSimpleName());
            return null;
        }
    }

    private boolean trySaveWrappedBlob(File targetFile, byte[] plaintext, boolean recreateAlias) {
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
            byte[] ct = cipher.doFinal(plaintext);
            byte[] blob = new byte[iv.length + ct.length];
            System.arraycopy(iv, 0, blob, 0, iv.length);
            System.arraycopy(ct, 0, blob, iv.length, ct.length);
            writeFileAtomic(targetFile, blob);
            return true;
        } catch (Exception e) {
            Log.w(TAG, "AndroidKeyStore keyring save failed (recreate=" + recreateAlias + "): "
                    + e.getClass().getSimpleName());
            return false;
        }
    }

    private KeyringData loadFallbackPrefsKeyring() {
        if (appContext == null) return null;
        byte[] plaintext = null;
        try {
            SharedPreferences prefs = appContext.getSharedPreferences(FALLBACK_PREFS, Context.MODE_PRIVATE);
            if (prefs == null) return null;
            String hex = prefs.getString(PREF_FALLBACK_KEYRING_HEX, null);
            if (hex == null || hex.isEmpty() || (hex.length() & 1) != 0) {
                return null;
            }
            plaintext = WifiCrypto.fromHex(hex, hex.length() / 2);
            return deserializeKeyring(plaintext);
        } catch (Exception e) {
            Log.w(TAG, "Fallback keyring load failed: " + e.getClass().getSimpleName());
            return null;
        } finally {
            if (plaintext != null) {
                Arrays.fill(plaintext, (byte) 0);
            }
        }
    }

    private boolean saveFallbackPrefsKeyring(byte[] plaintext) {
        if (appContext == null) return false;
        try {
            SharedPreferences prefs = appContext.getSharedPreferences(FALLBACK_PREFS, Context.MODE_PRIVATE);
            if (prefs == null) return false;
            prefs.edit().putString(PREF_FALLBACK_KEYRING_HEX, WifiCrypto.toHex(plaintext)).apply();
            return true;
        } catch (Exception e) {
            Log.w(TAG, "Fallback keyring save failed: " + e.getClass().getSimpleName());
            return false;
        }
    }

    private void clearFallbackPrefsKeyring() {
        if (appContext == null) return;
        try {
            SharedPreferences prefs = appContext.getSharedPreferences(FALLBACK_PREFS, Context.MODE_PRIVATE);
            if (prefs == null) return;
            prefs.edit().remove(PREF_FALLBACK_KEYRING_HEX).apply();
        } catch (Exception ignored) {}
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

    SecretKey getExistingWrappingKey() throws GeneralSecurityException, IOException {
        KeyStore ks = KeyStore.getInstance(ANDROID_KEYSTORE);
        ks.load(null);
        KeyStore.Entry entry = ks.getEntry(KEY_ALIAS, null);
        if (entry instanceof KeyStore.SecretKeyEntry) {
            return ((KeyStore.SecretKeyEntry) entry).getSecretKey();
        }
        return null;
    }

    SecretKey getOrCreateWrappingKey() throws GeneralSecurityException, IOException {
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
        if (len <= 0 || len > MAX_KEYRING_FILE_BYTES) {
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
