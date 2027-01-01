package com.nomi.watchmic;

import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioTrack;

import java.net.DatagramSocket;
import java.net.InetAddress;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;

/**
 * JVM unit tests verifying:
 * 1. Downlink sequence filtering resets across WifiCrypto.Session rotations and peer epoch changes.
 * 2. AudioTrack.write failures (<= 0 or IllegalStateException) do not refresh echo interlock timers
 *    and reset speaker visual state.
 * 3. Fatal AudioTrack.write errors (ERROR_DEAD_OBJECT / IllegalStateException) release wifiPlayer
 *    without deadlocking wifiPlayerLock and trigger rate-limited recreation in runWifiLoop while
 *    keeping microphone uplink active and unmuted.
 */
public class WifiDuplexRecoveryTest {

    private static byte[] makeLoudPcmFrame(int sampleCount) {
        byte[] pcm = new byte[sampleCount * 2];
        for (int i = 0; i < sampleCount; i++) {
            short sample = (i % 2 == 0) ? (short) 16000 : (short) -16000;
            pcm[i * 2] = (byte) (sample & 0xFF);
            pcm[i * 2 + 1] = (byte) ((sample >>> 8) & 0xFF);
        }
        return pcm;
    }

    private static class FakeAudioTrack extends AudioTrack {
        final AtomicInteger writeCalls = new AtomicInteger(0);
        final AtomicInteger playCalls = new AtomicInteger(0);
        final AtomicInteger stopCalls = new AtomicInteger(0);
        final AtomicInteger releaseCalls = new AtomicInteger(0);
        volatile int writeResult = Integer.MAX_VALUE; // Integer.MAX_VALUE => return sizeInBytes
        volatile boolean throwIllegalStateOnWrite = false;
        volatile Runnable onWriteHook = null;

        @Override
        public void play() {
            playCalls.incrementAndGet();
        }

        @Override
        public void stop() {
            stopCalls.incrementAndGet();
        }

        @Override
        public void release() {
            releaseCalls.incrementAndGet();
        }

        @Override
        public int write(byte[] audioData, int offsetInBytes, int sizeInBytes, int writeMode) {
            writeCalls.incrementAndGet();
            Runnable hook = onWriteHook;
            if (hook != null) {
                hook.run();
            }
            if (throwIllegalStateOnWrite) {
                throw new IllegalStateException("AudioTrack dead");
            }
            return (writeResult == Integer.MAX_VALUE) ? sizeInBytes : writeResult;
        }
    }

    public static void main(String[] args) throws Exception {
        testDownlinkSeqFilterResetsAcrossSessionRotationAndEpochChanges();
        testWriteFailureDoesNotRefreshEchoInterlockAndResetsSpkVis();
        testDeadObjectReleasesPlayerWithoutDeadlockingWifiPlayerLock();
        testRunWifiLoopRecoversPlayerWithRateLimitingAndKeepsMicUnmuted();
        testEchoSuppressedCallbackDeduplicationAndReset();
        System.out.println("WifiDuplexRecoveryTest: ALL TESTS PASSED");
    }

