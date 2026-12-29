package com.nomi.watchmic;

import android.bluetooth.BluetoothAdapter;
import android.content.BroadcastReceiver;
import android.content.Intent;
import android.content.IntentFilter;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.media.MediaRecorder;
import android.net.LocalServerSocket;
import android.net.wifi.WifiManager;
import android.os.PowerManager;

import java.lang.reflect.Field;
import java.net.DatagramSocket;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * JVM unit tests covering AudioBridgeService structured BridgeError dispatch,
 * centralized failSession lock/socket/foreground teardown, lastFailedMode preservation,
 * stale generation guarding, shared AudioRecord retry with AudioSource.DEFAULT fallback,
 * and race-free Bluetooth waiting state ordering.
 */
public class AudioBridgeServiceErrorTest {

    private static class RecordingCallback implements AudioBridgeService.BridgeCallback {
        final List<BridgeError> errors = new ArrayList<>();
        final List<Boolean> recoverables = new ArrayList<>();
        final AtomicInteger clearedCalls = new AtomicInteger(0);
        final AtomicInteger connectionChanges = new AtomicInteger(0);
        final AtomicInteger sessionStoppedCalls = new AtomicInteger(0);
        volatile boolean lastConnected = true;

        @Override
        public void onConnectionChanged(boolean connected) {
            lastConnected = connected;
            connectionChanges.incrementAndGet();
        }

        @Override
        public void onAudioLevel(float level) {}

        @Override
        public void onMuteChanged(boolean muted) {}

        @Override
        public void onBridgeError(BridgeError error, boolean recoverable) {
            errors.add(error);
            recoverables.add(recoverable);
        }

        @Override
        public void onBridgeErrorCleared() {
            clearedCalls.incrementAndGet();
        }

        @Override
        public void onSessionStopped(Mode stoppedMode) {
            sessionStoppedCalls.incrementAndGet();
        }
    }

    public static void main(String[] args) throws Exception {
        testFailSessionReleasesLocksStopsForegroundAndDispatchesError();
        testFailSessionIgnoresStaleGeneration();
        testFailSessionDeduplicatesSameGeneration();
        testAudioRecordRetryFallsBackToDefaultAndExhaustsAfterThreeAttempts();
        testBluetoothUnavailableDispatchesNonRecoverableAndReleasesWakeLock();
        testBluetoothDisabledReleasesLocksBeforeRegisteringReceiverAndAutoRecoversOnStateOn();
        System.out.println("AudioBridgeServiceErrorTest: ALL TESTS PASSED");
    }

    private static void testFailSessionReleasesLocksStopsForegroundAndDispatchesError() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        RecordingCallback cb = new RecordingCallback();
        service.setCallback(cb);

        AudioManager audioManager = new AudioManager();
        PowerManager.WakeLock wakeLock = new PowerManager().createTestWakeLock();
        wakeLock.acquire();
        WifiManager.WifiLock wifiLock = new WifiManager().createTestWifiLock();
        wifiLock.acquire();

        setField(service, "audioManager", audioManager);
        setField(service, "savedAudioMode", 2);
        setField(service, "savedSpeakerphone", true);
        setField(service, "wakeLock", wakeLock);
        setField(service, "wifiLock", wifiLock);
        ((AtomicBoolean) getField(service, "running")).set(true);
        ((AtomicInteger) getField(service, "sessionGen")).set(7);
        setField(service, "currentMode", Mode.WIFI);

        LocalServerSocket usbServer = new LocalServerSocket(Protocol.USB_SOCKET_NAME);
        DatagramSocket udpUplink = new DatagramSocket(0);
        setField(service, "usbServerSocket", usbServer);
        setField(service, "udpUplinkSocket", udpUplink);

        service.failSession(7, BridgeError.NETWORK_BIND_FAILED);

