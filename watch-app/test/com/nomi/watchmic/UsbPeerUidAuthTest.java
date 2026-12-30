package com.nomi.watchmic;

import android.app.Notification;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.media.MediaRecorder;
import android.net.Credentials;
import android.net.LocalServerSocket;
import android.net.LocalSocket;
import android.net.wifi.WifiManager;
import android.os.PowerManager;
import android.os.Process;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataInputStream;
import java.io.IOException;
import java.io.PipedInputStream;
import java.io.PipedOutputStream;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.ServerSocket;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

/**
 * JVM unit tests verifying USB abstract LocalServerSocket binding and peer UID enforcement:
 * 1. USB mode binds abstract socket Protocol.USB_SOCKET_NAME and does not bind TCP 127.0.0.1:19681.
 * 2. Connections with Process.SHELL_UID (2000) and UID 0 (adb root) are accepted, stream 48 kHz
 *    960-byte TYPE_MIC_AUDIO frames, and can issue TYPE_CTRL mute toggles.
 * 3. Connections with an unprivileged app UID (e.g. 10123), null credentials, or credential
 *    lookup IOException are immediately rejected and closed without preempting an active SHELL_UID
 *    session or altering mute state.
 * 4. stopBridge() and rapid mode switches cleanly close LocalServerSocket without leaking handles.
 */
public class UsbPeerUidAuthTest {

    private static final int LEGACY_TCP_USB_PORT = 19681;
    private static final int UNAUTH_APP_UID = 10123;

    public static void main(String[] args) throws Exception {
        testUsbModeBindsAbstractSocketNotLegacyTcpPort();
        testShellUidAcceptedAndStreamsAudioAndHandlesCtrl();
        testRootUidAcceptedForAdbRoot();
        testUnauthorizedAppUidRejectedWithoutPreemptingActiveShellSession();
        testMissingAndErrorCredentialsRejectedWithoutPreempting();
        testRapidModeSwitchAndStopClosesLocalServerSocket();
        System.out.println("UsbPeerUidAuthTest: ALL TESTS PASSED");
    }

    private static void testUsbModeBindsAbstractSocketNotLegacyTcpPort() throws Exception {
        TestableUsbService service = new TestableUsbService();
        try {
            service.startMode(Mode.USB);
            TestSupport.waitUntil(() -> service.lastServerSocket.get() != null, 2000,
                    "USB mode must create LocalServerSocket");

            LocalServerSocket server = service.lastServerSocket.get();
            TestSupport.assertTrue("USB LocalServerSocket must bind Protocol.USB_SOCKET_NAME, got: " + server.name,
                    Protocol.USB_SOCKET_NAME.equals(server.name));
            TestSupport.assertTrue("USB LocalServerSocket must stay open while active", !server.closed.get());

            // Confirm legacy TCP loopback port 19681 is NOT bound by USB mode
            try (ServerSocket probe = new ServerSocket()) {
                probe.setReuseAddress(false);
                probe.bind(new InetSocketAddress(InetAddress.getByAddress(new byte[]{127, 0, 0, 1}), LEGACY_TCP_USB_PORT));
            }
        } finally {
            service.onDestroy();
        }
        System.out.println("PASS testUsbModeBindsAbstractSocketNotLegacyTcpPort");
    }