    private static void testDownlinkSeqFilterResetsAcrossSessionRotationAndEpochChanges() {
        byte[] psk = WifiCrypto.randomBytes(Protocol.WIFI_CRYPTO_KEY_LEN);
        byte[] watchNonce1 = WifiCrypto.generateHandshakeNonce();
        byte[] pcNonce1 = WifiCrypto.generateHandshakeNonce();
        byte[] watchNonce2 = WifiCrypto.generateHandshakeNonce();
        byte[] pcNonce2 = WifiCrypto.generateHandshakeNonce();

        WifiCrypto.Session session1 = new WifiCrypto.Session(psk, watchNonce1, pcNonce1);
        WifiCrypto.Session session2 = new WifiCrypto.Session(psk, watchNonce2, pcNonce2);
        try {
            AudioBridgeService.WifiDownlinkSeqFilter filter = new AudioBridgeService.WifiDownlinkSeqFilter();

            // Normal progression within session1
            TestSupport.assertTrue("First packet seq=0 must be accepted", filter.accept(session1, 1L, 0));
            TestSupport.assertTrue("seq=1 must be accepted", filter.accept(session1, 1L, 1));
            TestSupport.assertTrue("Duplicate seq=1 must be rejected", !filter.accept(session1, 1L, 1));
            TestSupport.assertTrue("Stale seq=0 must be rejected", !filter.accept(session1, 1L, 0));

            // Advance session1 into the 1..63 danger zone (e.g. lastSeq = 25)
            TestSupport.assertTrue("seq=25 must be accepted", filter.accept(session1, 1L, 25));
            TestSupport.assertTrue("Stale seq=0 in same session must be rejected", !filter.accept(session1, 1L, 0));
            TestSupport.assertTrue("Stale seq=24 in same session must be rejected", !filter.accept(session1, 1L, 24));

            // Session rotates to session2 (PC reset wifiDownSeq_ to 0): seq=0 must be accepted immediately
            TestSupport.assertTrue("seq=0 must be accepted immediately after session rotation",
                    filter.accept(session2, 1L, 0));
            TestSupport.assertTrue("lastSeq must update to 0 on new session", filter.getLastSeq() == 0);
            TestSupport.assertTrue("seq=1 on new session must be accepted", filter.accept(session2, 1L, 1));

            // Advance session2 to lastSeq=63 (upper edge of 1..63 window), then bump peer epoch
            TestSupport.assertTrue("seq=63 must be accepted", filter.accept(session2, 1L, 63));
            TestSupport.assertTrue("Stale seq=0 in same epoch must be rejected", !filter.accept(session2, 1L, 0));
            TestSupport.assertTrue("seq=0 must be accepted immediately when peer epoch increments",
                    filter.accept(session2, 2L, 0));

            // 16-bit wraparound within the same session/epoch must continue working
            TestSupport.assertTrue("seq=65535 on fresh epoch must be accepted", filter.accept(session2, 3L, 65535));
            TestSupport.assertTrue("Wraparound seq=0 after 65535 must be accepted", filter.accept(session2, 3L, 0));
        } finally {
            session1.close();
            session2.close();
        }

        // Verify AudioBridgeService increments wifiDownlinkSeqEpoch on peer connect/change
        AudioBridgeService service = new AudioBridgeService();
        try {
            ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
            ((AtomicInteger) TestSupport.getField(service, "sessionGen")).set(3);
            ServiceTestSupport.wireServiceHandles(service);

            AtomicLong epoch = (AtomicLong) TestSupport.getField(service, "wifiDownlinkSeqEpoch");
            long beforeConnect = epoch.get();
            InetAddress peer1 = InetAddress.getByName("127.0.0.1");
            service.onWifiPeerSeen(peer1, Protocol.UDP_UPLINK_PORT, 3);
            long afterConnect = epoch.get();
            TestSupport.assertTrue("onWifiPeerSeen on new peer must increment wifiDownlinkSeqEpoch",
                    afterConnect > beforeConnect);

            // Repeated keepalive from same peer/port must NOT increment epoch
            service.onWifiPeerSeen(peer1, Protocol.UDP_UPLINK_PORT, 3);
            TestSupport.assertTrue("Same peer heartbeat must not increment wifiDownlinkSeqEpoch",
                    epoch.get() == afterConnect);
        } catch (Exception e) {
            throw new RuntimeException(e);
        } finally {
            service.onDestroy();
        }

        System.out.println("PASS testDownlinkSeqFilterResetsAcrossSessionRotationAndEpochChanges");
    }