        assertTrue(!wakeLock.isHeld() && wakeLock.releaseCalls.get() == 1,
                "failSession must release wakeLock once");
        assertTrue(!wifiLock.isHeld() && wifiLock.releaseCalls.get() == 1,
                "failSession must release wifiLock once");
        assertTrue(service.stopForegroundCalls.get() == 1,
                "failSession must stop foreground service");
        assertTrue(usbServer.closed.get() && udpUplink.isClosed(),
                "failSession must close active sockets");
        assertTrue(service.getCurrentMode() == Mode.NONE,
                "failSession must reset currentMode to NONE");
        assertTrue(service.getLastFailedMode() == Mode.WIFI,
                "failSession must preserve lastFailedMode=Mode.WIFI for Activity rebind retry");
        assertTrue(!((AtomicBoolean) getField(service, "running")).get(),
                "failSession must set running=false");
        assertTrue(audioManager.mode == 2 && audioManager.speakerphoneOn,
                "failSession must restore audio routing");
        assertTrue(service.getActiveError() == BridgeError.NETWORK_BIND_FAILED,
                "activeError must be exposed for rebinds");
        assertTrue(service.isActiveErrorRecoverable(),
                "NETWORK_BIND_FAILED should be recoverable");
        assertTrue(cb.errors.size() == 1 && cb.errors.get(0) == BridgeError.NETWORK_BIND_FAILED,
                "BridgeCallback.onBridgeError must be dispatched once with NETWORK_BIND_FAILED");
        assertTrue(cb.recoverables.get(0), "Callback recoverable flag must be true");
        assertTrue(!cb.lastConnected, "failSession must notify disconnected");

