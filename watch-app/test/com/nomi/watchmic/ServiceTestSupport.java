package com.nomi.watchmic;

import android.bluetooth.BluetoothAdapter;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.net.wifi.WifiManager;
import android.os.PowerManager;

import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.atomic.AtomicLong;

/**
 * Shared package-private callback adapter, lock/manager wiring helpers, and base
 * testable service double for Phase 1 watch-app service JVM tests.
 *
 * <p>Compiled only in Phase 1 (service tests), never in Phase 2 (UI tests), so
 * UI suites remain decoupled from {@link AudioBridgeService} and service stubs.
 */
final class ServiceTestSupport {

    private static final String TEST_HANDSHAKE_VERSION = "v2";
    private static final byte[] TEST_HS_LABEL_W2P = "NOMI_HS_W2P_V1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] TEST_HS_LABEL_P2W = "NOMI_HS_P2W_V1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] TEST_HS_LABEL_PAIR = "NOMI_HS_PAIR_V1".getBytes(StandardCharsets.US_ASCII);

    private ServiceTestSupport() {
    }

    /**
     * Builds a simulated PC discovery/handshake packet for watch-app JVM tests.
     * Kept test-only so production {@link WifiCrypto} does not expose peer-only builders.
     */
    static String buildPcHelloForTest(
            byte[] psk, int uplinkPort, int downlinkPort, byte[] pcNonce, byte[] watchNonce) {
        if (psk == null || psk.length != Protocol.WIFI_CRYPTO_KEY_LEN
                || pcNonce == null || pcNonce.length != Protocol.WIFI_CRYPTO_HS_NONCE_LEN) {
            throw new IllegalArgumentException("Invalid PSK or pcNonce length");
        }
        byte[] portBytes = new byte[]{(byte) ((uplinkPort >>> 8) & 0xFF), (byte) (uplinkPort & 0xFF)};
        byte[] pcAuth = Arrays.copyOf(
                WifiCrypto.hmacSha256(psk, TEST_HS_LABEL_P2W, pcNonce, portBytes), Protocol.WIFI_CRYPTO_HS_AUTH_LEN);
        StringBuilder sb = new StringBuilder();
        sb.append(Protocol.DISCOVER_PC_PREFIX)
                .append(uplinkPort).append(':').append(downlinkPort)
                .append(':').append(TEST_HANDSHAKE_VERSION)
                .append(':').append(WifiCrypto.toHex(pcNonce))
                .append(':').append(WifiCrypto.toHex(pcAuth));
        if (watchNonce != null) {
            if (watchNonce.length != Protocol.WIFI_CRYPTO_HS_NONCE_LEN) {
                throw new IllegalArgumentException("Invalid watchNonce length");
            }
            byte[] pairAuth = Arrays.copyOf(
                    WifiCrypto.hmacSha256(psk, TEST_HS_LABEL_PAIR, watchNonce, pcNonce, portBytes),
                    Protocol.WIFI_CRYPTO_HS_AUTH_LEN);
            sb.append(':').append(WifiCrypto.toHex(watchNonce)).append(':').append(WifiCrypto.toHex(pairAuth));
        }
        return sb.toString();
    }

    /**
     * Parses and verifies a watch discovery/handshake reply as a simulated PC peer.
     * Kept test-only so production {@link WifiCrypto} does not expose peer-only verifiers.
     */
    static byte[] parseAndVerifyWatchHelloForTest(String msg, byte[] psk) {
        if (msg == null || psk == null || psk.length != Protocol.WIFI_CRYPTO_KEY_LEN) {
            return null;
        }
        if (!msg.startsWith(Protocol.DISCOVER_WATCH_PREFIX)) {
            return null;
        }
        String rest = msg.substring(Protocol.DISCOVER_WATCH_PREFIX.length()).trim();
        String[] parts = rest.split(":");
        if (parts.length != 5 || !TEST_HANDSHAKE_VERSION.equals(parts[2])) {
            return null;
        }
        byte[] watchNonce = WifiCrypto.fromHex(parts[3], Protocol.WIFI_CRYPTO_HS_NONCE_LEN);
        byte[] watchAuth = WifiCrypto.fromHex(parts[4], Protocol.WIFI_CRYPTO_HS_AUTH_LEN);
        if (watchNonce == null || watchAuth == null) {
            return null;
        }
        byte[] expectedAuth = Arrays.copyOf(
                WifiCrypto.hmacSha256(psk, TEST_HS_LABEL_W2P, watchNonce), Protocol.WIFI_CRYPTO_HS_AUTH_LEN);
        if (!MessageDigest.isEqual(watchAuth, expectedAuth)) {
            return null;
        }
        return watchNonce;
    }

    /**
     * Empty implementation of the three abstract {@link AudioBridgeService.BridgeCallback}
     * methods so test suites can override only the callbacks they assert.
     */
    static class BridgeCallbackAdapter implements AudioBridgeService.BridgeCallback {
        @Override
        public void onConnectionChanged(boolean connected) {
        }

        @Override
        public void onAudioLevel(float level) {
        }

        @Override
        public void onMuteChanged(boolean muted) {
        }
    }

    /**
     * Bundle of wired lock and {@link AudioManager} test handles returned by
     * {@link #wireServiceHandles(AudioBridgeService)}.
     */
    static final class ServiceHandles {
        final PowerManager.WakeLock wakeLock;
        final WifiManager.WifiLock wifiLock;
        final AudioManager audioManager;

        ServiceHandles(PowerManager.WakeLock wakeLock,
                       WifiManager.WifiLock wifiLock,
                       AudioManager audioManager) {
            this.wakeLock = wakeLock;
            this.wifiLock = wifiLock;
            this.audioManager = audioManager;
        }
    }

    static PowerManager.WakeLock wireWakeLock(AudioBridgeService service) {
        PowerManager.WakeLock wakeLock = new PowerManager().createTestWakeLock();
        TestSupport.setField(service, "wakeLock", wakeLock);
        return wakeLock;
    }

    static WifiManager.WifiLock wireWifiLock(AudioBridgeService service) {
        WifiManager.WifiLock wifiLock = new WifiManager().createTestWifiLock();
        TestSupport.setField(service, "wifiLock", wifiLock);
        return wifiLock;
    }

    static AudioManager wireAudioManager(AudioBridgeService service) {
        AudioManager audioManager = new AudioManager();
        TestSupport.setField(service, "audioManager", audioManager);
        return audioManager;
    }

    static ServiceHandles wireServiceHandles(AudioBridgeService service) {
        return new ServiceHandles(
                wireWakeLock(service),
                wireWifiLock(service),
                wireAudioManager(service));
    }

    /**
     * Shared {@link AudioBridgeService} test double with wired lock/manager handles,
     * deterministic fake clock, Bluetooth stub hook, guarded Wi-Fi {@link AudioRecord}
     * creation with configurable read sleep duration, and recorded discovery broadcasts.
     */
    static class BaseTestableAudioBridgeService extends AudioBridgeService {
        final PowerManager.WakeLock testWakeLock;
        final WifiManager.WifiLock testWifiLock;
        final AudioManager testAudioManager;
        final AtomicLong fakeClockMs = new AtomicLong(0L);
        final List<Long> broadcastTimestamps = Collections.synchronizedList(new ArrayList<>());
        volatile BluetoothAdapter bluetoothAdapter = null;
        volatile boolean allowWifiAudioRecord = false;
        private final long wifiAudioRecordReadSleepMs;

        BaseTestableAudioBridgeService(long wifiAudioRecordReadSleepMs) {
            this.wifiAudioRecordReadSleepMs = wifiAudioRecordReadSleepMs;
            ServiceHandles handles = wireServiceHandles(this);
            this.testWakeLock = handles.wakeLock;
            this.testWifiLock = handles.wifiLock;
            this.testAudioManager = handles.audioManager;
        }

        @Override
        long clockElapsedMs() {
            return fakeClockMs.get();
        }

        @Override
        BluetoothAdapter getBluetoothAdapter() {
            return bluetoothAdapter;
        }

        @Override
        AudioRecord createWifiAudioRecord(int sampleRate, int frameBytes, int gen) {
            if (!allowWifiAudioRecord) {
                throw new AssertionError("AudioRecord should not be created while disconnected");
            }
            final long sleepMs = wifiAudioRecordReadSleepMs;
            return new AudioRecord(0, AudioRecord.STATE_INITIALIZED) {
                @Override
                public int read(short[] audioData, int offsetInShorts, int sizeInShorts) {
                    try {
                        Thread.sleep(sleepMs);
                    } catch (InterruptedException e) {
                        return 0;
                    }
                    return sizeInShorts;
                }
            };
        }

        @Override
        void sendDiscoveryBroadcast() {
            broadcastTimestamps.add(clockElapsedMs());
        }
    }
}
