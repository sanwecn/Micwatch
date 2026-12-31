package com.nomi.watchmic;

import android.content.Context;
import android.content.SharedPreferences;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.file.Files;
import java.security.GeneralSecurityException;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.atomic.AtomicLong;

import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;

/**
 * JVM unit tests for encrypted multi-PC WifiKeyStore:
 * - Versioned AES-256-GCM keyring persistence and reload
 * - Automatic migration from legacy single-key wifi_psk.enc and fallback SharedPreferences
 * - Upsert by fingerprint (preserving label / updating timestamp)
 * - 5-profile cap with LRU eviction and PSK zeroization
 * - Single-profile removal and full clear
 */
public class WifiKeyStoreTest {
    public static void main(String[] args) throws Exception {
        TestSupport.resetPassed();
        testEncryptedKeyringRoundTripAndPinPersistence();
        testLegacyEncryptedFileAutoMigration();
        testLegacyFallbackPrefsAutoMigration();
        testUpsertDeduplicationAndFiveProfileLruEvictionWithZeroization();
        testRemoveProfileAndClearAll();
        testSerializationRejectsCorruptPayloads();
        System.out.println("WifiKeyStoreTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static byte[] samplePsk(int seed) {
        byte[] psk = new byte[Protocol.WIFI_CRYPTO_KEY_LEN];
        for (int i = 0; i < psk.length; i++) {
            psk[i] = (byte) (seed + i * 7);
        }
        return psk;
    }

    private static SecretKey generateTestAes256Key() throws Exception {
        KeyGenerator kg = KeyGenerator.getInstance("AES");
        kg.init(256);
        return kg.generateKey();
    }

    private static boolean isAllZero(byte[] bytes) {
        for (byte b : bytes) {
            if (b != 0) return false;
        }
        return true;
    }

    private static void deleteDirQuietly(File dir) {
        if (dir == null || !dir.exists()) return;
        File[] children = dir.listFiles();
        if (children != null) {
            for (File c : children) {
                if (c.isDirectory()) {
                    deleteDirQuietly(c);
                } else {
                    //noinspection ResultOfMethodCallIgnored
                    c.delete();
                }
            }
        }
        //noinspection ResultOfMethodCallIgnored
        dir.delete();
    }

    private static final class TempDirContext extends Context {
        private final File filesDir;

        TempDirContext(File filesDir) {
            this.filesDir = filesDir;
        }

        @Override
        public File getFilesDir() {
            return filesDir;
        }
    }

    private static final class TestAesKeyStore extends WifiKeyStore {
        private final SecretKey wrapKey;
        private final AtomicLong fakeClockMs;

        TestAesKeyStore(Context context, SecretKey wrapKey, AtomicLong fakeClockMs) {
            super(context);
            this.wrapKey = wrapKey;
            this.fakeClockMs = fakeClockMs;
        }

        @Override
        long clockNowMs() {
            return fakeClockMs.get();
        }

        @Override
        SecretKey getExistingWrappingKey() throws GeneralSecurityException, IOException {
            return wrapKey;
        }

        @Override
        SecretKey getOrCreateWrappingKey() throws GeneralSecurityException, IOException {
            return wrapKey;
        }
    }

    private static void testEncryptedKeyringRoundTripAndPinPersistence() throws Exception {
        File tmpDir = Files.createTempDirectory("nomi_ks_roundtrip_").toFile();
        try {
            SecretKey wrapKey = generateTestAes256Key();
            AtomicLong clock = new AtomicLong(10_000L);
            TempDirContext ctx = new TempDirContext(tmpDir);

            byte[] pskA = samplePsk(0x11);
            byte[] pskB = samplePsk(0x22);
            String fpA = WifiCrypto.keyFingerprint(pskA);
            String fpB = WifiCrypto.keyFingerprint(pskB);

            List<WifiKeyStore.PcProfile> list = new ArrayList<>();
            WifiKeyStore.upsertProfile(list, pskA, "Home-Desktop", 10_000L);
            WifiKeyStore.upsertProfile(list, pskB, "Work-Laptop", 20_000L);

            TestAesKeyStore writer = new TestAesKeyStore(ctx, wrapKey, clock);
            TestSupport.assertTrue("saveKeyring succeeds",
                    writer.saveKeyring(new WifiKeyStore.KeyringData(list, fpB)));

            File keyringFile = new File(tmpDir, "wifi_keyring.enc");
            TestSupport.assertTrue("wifi_keyring.enc exists on disk", keyringFile.isFile());

            // Reload with a fresh WifiKeyStore instance (simulating app restart)
            TestAesKeyStore reader = new TestAesKeyStore(ctx, wrapKey, clock);
            WifiKeyStore.KeyringData loaded = reader.loadKeyring();
            TestSupport.assertEquals("reloaded profile count is 2", 2, loaded.profiles.size());
            TestSupport.assertEquals("pinnedPcId preserved across restart", fpB, loaded.pinnedPcId);
            TestSupport.assertEquals("profile 0 pcId", fpA, loaded.profiles.get(0).pcId);
            TestSupport.assertEquals("profile 0 label", "Home-Desktop", loaded.profiles.get(0).label);
            TestSupport.assertEquals("profile 0 lastSeenMs", 10_000L, loaded.profiles.get(0).lastSeenMs);
            TestSupport.assertBytesEquals("profile 0 PSK matches", pskA, loaded.profiles.get(0).copyPsk());
            TestSupport.assertEquals("profile 1 pcId", fpB, loaded.profiles.get(1).pcId);
            TestSupport.assertEquals("profile 1 label", "Work-Laptop", loaded.profiles.get(1).label);
            TestSupport.assertEquals("profile 1 lastSeenMs", 20_000L, loaded.profiles.get(1).lastSeenMs);
            TestSupport.assertBytesEquals("profile 1 PSK matches", pskB, loaded.profiles.get(1).copyPsk());
            loaded.zeroAllPsks();
        } finally {
            deleteDirQuietly(tmpDir);
        }
    }

    private static void testLegacyEncryptedFileAutoMigration() throws Exception {
        File tmpDir = Files.createTempDirectory("nomi_ks_migrate_file_").toFile();
        try {
            SecretKey wrapKey = generateTestAes256Key();
            AtomicLong clock = new AtomicLong(55_000L);
            TempDirContext ctx = new TempDirContext(tmpDir);

            byte[] legacyPsk = samplePsk(0x33);
            String expectedFp = WifiCrypto.keyFingerprint(legacyPsk);

            // Write legacy v1 wifi_psk.enc (12-byte IV + AES-256-GCM(32-byte PSK))
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.ENCRYPT_MODE, wrapKey);
            byte[] iv = cipher.getIV();
            byte[] ct = cipher.doFinal(legacyPsk);
            File legacyFile = new File(tmpDir, "wifi_psk.enc");
            try (FileOutputStream fos = new FileOutputStream(legacyFile)) {
                fos.write(iv);
                fos.write(ct);
            }
            TestSupport.assertTrue("legacy wifi_psk.enc seeded", legacyFile.isFile());

            TestAesKeyStore store = new TestAesKeyStore(ctx, wrapKey, clock);
            WifiKeyStore.KeyringData migrated = store.loadKeyring();
            TestSupport.assertEquals("migrated keyring has 1 profile", 1, migrated.profiles.size());
            TestSupport.assertEquals("migrated profile pcId matches legacy fingerprint",
                    expectedFp, migrated.profiles.get(0).pcId);
            TestSupport.assertEquals("migrated profile defaults label to fingerprint",
                    expectedFp, migrated.profiles.get(0).label);
            TestSupport.assertEquals("migrated pinnedPcId defaults to Auto (empty)", "", migrated.pinnedPcId);
            TestSupport.assertBytesEquals("migrated PSK matches legacy PSK",
                    legacyPsk, migrated.profiles.get(0).copyPsk());

            TestSupport.assertTrue("v2 wifi_keyring.enc created after migration",
                    new File(tmpDir, "wifi_keyring.enc").isFile());
            TestSupport.assertTrue("legacy wifi_psk.enc deleted after successful migration",
                    !legacyFile.exists());
            migrated.zeroAllPsks();
        } finally {
            deleteDirQuietly(tmpDir);
        }
    }

