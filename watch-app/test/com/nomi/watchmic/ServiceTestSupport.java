package com.nomi.watchmic;

import android.bluetooth.BluetoothAdapter;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.net.wifi.WifiManager;
import android.os.PowerManager;

import java.util.ArrayList;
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

    private ServiceTestSupport() {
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
