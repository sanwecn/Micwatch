package com.nomi.watchmic;

import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothServerSocket;
import android.bluetooth.BluetoothSocket;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.media.MediaRecorder;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.PipedInputStream;
import java.io.PipedOutputStream;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.net.SocketTimeoutException;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;
import java.util.concurrent.atomic.AtomicReference;

/**
 * JVM unit tests verifying unified DesktopCapture focus tracking, bounded recorder recovery,
 * reopenDesktopRecorder dispatch, MODE_IN_COMMUNICATION duplex routing guards, and end-to-end
 * Bluetooth and Wi-Fi Duplex recovery without dropping authenticated sessions.
 */
public class DesktopCaptureRecoveryTest {

    public static void main(String[] args) throws Exception {
        testFocusLossClearsRequestedAndRetriesAfterCallEnds();
        testFocusRequestFailedClearsRequestedRespectsCooldownAndArmsSilenceCheck();
        testFocusDelayedDefersSilenceCheckUntilGain();
        testNeedsReopenBoundedReadErrorsAnd300msSilenceAcrossFocusTransitions();
        testSetupDuplexAudioRoutingGuardsAllCallModes();
        testReopenDesktopRecorderBranchesByStreamSocketVsWifi();
        testBluetoothTransientReadErrorRecoversOnSameSocket();
        testWifiDuplexDefersRoutingDuringVoipAndRecoversOnSameSession();
        System.out.println("DesktopCaptureRecoveryTest: ALL TESTS PASSED");
    }

    private static void testFocusLossClearsRequestedAndRetriesAfterCallEnds() {
        AudioManager am = new AudioManager();
        AtomicLong clockMs = new AtomicLong(10_000L);
        AudioBridgeService.DesktopCapture guard =
                new AudioBridgeService.DesktopCapture(am, clockMs::get);

        guard.updateFocus(true);
        TestSupport.assertTrue("Initial focus should be requested",
                guard.isFocusRequested() && am.focusCalls == 1 && am.activeRequest != null);

        AudioFocusRequest firstReq = am.activeRequest;
        firstReq.listener.onAudioFocusChange(AudioManager.AUDIOFOCUS_LOSS);
        TestSupport.assertTrue("AUDIOFOCUS_LOSS must clear requested flag",
                !guard.isFocusRequested());

        // Within cooldown: must not spin on every audio frame
        guard.updateFocus(true);
        clockMs.addAndGet(AudioBridgeService.DesktopCapture.FOCUS_RETRY_COOLDOWN_MS - 1L);
        guard.updateFocus(true);
        TestSupport.assertTrue("Must not retry focus during cooldown",
                am.focusCalls == 1 && !guard.isFocusRequested());

        // Cooldown elapsed, but active call owns route: must NOT request focus during any call mode
        clockMs.addAndGet(1L);
        int[] callModes = new int[] {
            AudioManager.MODE_RINGTONE,
            AudioManager.MODE_IN_CALL,
            AudioManager.MODE_IN_COMMUNICATION
        };
        for (int callMode : callModes) {
            am.mode = callMode;
            guard.updateFocus(true);
            TestSupport.assertTrue("Must not retry focus while callOwnsRoute() for mode=" + callMode,
                    am.focusCalls == 1 && !guard.isFocusRequested());
        }

        // Call ends -> retry succeeds and arms 300ms digital-zero check
        am.mode = AudioManager.MODE_NORMAL;
        guard.updateFocus(true);
        TestSupport.assertTrue("Focus must be re-requested once callOwnsRoute() is false",
                am.focusCalls == 2 && guard.isFocusRequested() && am.activeRequest != null
                        && am.activeRequest != firstReq);

        // Stale listener from old request must not clobber new request
        firstReq.listener.onAudioFocusChange(AudioManager.AUDIOFOCUS_LOSS);
        TestSupport.assertTrue("Stale focus listener must be ignored", guard.isFocusRequested());

        short[] zeros = new short[320];
        for (int i = 0; i < 14; i++) {
            TestSupport.assertTrue("20ms frame " + i + " should settle before 300ms",
                    !guard.needsReopen(320, zeros, 20));
        }
        TestSupport.assertTrue("300ms of digital zero after AUDIOFOCUS_LOSS re-acquire must trigger reopen",
                guard.needsReopen(320, zeros, 20));
        TestSupport.assertTrue("Silence check only triggers once per focus return",
                !guard.needsReopen(320, zeros, 20));

        guard.updateFocus(false);
        TestSupport.assertTrue("Focus released on capture=false",
                !guard.isFocusRequested() && am.activeRequest == null);
        System.out.println("PASS testFocusLossClearsRequestedAndRetriesAfterCallEnds");
    }