    private static void testLegacyFallbackPrefsAutoMigration() throws Exception {
        TempDirContext ctx = new TempDirContext(null); // no filesDir -> fallback prefs path
        byte[] legacyPsk = samplePsk(0x44);
        String expectedFp = WifiCrypto.keyFingerprint(legacyPsk);

        SharedPreferences prefs = ctx.getSharedPreferences("nomi_wifi_psk_store", Context.MODE_PRIVATE);
        prefs.edit().putString("psk_hex", WifiCrypto.toHex(legacyPsk)).apply();

        WifiKeyStore store = new WifiKeyStore(ctx);
        WifiKeyStore.KeyringData migrated = store.loadKeyring();
        TestSupport.assertEquals("fallback prefs migrated 1 profile", 1, migrated.profiles.size());
        TestSupport.assertEquals("migrated pcId matches", expectedFp, migrated.profiles.get(0).pcId);
        TestSupport.assertBytesEquals("migrated PSK matches", legacyPsk, migrated.profiles.get(0).copyPsk());
        TestSupport.assertTrue("legacy psk_hex removed after migration",
                prefs.getString("psk_hex", null) == null);
        TestSupport.assertTrue("v2 keyring_v1_hex persisted in fallback prefs",
                prefs.getString("keyring_v1_hex", null) != null);
        migrated.zeroAllPsks();
    }