    private static void testShellUidAcceptedAndStreamsAudioAndHandlesCtrl() throws Exception {
        TestableUsbService service = new TestableUsbService();
        CountDownLatch connectedLatch = new CountDownLatch(1);
        service.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override
            public void onConnectionChanged(boolean connected) {
                if (connected) {
                    connectedLatch.countDown();
                }
            }

            @Override
            public void onAudioLevel(float level) {}

            @Override
            public void onMuteChanged(boolean muted) {}
        });

        try {
            service.startMode(Mode.USB);
            TestSupport.waitUntil(() -> service.lastServerSocket.get() != null, 2000,
                    "USB LocalServerSocket should be created");

            PipedOutputStream peerToWatch = new PipedOutputStream();
            PipedInputStream watchIn = new PipedInputStream(peerToWatch, 4096);
            PipedOutputStream watchOut = new PipedOutputStream();
            PipedInputStream peerFromWatch = new PipedInputStream(watchOut, 16384);

            LocalSocket shellSock = new LocalSocket(
                    new Credentials(4200, Process.SHELL_UID, Process.SHELL_UID),
                    watchIn,
                    watchOut);
            service.lastServerSocket.get().enqueueClientForTest(shellSock);

            TestSupport.assertTrue("SHELL_UID peer must be accepted and trigger onConnectionChanged(true)",
                    connectedLatch.await(2, TimeUnit.SECONDS));
            TestSupport.assertTrue("Accepted SHELL_UID socket must stay open", !shellSock.closed.get());

            // Verify 48 kHz 10ms (960-byte payload) TYPE_MIC_AUDIO frame arrives
            DataInputStream dis = new DataInputStream(peerFromWatch);
            Frame audioFrame = readNextFrame(dis);
            TestSupport.assertTrue("Expected TYPE_MIC_AUDIO, got type=" + audioFrame.type,
                    audioFrame.type == Protocol.TYPE_MIC_AUDIO);
            TestSupport.assertTrue("Expected 48 kHz USB audio frame, got " + audioFrame.sampleRateKhz,
                    audioFrame.sampleRateKhz == 48);
            TestSupport.assertTrue("Expected 960-byte 10ms 48kHz PCM payload, got " + audioFrame.payloadLen,
                    audioFrame.payloadLen == 960);

            // Verify authorized SHELL_UID peer can mute via TYPE_CTRL
            peerToWatch.write(buildCtrlFrame(Protocol.FLAG_MUTED));
            peerToWatch.flush();
            TestSupport.waitUntil(service::isMuted, 2000, "Authorized SHELL_UID TYPE_CTRL mute must take effect");

            peerToWatch.close();
            peerFromWatch.close();
        } finally {
            service.onDestroy();
        }
        System.out.println("PASS testShellUidAcceptedAndStreamsAudioAndHandlesCtrl");
    }

    private static void testRootUidAcceptedForAdbRoot() throws Exception {
        TestSupport.assertTrue("SHELL_UID must be allowed", AudioBridgeService.isAllowedUsbPeerUid(Process.SHELL_UID));
        TestSupport.assertTrue("UID 0 (adb root) must be allowed", AudioBridgeService.isAllowedUsbPeerUid(0));
        TestSupport.assertTrue("Unprivileged app UID must be rejected", !AudioBridgeService.isAllowedUsbPeerUid(UNAUTH_APP_UID));
        TestSupport.assertTrue("Negative UID must be rejected", !AudioBridgeService.isAllowedUsbPeerUid(-1));

        TestableUsbService service = new TestableUsbService();
        CountDownLatch connectedLatch = new CountDownLatch(1);
        service.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override
            public void onConnectionChanged(boolean connected) {
                if (connected) {
                    connectedLatch.countDown();
                }
            }

            @Override
            public void onAudioLevel(float level) {}

            @Override
            public void onMuteChanged(boolean muted) {}
        });

        try {
            service.startMode(Mode.USB);
            TestSupport.waitUntil(() -> service.lastServerSocket.get() != null, 2000,
                    "USB LocalServerSocket should be created");

            PipedOutputStream peerToWatch = new PipedOutputStream();
            PipedInputStream watchIn = new PipedInputStream(peerToWatch, 4096);
            ByteArrayOutputStream watchOut = new ByteArrayOutputStream();
            LocalSocket rootSock = new LocalSocket(new Credentials(1, 0, 0), watchIn, watchOut);
            service.lastServerSocket.get().enqueueClientForTest(rootSock);

            TestSupport.assertTrue("UID 0 (adb root) peer must be accepted", connectedLatch.await(2, TimeUnit.SECONDS));
            TestSupport.assertTrue("Accepted UID 0 socket must stay open", !rootSock.closed.get());
            peerToWatch.close();
        } finally {
            service.onDestroy();
        }
        System.out.println("PASS testRootUidAcceptedForAdbRoot");
    }

    private static void testUnauthorizedAppUidRejectedWithoutPreemptingActiveShellSession() throws Exception {
        TestableUsbService service = new TestableUsbService();
        CountDownLatch connectedLatch = new CountDownLatch(1);
        service.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override
            public void onConnectionChanged(boolean connected) {
                if (connected) {
                    connectedLatch.countDown();
                }
            }

            @Override
            public void onAudioLevel(float level) {}

            @Override
            public void onMuteChanged(boolean muted) {}
        });

        try {
            service.startMode(Mode.USB);
            TestSupport.waitUntil(() -> service.lastServerSocket.get() != null, 2000,
                    "USB LocalServerSocket should be created");

            // Establish legitimate SHELL_UID session and mute the watch
            PipedOutputStream legitToWatch = new PipedOutputStream();
            PipedInputStream legitWatchIn = new PipedInputStream(legitToWatch, 4096);
            PipedOutputStream legitWatchOut = new PipedOutputStream();
            PipedInputStream legitFromWatch = new PipedInputStream(legitWatchOut, 16384);

            LocalSocket legitSock = new LocalSocket(
                    new Credentials(4201, Process.SHELL_UID, Process.SHELL_UID),
                    legitWatchIn,
                    legitWatchOut);
            service.lastServerSocket.get().enqueueClientForTest(legitSock);

            TestSupport.assertTrue("Legitimate SHELL_UID session must connect",
                    connectedLatch.await(2, TimeUnit.SECONDS));

            service.setMuted(true);
            TestSupport.assertTrue("Service must be muted before attack attempt", service.isMuted());

            // Connect unauthorized Android app (UID 10123) attempting to preempt and unmute
            byte[] unmuteCtrl = buildCtrlFrame((byte) 0x00);
            ByteArrayOutputStream attackerOut = new ByteArrayOutputStream();
            LocalSocket attackerSock = new LocalSocket(
                    new Credentials(9999, UNAUTH_APP_UID, UNAUTH_APP_UID),
                    new ByteArrayInputStream(unmuteCtrl),
                    attackerOut);
            service.lastServerSocket.get().enqueueClientForTest(attackerSock);

            TestSupport.waitUntil(attackerSock.closed::get, 2000,
                    "Unauthorized app UID socket must be rejected and closed immediately");

            // Give a brief window to ensure no delayed preemption or unmute occurs
            Thread.sleep(80);
            TestSupport.assertTrue("Unauthorized app UID must receive 0 bytes, got " + attackerOut.size(),
                    attackerOut.size() == 0);
            TestSupport.assertTrue("Unauthorized app UID TYPE_CTRL unmute must NOT change mute state",
                    service.isMuted());
            TestSupport.assertTrue("Unauthorized app UID must NOT preempt active SHELL_UID session",
                    !legitSock.closed.get());
            TestSupport.assertTrue("Service must remain connected to legitimate SHELL_UID session",
                    service.isConnected());

            // Verify legitimate session is still alive and receiving muted DTX heartbeat frames
            DataInputStream dis = new DataInputStream(legitFromWatch);
            boolean sawMutedHeartbeat = false;
            for (int i = 0; i < 64; i++) {
                Frame f = readNextFrame(dis);
                if (f.type == Protocol.TYPE_HEARTBEAT && (f.flags & Protocol.FLAG_MUTED) != 0) {
                    sawMutedHeartbeat = true;
                    break;
                }
            }
            TestSupport.assertTrue("Legitimate SHELL_UID session must continue receiving muted DTX heartbeats",
                    sawMutedHeartbeat);

            legitToWatch.close();
            legitFromWatch.close();
        } finally {
            service.onDestroy();
        }
        System.out.println("PASS testUnauthorizedAppUidRejectedWithoutPreemptingActiveShellSession");
    }

    private static void testMissingAndErrorCredentialsRejectedWithoutPreempting() throws Exception {
        TestableUsbService service = new TestableUsbService();
        CountDownLatch connectedLatch = new CountDownLatch(1);
        service.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override
            public void onConnectionChanged(boolean connected) {
                if (connected) {
                    connectedLatch.countDown();
                }
            }

            @Override
            public void onAudioLevel(float level) {}

            @Override
            public void onMuteChanged(boolean muted) {}
        });

        try {
            service.startMode(Mode.USB);
            TestSupport.waitUntil(() -> service.lastServerSocket.get() != null, 2000,
                    "USB LocalServerSocket should be created");

            PipedOutputStream legitToWatch = new PipedOutputStream();
            PipedInputStream legitWatchIn = new PipedInputStream(legitToWatch, 4096);
            ByteArrayOutputStream legitWatchOut = new ByteArrayOutputStream();
            LocalSocket legitSock = new LocalSocket(
                    new Credentials(4202, Process.SHELL_UID, Process.SHELL_UID),
                    legitWatchIn,
                    legitWatchOut);
            service.lastServerSocket.get().enqueueClientForTest(legitSock);
            TestSupport.assertTrue("SHELL_UID session must connect", connectedLatch.await(2, TimeUnit.SECONDS));

            LocalSocket nullCredsSock = new LocalSocket(
                    (Credentials) null,
                    new ByteArrayInputStream(buildCtrlFrame((byte) 0x00)),
                    new ByteArrayOutputStream());
            LocalSocket errorCredsSock = new LocalSocket(
                    new IOException("SO_PEERCRED failed"),
                    new ByteArrayInputStream(buildCtrlFrame((byte) 0x00)),
                    new ByteArrayOutputStream());

            service.lastServerSocket.get().enqueueClientForTest(nullCredsSock);
            service.lastServerSocket.get().enqueueClientForTest(errorCredsSock);

            TestSupport.waitUntil(nullCredsSock.closed::get, 2000, "Null credentials peer must be closed");
            TestSupport.waitUntil(errorCredsSock.closed::get, 2000, "Peer with getPeerCredentials IOException must be closed");

            TestSupport.assertTrue("Rejected peers must not preempt active SHELL_UID socket", !legitSock.closed.get());
            TestSupport.assertTrue("Service must remain connected after rejecting invalid peers", service.isConnected());

            legitToWatch.close();
        } finally {
            service.onDestroy();
        }
        System.out.println("PASS testMissingAndErrorCredentialsRejectedWithoutPreempting");
    }

    private static void testRapidModeSwitchAndStopClosesLocalServerSocket() throws Exception {
        TestableUsbService service = new TestableUsbService();
        try {
            service.startMode(Mode.USB);
            TestSupport.waitUntil(() -> service.createdServers.size() == 1, 2000, "First USB server should start");
            LocalServerSocket first = service.createdServers.get(0);

            service.stopBridge();
            TestSupport.waitUntil(() -> first.closed.get() && service.getCurrentMode() == Mode.NONE, 2000,
                    "stopBridge must close LocalServerSocket and reset mode");

            service.startMode(Mode.USB);
            TestSupport.waitUntil(() -> service.createdServers.size() == 2, 2000, "Second USB server should start");
            LocalServerSocket second = service.createdServers.get(1);
            TestSupport.assertTrue("Second USB server must be open", !second.closed.get());

            service.onDestroy();
            TestSupport.waitUntil(second.closed::get, 2000, "onDestroy must close LocalServerSocket");
        } finally {
            service.onDestroy();
        }
        System.out.println("PASS testRapidModeSwitchAndStopClosesLocalServerSocket");
    }

    private static byte[] buildCtrlFrame(byte flags) {
        return new byte[]{
                Protocol.MAGIC_0,
                Protocol.MAGIC_1,
                Protocol.TYPE_CTRL,
                flags,
                0x00,
                48,
                0x00,
                0x00
        };
    }

    private static class Frame {
        final int type;
        final int flags;
        final int sampleRateKhz;
        final int payloadLen;

        Frame(int type, int flags, int sampleRateKhz, int payloadLen) {
            this.type = type;
            this.flags = flags;
            this.sampleRateKhz = sampleRateKhz;
            this.payloadLen = payloadLen;
        }
    }

    private static Frame readNextFrame(DataInputStream dis) throws IOException {
        while (true) {
            int b0 = dis.readUnsignedByte();
            if (b0 != (Protocol.MAGIC_0 & 0xFF)) continue;
            int b1 = dis.readUnsignedByte();
            if (b1 != (Protocol.MAGIC_1 & 0xFF)) continue;
            int type = dis.readUnsignedByte();
            int flags = dis.readUnsignedByte();
            dis.readUnsignedByte(); // battery
            int srKhz = dis.readUnsignedByte();
            int len = dis.readUnsignedShort();
            byte[] payload = new byte[len];
            dis.readFully(payload);
            return new Frame(type, flags, srKhz, len);
        }
    }

    private static class SyntheticAudioRecord extends AudioRecord {
        SyntheticAudioRecord() {
            super(MediaRecorder.AudioSource.MIC, AudioRecord.STATE_INITIALIZED);
        }

        @Override
        public int read(short[] audioData, int offsetInShorts, int sizeInShorts) {
            for (int i = 0; i < sizeInShorts; i++) {
                audioData[offsetInShorts + i] = (short) ((i % 2 == 0) ? 1200 : -1200);
            }
            try {
                Thread.sleep(5);
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                return -1;
            }
            return sizeInShorts;
        }
    }

    private static class TestableUsbService extends AudioBridgeService {
        final PowerManager.WakeLock testWakeLock = new PowerManager().createTestWakeLock();
        final WifiManager.WifiLock testWifiLock = new WifiManager().createTestWifiLock();
        final AudioManager testAudioManager = new AudioManager();
        final AtomicReference<LocalServerSocket> lastServerSocket = new AtomicReference<>();
        final List<LocalServerSocket> createdServers = Collections.synchronizedList(new ArrayList<>());

        TestableUsbService() throws Exception {
            TestSupport.setField(this, "wakeLock", testWakeLock);
            TestSupport.setField(this, "wifiLock", testWifiLock);
            TestSupport.setField(this, "audioManager", testAudioManager);
        }

        @Override
        Notification buildNotification(String text) {
            return new Notification();
        }

        @Override
        LocalServerSocket createUsbServerSocket(String name) throws IOException {
            LocalServerSocket ss = new LocalServerSocket(name);
            createdServers.add(ss);
            lastServerSocket.set(ss);
            return ss;
        }

        @Override
        AudioRecord createAudioRecordWithRetry(
                int sampleRate, int frameBytes, int gen, AtomicBoolean sessionAlive) {
            return new SyntheticAudioRecord();
        }
    }

}