    private static void testFocusRequestFailedClearsRequestedRespectsCooldownAndArmsSilenceCheck() {
        AudioManager am = new AudioManager();
        AtomicLong clockMs = new AtomicLong(5_000L);
        AudioBridgeService.DesktopCapture guard =
                new AudioBridgeService.DesktopCapture(am, clockMs::get);

        am.focusResult = AudioManager.AUDIOFOCUS_REQUEST_FAILED;
        guard.updateFocus(true);
        TestSupport.assertTrue("AUDIOFOCUS_REQUEST_FAILED must clear requested and request",
                am.focusCalls == 1 && !guard.isFocusRequested() && am.activeRequest == null);

        // Immediate retries must be suppressed by cooldown
        for (int i = 0; i < 20; i++) {
            clockMs.addAndGet(20L);
            guard.updateFocus(true);
        }
        TestSupport.assertTrue("Cooldown must prevent per-frame spin after AUDIOFOCUS_REQUEST_FAILED",
                am.focusCalls == 1 && !guard.isFocusRequested());

        // Advance past cooldown while VoIP call holds route -> still skipped
        clockMs.addAndGet(AudioBridgeService.DesktopCapture.FOCUS_RETRY_COOLDOWN_MS);
        am.mode = AudioManager.MODE_IN_COMMUNICATION;
        guard.updateFocus(true);
        TestSupport.assertTrue("Must not retry while MODE_IN_COMMUNICATION holds route",
                am.focusCalls == 1 && !guard.isFocusRequested());

        // Call ends, focus request now succeeds -> arms 300ms silence check
        am.mode = AudioManager.MODE_NORMAL;
        am.focusResult = AudioManager.AUDIOFOCUS_REQUEST_GRANTED;
        guard.updateFocus(true);
        TestSupport.assertTrue("Retry must succeed once callOwnsRoute() is false",
                am.focusCalls == 2 && guard.isFocusRequested() && am.activeRequest != null);

        short[] zeros = new short[480];
        for (int i = 0; i < 29; i++) {
            TestSupport.assertTrue("10ms frame " + i + " should settle before 300ms",
                    !guard.needsReopen(480, zeros, 10));
        }
        TestSupport.assertTrue("300ms of digital zero after AUDIOFOCUS_REQUEST_FAILED recovery must trigger reopen",
                guard.needsReopen(480, zeros, 10));

        // Verify updateFocus(false) after failure clears cooldown/failure state
        am.focusResult = AudioManager.AUDIOFOCUS_REQUEST_FAILED;
        guard.updateFocus(false);
        guard.updateFocus(true);
        TestSupport.assertTrue("Failed request after reset clears requested",
                am.focusCalls == 3 && !guard.isFocusRequested());
        guard.updateFocus(false);
        am.focusResult = AudioManager.AUDIOFOCUS_REQUEST_GRANTED;
        guard.updateFocus(true);
        TestSupport.assertTrue("Fresh unmute after updateFocus(false) requests immediately without stale cooldown",
                am.focusCalls == 4 && guard.isFocusRequested());
        // Fresh unmute should NOT trigger silence check since failure state was cleared on updateFocus(false)
        for (int i = 0; i < 40; i++) {
            TestSupport.assertTrue("Normal silence after fresh unmute must not reopen",
                    !guard.needsReopen(480, zeros, 10));
        }
        System.out.println("PASS testFocusRequestFailedClearsRequestedRespectsCooldownAndArmsSilenceCheck");
    }

