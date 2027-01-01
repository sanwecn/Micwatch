package com.nomi.watchmic;

import java.io.IOException;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;
import java.util.concurrent.atomic.AtomicReference;

/**
 * JVM unit tests for watch Wi-Fi local IPv4 resolution, single-pass network snapshots,
 * short-TTL snapshot caching, discovery DatagramPacket reuse, and BridgeCallback defaults.
 */
public class WifiPairingTest {
    public static void main(String[] args) throws Exception {
        TestSupport.resetPassed();
        testResolveLocalIpv4Address();
        testBridgeCallbackDefaultOnLocalIpChanged();
        testSinglePassSnapshotPrecedenceAndBroadcastDeduplication();
        testWifiStartupAndFirstDiscoveryTickSingleSnapshotAndPacketReuse();
        testSnapshotCacheTtlExpiryAndSendFailureInvalidation();
        testPendingWifiPskTransientLifecycleAndRollback();
        testWifiPairingVerifierStateMachine();
        System.out.println("WifiPairingTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static void testResolveLocalIpv4Address() throws Exception {
        String ip = AudioBridgeService.resolveLocalIpv4Address();
        TestSupport.assertTrue("resolveLocalIpv4Address never returns null", ip != null);
        if (!ip.isEmpty()) {
            InetAddress parsed = InetAddress.getByName(ip);
            TestSupport.assertTrue("resolved address is IPv4", parsed instanceof Inet4Address);
            TestSupport.assertTrue("resolved address is non-loopback", !parsed.isLoopbackAddress());
            TestSupport.assertTrue("resolved address does not start with 127.", !ip.startsWith("127."));
        }
    }

    private static void testBridgeCallbackDefaultOnLocalIpChanged() {
        AtomicReference<String> received = new AtomicReference<>("unset");
        AudioBridgeService.BridgeCallback legacyCb = new ServiceTestSupport.BridgeCallbackAdapter();
        legacyCb.onLocalIpChanged("192.168.1.50"); // must not throw

        AudioBridgeService.BridgeCallback ipCb = new ServiceTestSupport.BridgeCallbackAdapter() {
            @Override public void onLocalIpChanged(String ip) { received.set(ip); }
        };
        ipCb.onLocalIpChanged("10.0.0.42");
        TestSupport.assertTrue("callback received IP", "10.0.0.42".equals(received.get()));
    }

    private static void testSinglePassSnapshotPrecedenceAndBroadcastDeduplication() throws Exception {
        InetAddress loopbackAddr = InetAddress.getByName("127.0.0.1");
        InetAddress linkLocalAddr = InetAddress.getByName("169.254.12.34");
        InetAddress ethGlobalAddr = InetAddress.getByName("1.1.1.1");
        InetAddress ethSiteLocalAddr = InetAddress.getByName("10.0.0.5");
        InetAddress wlanGlobalAddr = InetAddress.getByName("8.8.8.8");
        InetAddress wlanSiteLocalAddr = InetAddress.getByName("192.168.1.50");
        InetAddress ipv6Addr = InetAddress.getByName("fe80::1");

        InetAddress bcastGlobal = InetAddress.getByName("255.255.255.255");
        InetAddress bcastWlan = InetAddress.getByName("192.168.1.255");
        InetAddress bcastEth = InetAddress.getByName("10.0.0.255");
        InetAddress bcastDown = InetAddress.getByName("172.16.0.255");
        InetAddress bcastLoopback = InetAddress.getByName("127.255.255.255");

        // 1. wlan* site-local beats all other tiers, yet still collects broadcasts from later interfaces (no early return)
        AudioBridgeService.WifiNetworkSnapshotBuilder b1 = new AudioBridgeService.WifiNetworkSnapshotBuilder();
        b1.addAddress("lo", true, true, loopbackAddr, bcastLoopback);
        b1.addAddress("wlan1", false, false, InetAddress.getByName("192.168.99.9"), bcastDown);
        b1.addAddress("wlan0", false, true, ipv6Addr, null);
        b1.addAddress("wlan0", false, true, wlanSiteLocalAddr, bcastWlan);
        b1.addAddress("wlan0", false, true, wlanGlobalAddr, bcastWlan); // duplicate broadcast
        b1.addAddress("eth0", false, true, ethSiteLocalAddr, bcastEth);
        b1.addAddress("eth0", false, true, ethGlobalAddr, bcastGlobal); // 255.255.255.255 excluded
        b1.addAddress("usb0", false, true, linkLocalAddr, null);

        AudioBridgeService.WifiNetworkSnapshot snap1 = b1.build();
        TestSupport.assertEquals("wlan site-local wins highest precedence", "192.168.1.50", snap1.localIpv4);
        TestSupport.assertEquals("broadcast addresses deduplicated and exclude 255.255.255.255/down/loopback",
                Arrays.asList(bcastWlan, bcastEth), snap1.broadcastAddresses);

        boolean unmodifiable = false;
        try {
            snap1.broadcastAddresses.add(bcastDown);
        } catch (UnsupportedOperationException expected) {
            unmodifiable = true;
        }
        TestSupport.assertTrue("broadcastAddresses list is immutable", unmodifiable);

        // 2. wlan* global beats generic site-local, generic global, and link-local
        AudioBridgeService.WifiNetworkSnapshotBuilder b2 = new AudioBridgeService.WifiNetworkSnapshotBuilder();
        b2.addAddress("eth0", false, true, ethSiteLocalAddr, bcastEth);
        b2.addAddress("eth1", false, true, ethGlobalAddr, null);
        b2.addAddress("usb0", false, true, linkLocalAddr, null);
        b2.addAddress("wifi0", false, true, wlanGlobalAddr, bcastWlan);
        TestSupport.assertEquals("wifi* global beats generic site-local", "8.8.8.8", b2.build().localIpv4);

        // 3. generic site-local beats generic global and link-local
        AudioBridgeService.WifiNetworkSnapshotBuilder b3 = new AudioBridgeService.WifiNetworkSnapshotBuilder();
        b3.addAddress("usb0", false, true, linkLocalAddr, null);
        b3.addAddress("eth1", false, true, ethGlobalAddr, null);
        b3.addAddress("eth0", false, true, ethSiteLocalAddr, bcastEth);
        TestSupport.assertEquals("generic site-local beats global and link-local", "10.0.0.5", b3.build().localIpv4);

        // 4. generic global beats link-local
        AudioBridgeService.WifiNetworkSnapshotBuilder b4 = new AudioBridgeService.WifiNetworkSnapshotBuilder();
        b4.addAddress("usb0", false, true, linkLocalAddr, null);
        b4.addAddress("eth1", false, true, ethGlobalAddr, null);
        TestSupport.assertEquals("generic global beats link-local", "1.1.1.1", b4.build().localIpv4);

        // 5. link-local fallback beats loopback-only/empty
        AudioBridgeService.WifiNetworkSnapshotBuilder b5 = new AudioBridgeService.WifiNetworkSnapshotBuilder();
        b5.addAddress("lo", true, true, loopbackAddr, bcastLoopback);
        b5.addAddress("eth0", false, true, loopbackAddr, null); // loopback IP on non-loopback iface
        b5.addAddress("usb0", false, true, linkLocalAddr, null);
        TestSupport.assertEquals("link-local used as fallback", "169.254.12.34", b5.build().localIpv4);

        // 6. loopback/down-only produces empty string and empty broadcasts
        AudioBridgeService.WifiNetworkSnapshotBuilder b6 = new AudioBridgeService.WifiNetworkSnapshotBuilder();
        b6.addAddress("lo", true, true, loopbackAddr, bcastLoopback);
        b6.addAddress("wlan0", false, false, wlanSiteLocalAddr, bcastWlan);
        AudioBridgeService.WifiNetworkSnapshot snap6 = b6.build();
        TestSupport.assertEquals("loopback/down-only yields empty IP", "", snap6.localIpv4);
        TestSupport.assertEquals("loopback/down-only yields empty broadcasts", 0, snap6.broadcastAddresses.size());
    }

    private static void testWifiStartupAndFirstDiscoveryTickSingleSnapshotAndPacketReuse() throws Exception {
        InetAddress bcastGlobal = InetAddress.getByName("255.255.255.255");
        InetAddress bcastWlan = InetAddress.getByName("192.168.1.255");
        InetAddress bcastEth = InetAddress.getByName("10.0.0.255");

        TestableSnapshotWifiService service = new TestableSnapshotWifiService();
        service.fakeClockMs.set(1000L);
        service.wifiIdlePollMs = 15L;
        service.wifiDiscoverySocketTimeoutMs = 20;
        service.wifiNetworkSnapshotTtlMs = 2000L;
        service.nextSnapshot.set(new AudioBridgeService.WifiNetworkSnapshot(
                "192.168.1.50",
                Arrays.asList(bcastWlan, bcastGlobal, bcastEth)));

        byte[] testPsk = new byte[Protocol.WIFI_CRYPTO_KEY_LEN];
        Arrays.fill(testPsk, (byte) 0x5A);
        TestSupport.setField(service, "wifiPsk", testPsk);

        AtomicReference<String> notifiedIp = new AtomicReference<>("");
        service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
            @Override public void onLocalIpChanged(String ip) { notifiedIp.set(ip); }
        });