    private static void testUpsertDeduplicationAndFiveProfileLruEvictionWithZeroization() {
        List<WifiKeyStore.PcProfile> profiles = new ArrayList<>();
        byte[] psk1 = samplePsk(0x01);
        byte[] psk2 = samplePsk(0x02);
        byte[] psk3 = samplePsk(0x03);
        byte[] psk4 = samplePsk(0x04);
        byte[] psk5 = samplePsk(0x05);
        byte[] psk6 = samplePsk(0x06);

        WifiKeyStore.PcProfile p1 = WifiKeyStore.upsertProfile(profiles, psk1, "PC-1", 100L);
        WifiKeyStore.PcProfile p2 = WifiKeyStore.upsertProfile(profiles, psk2, "PC-2", 50L); // oldest lastSeenMs
        WifiKeyStore.upsertProfile(profiles, psk3, "PC-3", 300L);
        WifiKeyStore.upsertProfile(profiles, psk4, "PC-4", 400L);
        WifiKeyStore.upsertProfile(profiles, psk5, "PC-5", 500L);
        TestSupport.assertEquals("5 profiles stored at cap", WifiKeyStore.MAX_PROFILES, profiles.size());

        // Upserting PC-1 again without a label preserves "PC-1", updates timestamp, and zeroes old PSK
        WifiKeyStore.PcProfile p1Updated = WifiKeyStore.upsertProfile(profiles, psk1, null, 600L);
        TestSupport.assertEquals("upsert duplicate does not grow list", WifiKeyStore.MAX_PROFILES, profiles.size());
        TestSupport.assertEquals("upsert without label preserves existing label", "PC-1", p1Updated.label);
        TestSupport.assertEquals("upsert updates lastSeenMs", 600L, p1Updated.lastSeenMs);
        TestSupport.assertTrue("replaced profile PSK is zeroed in memory", isAllZero(p1.pskRef()));

        // Adding a 6th distinct PC evicts PC-2 (smallest lastSeenMs=50) and zeroes its PSK
        WifiKeyStore.upsertProfile(profiles, psk6, "PC-6", 700L);
        TestSupport.assertEquals("cap remains 5 after adding 6th PC", WifiKeyStore.MAX_PROFILES, profiles.size());
        TestSupport.assertTrue("evicted PC-2 PSK is zeroed in memory", isAllZero(p2.pskRef()));

        boolean foundPc2 = false;
        boolean foundPc6 = false;
        for (WifiKeyStore.PcProfile p : profiles) {
            if (p.pcId.equals(p2.pcId)) foundPc2 = true;
            if ("PC-6".equals(p.label)) foundPc6 = true;
        }
        TestSupport.assertTrue("PC-2 was evicted as LRU", !foundPc2);
        TestSupport.assertTrue("PC-6 was added", foundPc6);
    }