    private static void testFocusDelayedDefersSilenceCheckUntilGain() {
        AudioManager am = new AudioManager();
        AtomicLong clockMs = new AtomicLong(1_000L);
        AudioBridgeService.DesktopCapture guard =
                new AudioBridgeService.DesktopCapture(am, clockMs::get);

        am.focusResult = AudioManager.AUDIOFOCUS_REQUEST_FAILED;
        guard.updateFocus(true);
        TestSupport.assertTrue("Failed focus leaves requested=false", !guard.isFocusRequested());

        clockMs.addAndGet(AudioBridgeService.DesktopCapture.FOCUS_RETRY_COOLDOWN_MS);
        am.focusResult = AudioManager.AUDIOFOCUS_REQUEST_DELAYED;
        guard.updateFocus(true);
        TestSupport.assertTrue("Delayed focus marks requested=true",
                guard.isFocusRequested() && am.activeRequest != null);

        short[] zeros = new short[320];
        for (int i = 0; i < 20; i++) {
            TestSupport.assertTrue("Silence check must not fire while focus is still delayed",
                    !guard.needsReopen(320, zeros, 20));
        }

        // Now delayed focus is granted via AUDIOFOCUS_GAIN
        am.activeRequest.listener.onAudioFocusChange(AudioManager.AUDIOFOCUS_GAIN);
        for (int i = 0; i < 14; i++) {
            TestSupport.assertTrue("Settling after delayed AUDIOFOCUS_GAIN",
                    !guard.needsReopen(320, zeros, 20));
        }
        TestSupport.assertTrue("300ms digital zero after delayed AUDIOFOCUS_GAIN must trigger reopen",
                guard.needsReopen(320, zeros, 20));
        System.out.println("PASS testFocusDelayedDefersSilenceCheckUntilGain");
    }

    private static void testNeedsReopenBoundedReadErrorsAnd300msSilenceAcrossFocusTransitions() {
        AudioManager am = new AudioManager();
        AtomicLong clockMs = new AtomicLong(0L);
        AudioBridgeService.DesktopCapture guard =
                new AudioBridgeService.DesktopCapture(am, clockMs::get);

        short[] pcm = new short[320];
        // Bounded read failures: 3 attempts allowed, 4th returns false
        TestSupport.assertTrue("Attempt 1 on ERROR_DEAD_OBJECT", guard.needsReopen(AudioRecord.ERROR_DEAD_OBJECT, pcm, 20));
        TestSupport.assertTrue("Attempt 2 on 0 read", guard.needsReopen(0, pcm, 20));
        TestSupport.assertTrue("Attempt 3 on ERROR_INVALID_OPERATION", guard.needsReopen(AudioRecord.ERROR_INVALID_OPERATION, pcm, 20));
        TestSupport.assertTrue("Attempt 4 must be bounded", !guard.needsReopen(AudioRecord.ERROR_DEAD_OBJECT, pcm, 20));

        // Healthy read resets attempt counter
        TestSupport.assertTrue("Healthy read resets counter", !guard.needsReopen(320, pcm, 20));
        TestSupport.assertTrue("ERROR_BAD_VALUE never retries", !guard.needsReopen(AudioRecord.ERROR_BAD_VALUE, pcm, 20));
        TestSupport.assertTrue("New read failure after healthy read retries again",
                guard.needsReopen(AudioRecord.ERROR_DEAD_OBJECT, pcm, 20));

        // Advisory focus: healthy non-zero audio after AUDIOFOCUS_LOSS_TRANSIENT -> GAIN never reopens
        guard.updateFocus(true);
        am.activeRequest.listener.onAudioFocusChange(AudioManager.AUDIOFOCUS_LOSS_TRANSIENT);
        am.activeRequest.listener.onAudioFocusChange(AudioManager.AUDIOFOCUS_GAIN);
        pcm[10] = 42;
        TestSupport.assertTrue("Non-zero audio cancels silence check immediately",
                !guard.needsReopen(320, pcm, 20));
        pcm[10] = 0;
        for (int i = 0; i < 25; i++) {
            TestSupport.assertTrue("Quiet audio after healthy frame must not trigger reopen",
                    !guard.needsReopen(320, pcm, 20));
        }
        System.out.println("PASS testNeedsReopenBoundedReadErrorsAnd300msSilenceAcrossFocusTransitions");
    }