        try {
            service.startMode(Mode.WIFI);
            TestSupport.waitUntil(() -> service.discoverySocket != null && service.discoverySocket.sentTargets.size() >= 3,
                    2000, "First discovery tick should send global + subnet broadcasts");

            TestSupport.assertEquals("Startup + first discovery tick must query network snapshot only once (down from 3)",
                    1, service.snapshotQueryCalls.get());
            TestSupport.assertEquals("Callback received local IPv4 from startup snapshot",
                    "192.168.1.50", notifiedIp.get());

            RecordingDatagramSocket sock = service.discoverySocket;
            TestSupport.assertEquals("Duplicate 255.255.255.255 skipped; sent exactly 3 targets",
                    3, sock.sentTargets.size());
            TestSupport.assertEquals("Sent targets order matches global then unique subnet broadcasts",
                    Arrays.asList(bcastGlobal, bcastWlan, bcastEth), new ArrayList<>(sock.sentTargets));
            TestSupport.assertEquals("All discovery sends target UDP_DISCOVERY_PORT",
                    Arrays.asList(Protocol.UDP_DISCOVERY_PORT, Protocol.UDP_DISCOVERY_PORT, Protocol.UDP_DISCOVERY_PORT),
                    new ArrayList<>(sock.sentPorts));

            // Verify a single DatagramPacket instance was reused across all targets in the broadcast call
            DatagramPacket firstPacket = sock.sentPackets.get(0);
            TestSupport.assertTrue("First sent DatagramPacket is non-null", firstPacket != null);
            for (int i = 1; i < sock.sentPackets.size(); i++) {
                TestSupport.assertTrue("DatagramPacket instance reused for target #" + i,
                        sock.sentPackets.get(i) == firstPacket);
            }
        } finally {
            service.stopBridge();
            service.onDestroy();
        }
    }

    private static void testSnapshotCacheTtlExpiryAndSendFailureInvalidation() throws Exception {
        InetAddress bcast1 = InetAddress.getByName("192.168.1.255");
        InetAddress bcast2 = InetAddress.getByName("192.168.2.255");
        InetAddress bcast3 = InetAddress.getByName("10.10.0.255");

        TestableSnapshotWifiService service = new TestableSnapshotWifiService();
        RecordingDatagramSocket sock = new RecordingDatagramSocket();
        try {
            service.fakeClockMs.set(5000L);
            service.wifiNetworkSnapshotTtlMs = 2000L;
            byte[] testPsk = new byte[Protocol.WIFI_CRYPTO_KEY_LEN];
            Arrays.fill(testPsk, (byte) 0x33);
            byte[] testNonce = new byte[Protocol.WIFI_CRYPTO_HS_NONCE_LEN];
            Arrays.fill(testNonce, (byte) 0x77);
            TestSupport.setField(service, "wifiPsk", testPsk);
            TestSupport.setField(service, "wifiWatchNonce", testNonce);
            TestSupport.setField(service, "udpDiscoverySocket", sock);

            service.nextSnapshot.set(new AudioBridgeService.WifiNetworkSnapshot(
                    "192.168.1.10", Collections.singletonList(bcast1)));

            // Forced startup snapshot
            AudioBridgeService.WifiNetworkSnapshot s1 = service.getWifiNetworkSnapshot(true);
            TestSupport.assertEquals("Initial forced snapshot queries once", 1, service.snapshotQueryCalls.get());
            TestSupport.assertEquals("Initial IP matches", "192.168.1.10", s1.localIpv4);

            // Within TTL (t = 6999, elapsed = 1999ms < 2000ms): discovery tick + broadcast reuse cached snapshot
            service.nextSnapshot.set(new AudioBridgeService.WifiNetworkSnapshot(
                    "192.168.2.20", Collections.singletonList(bcast2)));
            service.fakeClockMs.set(6999L);
            TestSupport.assertEquals("Cached IP returned before TTL expiry",
                    "192.168.1.10", service.getWifiNetworkSnapshot(false).localIpv4);
            service.sendDiscoveryBroadcast();
            TestSupport.assertEquals("No extra snapshot query before TTL expiry", 1, service.snapshotQueryCalls.get());
            TestSupport.assertEquals("Broadcast used cached subnet target", bcast1, sock.sentTargets.get(1));

            // At TTL expiry (t = 7000, elapsed = 2000ms >= 2000ms): tick refreshes once and broadcast reuses it
            service.fakeClockMs.set(7000L);
            TestSupport.assertEquals("Expired cache refreshes to updated IP",
                    "192.168.2.20", service.getWifiNetworkSnapshot(false).localIpv4);
            service.sendDiscoveryBroadcast();
            TestSupport.assertEquals("Expired tick + broadcast performs at most 1 snapshot query (down from 2)",
                    2, service.snapshotQueryCalls.get());
            TestSupport.assertEquals("Broadcast used refreshed subnet target",
                    bcast2, sock.sentTargets.get(sock.sentTargets.size() - 1));

            // Broadcast IOException invalidates cached snapshot immediately without waiting for TTL
            service.nextSnapshot.set(new AudioBridgeService.WifiNetworkSnapshot(
                    "10.10.0.99", Collections.singletonList(bcast3)));
            service.fakeClockMs.set(7500L); // only 500ms since refresh, well within 2000ms TTL
            sock.failNextSend.set(true);
            service.sendDiscoveryBroadcast();
            TestSupport.assertEquals("Failed broadcast still used cached snapshot before invalidating",
                    2, service.snapshotQueryCalls.get());

            // Immediate lookup at same timestamp must query fresh snapshot due to IOException invalidation
            AudioBridgeService.WifiNetworkSnapshot s3 = service.getWifiNetworkSnapshot(false);
            TestSupport.assertEquals("IOException invalidated cache immediately", 3, service.snapshotQueryCalls.get());
            TestSupport.assertEquals("Post-invalidation lookup returns new IP immediately", "10.10.0.99", s3.localIpv4);
            TestSupport.assertEquals("Post-invalidation lookup returns new broadcast immediately",
                    Collections.singletonList(bcast3), s3.broadcastAddresses);
        } finally {
            sock.close();
            service.onDestroy();
        }
    }

    private static void testPendingWifiPskTransientLifecycleAndRollback() throws Exception {
        final AtomicInteger saveCalls = new AtomicInteger(0);
        final AtomicInteger clearCalls = new AtomicInteger(0);
        final AtomicReference<byte[]> lastSavedPsk = new AtomicReference<>(null);
        final AtomicInteger pairingCallbackCount = new AtomicInteger(0);
        final AtomicBoolean lastCallbackPaired = new AtomicBoolean(false);
        final AtomicReference<String> lastCallbackKeyId = new AtomicReference<>("");

        AudioBridgeService service = new AudioBridgeService() {
            @Override
            WifiKeyStore createWifiKeyStore() {
                return new WifiKeyStore(this) {
                    @Override
                    public byte[] loadPsk() {
                        return null;
                    }

                    @Override
                    public boolean savePsk(byte[] psk) {
                        saveCalls.incrementAndGet();
                        lastSavedPsk.set(psk == null ? null : Arrays.copyOf(psk, psk.length));
                        return true;
                    }

                    @Override
                    public void clearPsk() {
                        clearCalls.incrementAndGet();
                        lastSavedPsk.set(null);
                    }
                };
            }
        };
        ServiceTestSupport.wireServiceHandles(service);
        service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
            @Override
            public void onWifiPairingChanged(boolean paired, String keyIdHex) {
                pairingCallbackCount.incrementAndGet();
                lastCallbackPaired.set(paired);
                lastCallbackKeyId.set(keyIdHex);
            }
        });

        try {
            // 1. Invalid pairing code rejected cleanly
            TestSupport.assertTrue("invalid pairing code rejected", !service.setPendingWifiPairingCode("12345"));
            TestSupport.assertTrue("still unpaired after invalid code", !service.isWifiPaired());
            TestSupport.assertTrue("no pending PSK after invalid code", !service.hasPendingWifiPsk());

            // 2. Valid 6-digit code loads transiently without persisting or marking isWifiPaired() true
            TestSupport.assertTrue("pending pairing code accepted", service.setPendingWifiPairingCode("482915"));
            TestSupport.assertTrue("hasWifiPsk true for handshake", service.hasWifiPsk());
            TestSupport.assertTrue("hasPendingWifiPsk true before commit", service.hasPendingWifiPsk());
            TestSupport.assertTrue("isWifiPaired stays false before handshake confirmation", !service.isWifiPaired());
            TestSupport.assertEquals("getWifiKeyIdHex empty while unconfirmed", "", service.getWifiKeyIdHex());
            TestSupport.assertEquals("WifiKeyStore.savePsk NOT called before confirmation", 0, saveCalls.get());
            TestSupport.assertEquals("onWifiPairingChanged NOT fired before confirmation", 0, pairingCallbackCount.get());

            // 3. Rollback on mismatch/timeout/cancel clears memory without touching WifiKeyStore
            service.clearPendingWifiPsk();
            TestSupport.assertTrue("hasWifiPsk false after rollback", !service.hasWifiPsk());
            TestSupport.assertTrue("hasPendingWifiPsk false after rollback", !service.hasPendingWifiPsk());
            TestSupport.assertTrue("isWifiPaired false after rollback", !service.isWifiPaired());
            TestSupport.assertEquals("savePsk still 0 after rollback", 0, saveCalls.get());
            TestSupport.assertEquals("clearPsk not invoked on transient rollback", 0, clearCalls.get());

            // 4. Commit after handshake confirmation persists to WifiKeyStore and marks paired
            byte[] expectedPsk = WifiCrypto.derivePskFromPairingCode("482915");
            String expectedFp = WifiCrypto.keyFingerprint(expectedPsk);
            TestSupport.assertTrue("re-load pending code accepted", service.setPendingWifiPairingCode("482915"));
            TestSupport.assertTrue("commitPendingWifiPsk succeeds", service.commitPendingWifiPsk());
            TestSupport.assertTrue("storage tasks complete", service.awaitStorageIdleForTest(2000L));
            TestSupport.assertTrue("isWifiPaired true after commit", service.isWifiPaired());
            TestSupport.assertTrue("hasPendingWifiPsk false after commit", !service.hasPendingWifiPsk());
            TestSupport.assertEquals("getWifiKeyIdHex matches fingerprint", expectedFp, service.getWifiKeyIdHex());
            TestSupport.assertEquals("WifiKeyStore.savePsk called once after commit", 1, saveCalls.get());
            TestSupport.assertTrue("persisted PSK matches derived key", Arrays.equals(expectedPsk, lastSavedPsk.get()));
            TestSupport.assertEquals("onWifiPairingChanged fired once after commit", 1, pairingCallbackCount.get());
            TestSupport.assertTrue("callback paired=true", lastCallbackPaired.get());
            TestSupport.assertEquals("callback keyId matches", expectedFp, lastCallbackKeyId.get());

            // 5. clearPendingWifiPsk after commit is a no-op and preserves confirmed key
            service.clearPendingWifiPsk();
            TestSupport.assertTrue("clearPendingWifiPsk does not disturb committed key", service.isWifiPaired());
            TestSupport.assertEquals("confirmed fingerprint preserved", expectedFp, service.getWifiKeyIdHex());
            Arrays.fill(expectedPsk, (byte) 0);
        } finally {
            service.onDestroy();
        }
    }

    private static void testWifiPairingVerifierStateMachine() {
        final AtomicReference<Runnable> scheduledTask = new AtomicReference<>(null);
        final AtomicLong scheduledDelay = new AtomicLong(-1L);
        final AtomicInteger cancelCount = new AtomicInteger(0);
        final AtomicInteger timeoutCount = new AtomicInteger(0);
        final AtomicLong lastTimedOutAttempt = new AtomicLong(0L);

        WifiPairingVerifier.Scheduler fakeScheduler = new WifiPairingVerifier.Scheduler() {
            @Override
            public void cancel(Runnable task) {
                cancelCount.incrementAndGet();
                if (scheduledTask.get() == task) {
                    scheduledTask.set(null);
                }
            }

            @Override
            public void postDelayed(Runnable task, long delayMs) {
                scheduledTask.set(task);
                scheduledDelay.set(delayMs);
            }
        };

        WifiPairingVerifier verifier = new WifiPairingVerifier(
                fakeScheduler,
                attemptId -> {
                    timeoutCount.incrementAndGet();
                    lastTimedOutAttempt.set(attemptId);
                });

        // 1. Happy path: IDLE -> DERIVING -> VERIFYING -> confirmed
        TestSupport.assertEquals("starts IDLE", WifiPairingVerifier.State.IDLE, verifier.getState());
        long id1 = verifier.beginDeriving(Mode.WIFI_MIC);
        TestSupport.assertTrue("attemptId > 0", id1 > 0L);
        TestSupport.assertEquals("state is DERIVING", WifiPairingVerifier.State.DERIVING, verifier.getState());
        TestSupport.assertEquals("duplicate beginDeriving rejected", 0L, verifier.beginDeriving(Mode.WIFI));
        TestSupport.assertTrue("onDeriveSucceeded transitions to VERIFYING", verifier.onDeriveSucceeded(id1));
        TestSupport.assertEquals("state is VERIFYING", WifiPairingVerifier.State.VERIFYING, verifier.getState());
        TestSupport.assertEquals("timeout armed with default 10s",
                WifiPairingVerifier.DEFAULT_TIMEOUT_MS, scheduledDelay.get());
        TestSupport.assertTrue("timeout runnable scheduled", scheduledTask.get() != null);

        Mode confirmed = verifier.onHandshakeConfirmed();
        TestSupport.assertEquals("confirmed mode matches requested WIFI_MIC", Mode.WIFI_MIC, confirmed);
        TestSupport.assertEquals("back to IDLE after confirmation", WifiPairingVerifier.State.IDLE, verifier.getState());
        TestSupport.assertTrue("timeout cleared after confirmation", scheduledTask.get() == null);
        TestSupport.assertEquals("stale attemptId rejected", false, verifier.isCurrentAttempt(id1));

        // 2. Key mismatch rollback
        long id2 = verifier.beginDeriving(Mode.WIFI);
        TestSupport.assertTrue("derive ok for id2", verifier.onDeriveSucceeded(id2));
        Runnable task2 = scheduledTask.get();
        TestSupport.assertTrue("mismatch transitions VERIFYING -> IDLE", verifier.onKeyMismatch());
        TestSupport.assertEquals("IDLE after mismatch", WifiPairingVerifier.State.IDLE, verifier.getState());
        TestSupport.assertTrue("timeout canceled on mismatch", scheduledTask.get() == null);
        // Running stale timeout task must be a no-op
        task2.run();
        TestSupport.assertEquals("stale timeout did not fire", 0, timeoutCount.get());

        // 3. Timeout rollback
        long id3 = verifier.beginDeriving(Mode.WIFI);
        TestSupport.assertTrue("derive ok for id3", verifier.onDeriveSucceeded(id3));
        Runnable task3 = scheduledTask.get();
        TestSupport.assertTrue("task3 scheduled", task3 != null);
        task3.run();
        TestSupport.assertEquals("timeout listener invoked once", 1, timeoutCount.get());
        TestSupport.assertEquals("timeout attemptId matches id3", id3, lastTimedOutAttempt.get());
        TestSupport.assertEquals("IDLE after timeout", WifiPairingVerifier.State.IDLE, verifier.getState());

        // 4. Cancel during DERIVING vs VERIFYING
        long id4 = verifier.beginDeriving(Mode.WIFI);
        TestSupport.assertTrue("cancel during DERIVING returns false (no bridge started)", !verifier.cancel());
        TestSupport.assertTrue("id4 invalidated by cancel", !verifier.isCurrentAttempt(id4));
        TestSupport.assertTrue("late onDeriveSucceeded rejected after cancel", !verifier.onDeriveSucceeded(id4));

        long id5 = verifier.beginDeriving(Mode.WIFI);
        TestSupport.assertTrue("derive ok for id5", verifier.onDeriveSucceeded(id5));
        int cancelsBefore = cancelCount.get();
        TestSupport.assertTrue("cancel during VERIFYING returns true (stop tentative bridge)", verifier.cancel());
        TestSupport.assertTrue("timeout canceled during VERIFYING cancel", cancelCount.get() > cancelsBefore);
        TestSupport.assertEquals("IDLE after VERIFYING cancel", WifiPairingVerifier.State.IDLE, verifier.getState());
    }

    private static final class RecordingDatagramSocket extends DatagramSocket {
        final List<InetAddress> sentTargets = Collections.synchronizedList(new ArrayList<InetAddress>());
        final List<Integer> sentPorts = Collections.synchronizedList(new ArrayList<Integer>());
        final List<DatagramPacket> sentPackets = Collections.synchronizedList(new ArrayList<DatagramPacket>());
        final AtomicBoolean failNextSend = new AtomicBoolean(false);

        RecordingDatagramSocket() throws IOException {
            super(0);
        }

        @Override
        public void send(DatagramPacket p) throws IOException {
            if (failNextSend.compareAndSet(true, false)) {
                throw new IOException("simulated broadcast send failure");
            }
            sentTargets.add(p.getAddress());
            sentPorts.add(p.getPort());
            sentPackets.add(p);
        }
    }

    private static final class TestableSnapshotWifiService extends AudioBridgeService {
        final AtomicLong fakeClockMs = new AtomicLong(0L);
        final AtomicInteger snapshotQueryCalls = new AtomicInteger(0);
        final AtomicReference<WifiNetworkSnapshot> nextSnapshot = new AtomicReference<>(WifiNetworkSnapshot.EMPTY);
        volatile RecordingDatagramSocket discoverySocket;

        TestableSnapshotWifiService() {
            ServiceTestSupport.wireServiceHandles(this);
        }

        @Override
        long clockElapsedMs() {
            return fakeClockMs.get();
        }

        @Override
        WifiNetworkSnapshot queryWifiNetworkSnapshot() {
            snapshotQueryCalls.incrementAndGet();
            return nextSnapshot.get();
        }

        @Override
        DatagramSocket createUdpBoundSocket(int port, boolean broadcast, int timeoutMs, int gen) throws IOException {
            if (port == Protocol.UDP_DISCOVERY_PORT) {
                RecordingDatagramSocket sock = new RecordingDatagramSocket();
                if (broadcast) {
                    sock.setBroadcast(true);
                }
                sock.setSoTimeout(timeoutMs);
                discoverySocket = sock;
                return sock;
            }
            DatagramSocket sock = new DatagramSocket(0);
            sock.setSoTimeout(timeoutMs);
            return sock;
        }
    }
}