    private static void testWriteFailureDoesNotRefreshEchoInterlockAndResetsSpkVis() {
        ServiceTestSupport.BaseTestableAudioBridgeService service =
                new ServiceTestSupport.BaseTestableAudioBridgeService(5L);
        try {
            byte[] loudPcm = makeLoudPcmFrame(320);
            service.fakeClockMs.set(10_000L);

            // 1. Successful write (> 0): updates lastSpkActiveMs, lastSpkAudioMs, and lastSpkVis
            FakeAudioTrack okTrack = new FakeAudioTrack();
            TestSupport.setField(service, "wifiPlayer", okTrack);
            int writtenOk = service.writeWifiSpeakerFrame(okTrack, loudPcm, 0, loudPcm.length, 10_000L);
            TestSupport.assertTrue("Successful write must return frame byte length", writtenOk == loudPcm.length);
            TestSupport.assertTrue("Successful write must update lastSpkActiveMs",
                    ((Long) TestSupport.getField(service, "lastSpkActiveMs")) == 10_000L);
            TestSupport.assertTrue("Successful write must update lastSpkAudioMs",
                    ((Long) TestSupport.getField(service, "lastSpkAudioMs")) == 10_000L);
            TestSupport.assertTrue("Successful loud write must set lastSpkVis > 0",
                    ((Float) TestSupport.getField(service, "lastSpkVis")) > 0f);
            TestSupport.assertTrue("Successful write must keep wifiPlayer intact",
                    TestSupport.getField(service, "wifiPlayer") == okTrack);

            // 2. Non-fatal write == 0: does NOT refresh lastSpkActiveMs/lastSpkAudioMs, resets lastSpkVis=0, keeps player
            service.fakeClockMs.set(11_000L);
            okTrack.writeResult = 0;
            int writtenZero = service.writeWifiSpeakerFrame(okTrack, loudPcm, 0, loudPcm.length, 11_000L);
            TestSupport.assertTrue("Zero write must return 0", writtenZero == 0);
            TestSupport.assertTrue("Zero write must NOT update lastSpkActiveMs",
                    ((Long) TestSupport.getField(service, "lastSpkActiveMs")) == 10_000L);
            TestSupport.assertTrue("Zero write must NOT update lastSpkAudioMs",
                    ((Long) TestSupport.getField(service, "lastSpkAudioMs")) == 10_000L);
            TestSupport.assertTrue("Zero write must reset lastSpkVis to 0f",
                    ((Float) TestSupport.getField(service, "lastSpkVis")) == 0f);
            TestSupport.assertTrue("Zero write must NOT release wifiPlayer",
                    TestSupport.getField(service, "wifiPlayer") == okTrack && okTrack.releaseCalls.get() == 0);

            // Verify echoSuppressed is now false (11_000 - 10_000 >= 360)
            long sinceSpk = service.fakeClockMs.get() - (Long) TestSupport.getField(service, "lastSpkActiveMs");
            TestSupport.assertTrue("echoSuppressed window must have expired when write returns 0", sinceSpk >= 360L);

            // 3. Fatal ERROR_DEAD_OBJECT: does NOT refresh timers, resets lastSpkVis, releases player & sets cooldown
            service.fakeClockMs.set(12_000L);
            okTrack.writeResult = AudioTrack.ERROR_DEAD_OBJECT;
            int writtenDead = service.writeWifiSpeakerFrame(okTrack, loudPcm, 0, loudPcm.length, 12_000L);
            TestSupport.assertTrue("Dead object write must return ERROR_DEAD_OBJECT",
                    writtenDead == AudioTrack.ERROR_DEAD_OBJECT);
            TestSupport.assertTrue("ERROR_DEAD_OBJECT must NOT refresh lastSpkActiveMs",
                    ((Long) TestSupport.getField(service, "lastSpkActiveMs")) == 10_000L);
            TestSupport.assertTrue("ERROR_DEAD_OBJECT must NOT refresh lastSpkAudioMs",
                    ((Long) TestSupport.getField(service, "lastSpkAudioMs")) == 10_000L);
            TestSupport.assertTrue("ERROR_DEAD_OBJECT must reset lastSpkVis to 0f",
                    ((Float) TestSupport.getField(service, "lastSpkVis")) == 0f);
            TestSupport.assertTrue("ERROR_DEAD_OBJECT must clear wifiPlayer",
                    TestSupport.getField(service, "wifiPlayer") == null);
            TestSupport.assertTrue("ERROR_DEAD_OBJECT must stop and release failed AudioTrack",
                    okTrack.stopCalls.get() == 1 && okTrack.releaseCalls.get() == 1);
            TestSupport.assertTrue("Recovery must be rate-limited immediately after ERROR_DEAD_OBJECT",
                    !service.canCreateWifiPlayer(12_000L));
            TestSupport.assertTrue("Recovery must remain rate-limited before cooldown elapses",
                    !service.canCreateWifiPlayer(12_999L));
            TestSupport.assertTrue("Recovery must be allowed once cooldown elapses",
                    service.canCreateWifiPlayer(13_000L));

            // 4. Fatal IllegalStateException: does NOT refresh timers, resets lastSpkVis, releases player & sets cooldown
            FakeAudioTrack iseTrack = new FakeAudioTrack();
            iseTrack.throwIllegalStateOnWrite = true;
            TestSupport.setField(service, "wifiPlayer", iseTrack);
            TestSupport.setField(service, "lastSpkVis", 0.75f);
            service.fakeClockMs.set(14_000L);
            int writtenIse = service.writeWifiSpeakerFrame(iseTrack, loudPcm, 0, loudPcm.length, 14_000L);
            TestSupport.assertTrue("IllegalStateException must return negative error code", writtenIse < 0);
            TestSupport.assertTrue("IllegalStateException must NOT refresh lastSpkActiveMs",
                    ((Long) TestSupport.getField(service, "lastSpkActiveMs")) == 10_000L);
            TestSupport.assertTrue("IllegalStateException must reset lastSpkVis to 0f",
                    ((Float) TestSupport.getField(service, "lastSpkVis")) == 0f);
            TestSupport.assertTrue("IllegalStateException must clear wifiPlayer",
                    TestSupport.getField(service, "wifiPlayer") == null);
            TestSupport.assertTrue("IllegalStateException must stop and release failed AudioTrack",
                    iseTrack.stopCalls.get() == 1 && iseTrack.releaseCalls.get() == 1);
            TestSupport.assertTrue("Recovery must be rate-limited after IllegalStateException",
                    !service.canCreateWifiPlayer(14_500L) && service.canCreateWifiPlayer(15_000L));
        } finally {
            service.onDestroy();
        }

        System.out.println("PASS testWriteFailureDoesNotRefreshEchoInterlockAndResetsSpkVis");
    }