    private static void testSetupDuplexAudioRoutingGuardsAllCallModes() throws Exception {
        AudioBridgeService svc = new AudioBridgeService();
        AudioManager am = ServiceTestSupport.wireAudioManager(svc);
        try {
            int[] guardedModes = new int[] {
                AudioManager.MODE_IN_COMMUNICATION,
                AudioManager.MODE_IN_CALL,
                AudioManager.MODE_RINGTONE
            };
            for (int mode : guardedModes) {
                am.mode = mode;
                boolean applied = svc.setupDuplexAudioRouting();
                TestSupport.assertTrue("setupDuplexAudioRouting must return false for mode=" + mode, !applied);
                TestSupport.assertTrue("setupDuplexAudioRouting must not call setMode for mode=" + mode,
                        am.setModeCalls.get() == 0);
                TestSupport.assertTrue("AudioManager mode must remain unchanged for mode=" + mode,
                        am.mode == mode);
                TestSupport.assertTrue("savedAudioMode must remain null for mode=" + mode,
                        TestSupport.getField(svc, "savedAudioMode") == null);
            }

            // Once call ends, setupDuplexAudioRouting applies MODE_NORMAL
            am.mode = AudioManager.MODE_NORMAL;
            boolean applied = svc.setupDuplexAudioRouting();
            TestSupport.assertTrue("setupDuplexAudioRouting must apply once in MODE_NORMAL", applied);
            TestSupport.assertTrue("setMode(MODE_NORMAL) should be called once",
                    am.setModeCalls.get() == 1 && am.mode == AudioManager.MODE_NORMAL);
            TestSupport.assertTrue("Second call is idempotent",
                    svc.setupDuplexAudioRouting() && am.setModeCalls.get() == 1);
        } finally {
            svc.onDestroy();
            ((ExecutorService) TestSupport.getField(svc, "controlExecutor"))
                    .awaitTermination(3, TimeUnit.SECONDS);
        }
        System.out.println("PASS testSetupDuplexAudioRoutingGuardsAllCallModes");
    }