    private static void testRemoveProfileAndClearAll() throws Exception {
        File tmpDir = Files.createTempDirectory("nomi_ks_remove_").toFile();
        try {
            SecretKey wrapKey = generateTestAes256Key();
            AtomicLong clock = new AtomicLong(1000L);
            TempDirContext ctx = new TempDirContext(tmpDir);
            TestAesKeyStore store = new TestAesKeyStore(ctx, wrapKey, clock);

            List<WifiKeyStore.PcProfile> profiles = new ArrayList<>();
            WifiKeyStore.PcProfile pA = WifiKeyStore.upsertProfile(profiles, samplePsk(0x71), "Alpha", 1000L);
            WifiKeyStore.PcProfile pB = WifiKeyStore.upsertProfile(profiles, samplePsk(0x72), "Beta", 2000L);

            TestSupport.assertTrue("removeProfile returns true for existing PC",
                    WifiKeyStore.removeProfile(profiles, pA.pcId));
            TestSupport.assertTrue("removed profile PSK is zeroed", isAllZero(pA.pskRef()));
            TestSupport.assertEquals("1 profile remains", 1, profiles.size());
            TestSupport.assertEquals("remaining profile is Beta", pB.pcId, profiles.get(0).pcId);

            TestSupport.assertTrue("saveKeyring persists remaining Beta",
                    store.saveKeyring(new WifiKeyStore.KeyringData(profiles, pB.pcId)));
            store.clearPsk();
            TestSupport.assertTrue("clearPsk deletes wifi_keyring.enc",
                    !new File(tmpDir, "wifi_keyring.enc").exists());
            TestSupport.assertEquals("loadKeyring empty after clearPsk", 0, store.loadKeyring().profiles.size());
        } finally {
            deleteDirQuietly(tmpDir);
        }
    }

    private static void testSerializationRejectsCorruptPayloads() {
        TestSupport.assertTrue("null rejected", WifiKeyStore.deserializeKeyring(null) == null);
        TestSupport.assertTrue("short buffer rejected", WifiKeyStore.deserializeKeyring(new byte[]{1, 2, 3}) == null);
        TestSupport.assertTrue("bad magic rejected",
                WifiKeyStore.deserializeKeyring(new byte[]{'B', 'A', 'D', '!', 1, 0, 0}) == null);
        TestSupport.assertTrue("unsupported version rejected",
                WifiKeyStore.deserializeKeyring(new byte[]{'N', 'M', 'K', 'R', 99, 0, 0}) == null);
        TestSupport.assertTrue("count > MAX_PROFILES rejected",
                WifiKeyStore.deserializeKeyring(new byte[]{'N', 'M', 'K', 'R', 1, 6, 0}) == null);

        // Pin to unknown pcId is normalized to "" (Auto)
        byte[] psk = samplePsk(0x99);
        WifiKeyStore.PcProfile p = new WifiKeyStore.PcProfile(null, "Desk", psk, 1234L);
        WifiKeyStore.KeyringData normalized = new WifiKeyStore.KeyringData(
                Collections.singletonList(p), "DEADBEEF");
        TestSupport.assertEquals("unknown pinnedPcId normalized to empty", "", normalized.pinnedPcId);
        normalized.zeroAllPsks();
    }
}