    private static void testDeadObjectReleasesPlayerWithoutDeadlockingWifiPlayerLock() throws Exception {
        ServiceTestSupport.BaseTestableAudioBridgeService service =
                new ServiceTestSupport.BaseTestableAudioBridgeService(5L);
        try {
            byte[] loudPcm = makeLoudPcmFrame(320);
            service.fakeClockMs.set(20_000L);

            CountDownLatch enteredWrite = new CountDownLatch(1);
            CountDownLatch allowWriteReturn = new CountDownLatch(1);
            FakeAudioTrack slowDeadTrack = new FakeAudioTrack();
            slowDeadTrack.writeResult = AudioTrack.ERROR_DEAD_OBJECT;
            slowDeadTrack.onWriteHook = () -> {
                enteredWrite.countDown();
                try {
                    allowWriteReturn.await(3, TimeUnit.SECONDS);
                } catch (InterruptedException ignored) {}
            };
            TestSupport.setField(service, "wifiPlayer", slowDeadTrack);

            Thread writerThread = new Thread(() ->
                    service.writeWifiSpeakerFrame(slowDeadTrack, loudPcm, 0, loudPcm.length, 20_000L));
            writerThread.start();

            TestSupport.assertTrue("Writer thread must enter AudioTrack.write",
                    enteredWrite.await(2, TimeUnit.SECONDS));

            // While writerThread is inside AudioTrack.write, wifiPlayerLock MUST NOT be held,
            // so concurrent releaseWifiPlayerIfMatch / wifiPlayerLock acquisition must succeed immediately.
            Object lock = TestSupport.getField(service, "wifiPlayerLock");
            CountDownLatch lockAcquired = new CountDownLatch(1);
            Thread releaserThread = new Thread(() -> {
                synchronized (lock) {
                    lockAcquired.countDown();
                }
            });
            releaserThread.start();
            TestSupport.assertTrue("wifiPlayerLock must NOT be held across AudioTrack.write",
                    lockAcquired.await(1, TimeUnit.SECONDS));
            releaserThread.join(1000L);

            allowWriteReturn.countDown();
            writerThread.join(2000L);
            TestSupport.assertTrue("Writer thread must finish cleanly without deadlock", !writerThread.isAlive());
            TestSupport.assertTrue("Dead AudioTrack must be cleared after write returns ERROR_DEAD_OBJECT",
                    TestSupport.getField(service, "wifiPlayer") == null);
            TestSupport.assertTrue("Dead AudioTrack must be released once",
                    slowDeadTrack.releaseCalls.get() == 1);
        } finally {
            service.onDestroy();
        }

        System.out.println("PASS testDeadObjectReleasesPlayerWithoutDeadlockingWifiPlayerLock");
    }

