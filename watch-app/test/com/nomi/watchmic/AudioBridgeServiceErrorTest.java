package com.nomi.watchmic;

import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothServerSocket;
import android.bluetooth.BluetoothSocket;
import android.content.BroadcastReceiver;
import android.content.Intent;
import android.content.IntentFilter;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.media.MediaRecorder;
import android.net.LocalServerSocket;
import android.net.wifi.WifiManager;
import android.os.PowerManager;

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
        testBluetoothSecurityExceptionStopsLoopAndDispatchesPermissionDenied();
        System.out.println("AudioBridgeServiceErrorTest: ALL TESTS PASSED");
    }

    private static void testFailSessionReleasesLocksStopsForegroundAndDispatchesError() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        RecordingCallback cb = new RecordingCallback();
        service.setCallback(cb);

        ServiceTestSupport.ServiceHandles handles = ServiceTestSupport.wireServiceHandles(service);
        AudioManager audioManager = handles.audioManager;
        PowerManager.WakeLock wakeLock = handles.wakeLock;
        wakeLock.acquire();
        WifiManager.WifiLock wifiLock = handles.wifiLock;
        wifiLock.acquire();

        TestSupport.setField(service, "savedAudioMode", 2);
        TestSupport.setField(service, "savedSpeakerphone", true);
        ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
        ((AtomicInteger) TestSupport.getField(service, "sessionGen")).set(7);
        TestSupport.setField(service, "currentMode", Mode.WIFI);

        LocalServerSocket usbServer = new LocalServerSocket(Protocol.USB_SOCKET_NAME);
        DatagramSocket udpUplink = new DatagramSocket(0);
        TestSupport.setField(service, "usbServerSocket", usbServer);
        TestSupport.setField(service, "udpUplinkSocket", udpUplink);

        service.failSession(7, BridgeError.NETWORK_BIND_FAILED);

        TestSupport.assertTrue("failSession must release wakeLock once",
                !wakeLock.isHeld() && wakeLock.releaseCalls.get() == 1);
        TestSupport.assertTrue("failSession must release wifiLock once",
                !wifiLock.isHeld() && wifiLock.releaseCalls.get() == 1);
        TestSupport.assertTrue("failSession must stop foreground service", service.stopForegroundCalls.get() == 1);
        TestSupport.assertTrue("failSession must close active sockets", usbServer.closed.get() && udpUplink.isClosed());
        TestSupport.assertTrue("failSession must reset currentMode to NONE", service.getCurrentMode() == Mode.NONE);
        TestSupport.assertTrue("failSession must preserve lastFailedMode=Mode.WIFI for Activity rebind retry",
                service.getLastFailedMode() == Mode.WIFI);
        TestSupport.assertTrue("failSession must set running=false",
                !((AtomicBoolean) TestSupport.getField(service, "running")).get());
        TestSupport.assertTrue("failSession must restore audio routing",
                audioManager.mode == 2 && audioManager.speakerphoneOn);
        TestSupport.assertTrue("activeError must be exposed for rebinds",
                service.getActiveError() == BridgeError.NETWORK_BIND_FAILED);
        TestSupport.assertTrue("NETWORK_BIND_FAILED should be recoverable", service.isActiveErrorRecoverable());
        TestSupport.assertTrue("BridgeCallback.onBridgeError must be dispatched once with NETWORK_BIND_FAILED",
                cb.errors.size() == 1 && cb.errors.get(0) == BridgeError.NETWORK_BIND_FAILED);
        TestSupport.assertTrue("Callback recoverable flag must be true", cb.recoverables.get(0));
        TestSupport.assertTrue("failSession must notify disconnected", !cb.lastConnected);

        shutdownControlExecutor(service);
        System.out.println("PASS testFailSessionReleasesLocksStopsForegroundAndDispatchesError");
    }

    private static void testFailSessionIgnoresStaleGeneration() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        RecordingCallback cb = new RecordingCallback();
        service.setCallback(cb);

        PowerManager.WakeLock wakeLock = ServiceTestSupport.wireWakeLock(service);
        wakeLock.acquire();
        WifiManager.WifiLock wifiLock = ServiceTestSupport.wireWifiLock(service);
        wifiLock.acquire();
        DatagramSocket udpUplink = new DatagramSocket(0);

        TestSupport.setField(service, "udpUplinkSocket", udpUplink);
        ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
        ((AtomicInteger) TestSupport.getField(service, "sessionGen")).set(10);
        TestSupport.setField(service, "currentMode", Mode.WIFI);

        // Stale generation (9 != 10) must be completely ignored
        service.failSession(9, BridgeError.AUDIO_INIT_FAILED);

        TestSupport.assertTrue("Stale failSession must not release active wakeLock", wakeLock.isHeld());
        TestSupport.assertTrue("Stale failSession must not release active wifiLock", wifiLock.isHeld());
        TestSupport.assertTrue("Stale failSession must not close active sockets", !udpUplink.isClosed());
        TestSupport.assertTrue("Stale failSession must not stop foreground service",
                service.stopForegroundCalls.get() == 0);
        TestSupport.assertTrue("Stale failSession must not reset currentMode", service.getCurrentMode() == Mode.WIFI);
        TestSupport.assertTrue("Stale failSession must not set activeError", service.getActiveError() == null);
        TestSupport.assertTrue("Stale failSession must not dispatch onBridgeError", cb.errors.isEmpty());

        udpUplink.close();
        shutdownControlExecutor(service);
        System.out.println("PASS testFailSessionIgnoresStaleGeneration");
    }

    private static void testFailSessionDeduplicatesSameGeneration() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        RecordingCallback cb = new RecordingCallback();
        service.setCallback(cb);

        PowerManager.WakeLock wakeLock = ServiceTestSupport.wireWakeLock(service);
        wakeLock.acquire();
        ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
        ((AtomicInteger) TestSupport.getField(service, "sessionGen")).set(4);
        TestSupport.setField(service, "currentMode", Mode.WIFI_MIC);

        service.failSession(4, BridgeError.AUDIO_INIT_FAILED);
        service.failSession(4, BridgeError.NETWORK_BIND_FAILED);

        TestSupport.assertTrue("Only the first failSession for a generation may dispatch",
                cb.errors.size() == 1 && cb.errors.get(0) == BridgeError.AUDIO_INIT_FAILED);
        TestSupport.assertTrue("wakeLock must only be released once", wakeLock.releaseCalls.get() == 1);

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
        ((AtomicBoolean) TestSupport.getField(fallbackService, "running")).set(true);
        ((AtomicInteger) TestSupport.getField(fallbackService, "sessionGen")).set(1);

        AudioRecord chosen = fallbackService.createAudioRecordWithRetry(16000, 640, 1, null);
        TestSupport.assertTrue("Should fall back to AudioSource.DEFAULT when MIC is uninitialized",
                chosen != null && chosen.audioSource == MediaRecorder.AudioSource.DEFAULT);
        TestSupport.assertTrue("Should try MIC then DEFAULT",
                sourcesTried.size() == 2
                && sourcesTried.get(0) == MediaRecorder.AudioSource.MIC
                && sourcesTried.get(1) == MediaRecorder.AudioSource.DEFAULT);
        TestSupport.assertTrue("Uninitialized MIC AudioRecord must be released", createdRecords.get(0).released.get());
        TestSupport.assertTrue("Initialized DEFAULT AudioRecord must remain open", !chosen.released.get());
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
        ((AtomicBoolean) TestSupport.getField(failingService, "running")).set(true);
        ((AtomicInteger) TestSupport.getField(failingService, "sessionGen")).set(2);

        AudioRecord none = failingService.createAudioRecordWithRetry(16000, 640, 2, null);
        TestSupport.assertTrue("Should return null when all 3 attempts fail", none == null);
        TestSupport.assertTrue("Expected 3 attempts x 2 sources (MIC + DEFAULT) = 6 instantiations, got " + totalAttempts.get(),
                totalAttempts.get() == 6);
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

        PowerManager.WakeLock wakeLock = ServiceTestSupport.wireWakeLock(service);
        wakeLock.acquire();
        ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
        ((AtomicInteger) TestSupport.getField(service, "sessionGen")).set(3);
        TestSupport.setField(service, "currentMode", Mode.BLUETOOTH);

        service.runBluetoothLoop(3);

        TestSupport.assertTrue("wakeLock must be released when BluetoothAdapter is null", !wakeLock.isHeld());
        TestSupport.assertTrue("Foreground service must stop", service.stopForegroundCalls.get() == 1);
        TestSupport.assertTrue("Must dispatch BLUETOOTH_UNAVAILABLE",
                cb.errors.size() == 1 && cb.errors.get(0) == BridgeError.BLUETOOTH_UNAVAILABLE);
        TestSupport.assertTrue("BLUETOOTH_UNAVAILABLE must be non-recoverable", !cb.recoverables.get(0));
        TestSupport.assertTrue("onSessionStopped must not fire after failSession", cb.sessionStoppedCalls.get() == 0);
        TestSupport.assertTrue("Active error state must reflect non-recoverable BLUETOOTH_UNAVAILABLE",
                service.getActiveError() == BridgeError.BLUETOOTH_UNAVAILABLE
                && !service.isActiveErrorRecoverable());
        TestSupport.assertTrue("Must not register BT receiver when adapter is null",
                service.registeredReceivers.isEmpty());

        shutdownControlExecutor(service);
        System.out.println("PASS testBluetoothUnavailableDispatchesNonRecoverableAndReleasesWakeLock");
    }

    private static void testBluetoothDisabledReleasesLocksBeforeRegisteringReceiverAndAutoRecoversOnStateOn() throws Exception {
        final BluetoothAdapter fakeAdapter = new BluetoothAdapter();
        fakeAdapter.enabled = false;
        final CountDownLatch restartedLatch = new CountDownLatch(1);
        final List<Mode> restartedModes = new ArrayList<>();
        final PowerManager.WakeLock[] wakeLockHolder = new PowerManager.WakeLock[1];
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
                wakeLockAlreadyReleasedAtRegister.set(!wakeLockHolder[0].isHeld());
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

        PowerManager.WakeLock wakeLock = ServiceTestSupport.wireWakeLock(service);
        wakeLock.acquire();
        wakeLockHolder[0] = wakeLock;
        ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
        ((AtomicInteger) TestSupport.getField(service, "sessionGen")).set(5);
        TestSupport.setField(service, "currentMode", Mode.BLUETOOTH);

        service.runBluetoothLoop(5);

        TestSupport.assertTrue("wakeLock must be released BEFORE registering btStateReceiver",
                wakeLockAlreadyReleasedAtRegister.get());
        TestSupport.assertTrue("stopForeground must be called BEFORE registering btStateReceiver",
                stopForegroundAlreadyCalledAtRegister.get());
        TestSupport.assertTrue("BLUETOOTH_DISABLED error must be dispatched BEFORE registering btStateReceiver",
                errorAlreadyDispatchedAtRegister.get());
        TestSupport.assertTrue("Entering BT waiting state must NOT invoke cleanupOnWorkerExit/onSessionStopped",
                cb.sessionStoppedCalls.get() == 0);
        TestSupport.assertTrue("currentMode must stay Mode.BLUETOOTH while waiting for BT STATE_ON",
                service.getCurrentMode() == Mode.BLUETOOTH);
        TestSupport.assertTrue("Must register ACTION_STATE_CHANGED BroadcastReceiver while waiting",
                service.registerReceiverCalls.get() == 1 && service.registeredReceivers.size() == 1);

        // Non-STATE_ON broadcast should keep waiting
        Intent turningOn = new Intent(BluetoothAdapter.ACTION_STATE_CHANGED)
                .putExtra(BluetoothAdapter.EXTRA_STATE, BluetoothAdapter.STATE_OFF);
        service.handleBluetoothStateIntent(turningOn);
        TestSupport.assertTrue("STATE_OFF must not trigger restart", restartedModes.isEmpty());
        TestSupport.assertTrue("Receiver must stay registered on STATE_OFF", service.registeredReceivers.size() == 1);

        // STATE_ON broadcast must unregister receiver, clear error, and restart Mode.BLUETOOTH
        fakeAdapter.enabled = true;
        Intent stateOn = new Intent(BluetoothAdapter.ACTION_STATE_CHANGED)
                .putExtra(BluetoothAdapter.EXTRA_STATE, BluetoothAdapter.STATE_ON);
        service.handleBluetoothStateIntent(stateOn);

        TestSupport.assertTrue("STATE_ON must restart Mode.BLUETOOTH", restartedLatch.await(2, TimeUnit.SECONDS));
        TestSupport.assertTrue("Restarted mode must be Mode.BLUETOOTH",
                restartedModes.size() == 1 && restartedModes.get(0) == Mode.BLUETOOTH);
        TestSupport.assertTrue("BT state receiver must be unregistered on STATE_ON",
                service.registeredReceivers.isEmpty() && service.unregisterReceiverCalls.get() == 1);
        TestSupport.assertTrue("BridgeCallback.onBridgeErrorCleared must be called on recovery",
                cb.clearedCalls.get() == 1);
        TestSupport.assertTrue("Active error must be cleared on recovery", service.getActiveError() == null);

        shutdownControlExecutor(service);
        System.out.println("PASS testBluetoothDisabledReleasesLocksBeforeRegisteringReceiverAndAutoRecoversOnStateOn");
    }

    private static void testBluetoothSecurityExceptionStopsLoopAndDispatchesPermissionDenied() throws Exception {
        // Case 1: SecurityException thrown by listenUsingRfcommWithServiceRecord
        final AtomicInteger listenCalls = new AtomicInteger(0);
        final BluetoothAdapter deniedListenAdapter = new BluetoothAdapter() {
            @Override
            public BluetoothServerSocket listenUsingRfcommWithServiceRecord(String name, java.util.UUID uuid) {
                listenCalls.incrementAndGet();
                throw new SecurityException("Missing BLUETOOTH_CONNECT permission");
            }
        };
        deniedListenAdapter.enabled = true;

        AudioBridgeService listenService = new AudioBridgeService() {
            @Override
            BluetoothAdapter getBluetoothAdapter() {
                return deniedListenAdapter;
            }
        };
        RecordingCallback listenCb = new RecordingCallback();
        listenService.setCallback(listenCb);
        PowerManager.WakeLock listenWakeLock = ServiceTestSupport.wireWakeLock(listenService);
        listenWakeLock.acquire();
        ((AtomicBoolean) TestSupport.getField(listenService, "running")).set(true);
        ((AtomicInteger) TestSupport.getField(listenService, "sessionGen")).set(11);
        TestSupport.setField(listenService, "currentMode", Mode.BLUETOOTH);

        listenService.runBluetoothLoop(11);

        TestSupport.assertEquals("SecurityException must stop BT loop after single listen attempt (no retry spin)",
                1, listenCalls.get());
        TestSupport.assertTrue("wakeLock must be released on BT SecurityException", !listenWakeLock.isHeld());
        TestSupport.assertEquals("Foreground service must stop on BT SecurityException",
                1, listenService.stopForegroundCalls.get());
        TestSupport.assertTrue("Must dispatch BLUETOOTH_UNAVAILABLE on BT SecurityException",
                listenCb.errors.size() == 1 && listenCb.errors.get(0) == BridgeError.BLUETOOTH_UNAVAILABLE);
        TestSupport.assertTrue("BLUETOOTH_UNAVAILABLE on BT SecurityException must be non-recoverable",
                !listenCb.recoverables.get(0));
        TestSupport.assertEquals("onSessionStopped must not fire after failSession", 0, listenCb.sessionStoppedCalls.get());
        shutdownControlExecutor(listenService);

        // Case 2: SecurityException thrown by server.accept(timeout)
        final AtomicInteger acceptCalls = new AtomicInteger(0);
        final BluetoothServerSocket deniedAcceptServer = new BluetoothServerSocket() {
            @Override
            public BluetoothSocket accept(int timeout) {
                acceptCalls.incrementAndGet();
                throw new SecurityException("Missing BLUETOOTH_CONNECT permission on accept");
            }
        };
        final BluetoothAdapter deniedAcceptAdapter = new BluetoothAdapter();
        deniedAcceptAdapter.enabled = true;
        deniedAcceptAdapter.setNextServerSocketForTest(deniedAcceptServer);

        AudioBridgeService acceptService = new AudioBridgeService() {
            @Override
            BluetoothAdapter getBluetoothAdapter() {
                return deniedAcceptAdapter;
            }
        };
        RecordingCallback acceptCb = new RecordingCallback();
        acceptService.setCallback(acceptCb);
        PowerManager.WakeLock acceptWakeLock = ServiceTestSupport.wireWakeLock(acceptService);
        acceptWakeLock.acquire();
        ((AtomicBoolean) TestSupport.getField(acceptService, "running")).set(true);
        ((AtomicInteger) TestSupport.getField(acceptService, "sessionGen")).set(12);
        TestSupport.setField(acceptService, "currentMode", Mode.BLUETOOTH);

        acceptService.runBluetoothLoop(12);

        TestSupport.assertEquals("SecurityException must stop BT loop after single accept attempt",
                1, acceptCalls.get());
        TestSupport.assertTrue("Server socket must be closed on accept SecurityException",
                deniedAcceptServer.closed.get());
        TestSupport.assertTrue("wakeLock must be released on accept SecurityException", !acceptWakeLock.isHeld());
        TestSupport.assertTrue("Must dispatch BLUETOOTH_UNAVAILABLE on accept SecurityException",
                acceptCb.errors.size() == 1 && acceptCb.errors.get(0) == BridgeError.BLUETOOTH_UNAVAILABLE);
        TestSupport.assertTrue("Accept SecurityException error must be non-recoverable",
                !acceptCb.recoverables.get(0));
        shutdownControlExecutor(acceptService);

        System.out.println("PASS testBluetoothSecurityExceptionStopsLoopAndDispatchesPermissionDenied");
    }

    private static void shutdownControlExecutor(AudioBridgeService service) throws Exception {
        ExecutorService exec = (ExecutorService) TestSupport.getField(service, "controlExecutor");
        exec.shutdownNow();
    }

}