    private static void testReopenDesktopRecorderBranchesByStreamSocketVsWifi() throws Exception {
        AtomicInteger streamCreateCalls = new AtomicInteger(0);
        AtomicInteger wifiCreateCalls = new AtomicInteger(0);
        AtomicInteger lastStreamRate = new AtomicInteger(0);
        AtomicInteger lastWifiRate = new AtomicInteger(0);

        AudioBridgeService svc = new AudioBridgeService() {
            @Override
            AudioRecord createAudioRecordWithRetry(int sampleRate, int frameBytes, int gen, AtomicBoolean sessionAlive) {
                streamCreateCalls.incrementAndGet();
                lastStreamRate.set(sampleRate);
                return new AudioRecord(MediaRecorder.AudioSource.MIC, AudioRecord.STATE_INITIALIZED);
            }

            @Override
            AudioRecord createWifiAudioRecord(int sampleRate, int frameBytes, int gen) {
                wifiCreateCalls.incrementAndGet();
                lastWifiRate.set(sampleRate);
                return new AudioRecord(MediaRecorder.AudioSource.MIC, AudioRecord.STATE_INITIALIZED);
            }
        };
        try {
            ((AtomicBoolean) TestSupport.getField(svc, "running")).set(true);
            ((AtomicInteger) TestSupport.getField(svc, "sessionGen")).set(11);
            AtomicBoolean alive = new AtomicBoolean(true);

            // Bluetooth (16 kHz, non-null sessionAlive) -> createAudioRecordWithRetry
            AudioRecord btRec = svc.reopenDesktopRecorder(Protocol.SR_BT, 640, Protocol.WIRELESS_FRAME_MS, 11, alive);
            TestSupport.assertTrue("Bluetooth reopen must succeed", btRec != null);
            TestSupport.assertTrue("Bluetooth reopen must use createAudioRecordWithRetry, not createWifiAudioRecord",
                    streamCreateCalls.get() == 1 && wifiCreateCalls.get() == 0 && lastStreamRate.get() == Protocol.SR_BT);
            btRec.release();

            // USB (48 kHz, non-null sessionAlive) -> createAudioRecordWithRetry
            AudioRecord usbRec = svc.reopenDesktopRecorder(Protocol.SR_USB, 960, Protocol.USB_FRAME_MS, 11, alive);
            TestSupport.assertTrue("USB reopen must succeed", usbRec != null);
            TestSupport.assertTrue("USB reopen must use createAudioRecordWithRetry",
                    streamCreateCalls.get() == 2 && wifiCreateCalls.get() == 0 && lastStreamRate.get() == Protocol.SR_USB);
            usbRec.release();

            // Wi-Fi (16 kHz, null sessionAlive) -> createWifiAudioRecord
            AudioRecord wifiRec = svc.reopenDesktopRecorder(Protocol.SR_WIFI, 640, Protocol.WIRELESS_FRAME_MS, 11, null);
            TestSupport.assertTrue("Wi-Fi reopen must succeed", wifiRec != null);
            TestSupport.assertTrue("Wi-Fi reopen must use createWifiAudioRecord",
                    streamCreateCalls.get() == 2 && wifiCreateCalls.get() == 1 && lastWifiRate.get() == Protocol.SR_WIFI);
            wifiRec.release();
        } finally {
            svc.onDestroy();
            ((ExecutorService) TestSupport.getField(svc, "controlExecutor"))
                    .awaitTermination(3, TimeUnit.SECONDS);
        }
        System.out.println("PASS testReopenDesktopRecorderBranchesByStreamSocketVsWifi");
    }