    private static void testRunWifiLoopRecoversPlayerWithRateLimitingAndKeepsMicUnmuted() throws Exception {
        final List<FakeAudioTrack> createdTracks = Collections.synchronizedList(new ArrayList<>());
        final AtomicInteger createAttempts = new AtomicInteger(0);
        final AtomicBoolean failNextCreate = new AtomicBoolean(false);
        final CountDownLatch firstTrackReady = new CountDownLatch(1);
        final CountDownLatch secondTrackReady = new CountDownLatch(1);

        ServiceTestSupport.BaseTestableAudioBridgeService service =
                new ServiceTestSupport.BaseTestableAudioBridgeService(10L) {
                    @Override
                    DatagramSocket createUdpBoundSocket(int port, boolean broadcast, int timeoutMs, int gen)
                            throws java.io.IOException {
                        DatagramSocket sock = new DatagramSocket(0);
                        sock.setSoTimeout(timeoutMs);
                        return sock;
                    }

                    @Override
                    AudioTrack createWifiAudioTrack(AudioAttributes attrs, AudioFormat format, int bufferSizeInBytes) {
                        int attempt = createAttempts.incrementAndGet();
                        if (failNextCreate.compareAndSet(true, false)) {
                            throw new IllegalStateException("Simulated transient AudioFlinger failure");
                        }
                        FakeAudioTrack track = new FakeAudioTrack();
                        createdTracks.add(track);
                        if (createdTracks.size() == 1) {
                            firstTrackReady.countDown();
                        } else if (createdTracks.size() == 2) {
                            secondTrackReady.countDown();
                        }
                        return track;
                    }
                };

        WifiCrypto.Session session = null;
        try {
            service.fakeClockMs.set(50_000L);
            service.allowWifiAudioRecord = true;
            service.wifiPeerTimeoutMs = 60_000L;
            service.wifiPlayerRecoveryCooldownMs = 1000L;

            byte[] psk = WifiCrypto.randomBytes(Protocol.WIFI_CRYPTO_KEY_LEN);
            byte[] watchNonce = WifiCrypto.generateHandshakeNonce();
            byte[] pcNonce = WifiCrypto.generateHandshakeNonce();
            TestSupport.setField(service, "wifiPsk", psk);
            TestSupport.setField(service, "wifiWatchNonce", watchNonce);

            service.startMode(Mode.WIFI);

            // Wait briefly for startMode to initialize sessionGen and sockets, then inject authenticated peer
            long deadline = System.currentTimeMillis() + 3000L;
            while (service.getCurrentMode() != Mode.WIFI && System.currentTimeMillis() < deadline) {
                Thread.sleep(10L);
            }
            int gen = ((AtomicInteger) TestSupport.getField(service, "sessionGen")).get();
            session = new WifiCrypto.Session(psk, watchNonce, pcNonce);
            TestSupport.setField(service, "wifiCryptoSession", session);
            service.onWifiPeerSeen(InetAddress.getByName("127.0.0.1"), Protocol.UDP_UPLINK_PORT, gen);

            TestSupport.assertTrue("Initial Wi-Fi AudioTrack must be created",
                    firstTrackReady.await(3, TimeUnit.SECONDS));
            FakeAudioTrack track1 = createdTracks.get(0);

            // Wait until wifiPlayer field is published
            deadline = System.currentTimeMillis() + 2000L;
            while (TestSupport.getField(service, "wifiPlayer") != track1 && System.currentTimeMillis() < deadline) {
                Thread.sleep(5L);
            }
            TestSupport.assertTrue("Initial wifiPlayer must be published",
                    TestSupport.getField(service, "wifiPlayer") == track1);

            // Trigger ERROR_DEAD_OBJECT on track1 and configure next recovery attempt to fail transiently once
            byte[] loudPcm = makeLoudPcmFrame(320);
            track1.writeResult = AudioTrack.ERROR_DEAD_OBJECT;
            failNextCreate.set(true);
            service.fakeClockMs.set(51_000L);
            int res = service.writeWifiSpeakerFrame(track1, loudPcm, 0, loudPcm.length, 51_000L);
            TestSupport.assertTrue("Dead track write must return ERROR_DEAD_OBJECT",
                    res == AudioTrack.ERROR_DEAD_OBJECT);
            TestSupport.assertTrue("track1 must be released and wifiPlayer cleared",
                    TestSupport.getField(service, "wifiPlayer") == null && track1.releaseCalls.get() == 1);

            // Stay inside cooldown (51_500 < 52_000): runWifiLoop must NOT recreate wifiPlayer yet
            service.fakeClockMs.set(51_500L);
            Thread.sleep(60L);
            TestSupport.assertTrue("Recreation must be rate-limited during cooldown",
                    createAttempts.get() == 1 && TestSupport.getField(service, "wifiPlayer") == null);
            TestSupport.assertTrue("Session must remain active and unmuted during recovery cooldown",
                    service.getCurrentMode() == Mode.WIFI && !service.isMuted() && service.getActiveError() == null);
            TestSupport.assertTrue("lastSpkActiveMs must remain 0 so echoSuppressed is false",
                    ((Long) TestSupport.getField(service, "lastSpkActiveMs")) == 0L);

            // Advance past first cooldown (52_000): transient create failure occurs, session stays alive & backs off
            service.fakeClockMs.set(52_000L);
            deadline = System.currentTimeMillis() + 2000L;
            while (createAttempts.get() < 2 && System.currentTimeMillis() < deadline) {
                Thread.sleep(10L);
            }
            TestSupport.assertTrue("Transient recovery failure must be attempted after cooldown",
                    createAttempts.get() == 2);
            Thread.sleep(60L);
            TestSupport.assertTrue("Transient recovery failure must NOT kill Wi-Fi session",
                    service.getCurrentMode() == Mode.WIFI && service.getActiveError() == null);
            TestSupport.assertTrue("Second failure must apply another cooldown window",
                    createAttempts.get() == 2 && TestSupport.getField(service, "wifiPlayer") == null);

            // Advance past second cooldown (53_000): recovery succeeds and installs track2
            service.fakeClockMs.set(53_000L);
            TestSupport.assertTrue("Second AudioTrack must be recreated after backoff elapses",
                    secondTrackReady.await(3, TimeUnit.SECONDS));
            deadline = System.currentTimeMillis() + 2000L;
            while (TestSupport.getField(service, "wifiPlayer") == null && System.currentTimeMillis() < deadline) {
                Thread.sleep(5L);
            }
            FakeAudioTrack track2 = createdTracks.get(1);
            TestSupport.assertTrue("Recovered wifiPlayer must be published",
                    TestSupport.getField(service, "wifiPlayer") == track2);

            // Verify recovered track2 plays audio and resumes normal echo interlock
            int recoveredWrite = service.writeWifiSpeakerFrame(track2, loudPcm, 0, loudPcm.length, 53_100L);
            TestSupport.assertTrue("Recovered track must write full frame", recoveredWrite == loudPcm.length);
            TestSupport.assertTrue("Recovered track write must refresh lastSpkActiveMs",
                    ((Long) TestSupport.getField(service, "lastSpkActiveMs")) == 53_100L);
        } finally {
            service.onDestroy();
            if (session != null) {
                session.close();
            }
        }

        System.out.println("PASS testRunWifiLoopRecoversPlayerWithRateLimitingAndKeepsMicUnmuted");
    }