        shutdownControlExecutor(service);
        System.out.println("PASS testFailSessionReleasesLocksStopsForegroundAndDispatchesError");
    }

    private static void testFailSessionIgnoresStaleGeneration() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        RecordingCallback cb = new RecordingCallback();
        service.setCallback(cb);

        PowerManager.WakeLock wakeLock = new PowerManager().createTestWakeLock();
        wakeLock.acquire();
        WifiManager.WifiLock wifiLock = new WifiManager().createTestWifiLock();
        wifiLock.acquire();
        DatagramSocket udpUplink = new DatagramSocket(0);

        setField(service, "wakeLock", wakeLock);
        setField(service, "wifiLock", wifiLock);
        setField(service, "udpUplinkSocket", udpUplink);
        ((AtomicBoolean) getField(service, "running")).set(true);
        ((AtomicInteger) getField(service, "sessionGen")).set(10);
        setField(service, "currentMode", Mode.WIFI);

        // Stale generation (9 != 10) must be completely ignored
        service.failSession(9, BridgeError.AUDIO_INIT_FAILED);

        assertTrue(wakeLock.isHeld(), "Stale failSession must not release active wakeLock");
        assertTrue(wifiLock.isHeld(), "Stale failSession must not release active wifiLock");
        assertTrue(!udpUplink.isClosed(), "Stale failSession must not close active sockets");
        assertTrue(service.stopForegroundCalls.get() == 0,
                "Stale failSession must not stop foreground service");
        assertTrue(service.getCurrentMode() == Mode.WIFI,
                "Stale failSession must not reset currentMode");
        assertTrue(service.getActiveError() == null,
                "Stale failSession must not set activeError");
        assertTrue(cb.errors.isEmpty(),
                "Stale failSession must not dispatch onBridgeError");

        udpUplink.close();
        shutdownControlExecutor(service);
        System.out.println("PASS testFailSessionIgnoresStaleGeneration");
    }

    private static void testFailSessionDeduplicatesSameGeneration() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        RecordingCallback cb = new RecordingCallback();
        service.setCallback(cb);

        PowerManager.WakeLock wakeLock = new PowerManager().createTestWakeLock();
        wakeLock.acquire();
        setField(service, "wakeLock", wakeLock);
        ((AtomicBoolean) getField(service, "running")).set(true);
        ((AtomicInteger) getField(service, "sessionGen")).set(4);
        setField(service, "currentMode", Mode.WIFI_MIC);

        service.failSession(4, BridgeError.AUDIO_INIT_FAILED);
        service.failSession(4, BridgeError.NETWORK_BIND_FAILED);

        assertTrue(cb.errors.size() == 1 && cb.errors.get(0) == BridgeError.AUDIO_INIT_FAILED,
                "Only the first failSession for a generation may dispatch");
        assertTrue(wakeLock.releaseCalls.get() == 1,
                "wakeLock must only be released once");

        shutdownControlExecutor(service);
        System.out.println("PASS testFailSessionDeduplicatesSameGeneration");
    }

    private static void testAudioRecordRetryFallsBackToDefaultAndExhaustsAfterThreeAttempts() throws Exception {
        final List<Integer> sourcesTried = new ArrayList<>();
        final List<AudioRecord> createdRecords = new ArrayList<>();

        // Case 1: MIC fails on attempt 1, DEFAULT succeeds on attempt 1
        AudioBridgeService fallbackService = new AudioBridgeService() {
            @Override
            int getMinAudioRecordBufferSize(int sampleRate) {
                return 1024;
            }

            @Override
            AudioRecord instantiateAudioRecord(int audioSource, int sampleRate, int bufSize) {
                sourcesTried.add(audioSource);
                int state = (audioSource == MediaRecorder.AudioSource.DEFAULT)
                        ? AudioRecord.STATE_INITIALIZED
                        : AudioRecord.STATE_UNINITIALIZED;
                AudioRecord rec = new AudioRecord(audioSource, state);
                createdRecords.add(rec);
                return rec;
            }
        };
        ((AtomicBoolean) getField(fallbackService, "running")).set(true);
        ((AtomicInteger) getField(fallbackService, "sessionGen")).set(1);

        AudioRecord chosen = fallbackService.createAudioRecordWithRetry(16000, 640, 1, null);
        assertTrue(chosen != null && chosen.audioSource == MediaRecorder.AudioSource.DEFAULT,
                "Should fall back to AudioSource.DEFAULT when MIC is uninitialized");
        assertTrue(sourcesTried.size() == 2
                && sourcesTried.get(0) == MediaRecorder.AudioSource.MIC
                && sourcesTried.get(1) == MediaRecorder.AudioSource.DEFAULT,
                "Should try MIC then DEFAULT");
        assertTrue(createdRecords.get(0).released.get(),
                "Uninitialized MIC AudioRecord must be released");
        assertTrue(!chosen.released.get(),
                "Initialized DEFAULT AudioRecord must remain open");
        shutdownControlExecutor(fallbackService);

        // Case 2: Both MIC and DEFAULT fail across all 3 attempts
        final AtomicInteger totalAttempts = new AtomicInteger(0);
        AudioBridgeService failingService = new AudioBridgeService() {
            @Override
            int getMinAudioRecordBufferSize(int sampleRate) {
                return 1024;
            }

            @Override
            AudioRecord instantiateAudioRecord(int audioSource, int sampleRate, int bufSize) {
                totalAttempts.incrementAndGet();
                return new AudioRecord(audioSource, AudioRecord.STATE_UNINITIALIZED);
            }
        };
        ((AtomicBoolean) getField(failingService, "running")).set(true);
        ((AtomicInteger) getField(failingService, "sessionGen")).set(2);

        AudioRecord none = failingService.createAudioRecordWithRetry(16000, 640, 2, null);
        assertTrue(none == null, "Should return null when all 3 attempts fail");
        assertTrue(totalAttempts.get() == 6,
                "Expected 3 attempts x 2 sources (MIC + DEFAULT) = 6 instantiations, got " + totalAttempts.get());
        shutdownControlExecutor(failingService);

        System.out.println("PASS testAudioRecordRetryFallsBackToDefaultAndExhaustsAfterThreeAttempts");
    }

    private static void testBluetoothUnavailableDispatchesNonRecoverableAndReleasesWakeLock() throws Exception {
        AudioBridgeService service = new AudioBridgeService() {
            @Override
            BluetoothAdapter getBluetoothAdapter() {
                return null;
            }
        };
        RecordingCallback cb = new RecordingCallback();
        service.setCallback(cb);

        PowerManager.WakeLock wakeLock = new PowerManager().createTestWakeLock();
        wakeLock.acquire();
        setField(service, "wakeLock", wakeLock);
        ((AtomicBoolean) getField(service, "running")).set(true);
        ((AtomicInteger) getField(service, "sessionGen")).set(3);
        setField(service, "currentMode", Mode.BLUETOOTH);

        service.runBluetoothLoop(3);

        assertTrue(!wakeLock.isHeld(), "wakeLock must be released when BluetoothAdapter is null");
        assertTrue(service.stopForegroundCalls.get() == 1, "Foreground service must stop");
        assertTrue(cb.errors.size() == 1 && cb.errors.get(0) == BridgeError.BLUETOOTH_UNAVAILABLE,
                "Must dispatch BLUETOOTH_UNAVAILABLE");
        assertTrue(!cb.recoverables.get(0), "BLUETOOTH_UNAVAILABLE must be non-recoverable");
        assertTrue(cb.sessionStoppedCalls.get() == 0,
                "onSessionStopped must not fire after failSession");
        assertTrue(service.getActiveError() == BridgeError.BLUETOOTH_UNAVAILABLE
                && !service.isActiveErrorRecoverable(),
                "Active error state must reflect non-recoverable BLUETOOTH_UNAVAILABLE");
        assertTrue(service.registeredReceivers.isEmpty(),
                "Must not register BT receiver when adapter is null");

        shutdownControlExecutor(service);
        System.out.println("PASS testBluetoothUnavailableDispatchesNonRecoverableAndReleasesWakeLock");
    }

    private static void testBluetoothDisabledReleasesLocksBeforeRegisteringReceiverAndAutoRecoversOnStateOn() throws Exception {
        final BluetoothAdapter fakeAdapter = new BluetoothAdapter();
        fakeAdapter.enabled = false;
        final CountDownLatch restartedLatch = new CountDownLatch(1);
        final List<Mode> restartedModes = new ArrayList<>();
        final PowerManager.WakeLock wakeLock = new PowerManager().createTestWakeLock();
        wakeLock.acquire();
        final AtomicBoolean wakeLockAlreadyReleasedAtRegister = new AtomicBoolean(false);
        final AtomicBoolean stopForegroundAlreadyCalledAtRegister = new AtomicBoolean(false);
        final AtomicBoolean errorAlreadyDispatchedAtRegister = new AtomicBoolean(false);

        final RecordingCallback cb = new RecordingCallback();

        AudioBridgeService service = new AudioBridgeService() {
            @Override
            BluetoothAdapter getBluetoothAdapter() {
                return fakeAdapter;
            }

            @Override
            public Intent registerReceiver(BroadcastReceiver receiver, IntentFilter filter) {
                // Verify ordering invariant: locks released, foreground stopped, and error dispatched
                // BEFORE registering btStateReceiver so an immediate STATE_ON can never be clobbered!
                wakeLockAlreadyReleasedAtRegister.set(!wakeLock.isHeld());
                stopForegroundAlreadyCalledAtRegister.set(stopForegroundCalls.get() == 1);
                errorAlreadyDispatchedAtRegister.set(cb.errors.size() == 1
                        && cb.errors.get(0) == BridgeError.BLUETOOTH_DISABLED);
                return super.registerReceiver(receiver, filter);
            }

            @Override
            public void startMode(Mode mode) {
                restartedModes.add(mode);
                restartedLatch.countDown();
            }
        };
        service.setCallback(cb);

        setField(service, "wakeLock", wakeLock);
        ((AtomicBoolean) getField(service, "running")).set(true);
        ((AtomicInteger) getField(service, "sessionGen")).set(5);
        setField(service, "currentMode", Mode.BLUETOOTH);

        service.runBluetoothLoop(5);

        assertTrue(wakeLockAlreadyReleasedAtRegister.get(),
                "wakeLock must be released BEFORE registering btStateReceiver");
        assertTrue(stopForegroundAlreadyCalledAtRegister.get(),
                "stopForeground must be called BEFORE registering btStateReceiver");
        assertTrue(errorAlreadyDispatchedAtRegister.get(),
                "BLUETOOTH_DISABLED error must be dispatched BEFORE registering btStateReceiver");
        assertTrue(cb.sessionStoppedCalls.get() == 0,
                "Entering BT waiting state must NOT invoke cleanupOnWorkerExit/onSessionStopped");
        assertTrue(service.getCurrentMode() == Mode.BLUETOOTH,
                "currentMode must stay Mode.BLUETOOTH while waiting for BT STATE_ON");
        assertTrue(service.registerReceiverCalls.get() == 1 && service.registeredReceivers.size() == 1,
                "Must register ACTION_STATE_CHANGED BroadcastReceiver while waiting");

        // Non-STATE_ON broadcast should keep waiting
        Intent turningOn = new Intent(BluetoothAdapter.ACTION_STATE_CHANGED)
                .putExtra(BluetoothAdapter.EXTRA_STATE, BluetoothAdapter.STATE_OFF);
        service.handleBluetoothStateIntent(turningOn);
        assertTrue(restartedModes.isEmpty(), "STATE_OFF must not trigger restart");
        assertTrue(service.registeredReceivers.size() == 1, "Receiver must stay registered on STATE_OFF");

        // STATE_ON broadcast must unregister receiver, clear error, and restart Mode.BLUETOOTH
        fakeAdapter.enabled = true;
        Intent stateOn = new Intent(BluetoothAdapter.ACTION_STATE_CHANGED)
                .putExtra(BluetoothAdapter.EXTRA_STATE, BluetoothAdapter.STATE_ON);
        service.handleBluetoothStateIntent(stateOn);

        assertTrue(restartedLatch.await(2, TimeUnit.SECONDS),
                "STATE_ON must restart Mode.BLUETOOTH");
        assertTrue(restartedModes.size() == 1 && restartedModes.get(0) == Mode.BLUETOOTH,
                "Restarted mode must be Mode.BLUETOOTH");
        assertTrue(service.registeredReceivers.isEmpty() && service.unregisterReceiverCalls.get() == 1,
                "BT state receiver must be unregistered on STATE_ON");
        assertTrue(cb.clearedCalls.get() == 1,
                "BridgeCallback.onBridgeErrorCleared must be called on recovery");
        assertTrue(service.getActiveError() == null,
                "Active error must be cleared on recovery");

        shutdownControlExecutor(service);
        System.out.println("PASS testBluetoothDisabledReleasesLocksBeforeRegisteringReceiverAndAutoRecoversOnStateOn");
    }

    private static void shutdownControlExecutor(AudioBridgeService service) throws Exception {
        ExecutorService exec = (ExecutorService) getField(service, "controlExecutor");
        exec.shutdownNow();
    }

    private static void setField(Object target, String name, Object value) throws Exception {
        Class<?> cls = target.getClass();
        while (cls != null) {
            try {
                Field f = cls.getDeclaredField(name);
                f.setAccessible(true);
                f.set(target, value);
                return;
            } catch (NoSuchFieldException ignored) {
                cls = cls.getSuperclass();
            }
        }
        throw new NoSuchFieldException(name);
    }

    private static Object getField(Object target, String name) throws Exception {
        Class<?> cls = target.getClass();
        while (cls != null) {
            try {
                Field f = cls.getDeclaredField(name);
                f.setAccessible(true);
                return f.get(target);
            } catch (NoSuchFieldException ignored) {
                cls = cls.getSuperclass();
            }
        }
        throw new NoSuchFieldException(name);
    }

    private static void assertTrue(boolean cond, String message) {
        if (!cond) {
            throw new AssertionError("Assertion failed: " + message);
        }
    }
}