    private static void testBluetoothTransientReadErrorRecoversOnSameSocket() throws Exception {
        CountDownLatch waitingInCall = new CountDownLatch(1);
        CountDownLatch replacementEntered = new CountDownLatch(1);
        AtomicInteger streamRecorderOpens = new AtomicInteger(0);
        AtomicInteger wifiRecorderOpens = new AtomicInteger(0);

        AudioManager am = new AudioManager() {
            @Override
            public int getMode() {
                int current = mode;
                if (current == MODE_IN_CALL) {
                    waitingInCall.countDown();
                }
                return current;
            }
        };

        AudioRecord broken = new AudioRecord(MediaRecorder.AudioSource.MIC, AudioRecord.STATE_INITIALIZED) {
            @Override
            public int read(short[] pcm, int offset, int count) {
                am.mode = AudioManager.MODE_IN_CALL;
                return AudioRecord.ERROR_DEAD_OBJECT;
            }
        };

        AudioRecord replacement = new AudioRecord(MediaRecorder.AudioSource.MIC, AudioRecord.STATE_INITIALIZED) {
            @Override
            public int read(short[] pcm, int offset, int count) {
                replacementEntered.countDown();
                try {
                    Thread.sleep(20);
                } catch (InterruptedException e) {
                    return 0;
                }
                return count;
            }
        };

        PipedOutputStream peerCtrlOut = new PipedOutputStream();
        PipedInputStream watchIn = new PipedInputStream(peerCtrlOut, 4096);
        ByteArrayOutputStream watchOut = new ByteArrayOutputStream();
        BluetoothSocket clientSock = new BluetoothSocket() {
            @Override
            public InputStream getInputStream() {
                return watchIn;
            }

            @Override
            public OutputStream getOutputStream() {
                return watchOut;
            }
        };

        AtomicBoolean acceptedOnce = new AtomicBoolean(false);
        BluetoothServerSocket serverSock = new BluetoothServerSocket() {
            @Override
            public BluetoothSocket accept(int timeout) throws IOException {
                if (closed.get()) {
                    throw new IOException("closed");
                }
                if (acceptedOnce.compareAndSet(false, true)) {
                    return clientSock;
                }
                try {
                    Thread.sleep(50);
                } catch (InterruptedException ignored) {}
                throw new IOException("Try again");
            }
        };

        BluetoothAdapter adapter = new BluetoothAdapter();
        adapter.setEnabledForTest(true);
        adapter.setNextServerSocketForTest(serverSock);

        AudioBridgeService svc = new AudioBridgeService() {
            @Override
            BluetoothAdapter getBluetoothAdapter() {
                return adapter;
            }

            @Override
            AudioRecord createAudioRecordWithRetry(int sampleRate, int frameBytes, int gen, AtomicBoolean sessionAlive) {
                TestSupport.assertTrue("Bluetooth must open at SR_BT", sampleRate == Protocol.SR_BT);
                return streamRecorderOpens.getAndIncrement() == 0 ? broken : replacement;
            }

            @Override
            AudioRecord createWifiAudioRecord(int sampleRate, int frameBytes, int gen) {
                wifiRecorderOpens.incrementAndGet();
                return super.createWifiAudioRecord(sampleRate, frameBytes, gen);
            }
        };
        TestSupport.setField(svc, "audioManager", am);
        ServiceTestSupport.wireWakeLock(svc);
        ServiceTestSupport.wireWifiLock(svc);

        try {
            svc.startMode(Mode.BLUETOOTH);
            TestSupport.assertTrue("Bluetooth should enter callOwnsRoute wait after transient read error",
                    waitingInCall.await(3, TimeUnit.SECONDS));

            // Confirm keepalive heartbeats are written over the same RFCOMM socket during the call
            int beforeBytes = watchOut.size();
            TestSupport.waitUntil(() -> watchOut.size() > beforeBytes, 2000,
                    "Bluetooth must send keepalive heartbeat during call-route wait");
            byte[] captured = watchOut.toByteArray();
            TestSupport.assertTrue("Heartbeat packet must have protocol magic and TYPE_HEARTBEAT",
                    captured.length >= 8
                            && captured[0] == Protocol.MAGIC_0
                            && captured[1] == Protocol.MAGIC_1
                            && captured[2] == Protocol.TYPE_HEARTBEAT);
            TestSupport.assertTrue("RFCOMM client socket must remain open during call wait",
                    !clientSock.closed.get());
            TestSupport.assertTrue("Broken recorder must be released while waiting",
                    broken.released.get() && streamRecorderOpens.get() == 1);

            // End call -> replacement recorder reopens on same RFCOMM socket via createAudioRecordWithRetry
            am.mode = AudioManager.MODE_NORMAL;
            TestSupport.assertTrue("Bluetooth must reopen and resume capture on same socket after call",
                    replacementEntered.await(3, TimeUnit.SECONDS));
            TestSupport.assertTrue("Bluetooth must reopen via createAudioRecordWithRetry, never createWifiAudioRecord",
                    streamRecorderOpens.get() == 2 && wifiRecorderOpens.get() == 0);
            TestSupport.assertTrue("RFCOMM socket still open after recovery", !clientSock.closed.get());
        } finally {
            try { peerCtrlOut.close(); } catch (IOException ignored) {}
            svc.onDestroy();
            ((ExecutorService) TestSupport.getField(svc, "controlExecutor"))
                    .awaitTermination(5, TimeUnit.SECONDS);
        }
        TestSupport.assertTrue("Focus must be released on Bluetooth teardown", am.activeRequest == null);
        System.out.println("PASS testBluetoothTransientReadErrorRecoversOnSameSocket");
    }

