package com.nomi.watchmic;

import android.media.AudioRecord;

import java.io.IOException;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.Deque;
import java.util.List;
import java.util.concurrent.AbstractExecutorService;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.Executor;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.TimeUnit;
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
        testServiceAndCoordinatorCancelAndImmediateRetry();
        testServiceAndCoordinatorStaleCallbacksIgnored();
        testServiceAndCoordinatorCommitFailurePreservesOriginalPairing();
        testServiceAndCoordinatorEndToEndHandshakeSuccess();
        testServiceSharedAttemptIdAcrossRecreatedCoordinator();
        testCommitPendingWifiPskPersistenceLifecycleAndFailures();
        testNonDestructiveWifiRepairCancelInvalidAndRestoreMode();
        testCancelInFlightWifiRepairPreservesFingerprintPersistenceAndReconnect();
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

        byte[] validPsk = WifiCrypto.derivePskFromPairingCode("482915");
        byte[] replacementPsk = WifiCrypto.derivePskFromPairingCode("654321");
        try {
            // 1. Null/empty/invalid-length PSK or non-positive attemptId rejected cleanly
            TestSupport.assertTrue("null PSK rejected", !service.setPendingWifiPsk(1L, null));
            TestSupport.assertTrue("empty PSK rejected", !service.setPendingWifiPsk(1L, new byte[0]));
            TestSupport.assertTrue("short PSK rejected",
                    !service.setPendingWifiPsk(1L, new byte[Protocol.WIFI_CRYPTO_KEY_LEN - 1]));
            TestSupport.assertTrue("oversized PSK rejected",
                    !service.setPendingWifiPsk(1L, new byte[Protocol.WIFI_CRYPTO_KEY_LEN + 1]));
            TestSupport.assertTrue("zero attemptId rejected", !service.setPendingWifiPsk(0L, validPsk));
            TestSupport.assertTrue("negative attemptId rejected", !service.setPendingWifiPsk(-1L, validPsk));
            TestSupport.assertTrue("still unpaired after invalid pending PSK", !service.isWifiPaired());
            TestSupport.assertTrue("no pending PSK after invalid inputs", !service.hasPendingWifiPsk());

            // 2. Valid derived PSK loads transiently without persisting or marking isWifiPaired() true
            TestSupport.assertTrue("pending PSK accepted", service.setPendingWifiPsk(1L, validPsk));
            TestSupport.assertTrue("hasWifiPsk true for handshake", service.hasWifiPsk());
            TestSupport.assertTrue("hasPendingWifiPsk true before commit", service.hasPendingWifiPsk());
            TestSupport.assertEquals("pending attemptId tracked", 1L, service.getPendingWifiPairingAttemptId());
            TestSupport.assertTrue("isWifiPaired stays false before handshake confirmation", !service.isWifiPaired());
            TestSupport.assertEquals("getWifiKeyIdHex empty while unconfirmed", "", service.getWifiKeyIdHex());
            TestSupport.assertEquals("WifiKeyStore.savePsk NOT called before confirmation", 0, saveCalls.get());
            TestSupport.assertEquals("onWifiPairingChanged NOT fired before confirmation", 0, pairingCallbackCount.get());

            // 2b. Wrong attemptId cannot commit or clear active attempt 1
            TestSupport.assertTrue("wrong attemptId cannot commit", !service.commitPendingWifiPsk(99L));
            service.clearPendingWifiPsk(99L);
            TestSupport.assertTrue("wrong attemptId clear did not drop attempt 1", service.hasPendingWifiPsk());
            TestSupport.assertEquals("attempt 1 still active", 1L, service.getPendingWifiPairingAttemptId());

            // 3. Rollback on matching attemptId clears memory without touching WifiKeyStore
            service.clearPendingWifiPsk(1L);
            TestSupport.assertTrue("hasWifiPsk false after rollback", !service.hasWifiPsk());
            TestSupport.assertTrue("hasPendingWifiPsk false after rollback", !service.hasPendingWifiPsk());
            TestSupport.assertEquals("pending attemptId reset to 0", 0L, service.getPendingWifiPairingAttemptId());
            TestSupport.assertTrue("isWifiPaired false after rollback", !service.isWifiPaired());
            TestSupport.assertEquals("savePsk still 0 after rollback", 0, saveCalls.get());
            TestSupport.assertEquals("clearPsk not invoked on transient rollback", 0, clearCalls.get());

            // 3b. Stale attemptId <= latest (99L) is rejected even after clear
            TestSupport.assertTrue("stale attemptId rejected", !service.setPendingWifiPsk(1L, validPsk));
            TestSupport.assertTrue("equal attemptId rejected", !service.setPendingWifiPsk(99L, validPsk));

            // 4. Commit after handshake confirmation persists to WifiKeyStore and marks paired
            String expectedFp = WifiCrypto.keyFingerprint(validPsk);
            TestSupport.assertTrue("re-load pending PSK accepted with higher attemptId",
                    service.setPendingWifiPsk(100L, validPsk));
            TestSupport.assertTrue("commitPendingWifiPsk succeeds for matching attemptId",
                    service.commitPendingWifiPsk(100L));
            TestSupport.assertTrue("storage tasks complete", service.awaitStorageIdleForTest(2000L));
            TestSupport.assertTrue("isWifiPaired true after commit", service.isWifiPaired());
            TestSupport.assertTrue("hasPendingWifiPsk false after commit", !service.hasPendingWifiPsk());
            TestSupport.assertEquals("getWifiKeyIdHex matches fingerprint", expectedFp, service.getWifiKeyIdHex());
            TestSupport.assertEquals("WifiKeyStore.savePsk called once after commit", 1, saveCalls.get());
            TestSupport.assertTrue("persisted PSK matches derived key", Arrays.equals(validPsk, lastSavedPsk.get()));
            TestSupport.assertEquals("onWifiPairingChanged fired once after commit", 1, pairingCallbackCount.get());
            TestSupport.assertTrue("callback paired=true", lastCallbackPaired.get());
            TestSupport.assertEquals("callback keyId matches", expectedFp, lastCallbackKeyId.get());

            // 5. Re-pairing preserves original confirmed key until the new attempt commits
            TestSupport.assertTrue("new pending attempt accepted while already paired",
                    service.setPendingWifiPsk(101L, replacementPsk));
            TestSupport.assertTrue("original pairing preserved while pending", service.isWifiPaired());
            TestSupport.assertEquals("original fingerprint preserved while pending", expectedFp, service.getWifiKeyIdHex());
            TestSupport.assertEquals("savePsk still 1 before new commit", 1, saveCalls.get());
            service.clearPendingWifiPsk(101L);
            TestSupport.assertTrue("original pairing intact after pending rollback", service.isWifiPaired());
            TestSupport.assertEquals("original fingerprint intact after rollback", expectedFp, service.getWifiKeyIdHex());
            TestSupport.assertTrue("hasPendingWifiPsk false after rollback", !service.hasPendingWifiPsk());
        } finally {
            Arrays.fill(validPsk, (byte) 0);
            Arrays.fill(replacementPsk, (byte) 0);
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

        // 1. Happy path: IDLE -> DERIVING -> VERIFYING -> confirmed (attempt-scoped)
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
        TestSupport.assertEquals("wrong attemptId rejected by onHandshakeConfirmed",
                Mode.NONE, verifier.onHandshakeConfirmed(id1 + 99L));
        TestSupport.assertEquals("still VERIFYING after wrong attemptId",
                WifiPairingVerifier.State.VERIFYING, verifier.getState());

        Mode confirmed = verifier.onHandshakeConfirmed(id1);
        TestSupport.assertEquals("confirmed mode matches requested WIFI_MIC", Mode.WIFI_MIC, confirmed);
        TestSupport.assertEquals("back to IDLE after confirmation", WifiPairingVerifier.State.IDLE, verifier.getState());
        TestSupport.assertTrue("timeout cleared after confirmation", scheduledTask.get() == null);
        TestSupport.assertEquals("stale attemptId rejected", false, verifier.isCurrentAttempt(id1));

        // 2. Key mismatch rollback (attempt-scoped)
        long id2 = verifier.beginDeriving(Mode.WIFI);
        TestSupport.assertTrue("derive ok for id2", verifier.onDeriveSucceeded(id2));
        Runnable task2 = scheduledTask.get();
        TestSupport.assertTrue("wrong attemptId rejected by onKeyMismatch", !verifier.onKeyMismatch(id1));
        TestSupport.assertTrue("mismatch transitions VERIFYING -> IDLE for id2", verifier.onKeyMismatch(id2));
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

        // 4. Cancel during DERIVING vs VERIFYING returns exact canceledAttemptId
        long id4 = verifier.beginDeriving(Mode.WIFI);
        WifiPairingVerifier.CancelResult c4 = verifier.cancelWithResult();
        TestSupport.assertEquals("cancel during DERIVING reports id4", id4, c4.canceledAttemptId);
        TestSupport.assertTrue("cancel during DERIVING returns wasVerifying=false", !c4.wasVerifying);
        TestSupport.assertTrue("id4 invalidated by cancel", !verifier.isCurrentAttempt(id4));
        TestSupport.assertTrue("late onDeriveSucceeded rejected after cancel", !verifier.onDeriveSucceeded(id4));

        long id5 = verifier.beginDeriving(Mode.WIFI);
        TestSupport.assertTrue("derive ok for id5", verifier.onDeriveSucceeded(id5));
        int cancelsBefore = cancelCount.get();
        WifiPairingVerifier.CancelResult c5 = verifier.cancelWithResult();
        TestSupport.assertEquals("cancel during VERIFYING reports id5", id5, c5.canceledAttemptId);
        TestSupport.assertTrue("cancel during VERIFYING returns wasVerifying=true", c5.wasVerifying);
        TestSupport.assertTrue("timeout canceled during VERIFYING cancel", cancelCount.get() > cancelsBefore);
        TestSupport.assertEquals("IDLE after VERIFYING cancel", WifiPairingVerifier.State.IDLE, verifier.getState());
    }

    private static void testServiceAndCoordinatorCancelAndImmediateRetry() throws Exception {
        PairingHarness h = new PairingHarness(true);
        try {
            byte[] origPsk = WifiCrypto.derivePskFromPairingCode("100001");
            String origFp = WifiCrypto.keyFingerprint(origPsk);
            TestSupport.assertTrue("seed original confirmed pairing", h.service.setWifiPsk(origPsk));
            TestSupport.assertTrue("storage idle after seed", h.service.awaitStorageIdleForTest(2000L));
            int savesAfterSeed = h.saveCalls.get();

            // 1. Submit attempt A (stays queued in deriveQueue)
            long idA = h.coordinator.submitCode("111111".toCharArray(), Mode.WIFI);
            TestSupport.assertTrue("attempt A started", idA > 0L);
            TestSupport.assertEquals("one derive task queued for A", 1, h.deriveQueue.size());
            Runnable deriveTaskA = h.deriveQueue.removeFirst();

            // 2. Cancel A before its derivation finishes, then immediately retry with attempt B
            h.coordinator.cancel(true);
            long idB = h.coordinator.submitCode("222222".toCharArray(), Mode.WIFI_MIC);
            TestSupport.assertTrue("attempt B started with strictly newer attemptId", idB > idA);
            TestSupport.assertEquals("one derive task queued for B", 1, h.deriveQueue.size());
            Runnable deriveTaskB = h.deriveQueue.removeFirst();

            // 3. Attempt B finishes derivation first and enters VERIFYING
            deriveTaskB.run();
            h.drainUi();
            TestSupport.assertEquals("coordinator verifying B", WifiPairingVerifier.State.VERIFYING, h.coordinator.getState());
            TestSupport.assertEquals("service holds pending attempt B", idB, h.service.getPendingWifiPairingAttemptId());
            TestSupport.assertEquals("startMode called once for B", Mode.WIFI_MIC, h.lastStartedMode.get());
            TestSupport.assertEquals("original confirmed pairing still preserved during B verification",
                    origFp, h.service.getWifiKeyIdHex());

            // 4. Late derivation task A now runs and posts its UI completion
            deriveTaskA.run();
            h.drainUi();
            TestSupport.assertEquals("late A did NOT clear or overwrite B in service",
                    idB, h.service.getPendingWifiPairingAttemptId());
            TestSupport.assertTrue("B still pending after late A", h.service.hasPendingWifiPsk());
            TestSupport.assertEquals("coordinator still VERIFYING B after late A",
                    WifiPairingVerifier.State.VERIFYING, h.coordinator.getState());
            TestSupport.assertEquals("no spurious error shown from late A", 0, h.errorMessages.size());

            // 5. Handshake confirmation for B succeeds and persists B's key
            byte[] expectedPskB = WifiCrypto.derivePskFromPairingCode("222222");
            String expectedFpB = WifiCrypto.keyFingerprint(expectedPskB);
            TestSupport.assertTrue("handshake confirmation for B succeeds",
                    h.coordinator.onWifiPairingHandshakeConfirmed(idB));
            TestSupport.assertTrue("storage idle after commit B", h.service.awaitStorageIdleForTest(2000L));
            TestSupport.assertEquals("UI transitioned to confirmed WIFI_MIC", Mode.WIFI_MIC, h.confirmedMode.get());
            TestSupport.assertEquals("confirmed key fingerprint is now B", expectedFpB, h.service.getWifiKeyIdHex());
            TestSupport.assertEquals("WifiKeyStore.savePsk called once for B", savesAfterSeed + 1, h.saveCalls.get());
            TestSupport.assertTrue("persisted key bytes match B (not A)", Arrays.equals(expectedPskB, h.lastSavedPsk.get()));
            Arrays.fill(origPsk, (byte) 0);
            Arrays.fill(expectedPskB, (byte) 0);
        } finally {
            h.close();
        }
    }

    private static void testServiceAndCoordinatorStaleCallbacksIgnored() throws Exception {
        PairingHarness h = new PairingHarness(false);
        try {
            // Submit A, cancel, submit B and reach VERIFYING
            long idA = h.coordinator.submitCode("313131".toCharArray(), Mode.WIFI);
            h.drainDeriveAndUi();
            h.coordinator.cancel(true);
            long idB = h.coordinator.submitCode("424242".toCharArray(), Mode.WIFI);
            h.drainDeriveAndUi();
            TestSupport.assertEquals("B is VERIFYING", WifiPairingVerifier.State.VERIFYING, h.coordinator.getState());
            TestSupport.assertEquals("service pending is B", idB, h.service.getPendingWifiPairingAttemptId());

            // 1. Generic onConnectionChanged(true) from another transport/old session must NOT confirm pairing
            h.genericConnectionCallbackCount.set(0);
            h.bridgeCallback.onConnectionChanged(true);
            h.drainUi();
            TestSupport.assertEquals("generic connection callback observed", 1, h.genericConnectionCallbackCount.get());
            TestSupport.assertEquals("generic onConnectionChanged(true) did NOT confirm pairing",
                    Mode.NONE, h.confirmedMode.get());
            TestSupport.assertTrue("device still unpaired after generic onConnectionChanged", !h.service.isWifiPaired());
            TestSupport.assertEquals("B still pending after generic onConnectionChanged",
                    idB, h.service.getPendingWifiPairingAttemptId());

            // 2. Late attempt-attributed handshake confirmation for old attempt A must be ignored
            TestSupport.assertTrue("stale handshake confirmation for A rejected",
                    !h.coordinator.onWifiPairingHandshakeConfirmed(idA));
            TestSupport.assertEquals("still VERIFYING B after stale A confirm",
                    WifiPairingVerifier.State.VERIFYING, h.coordinator.getState());
            TestSupport.assertEquals("UI NOT confirmed by stale A", Mode.NONE, h.confirmedMode.get());
            TestSupport.assertEquals("B still pending in service", idB, h.service.getPendingWifiPairingAttemptId());

            // 3. Late key mismatch for old attempt A must NOT abort B
            TestSupport.assertTrue("stale mismatch for A rejected",
                    !h.coordinator.onWifiPairingKeyMismatch(idA));
            TestSupport.assertEquals("still VERIFYING B after stale A mismatch",
                    WifiPairingVerifier.State.VERIFYING, h.coordinator.getState());
            TestSupport.assertEquals("no error shown from stale A mismatch", 0, h.errorMessages.size());

            // 4. Genuine handshake confirmation for B succeeds
            TestSupport.assertTrue("handshake confirmation for B succeeds",
                    h.coordinator.onWifiPairingHandshakeConfirmed(idB));
            TestSupport.assertTrue("storage idle after B commit", h.service.awaitStorageIdleForTest(2000L));
            TestSupport.assertEquals("UI confirmed for B", Mode.WIFI, h.confirmedMode.get());
            TestSupport.assertTrue("device paired after B commit", h.service.isWifiPaired());
        } finally {
            h.close();
        }
    }

    private static void testServiceAndCoordinatorCommitFailurePreservesOriginalPairing() throws Exception {
        PairingHarness h = new PairingHarness(true);
        try {
            byte[] origPsk = WifiCrypto.derivePskFromPairingCode("555000");
            String origFp = WifiCrypto.keyFingerprint(origPsk);
            TestSupport.assertTrue("seed original pairing", h.service.setWifiPsk(origPsk));
            TestSupport.assertTrue("storage idle after seed", h.service.awaitStorageIdleForTest(2000L));
            int savesBefore = h.saveCalls.get();

            long idC = h.coordinator.submitCode("666999".toCharArray(), Mode.WIFI_MIC);
            h.drainDeriveAndUi();
            TestSupport.assertEquals("C is VERIFYING", WifiPairingVerifier.State.VERIFYING, h.coordinator.getState());

            // Force commitPendingWifiPsk to return false
            h.failNextCommit.set(true);
            int stopsBefore = h.stopBridgeCalls.get();
            TestSupport.assertTrue("handshake confirmation returns false when commit fails",
                    !h.coordinator.onWifiPairingHandshakeConfirmed(idC));
            TestSupport.assertEquals("completeVerifiedWifiPairing NOT called on commit failure",
                    Mode.NONE, h.confirmedMode.get());
            TestSupport.assertEquals("verifier reset to IDLE on commit failure",
                    WifiPairingVerifier.State.IDLE, h.coordinator.getState());
            TestSupport.assertTrue("stopBridge called on commit failure", h.stopBridgeCalls.get() > stopsBefore);
            TestSupport.assertTrue("pending PSK cleared on commit failure", !h.service.hasPendingWifiPsk());
            TestSupport.assertEquals("error shown on pairing view", 1, h.errorMessages.size());
            TestSupport.assertEquals("WifiKeyStore.savePsk NOT called on commit failure", savesBefore, h.saveCalls.get());
            TestSupport.assertTrue("original pairing still active after commit failure", h.service.isWifiPaired());
            TestSupport.assertEquals("original fingerprint preserved after commit failure",
                    origFp, h.service.getWifiKeyIdHex());
            Arrays.fill(origPsk, (byte) 0);
        } finally {
            h.close();
        }
    }

    private static void testServiceAndCoordinatorEndToEndHandshakeSuccess() throws Exception {
        final byte[] expectedPsk = WifiCrypto.derivePskFromPairingCode("739184");
        final String expectedFp = WifiCrypto.keyFingerprint(expectedPsk);
        final AtomicInteger saveCalls = new AtomicInteger(0);
        final AtomicReference<byte[]> savedPsk = new AtomicReference<>(null);
        final AtomicReference<Mode> confirmedMode = new AtomicReference<>(Mode.NONE);
        final AtomicReference<WifiPairingCoordinator> coordinatorRef = new AtomicReference<>(null);
        final AtomicReference<AudioBridgeService> serviceRef = new AtomicReference<>(null);

        final byte[] pcNonce = new byte[Protocol.WIFI_CRYPTO_HS_NONCE_LEN];
        Arrays.fill(pcNonce, (byte) 0x24);

        AudioBridgeService service = new AudioBridgeService() {
            @Override
            WifiKeyStore createWifiKeyStore() {
                return new WifiKeyStore(this) {
                    @Override public byte[] loadPsk() { return null; }
                    @Override
                    public boolean savePsk(byte[] psk) {
                        saveCalls.incrementAndGet();
                        savedPsk.set(psk == null ? null : Arrays.copyOf(psk, psk.length));
                        return true;
                    }
                    @Override public void clearPsk() { savedPsk.set(null); }
                };
            }

            @Override
            WifiNetworkSnapshot queryWifiNetworkSnapshot() {
                return new WifiNetworkSnapshot("192.168.1.50", Collections.<InetAddress>emptyList());
            }

            @Override
            DatagramSocket createUdpBoundSocket(int port, boolean broadcast, int timeoutMs, int gen) throws IOException {
                if (port == Protocol.UDP_DISCOVERY_PORT) {
                    DatagramSocket sock = new DatagramSocket(0) {
                        private boolean delivered = false;

                        @Override
                        public void send(DatagramPacket p) {}

                        @Override
                        public void receive(DatagramPacket p) throws IOException {
                            if (!delivered) {
                                AudioBridgeService svc = serviceRef.get();
                                byte[] currentWatchNonce = null;
                                if (svc != null) {
                                    try {
                                        currentWatchNonce = (byte[]) TestSupport.getField(svc, "wifiWatchNonce");
                                    } catch (Exception ignored) {}
                                }
                                if (currentWatchNonce != null
                                        && currentWatchNonce.length == Protocol.WIFI_CRYPTO_HS_NONCE_LEN) {
                                    String pcHello = ServiceTestSupport.buildPcHelloForTest(
                                            expectedPsk, 54321, Protocol.UDP_DOWNLINK_PORT, pcNonce, currentWatchNonce);
                                    byte[] hello = pcHello.getBytes(java.nio.charset.StandardCharsets.UTF_8);
                                    delivered = true;
                                    System.arraycopy(hello, 0, p.getData(), p.getOffset(), hello.length);
                                    p.setLength(hello.length);
                                    p.setAddress(InetAddress.getByName("192.168.1.99"));
                                    p.setPort(Protocol.UDP_DISCOVERY_PORT);
                                    return;
                                }
                            }
                            throw new java.net.SocketTimeoutException("idle");
                        }
                    };
                    sock.setSoTimeout(timeoutMs);
                    return sock;
                }
                DatagramSocket sock = new DatagramSocket(0);
                sock.setSoTimeout(timeoutMs);
                return sock;
            }
        };
        serviceRef.set(service);
        ServiceTestSupport.wireServiceHandles(service);
        service.wifiIdlePollMs = 15L;
        service.wifiDiscoverySocketTimeoutMs = 20;

        WifiPairingCoordinator coordinator = new WifiPairingCoordinator(
                Runnable::run,
                Runnable::run,
                new WifiPairingVerifier.Scheduler() {
                    @Override public void cancel(Runnable task) {}
                    @Override public void postDelayed(Runnable task, long delayMs) {}
                },
                new WifiPairingCoordinator.Host() {
                    @Override public boolean isUiAlive() { return true; }
                    @Override public boolean isPairingViewVisible() { return true; }
                    @Override public AudioBridgeService getBridgeService() { return service; }
                    @Override public void onShowBusy() {}
                    @Override public void onShowVerifying() {}
                    @Override public void onShowError(WifiPairingError error, boolean vibrate) {}
                    @Override public void onPairingConfirmed(Mode mode) { confirmedMode.set(mode); }
                });
        coordinatorRef.set(coordinator);

        service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
            @Override
            public void onWifiPairingHandshakeConfirmed(long attemptId) {
                WifiPairingCoordinator c = coordinatorRef.get();
                if (c != null) {
                    c.onWifiPairingHandshakeConfirmed(attemptId);
                }
            }
        });

        try {
            // Submit code -> installs pending PSK and starts Mode.WIFI_MIC
            long attemptId = coordinator.submitCode("739184".toCharArray(), Mode.WIFI_MIC);
            TestSupport.assertTrue("end-to-end attempt started", attemptId > 0L);

            // Wait for discovery thread to receive the authenticated PcHello and confirm pending pairing
            TestSupport.waitUntil(() -> confirmedMode.get() == Mode.WIFI_MIC,
                    3000, "Authenticated PcHello should confirm pending pairing end-to-end");

            TestSupport.assertTrue("storage idle after end-to-end confirm", service.awaitStorageIdleForTest(2000L));
            TestSupport.assertEquals("UI received confirmed WIFI_MIC", Mode.WIFI_MIC, confirmedMode.get());
            TestSupport.assertTrue("service now paired", service.isWifiPaired());
            TestSupport.assertTrue("pending PSK cleared after commit", !service.hasPendingWifiPsk());
            TestSupport.assertEquals("confirmed fingerprint matches", expectedFp, service.getWifiKeyIdHex());
            TestSupport.assertEquals("WifiKeyStore.savePsk called once", 1, saveCalls.get());
            TestSupport.assertTrue("saved PSK matches derived key", Arrays.equals(expectedPsk, savedPsk.get()));
        } finally {
            service.stopBridge();
            service.onDestroy();
            Arrays.fill(expectedPsk, (byte) 0);
        }
    }

    private static void testServiceSharedAttemptIdAcrossRecreatedCoordinator() throws Exception {
        PairingHarness h1 = new PairingHarness(true);
        try {
            // 1. Coordinator 1 submits and cancels multiple attempts while AudioBridgeService stays alive.
            long id1 = h1.coordinator.submitCode("111111".toCharArray(), Mode.WIFI);
            TestSupport.assertTrue("coord1 attempt 1 allocated", id1 > 0L);
            Runnable lateDeriveTask1 = h1.deriveQueue.removeFirst();
            h1.coordinator.cancel(true);

            long id2 = h1.coordinator.submitCode("222222".toCharArray(), Mode.WIFI);
            TestSupport.assertTrue("coord1 attempt 2 > attempt 1", id2 > id1);
            h1.drainDeriveAndUi();
            TestSupport.assertEquals("coord1 verifying attempt 2", WifiPairingVerifier.State.VERIFYING, h1.coordinator.getState());
            h1.coordinator.cancel(true);

            long id3 = h1.coordinator.submitCode("333333".toCharArray(), Mode.WIFI_MIC);
            TestSupport.assertTrue("coord1 attempt 3 > attempt 2", id3 > id2);
            h1.drainDeriveAndUi();
            TestSupport.assertEquals("coord1 verifying attempt 3", WifiPairingVerifier.State.VERIFYING, h1.coordinator.getState());
            h1.coordinator.cancel(true);
            TestSupport.assertTrue("no pending PSK after coord1 cancels", !h1.service.hasPendingWifiPsk());

            // 2. Simulate MainActivity recreation: bind a brand-new Coordinator 2 to the SAME running service.
            final AtomicReference<Mode> confirmedMode2 = new AtomicReference<>(Mode.NONE);
            final List<String> errors2 = new ArrayList<>();
            final Deque<Runnable> deriveQueue2 = new ArrayDeque<>();
            final Deque<Runnable> uiQueue2 = new ArrayDeque<>();
            WifiPairingCoordinator coordinator2 = new WifiPairingCoordinator(
                    deriveQueue2::addLast,
                    uiQueue2::addLast,
                    new WifiPairingVerifier.Scheduler() {
                        @Override public void cancel(Runnable task) {}
                        @Override public void postDelayed(Runnable task, long delayMs) {}
                    },
                    new WifiPairingCoordinator.Host() {
                        @Override public boolean isUiAlive() { return true; }
                        @Override public boolean isPairingViewVisible() { return true; }
                        @Override public AudioBridgeService getBridgeService() { return h1.service; }
                        @Override public void onShowBusy() {}
                        @Override public void onShowVerifying() {}
                        @Override public void onShowError(WifiPairingError error, boolean vibrate) { errors2.add(error.getMessage()); }
                        @Override public void onPairingConfirmed(Mode mode) { confirmedMode2.set(mode); }
                    });
            h1.service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
                @Override
                public void onWifiPairingHandshakeConfirmed(long attemptId) {
                    coordinator2.onWifiPairingHandshakeConfirmed(attemptId);
                }

                @Override
                public void onWifiPairingKeyMismatch(long attemptId) {
                    coordinator2.onWifiPairingKeyMismatch(attemptId);
                }
            });

            // 3. Coordinator 2's VERY FIRST submission must receive a strictly newer attemptId and succeed immediately.
            long id4 = coordinator2.submitCode("444444".toCharArray(), Mode.WIFI_MIC);
            TestSupport.assertTrue("coord2 first attemptId strictly exceeds coord1's latest", id4 > id3);
            while (!deriveQueue2.isEmpty() || !uiQueue2.isEmpty()) {
                if (!deriveQueue2.isEmpty()) deriveQueue2.removeFirst().run();
                if (!uiQueue2.isEmpty()) uiQueue2.removeFirst().run();
            }
            TestSupport.assertEquals("coord2 enters VERIFYING on first try",
                    WifiPairingVerifier.State.VERIFYING, coordinator2.getState());
            TestSupport.assertEquals("service holds coord2's pending attemptId",
                    id4, h1.service.getPendingWifiPairingAttemptId());
            TestSupport.assertEquals("coord2 has no errors", 0, errors2.size());

            // 4. Late derivation task and late callbacks from Coordinator 1 must be ignored.
            lateDeriveTask1.run();
            h1.drainUi();
            TestSupport.assertTrue("late handshake confirmation for coord1 attempt 3 rejected by coord2",
                    !coordinator2.onWifiPairingHandshakeConfirmed(id3));
            TestSupport.assertTrue("late key mismatch for coord1 attempt 2 rejected by coord2",
                    !coordinator2.onWifiPairingKeyMismatch(id2));
            TestSupport.assertEquals("coord2 still VERIFYING after late coord1 events",
                    WifiPairingVerifier.State.VERIFYING, coordinator2.getState());
            TestSupport.assertEquals("service still holds coord2 attemptId after late coord1 events",
                    id4, h1.service.getPendingWifiPairingAttemptId());
            TestSupport.assertEquals("coord2 not falsely confirmed by late coord1 callback",
                    Mode.NONE, confirmedMode2.get());

            // 5. Handshake confirmation for Coordinator 2's first attempt commits and persists cleanly.
            byte[] expectedPsk4 = WifiCrypto.derivePskFromPairingCode("444444");
            String expectedFp4 = WifiCrypto.keyFingerprint(expectedPsk4);
            TestSupport.assertTrue("coord2 first attempt commits on handshake confirmation",
                    coordinator2.onWifiPairingHandshakeConfirmed(id4));
            TestSupport.assertTrue("storage idle after coord2 commit", h1.service.awaitStorageIdleForTest(2000L));
            TestSupport.assertEquals("coord2 entered confirmed WIFI_MIC mode", Mode.WIFI_MIC, confirmedMode2.get());
            TestSupport.assertTrue("service is paired after coord2 commit", h1.service.isWifiPaired());
            TestSupport.assertTrue("service PSK is persisted after coord2 commit", h1.service.isWifiPskPersisted());
            TestSupport.assertEquals("service fingerprint matches coord2 key", expectedFp4, h1.service.getWifiKeyIdHex());
            TestSupport.assertTrue("persisted key matches coord2 key", Arrays.equals(expectedPsk4, h1.lastSavedPsk.get()));
            Arrays.fill(expectedPsk4, (byte) 0);
        } finally {
            h1.close();
        }
    }

    private static void testCommitPendingWifiPskPersistenceLifecycleAndFailures() throws Exception {
        // Subtest A: onWifiPairingChanged and isWifiPskPersisted() must wait until savePsk() actually succeeds.
        final CountDownLatch saveEntered = new CountDownLatch(1);
        final CountDownLatch releaseSave = new CountDownLatch(1);
        final AtomicInteger saveCallsA = new AtomicInteger(0);
        final AtomicInteger cbCallsA = new AtomicInteger(0);
        final AtomicReference<String> cbKeyIdA = new AtomicReference<>("");
        AudioBridgeService serviceA = new AudioBridgeService() {
            @Override
            WifiKeyStore createWifiKeyStore() {
                return new WifiKeyStore(this) {
                    @Override public byte[] loadPsk() { return null; }
                    @Override
                    public boolean savePsk(byte[] psk) {
                        saveCallsA.incrementAndGet();
                        saveEntered.countDown();
                        try {
                            releaseSave.await(5, TimeUnit.SECONDS);
                        } catch (InterruptedException e) {
                            Thread.currentThread().interrupt();
                            return false;
                        }
                        return true;
                    }
                    @Override public void clearPsk() {}
                };
            }
        };
        ServiceTestSupport.wireServiceHandles(serviceA);
        serviceA.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
            @Override
            public void onWifiPairingChanged(boolean paired, String keyIdHex) {
                cbCallsA.incrementAndGet();
                cbKeyIdA.set(keyIdHex);
            }
        });
        byte[] pskA = WifiCrypto.derivePskFromPairingCode("515151");
        try {
            long idA = serviceA.allocateWifiPairingAttemptId();
            TestSupport.assertTrue("pending PSK loaded for deferred persistence test",
                    serviceA.setPendingWifiPsk(idA, pskA));
            TestSupport.assertTrue("commitPendingWifiPsk confirms current connection",
                    serviceA.commitPendingWifiPsk(idA));
            TestSupport.assertTrue("storage thread entered savePsk", saveEntered.await(3, TimeUnit.SECONDS));
            TestSupport.assertTrue("current connection is confirmed before savePsk finishes", serviceA.isWifiPaired());
            TestSupport.assertTrue("isWifiPskPersisted stays false before savePsk finishes", !serviceA.isWifiPskPersisted());
            TestSupport.assertEquals("onWifiPairingChanged must NOT fire before savePsk succeeds", 0, cbCallsA.get());

            releaseSave.countDown();
            TestSupport.assertTrue("storage idle after savePsk completes", serviceA.awaitStorageIdleForTest(2000L));
            TestSupport.assertEquals("savePsk called once", 1, saveCallsA.get());
            TestSupport.assertTrue("isWifiPskPersisted becomes true after savePsk succeeds", serviceA.isWifiPskPersisted());
            TestSupport.assertEquals("onWifiPairingChanged fires once after savePsk succeeds", 1, cbCallsA.get());
            TestSupport.assertEquals("callback fingerprint matches confirmed key", serviceA.getWifiKeyIdHex(), cbKeyIdA.get());
        } finally {
            Arrays.fill(pskA, (byte) 0);
            releaseSave.countDown();
            serviceA.onDestroy();
        }

        // Subtest B: storageExecutor rejects persistence task -> current connection confirmed, NOT reported persisted.
        final AtomicInteger saveCallsB = new AtomicInteger(0);
        final AtomicInteger cbCallsB = new AtomicInteger(0);
        AudioBridgeService serviceB = new AudioBridgeService() {
            @Override
            ExecutorService createStorageExecutor() {
                return new AbstractExecutorService() {
                    private volatile boolean shutdown = false;
                    @Override public void shutdown() { shutdown = true; }
                    @Override public List<Runnable> shutdownNow() { shutdown = true; return Collections.emptyList(); }
                    @Override public boolean isShutdown() { return shutdown; }
                    @Override public boolean isTerminated() { return shutdown; }
                    @Override public boolean awaitTermination(long timeout, TimeUnit unit) { return true; }
                    @Override public void execute(Runnable command) {
                        throw new RejectedExecutionException("simulated storage rejection");
                    }
                };
            }

            @Override
            WifiKeyStore createWifiKeyStore() {
                return new WifiKeyStore(this) {
                    @Override public byte[] loadPsk() { return null; }
                    @Override public boolean savePsk(byte[] psk) { saveCallsB.incrementAndGet(); return true; }
                    @Override public void clearPsk() {}
                };
            }
        };
        ServiceTestSupport.wireServiceHandles(serviceB);
        serviceB.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
            @Override
            public void onWifiPairingChanged(boolean paired, String keyIdHex) {
                cbCallsB.incrementAndGet();
            }
        });
        byte[] pskB = WifiCrypto.derivePskFromPairingCode("626262");
        try {
            long idB = serviceB.allocateWifiPairingAttemptId();
            TestSupport.assertTrue("pending PSK loaded for rejection test",
                    serviceB.setPendingWifiPsk(idB, pskB));
            TestSupport.assertTrue("commitPendingWifiPsk confirms current connection even if storage rejects",
                    serviceB.commitPendingWifiPsk(idB));
            TestSupport.assertTrue("current connection remains confirmed in memory on rejection", serviceB.isWifiPaired());
            TestSupport.assertTrue("pending PSK cleared after confirm on rejection", !serviceB.hasPendingWifiPsk());
            TestSupport.assertTrue("isWifiPskPersisted stays false when storage rejects", !serviceB.isWifiPskPersisted());
            TestSupport.assertEquals("savePsk not called when storage rejects", 0, saveCallsB.get());
            TestSupport.assertEquals("onWifiPairingChanged NOT fired when storage rejects", 0, cbCallsB.get());
        } finally {
            Arrays.fill(pskB, (byte) 0);
            serviceB.onDestroy();
        }

        // Subtest C: WifiKeyStore.savePsk returns false -> current connection confirmed, NOT reported persisted.
        final AtomicInteger saveCallsC = new AtomicInteger(0);
        final AtomicInteger cbCallsC = new AtomicInteger(0);
        AudioBridgeService serviceC = new AudioBridgeService() {
            @Override
            WifiKeyStore createWifiKeyStore() {
                return new WifiKeyStore(this) {
                    @Override public byte[] loadPsk() { return null; }
                    @Override
                    public boolean savePsk(byte[] psk) {
                        saveCallsC.incrementAndGet();
                        return false;
                    }
                    @Override public void clearPsk() {}
                };
            }
        };
        ServiceTestSupport.wireServiceHandles(serviceC);
        serviceC.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
            @Override
            public void onWifiPairingChanged(boolean paired, String keyIdHex) {
                cbCallsC.incrementAndGet();
            }
        });
        byte[] pskC = WifiCrypto.derivePskFromPairingCode("737373");
        try {
            long idC = serviceC.allocateWifiPairingAttemptId();
            TestSupport.assertTrue("pending PSK loaded for save failure test",
                    serviceC.setPendingWifiPsk(idC, pskC));
            TestSupport.assertTrue("commitPendingWifiPsk confirms current connection before storage write",
                    serviceC.commitPendingWifiPsk(idC));
            TestSupport.assertTrue("storage idle after failed savePsk", serviceC.awaitStorageIdleForTest(2000L));
            TestSupport.assertEquals("savePsk attempted once", 1, saveCallsC.get());
            TestSupport.assertTrue("current connection remains confirmed in memory on savePsk=false", serviceC.isWifiPaired());
            TestSupport.assertTrue("isWifiPskPersisted stays false when savePsk returns false", !serviceC.isWifiPskPersisted());
            TestSupport.assertEquals("onWifiPairingChanged NOT fired when savePsk returns false", 0, cbCallsC.get());
        } finally {
            Arrays.fill(pskC, (byte) 0);
            serviceC.onDestroy();
        }
    }

    private static void testNonDestructiveWifiRepairCancelInvalidAndRestoreMode() throws Exception {
        PairingHarness h = new PairingHarness(false);
        WatchPolicy.WifiRepairFlow flow = new WatchPolicy.WifiRepairFlow();
        byte[] origPsk = WifiCrypto.derivePskFromPairingCode("123456");
        try {
            // Establish initial Wi-Fi pairing via setWifiPsk (matching USB TYPE_KEY_SYNC path)
            TestSupport.assertTrue("initial setWifiPsk succeeds", h.service.setWifiPsk(origPsk));
            TestSupport.assertTrue("storage idle after initial seed", h.service.awaitStorageIdleForTest(2000L));
            TestSupport.assertTrue("service reports paired after initial key", h.service.isWifiPaired());
            String origFp = h.service.getWifiKeyIdHex();
            TestSupport.assertTrue("initial fingerprint is 8-char non-empty hex",
                    origFp != null && origFp.length() == 8);

            // 1. Enter non-destructive re-pair from Mode.WIFI_MIC -> cancel -> original pairing preserved
            Mode repairTarget = flow.beginForMode(Mode.WIFI_MIC);
            TestSupport.assertEquals("re-pair target preserves WIFI_MIC", Mode.WIFI_MIC, repairTarget);
            h.service.stopBridge(); // MainActivity stops bridge without calling unpairWifi()
            TestSupport.assertTrue("entering re-pair does not clear existing pairing", h.service.isWifiPaired());
            TestSupport.assertEquals("entering re-pair preserves original key fingerprint",
                    origFp, h.service.getWifiKeyIdHex());

            flow.clear(); // User presses Back / Cancel on WifiPairingView
            h.coordinator.cancel(false);
            TestSupport.assertEquals("cancel clears pending target mode", Mode.NONE, flow.getPendingTargetMode());
            TestSupport.assertTrue("canceling re-pair preserves original pairing", h.service.isWifiPaired());
            TestSupport.assertEquals("canceling re-pair preserves original key fingerprint",
                    origFp, h.service.getWifiKeyIdHex());
            TestSupport.assertTrue("original pairing remains directly usable for WIFI_MIC after cancel",
                    !WatchPolicy.shouldPromptWifiPairing(Mode.WIFI_MIC, h.service.isWifiPaired()));
            TestSupport.assertTrue("original pairing remains directly usable for WIFI after cancel",
                    !WatchPolicy.shouldPromptWifiPairing(Mode.WIFI, h.service.isWifiPaired()));

            // 2. Enter re-pair from Mode.WIFI_MIC -> submit invalid inputs -> original pairing & target mode preserved
            TestSupport.assertEquals("re-pair starts for WIFI_MIC", Mode.WIFI_MIC, flow.beginForMode(Mode.WIFI_MIC));
            TestSupport.assertEquals("short code rejected by coordinator",
                    0L, h.coordinator.submitCode("123".toCharArray(), flow.getPendingTargetMode()));
            TestSupport.assertEquals("coordinator stays IDLE after short code",
                    WifiPairingVerifier.State.IDLE, h.coordinator.getState());
            TestSupport.assertTrue("hyphenated invalid 6-char code fails derivation cleanly",
                    h.coordinator.submitCode("12-34 ".toCharArray(), flow.getPendingTargetMode()) > 0L);
            TestSupport.assertEquals("coordinator returns to IDLE after invalid 6-char code",
                    WifiPairingVerifier.State.IDLE, h.coordinator.getState());
            TestSupport.assertTrue("no pending PSK after hyphenated invalid code", !h.service.hasPendingWifiPsk());
            TestSupport.assertEquals("empty code rejected by coordinator",
                    0L, h.coordinator.submitCode(new char[0], flow.getPendingTargetMode()));
            TestSupport.assertEquals("null code rejected by coordinator",
                    0L, h.coordinator.submitCode(null, flow.getPendingTargetMode()));
            TestSupport.assertEquals("four invalid submissions reported four errors", 4, h.errorMessages.size());
            TestSupport.assertEquals("invalid submissions do not confirm mode", Mode.NONE, h.confirmedMode.get());
            TestSupport.assertEquals("pending WIFI_MIC target preserved after invalid attempts",
                    Mode.WIFI_MIC, flow.getPendingTargetMode());
            TestSupport.assertTrue("invalid submissions preserve original pairing", h.service.isWifiPaired());
            TestSupport.assertEquals("invalid submissions preserve original key fingerprint",
                    origFp, h.service.getWifiKeyIdHex());

            // 3. Submit valid new 6-digit code -> replaces key on handshake confirm and restores original Mode.WIFI_MIC
            long attempt1 = h.coordinator.submitCode("654321".toCharArray(), flow.getPendingTargetMode());
            TestSupport.assertTrue("valid new pairing code starts verifying", attempt1 > 0L);
            TestSupport.assertEquals("coordinator enters VERIFYING for WIFI_MIC",
                    WifiPairingVerifier.State.VERIFYING, h.coordinator.getState());
            TestSupport.assertEquals("pending PSK installed for attempt1",
                    attempt1, h.service.getPendingWifiPairingAttemptId());
            TestSupport.assertEquals("original fingerprint still preserved before handshake confirm",
                    origFp, h.service.getWifiKeyIdHex());
            TestSupport.assertTrue("handshake confirm commits new key",
                    h.coordinator.onWifiPairingHandshakeConfirmed(attempt1));
            TestSupport.assertTrue("storage idle after commit1", h.service.awaitStorageIdleForTest(2000L));
            String newFp = h.service.getWifiKeyIdHex();
            TestSupport.assertTrue("new fingerprint differs from original",
                    newFp != null && newFp.length() == 8 && !newFp.equals(origFp));
            TestSupport.assertEquals("coordinator confirmed WIFI_MIC mode", Mode.WIFI_MIC, h.confirmedMode.get());
            Mode resumedFromCallback = flow.consumeOnPairingChanged(h.service.isWifiPaired(), true);
            TestSupport.assertEquals("valid code resumes original WIFI_MIC mode", Mode.WIFI_MIC, resumedFromCallback);
            TestSupport.assertEquals("pending target cleared after resume", Mode.NONE, flow.getPendingTargetMode());
            // Subsequent pairing-changed callback sees pairing view already hidden -> no duplicate mode entry
            TestSupport.assertEquals("duplicate pairing-changed callback is a no-op when pairing UI is hidden",
                    Mode.NONE, flow.consumeOnPairingChanged(true, false));

            // 4. Enter re-pair from Mode.WIFI -> valid new code via coordinator + flow restores Mode.WIFI
            TestSupport.assertEquals("re-pair starts for WIFI", Mode.WIFI, flow.beginForMode(Mode.WIFI));
            long attempt2 = h.coordinator.submitCode("246810".toCharArray(), flow.getPendingTargetMode());
            TestSupport.assertTrue("second valid code starts verifying", attempt2 > 0L);
            TestSupport.assertTrue("second handshake confirm commits key",
                    h.coordinator.onWifiPairingHandshakeConfirmed(attempt2));
            TestSupport.assertTrue("storage idle after commit2", h.service.awaitStorageIdleForTest(2000L));
            TestSupport.assertEquals("coordinator confirmed WIFI mode", Mode.WIFI, h.confirmedMode.get());
            TestSupport.assertEquals("valid code restores Mode.WIFI",
                    Mode.WIFI, flow.consumeOnPairingChanged(h.service.isWifiPaired(), true));
            TestSupport.assertEquals("pending target cleared after WIFI restore", Mode.NONE, flow.getPendingTargetMode());

            // 5. Independent explicit unpairWifi() still clears pairing
            h.service.unpairWifi();
            TestSupport.assertTrue("explicit unpairWifi clears paired state", !h.service.isWifiPaired());
            TestSupport.assertEquals("explicit unpairWifi clears fingerprint", "", h.service.getWifiKeyIdHex());
        } finally {
            Arrays.fill(origPsk, (byte) 0);
            h.close();
        }
    }

    private static final class PairingHarness {
        final AtomicInteger saveCalls = new AtomicInteger(0);
        final AtomicReference<byte[]> lastSavedPsk = new AtomicReference<>(null);
        final AtomicBoolean failNextCommit = new AtomicBoolean(false);
        final AtomicInteger stopBridgeCalls = new AtomicInteger(0);
        final AtomicReference<Mode> lastStartedMode = new AtomicReference<>(Mode.NONE);
        final AtomicReference<Mode> confirmedMode = new AtomicReference<>(Mode.NONE);
        final AtomicInteger genericConnectionCallbackCount = new AtomicInteger(0);
        final List<String> errorMessages = new ArrayList<>();
        final Deque<Runnable> deriveQueue = new ArrayDeque<>();
        final Deque<Runnable> uiQueue = new ArrayDeque<>();
        final AudioBridgeService service;
        final WifiPairingCoordinator coordinator;
        final AudioBridgeService.BridgeCallback bridgeCallback;

        PairingHarness(boolean manualQueues) {
            this.service = new AudioBridgeService() {
                @Override
                WifiKeyStore createWifiKeyStore() {
                    return new WifiKeyStore(this) {
                        @Override public byte[] loadPsk() { return null; }
                        @Override
                        public boolean savePsk(byte[] psk) {
                            saveCalls.incrementAndGet();
                            lastSavedPsk.set(psk == null ? null : Arrays.copyOf(psk, psk.length));
                            return true;
                        }
                        @Override public void clearPsk() { lastSavedPsk.set(null); }
                    };
                }

                @Override
                public void startMode(Mode mode) {
                    lastStartedMode.set(mode);
                }

                @Override
                public void stopBridge() {
                    stopBridgeCalls.incrementAndGet();
                }

                @Override
                public boolean commitPendingWifiPsk(long attemptId) {
                    if (failNextCommit.compareAndSet(true, false)) {
                        return false;
                    }
                    return super.commitPendingWifiPsk(attemptId);
                }
            };
            ServiceTestSupport.wireServiceHandles(this.service);

            Executor deriveExec = manualQueues ? deriveQueue::addLast : Runnable::run;
            Executor uiExec = manualQueues ? uiQueue::addLast : Runnable::run;
            this.coordinator = new WifiPairingCoordinator(
                    deriveExec,
                    uiExec,
                    new WifiPairingVerifier.Scheduler() {
                        @Override public void cancel(Runnable task) {}
                        @Override public void postDelayed(Runnable task, long delayMs) {}
                    },
                    new WifiPairingCoordinator.Host() {
                        @Override public boolean isUiAlive() { return true; }
                        @Override public boolean isPairingViewVisible() { return true; }
                        @Override public AudioBridgeService getBridgeService() { return service; }
                        @Override public void onShowBusy() {}
                        @Override public void onShowVerifying() {}
                        @Override
                        public void onShowError(WifiPairingError error, boolean vibrate) {
                            errorMessages.add(error.getMessage());
                        }
                        @Override
                        public void onPairingConfirmed(Mode mode) {
                            confirmedMode.set(mode);
                        }
                    });
            this.bridgeCallback = new ServiceTestSupport.BridgeCallbackAdapter() {
                @Override
                public void onConnectionChanged(boolean connected) {
                    genericConnectionCallbackCount.incrementAndGet();
                }

                @Override
                public void onWifiPairingHandshakeConfirmed(long attemptId) {
                    coordinator.onWifiPairingHandshakeConfirmed(attemptId);
                }

                @Override
                public void onWifiPairingKeyMismatch(long attemptId) {
                    coordinator.onWifiPairingKeyMismatch(attemptId);
                }
            };
            this.service.setCallback(this.bridgeCallback);
        }

        void drainUi() {
            while (!uiQueue.isEmpty()) {
                uiQueue.removeFirst().run();
            }
        }

        void drainDeriveAndUi() {
            while (!deriveQueue.isEmpty() || !uiQueue.isEmpty()) {
                if (!deriveQueue.isEmpty()) {
                    deriveQueue.removeFirst().run();
                }
                if (!uiQueue.isEmpty()) {
                    uiQueue.removeFirst().run();
                }
            }
        }

        void close() {
            service.onDestroy();
        }
    }

    private static void testCancelInFlightWifiRepairPreservesFingerprintPersistenceAndReconnect() throws Exception {
        final DatagramSocket pcUplinkRx = new DatagramSocket(0, InetAddress.getByName("127.0.0.1"));
        pcUplinkRx.setSoTimeout(300);
        final int pcUplinkPort = pcUplinkRx.getLocalPort();

        final DatagramSocket watchDownSock = new DatagramSocket(0, InetAddress.getByName("127.0.0.1"));
        watchDownSock.setSoTimeout(100);
        final int watchDownPort = watchDownSock.getLocalPort();

        final DatagramSocket watchDiscSock = new DatagramSocket(0, InetAddress.getByName("127.0.0.1"));
        watchDiscSock.setSoTimeout(50);
        final int watchDiscPort = watchDiscSock.getLocalPort();

        final DatagramSocket pcDiscSock = new DatagramSocket(0, InetAddress.getByName("127.0.0.1"));
        pcDiscSock.setSoTimeout(1000);

        final CountDownLatch deriveEntered = new CountDownLatch(1);
        final CountDownLatch releaseDerive = new CountDownLatch(1);
        final CountDownLatch deriveFinished = new CountDownLatch(1);
        final AtomicBoolean pairingUiVisible = new AtomicBoolean(true);
        final AtomicInteger uiErrorCount = new AtomicInteger(0);
        final AtomicReference<Mode> confirmedMode = new AtomicReference<>(Mode.NONE);
        final Deque<Runnable> uiQueue = new ArrayDeque<>();
        final AtomicInteger saveCount = new AtomicInteger(0);
        final AtomicReference<byte[]> persistedPsk = new AtomicReference<>(null);
        final AtomicInteger pairingChangedCallbacks = new AtomicInteger(0);
        final AtomicBoolean connectedCallback = new AtomicBoolean(false);

        final AudioBridgeService service = new AudioBridgeService() {
            @Override
            WifiKeyStore createWifiKeyStore() {
                return new WifiKeyStore(this) {
                    @Override
                    public synchronized boolean savePsk(byte[] psk) {
                        saveCount.incrementAndGet();
                        persistedPsk.set(psk == null ? null : Arrays.copyOf(psk, psk.length));
                        return true;
                    }

                    @Override
                    public synchronized byte[] loadPsk() {
                        byte[] saved = persistedPsk.get();
                        return saved == null ? null : Arrays.copyOf(saved, saved.length);
                    }

                    @Override
                    public synchronized void clearPsk() {
                        persistedPsk.set(null);
                    }
                };
            }

            @Override
            DatagramSocket createUdpBoundSocket(int port, boolean broadcast, int timeoutMs, int gen) {
                return (port == Protocol.UDP_DISCOVERY_PORT) ? watchDiscSock : watchDownSock;
            }

            @Override
            AudioRecord createWifiAudioRecord(int sampleRate, int frameBytes, int gen) {
                return new AudioRecord(0, AudioRecord.STATE_INITIALIZED) {
                    @Override
                    public int read(short[] audioData, int offsetInShorts, int sizeInShorts) {
                        Arrays.fill(audioData, offsetInShorts, offsetInShorts + sizeInShorts, (short) 0);
                        try {
                            Thread.sleep(20);
                        } catch (InterruptedException e) {
                            return 0;
                        }
                        return sizeInShorts;
                    }
                };
            }

            @Override
            void sendDiscoveryBroadcast() {
                // Suppress LAN broadcasts during loopback handshake test.
            }
        };
        ServiceTestSupport.wireServiceHandles(service);
        service.wifiIdleTimeoutMs = 30_000L;
        service.wifiIdlePollMs = 20L;

        final ExecutorService pairingExecutor = Executors.newSingleThreadExecutor();
        final Executor controlledDeriveExecutor = task -> pairingExecutor.execute(() -> {
            deriveEntered.countDown();
            try {
                releaseDerive.await(5, TimeUnit.SECONDS);
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
            }
            try {
                task.run();
            } finally {
                deriveFinished.countDown();
            }
        });
        final Executor queuedUiExecutor = task -> {
            synchronized (uiQueue) {
                uiQueue.addLast(task);
            }
        };
        final WifiPairingCoordinator coordinator = new WifiPairingCoordinator(
                controlledDeriveExecutor,
                queuedUiExecutor,
                new WifiPairingVerifier.Scheduler() {
                    @Override public void cancel(Runnable task) {}
                    @Override public void postDelayed(Runnable task, long delayMs) {}
                },
                new WifiPairingCoordinator.Host() {
                    @Override public boolean isUiAlive() { return true; }
                    @Override public boolean isPairingViewVisible() { return pairingUiVisible.get(); }
                    @Override public AudioBridgeService getBridgeService() { return service; }
                    @Override public void onShowBusy() {}
                    @Override public void onShowVerifying() {}
                    @Override public void onShowError(WifiPairingError error, boolean vibrate) { uiErrorCount.incrementAndGet(); }
                    @Override public void onPairingConfirmed(Mode mode) { confirmedMode.set(mode); }
                });
        WatchPolicy.WifiRepairFlow flow = new WatchPolicy.WifiRepairFlow();
        byte[] seedPsk = WifiCrypto.derivePskFromPairingCode("123456");
        byte[] replacementPsk = WifiCrypto.derivePskFromPairingCode("654321");
        try {
            // 1. Establish initial pairing ("123456") via setWifiPsk and wait for persistence.
            TestSupport.assertTrue("initial setWifiPsk succeeds", service.setWifiPsk(seedPsk));
            TestSupport.assertTrue("initial persistence completes", service.awaitStorageIdleForTest(3000L));
            final String origFp = service.getWifiKeyIdHex();
            final byte[] origPsk = persistedPsk.get();
            final String replacementFp = WifiCrypto.keyFingerprint(replacementPsk);
            TestSupport.assertTrue("initial fingerprint is 8-char hex", origFp != null && origFp.length() == 8);
            TestSupport.assertTrue("initial PSK persisted", origPsk != null && origPsk.length == Protocol.WIFI_CRYPTO_KEY_LEN);
            TestSupport.assertEquals("initial savePsk called once", 1, saveCount.get());
            TestSupport.assertTrue("replacement fingerprint differs", !origFp.equals(replacementFp));

            service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
                @Override
                public void onWifiPairingChanged(boolean paired, String keyIdHex) {
                    pairingChangedCallbacks.incrementAndGet();
                }

                @Override
                public void onConnectionChanged(boolean connected) {
                    if (connected) {
                        connectedCallback.set(true);
                    }
                }
            });

            // 2. Enter non-destructive re-pair from mismatch prompt and submit new 6-digit code ("654321").
            TestSupport.assertEquals("re-pair target is WIFI_MIC", Mode.WIFI_MIC, flow.beginForMode(Mode.WIFI_MIC));
            service.stopBridge();
            long attemptId = coordinator.submitCode("654321".toCharArray(), flow.getPendingTargetMode());
            TestSupport.assertTrue("coordinator allocated pairing attempt", attemptId > 0L);
            TestSupport.assertTrue("coordinator marks pairing active during derivation", coordinator.isActive());
            TestSupport.assertEquals("coordinator is DERIVING",
                    WifiPairingVerifier.State.DERIVING, coordinator.getState());
            TestSupport.assertTrue("background derivation entered",
                    deriveEntered.await(3, TimeUnit.SECONDS));

            // 3. Press hardware BACK before derivation completes (mirrors MainActivity KEYCODE_BACK).
            pairingUiVisible.set(false);
            flow.clear();
            boolean wasVerifying = coordinator.cancel(false);
            TestSupport.assertTrue("BACK during derivation reports wasVerifying=false", !wasVerifying);
            TestSupport.assertEquals("BACK clears pending target mode", Mode.NONE, flow.getPendingTargetMode());
            TestSupport.assertTrue("BACK clears coordinator active state", !coordinator.isActive());
            TestSupport.assertEquals("BACK resets coordinator to IDLE",
                    WifiPairingVerifier.State.IDLE, coordinator.getState());

            // 4. Let the delayed background derivation finish, drain UI completion and storageExecutor.
            releaseDerive.countDown();
            TestSupport.assertTrue("background derivation task finished",
                    deriveFinished.await(3, TimeUnit.SECONDS));
            while (true) {
                Runnable uiTask;
                synchronized (uiQueue) {
                    uiTask = uiQueue.pollFirst();
                }
                if (uiTask == null) {
                    break;
                }
                uiTask.run();
            }
            TestSupport.assertTrue("canceled derivation must not install pending PSK", !service.hasPendingWifiPsk());
            TestSupport.assertEquals("canceled submission must not show UI validation error", 0, uiErrorCount.get());
            TestSupport.assertEquals("canceled submission must not enter Wi-Fi mode",
                    Mode.NONE, confirmedMode.get());
            TestSupport.assertTrue("storageExecutor stays idle after canceled submission",
                    service.awaitStorageIdleForTest(3000L));

            // 5. Verify original fingerprint, in-memory state, and persisted PSK are completely untouched.
            TestSupport.assertTrue("service remains paired after canceled re-pair", service.isWifiPaired());
            TestSupport.assertEquals("in-memory fingerprint unchanged", origFp, service.getWifiKeyIdHex());
            TestSupport.assertEquals("no pairing-changed callback emitted for canceled task",
                    0, pairingChangedCallbacks.get());
            TestSupport.assertEquals("savePsk not called again for canceled task", 1, saveCount.get());
            byte[] savedAfterCancel = persistedPsk.get();
            TestSupport.assertTrue("persisted PSK bytes unchanged", Arrays.equals(origPsk, savedAfterCancel));
            TestSupport.assertEquals("persisted PSK fingerprint unchanged",
                    origFp, WifiCrypto.keyFingerprint(savedAfterCancel));

            // 6. Verify Wi-Fi reconnect still succeeds using the original pairing key (not replacement key).
            service.startMode(Mode.WIFI_MIC);
            TestSupport.waitUntil(() -> service.getCurrentMode() == Mode.WIFI_MIC,
                    2000, "Mode.WIFI_MIC should start with original pairing");

            InetAddress loopback = InetAddress.getByName("127.0.0.1");
            byte[] pcNonce = WifiCrypto.generateHandshakeNonce();
            byte[] unsolicitedBytes = ServiceTestSupport.buildPcHelloForTest(origPsk, pcUplinkPort, watchDownPort, pcNonce, null)
                    .getBytes(StandardCharsets.UTF_8);
            pcDiscSock.send(new DatagramPacket(unsolicitedBytes, unsolicitedBytes.length, loopback, watchDiscPort));

            byte[] rxBuf = new byte[512];
            DatagramPacket rx = new DatagramPacket(rxBuf, rxBuf.length);
            pcDiscSock.receive(rx);
            String watchHello = new String(rx.getData(), 0, rx.getLength(), StandardCharsets.UTF_8);
            byte[] watchNonce = ServiceTestSupport.parseAndVerifyWatchHelloForTest(watchHello, origPsk);
            TestSupport.assertTrue("watch handshake replies authenticated with original PSK", watchNonce != null);
            TestSupport.assertTrue("watch handshake does not authenticate with canceled replacement PSK",
                    ServiceTestSupport.parseAndVerifyWatchHelloForTest(watchHello, replacementPsk) == null);

            byte[] pairedReplyBytes = ServiceTestSupport.buildPcHelloForTest(origPsk, pcUplinkPort, watchDownPort, pcNonce, watchNonce)
                    .getBytes(StandardCharsets.UTF_8);
            pcDiscSock.send(new DatagramPacket(pairedReplyBytes, pairedReplyBytes.length, loopback, watchDiscPort));

            TestSupport.waitUntil(() -> service.isConnected() && connectedCallback.get(),
                    2000, "watch should reconnect over Wi-Fi using original pairing after canceled re-pair");
        } finally {
            releaseDerive.countDown();
            Arrays.fill(seedPsk, (byte) 0);
            Arrays.fill(replacementPsk, (byte) 0);
            pairingExecutor.shutdownNow();
            service.stopBridge();
            service.onDestroy();
            pcDiscSock.close();
            watchDiscSock.close();
            watchDownSock.close();
            pcUplinkRx.close();
        }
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