    private static void testEchoSuppressedCallbackDeduplicationAndReset() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        List<Boolean> events = Collections.synchronizedList(new ArrayList<>());
        service.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override public void onConnectionChanged(boolean connected) {}
            @Override public void onAudioLevel(float level) {}
            @Override public void onMuteChanged(boolean muted) {}
            @Override public void onEchoSuppressedChanged(boolean suppressed) {
                events.add(suppressed);
            }
        });

        try {
            TestSupport.assertTrue("Initial isEchoSuppressed must be false", !service.isEchoSuppressed());

            java.lang.reflect.Method notifyEcho = AudioBridgeService.class.getDeclaredMethod(
                    "notifyEchoSuppressed", boolean.class);
            notifyEcho.setAccessible(true);
            java.lang.reflect.Method resetSpk = AudioBridgeService.class.getDeclaredMethod("resetSpeakerVisualState");
            resetSpk.setAccessible(true);
            java.lang.reflect.Method notifyConn = AudioBridgeService.class.getDeclaredMethod(
                    "notifyConnected", boolean.class);
            notifyConn.setAccessible(true);

            // Repeated false is a no-op
            notifyEcho.invoke(service, false);
            TestSupport.assertTrue("Unchanged false must not dispatch callback", events.isEmpty());

            // Transition to true dispatches once; repeated true is deduplicated
            notifyEcho.invoke(service, true);
            notifyEcho.invoke(service, true);
            notifyEcho.invoke(service, true);
            TestSupport.assertTrue("isEchoSuppressed must be true", service.isEchoSuppressed());
            TestSupport.assertEquals("Repeated true must dispatch exactly once", 1, events.size());
            TestSupport.assertEquals("First event must be true", Boolean.TRUE, events.get(0));

            // resetSpeakerVisualState resets to false and dispatches once
            resetSpk.invoke(service);
            resetSpk.invoke(service);
            TestSupport.assertTrue("resetSpeakerVisualState must clear echoSuppressed", !service.isEchoSuppressed());
            TestSupport.assertEquals("Reset to false must dispatch once", 2, events.size());
            TestSupport.assertEquals("Second event must be false", Boolean.FALSE, events.get(1));

            // notifyConnected(false) also clears echoSuppressed immediately
            notifyEcho.invoke(service, true);
            TestSupport.assertTrue("isEchoSuppressed true before disconnect", service.isEchoSuppressed());
            notifyConn.invoke(service, false);
            TestSupport.assertTrue("Disconnect must clear echoSuppressed", !service.isEchoSuppressed());
            TestSupport.assertEquals("Disconnect must dispatch false transition", 4, events.size());
            TestSupport.assertEquals("Fourth event must be false", Boolean.FALSE, events.get(3));
        } finally {
            service.onDestroy();
        }

        System.out.println("PASS testEchoSuppressedCallbackDeduplicationAndReset");
    }
}