    private static void testWifiDuplexDefersRoutingDuringVoipAndRecoversOnSameSession() throws Exception {
        CountDownLatch wifiReady = new CountDownLatch(1);
        CountDownLatch waitingInVoip = new CountDownLatch(1);
        CountDownLatch replacementEntered = new CountDownLatch(1);
        AtomicInteger wifiRecorderOpens = new AtomicInteger(0);
        AtomicInteger streamRecorderOpens = new AtomicInteger(0);
        AtomicReference<AudioRecord> brokenRef = new AtomicReference<>();

        AudioManager am = new AudioManager() {
            @Override
            public int getMode() {
                int current = mode;
                AudioRecord b = brokenRef.get();
                if (current == MODE_IN_COMMUNICATION && b != null && b.released.get()) {
                    waitingInVoip.countDown();
                }
                return current;
            }
        };
        // Active VoIP call already holds MODE_IN_COMMUNICATION when Wi-Fi Duplex connects!
        am.mode = AudioManager.MODE_IN_COMMUNICATION;

        AudioRecord broken = new AudioRecord(MediaRecorder.AudioSource.MIC, AudioRecord.STATE_INITIALIZED) {
            @Override
            public int read(short[] pcm, int offset, int count) {
                return AudioRecord.ERROR_DEAD_OBJECT;
            }
        };
        brokenRef.set(broken);
        AudioRecord replacement = new AudioRecord(MediaRecorder.AudioSource.MIC, AudioRecord.STATE_INITIALIZED) {
            @Override
            public int read(short[] pcm, int offset, int count) {
                replacementEntered.countDown();
                try {
                    Thread.sleep(20);
                } catch (InterruptedException e) {
                    return 0;
                }
                return count;
            }
        };

        AudioBridgeService svc = new AudioBridgeService() {
            @Override
            DatagramSocket createUdpBoundSocket(int port, boolean broadcast, int timeoutMs, int gen) throws IOException {
                DatagramSocket s = new DatagramSocket(0);
                s.setSoTimeout(timeoutMs);
                if (port == Protocol.UDP_DISCOVERY_PORT) {
                    wifiReady.countDown();
                }
                return s;
            }

            @Override
            AudioRecord createWifiAudioRecord(int sampleRate, int frameBytes, int gen) {
                return wifiRecorderOpens.getAndIncrement() == 0 ? broken : replacement;
            }

            @Override
            AudioRecord createAudioRecordWithRetry(int sampleRate, int frameBytes, int gen, AtomicBoolean sessionAlive) {
                streamRecorderOpens.incrementAndGet();
                return super.createAudioRecordWithRetry(sampleRate, frameBytes, gen, sessionAlive);
            }
        };
        TestSupport.setField(svc, "audioManager", am);
        ServiceTestSupport.wireWakeLock(svc);
        ServiceTestSupport.wireWifiLock(svc);
        svc.wifiIdleTimeoutMs = 60_000L;
        svc.wifiIdlePollMs = 15L;
        svc.wifiDiscoverySocketTimeoutMs = 20;
        svc.wifiPeerTimeoutMs = 60_000L;

        byte[] psk = WifiCrypto.randomBytes(Protocol.WIFI_CRYPTO_KEY_LEN);
        byte[] wn = WifiCrypto.generateHandshakeNonce();
        byte[] pn = WifiCrypto.generateHandshakeNonce();
        WifiCrypto.Session watchSession = new WifiCrypto.Session(psk, wn, pn);
        WifiCrypto.Session pcSession = new WifiCrypto.Session(psk, wn, pn);

        try (DatagramSocket pcUplinkReceiver = new DatagramSocket(0, InetAddress.getLoopbackAddress())) {
            pcUplinkReceiver.setSoTimeout(100);
            svc.startMode(Mode.WIFI);
            TestSupport.assertTrue("Mode.WIFI must initialize sockets before peer injection",
                    wifiReady.await(3, TimeUnit.SECONDS));
            int gen = ((AtomicInteger) TestSupport.getField(svc, "sessionGen")).get();

            TestSupport.setField(svc, "wifiCryptoSession", watchSession);
            svc.onWifiPeerSeen(InetAddress.getLoopbackAddress(), pcUplinkReceiver.getLocalPort(), gen);

            TestSupport.assertTrue("Wi-Fi Duplex must enter DesktopCapture call-route wait during VoIP",
                    waitingInVoip.await(3, TimeUnit.SECONDS));

            // Receive an encrypted keepalive heartbeat sent while waiting on MODE_IN_COMMUNICATION
            AtomicReference<WifiCrypto.DecryptedPacket> hbFrameRef = new AtomicReference<>();
            byte[] rxBuf = new byte[2048];
            WifiCrypto.DecryptedPacket scratch = new WifiCrypto.DecryptedPacket(1024);
            long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(3);
            while (System.nanoTime() < deadline) {
                try {
                    DatagramPacket dp = new DatagramPacket(rxBuf, rxBuf.length);
                    pcUplinkReceiver.receive(dp);
                    if (pcSession.decryptUplinkForTest(rxBuf, dp.getLength(), scratch)
                            && scratch.type == Protocol.TYPE_HEARTBEAT) {
                        hbFrameRef.set(scratch);
                        break;
                    }
                } catch (SocketTimeoutException ignored) {}
            }

            TestSupport.assertTrue("Wi-Fi Duplex must send encrypted TYPE_HEARTBEAT during VoIP wait",
                    hbFrameRef.get() != null);
            TestSupport.assertTrue("Heartbeat during Wi-Fi Duplex call wait must preserve FLAG_DUPLEX",
                    (hbFrameRef.get().flags & Protocol.FLAG_DUPLEX) != 0);
            TestSupport.assertTrue("setupDuplexAudioRouting must NOT call setMode while VoIP holds MODE_IN_COMMUNICATION",
                    am.setModeCalls.get() == 0 && am.mode == AudioManager.MODE_IN_COMMUNICATION);
            TestSupport.assertTrue("Authenticated Wi-Fi session must remain intact during VoIP wait",
                    TestSupport.getField(svc, "wifiCryptoSession") == watchSession && !watchSession.isClosed());
            TestSupport.assertTrue("Broken recorder released with no premature reopen during VoIP",
                    broken.released.get() && wifiRecorderOpens.get() == 1);

            // VoIP call ends -> Wi-Fi Duplex reopens AudioRecord via createWifiAudioRecord and applies duplex routing
            am.mode = AudioManager.MODE_NORMAL;
            TestSupport.assertTrue("Wi-Fi Duplex must reopen recorder and resume capture once VoIP ends",
                    replacementEntered.await(3, TimeUnit.SECONDS));
            TestSupport.waitUntil(() -> am.setModeCalls.get() >= 1, 2000,
                    "Deferred setupDuplexAudioRouting must apply once MODE_IN_COMMUNICATION clears");
            TestSupport.assertTrue("Wi-Fi Duplex must reopen via createWifiAudioRecord, never createAudioRecordWithRetry",
                    wifiRecorderOpens.get() == 2 && streamRecorderOpens.get() == 0);
            TestSupport.assertTrue("Same authenticated WifiCrypto.Session preserved across recovery",
                    TestSupport.getField(svc, "wifiCryptoSession") == watchSession && !watchSession.isClosed());
            TestSupport.assertTrue("Duplex routing applied with MODE_NORMAL after VoIP ends",
                    am.mode == AudioManager.MODE_NORMAL && am.setModeCalls.get() == 1);
        } finally {
            svc.onDestroy();
            ((ExecutorService) TestSupport.getField(svc, "controlExecutor"))
                    .awaitTermination(5, TimeUnit.SECONDS);
        }
        TestSupport.assertTrue("Focus must be released on Wi-Fi Duplex teardown", am.activeRequest == null);
        System.out.println("PASS testWifiDuplexDefersRoutingDuringVoipAndRecoversOnSameSession");
    }
}
