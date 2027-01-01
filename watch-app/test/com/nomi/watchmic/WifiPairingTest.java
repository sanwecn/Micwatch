package com.nomi.watchmic;

import android.media.AudioRecord;

import java.io.IOException;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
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
    private static final String TEST_HANDSHAKE_VERSION = "v2";
    private static final byte[] TEST_HS_LABEL_W2P = "NOMI_HS_W2P_V1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] TEST_HS_LABEL_P2W = "NOMI_HS_P2W_V1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] TEST_HS_LABEL_PAIR = "NOMI_HS_PAIR_V1".getBytes(StandardCharsets.US_ASCII);

    public static void main(String[] args) throws Exception {
        TestSupport.resetPassed();
        testResolveLocalIpv4Address();
        testBridgeCallbackDefaultOnLocalIpChanged();
        testSinglePassSnapshotPrecedenceAndBroadcastDeduplication();
        testWifiStartupAndFirstDiscoveryTickSingleSnapshotAndPacketReuse();
        testSnapshotCacheTtlExpiryAndSendFailureInvalidation();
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

    private static void testNonDestructiveWifiRepairCancelInvalidAndRestoreMode() {
        AudioBridgeService service = new AudioBridgeService();
        ServiceTestSupport.wireServiceHandles(service);
        WatchPolicy.WifiRepairFlow flow = new WatchPolicy.WifiRepairFlow();
        try {
            // Establish initial Wi-Fi pairing with code "123456"
            TestSupport.assertTrue("initial pairing code succeeds", service.setWifiPairingCode("123456"));
            TestSupport.assertTrue("service reports paired after initial code", service.isWifiPaired());
            String origFp = service.getWifiKeyIdHex();
            TestSupport.assertTrue("initial fingerprint is 8-char non-empty hex",
                    origFp != null && origFp.length() == 8);

            // 1. Enter non-destructive re-pair from Mode.WIFI_MIC -> cancel -> original pairing preserved
            Mode repairTarget = flow.beginForMode(Mode.WIFI_MIC);
            TestSupport.assertEquals("re-pair target preserves WIFI_MIC", Mode.WIFI_MIC, repairTarget);
            service.stopBridge(); // MainActivity stops bridge without calling unpairWifi()
            TestSupport.assertTrue("entering re-pair does not clear existing pairing", service.isWifiPaired());
            TestSupport.assertEquals("entering re-pair preserves original key fingerprint",
                    origFp, service.getWifiKeyIdHex());

            flow.clear(); // User presses Back / Cancel on WifiPairingView
            TestSupport.assertEquals("cancel clears pending target mode", Mode.NONE, flow.getPendingTargetMode());
            TestSupport.assertTrue("canceling re-pair preserves original pairing", service.isWifiPaired());
            TestSupport.assertEquals("canceling re-pair preserves original key fingerprint",
                    origFp, service.getWifiKeyIdHex());
            TestSupport.assertTrue("original pairing remains directly usable for WIFI_MIC after cancel",
                    !WatchPolicy.shouldPromptWifiPairing(Mode.WIFI_MIC, service.isWifiPaired()));
            TestSupport.assertTrue("original pairing remains directly usable for WIFI after cancel",
                    !WatchPolicy.shouldPromptWifiPairing(Mode.WIFI, service.isWifiPaired()));

            // 2. Enter re-pair from Mode.WIFI_MIC -> submit invalid inputs -> original pairing & target mode preserved
            TestSupport.assertEquals("re-pair starts for WIFI_MIC", Mode.WIFI_MIC, flow.beginForMode(Mode.WIFI_MIC));
            TestSupport.assertTrue("short code rejected", !service.setWifiPairingCode("123"));
            TestSupport.assertEquals("failed submission does not enter mode",
                    Mode.NONE, flow.onSubmissionCompleted(false, true, Mode.WIFI_MIC));
            TestSupport.assertTrue("hyphenated short code rejected", !service.setWifiPairingCode("12-34 "));
            TestSupport.assertEquals("failed hyphenated submission does not enter mode",
                    Mode.NONE, flow.onSubmissionCompleted(false, true, Mode.WIFI_MIC));
            TestSupport.assertTrue("empty code rejected", !service.setWifiPairingCode(""));
            TestSupport.assertTrue("null code rejected", !service.setWifiPairingCode(null));
            TestSupport.assertEquals("pending WIFI_MIC target preserved after invalid attempts",
                    Mode.WIFI_MIC, flow.getPendingTargetMode());
            TestSupport.assertTrue("invalid submissions preserve original pairing", service.isWifiPaired());
            TestSupport.assertEquals("invalid submissions preserve original key fingerprint",
                    origFp, service.getWifiKeyIdHex());

            // 3. Submit valid new 6-digit code -> replaces key and restores original Mode.WIFI_MIC
            TestSupport.assertTrue("valid new pairing code succeeds", service.setWifiPairingCode("654321"));
            String newFp = service.getWifiKeyIdHex();
            TestSupport.assertTrue("new fingerprint differs from original",
                    newFp != null && newFp.length() == 8 && !newFp.equals(origFp));
            Mode resumedFromCallback = flow.consumeOnPairingChanged(service.isWifiPaired(), true);
            TestSupport.assertEquals("valid code resumes original WIFI_MIC mode", Mode.WIFI_MIC, resumedFromCallback);
            TestSupport.assertEquals("pending target cleared after resume", Mode.NONE, flow.getPendingTargetMode());
            // Subsequent UI callback sees pairing view already hidden -> no duplicate mode entry
            TestSupport.assertEquals("duplicate completion callback is a no-op when pairing UI is hidden",
                    Mode.NONE, flow.onSubmissionCompleted(true, false, Mode.WIFI_MIC));

            // 4. Enter re-pair from Mode.WIFI -> valid new code via onSubmissionCompleted restores Mode.WIFI
            TestSupport.assertEquals("re-pair starts for WIFI", Mode.WIFI, flow.beginForMode(Mode.WIFI));
            TestSupport.assertTrue("second valid code succeeds", service.setWifiPairingCode("246810"));
            TestSupport.assertEquals("valid code restores Mode.WIFI",
                    Mode.WIFI, flow.onSubmissionCompleted(true, true, Mode.WIFI));
            TestSupport.assertEquals("pending target cleared after WIFI restore", Mode.NONE, flow.getPendingTargetMode());

            // 5. Independent explicit unpairWifi() still clears pairing
            service.unpairWifi();
            TestSupport.assertTrue("explicit unpairWifi clears paired state", !service.isWifiPaired());
            TestSupport.assertEquals("explicit unpairWifi clears fingerprint", "", service.getWifiKeyIdHex());
        } finally {
            service.stopBridge();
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
        final AtomicBoolean delayNextDerive = new AtomicBoolean(false);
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
            byte[] deriveWifiPairingPsk(String pairingCode) {
                if (delayNextDerive.compareAndSet(true, false)) {
                    deriveEntered.countDown();
                    try {
                        releaseDerive.await(5, TimeUnit.SECONDS);
                    } catch (InterruptedException e) {
                        Thread.currentThread().interrupt();
                    }
                }
                return super.deriveWifiPairingPsk(pairingCode);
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

        ExecutorService pairingExecutor = Executors.newSingleThreadExecutor();
        WatchPolicy.WifiRepairFlow flow = new WatchPolicy.WifiRepairFlow();
        try {
            // 1. Establish initial pairing ("123456") and wait for persistence.
            TestSupport.assertTrue("initial pairing code succeeds", service.setWifiPairingCode("123456"));
            TestSupport.assertTrue("initial persistence completes", service.awaitStorageIdleForTest(3000L));
            final String origFp = service.getWifiKeyIdHex();
            final byte[] origPsk = persistedPsk.get();
            final byte[] replacementPsk = WifiCrypto.derivePskFromPairingCode("654321");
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
            delayNextDerive.set(true);
            WatchPolicy.WifiRepairFlow.PairingSubmission submission = flow.beginSubmission(Mode.WIFI_MIC);
            TestSupport.assertTrue("submission handle created", submission != null);
            TestSupport.assertTrue("flow marks submission in flight", flow.isSubmissionInFlight());

            Future<Boolean> pairingTask = pairingExecutor.submit(
                    () -> service.setWifiPairingCode("654321", submission::isCanceled));
            TestSupport.assertTrue("background derivation entered",
                    deriveEntered.await(3, TimeUnit.SECONDS));

            // 3. Press hardware BACK before derivation completes (mirrors MainActivity KEYCODE_BACK).
            flow.clear();
            TestSupport.assertTrue("BACK cancels active submission token", submission.isCanceled());
            TestSupport.assertEquals("BACK clears pending target mode", Mode.NONE, flow.getPendingTargetMode());
            TestSupport.assertTrue("BACK clears in-flight state", !flow.isSubmissionInFlight());

            // 4. Let the delayed background derivation finish and drain storageExecutor.
            releaseDerive.countDown();
            boolean pairedOk = pairingTask.get(3, TimeUnit.SECONDS);
            TestSupport.assertTrue("canceled submission must return false without committing", !pairedOk);
            TestSupport.assertTrue("canceled submission must not show UI validation error",
                    !flow.shouldShowSubmissionError(submission, pairedOk, false));
            TestSupport.assertEquals("canceled submission must not enter Wi-Fi mode",
                    Mode.NONE, flow.completeSubmission(submission, pairedOk, false));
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
            byte[] unsolicitedBytes = buildPcHelloForTest(origPsk, pcUplinkPort, watchDownPort, pcNonce, null)
                    .getBytes(StandardCharsets.UTF_8);
            pcDiscSock.send(new DatagramPacket(unsolicitedBytes, unsolicitedBytes.length, loopback, watchDiscPort));

            byte[] rxBuf = new byte[512];
            DatagramPacket rx = new DatagramPacket(rxBuf, rxBuf.length);
            pcDiscSock.receive(rx);
            String watchHello = new String(rx.getData(), 0, rx.getLength(), StandardCharsets.UTF_8);
            byte[] watchNonce = parseAndVerifyWatchHelloForTest(watchHello, origPsk);
            TestSupport.assertTrue("watch handshake replies authenticated with original PSK", watchNonce != null);
            TestSupport.assertTrue("watch handshake does not authenticate with canceled replacement PSK",
                    parseAndVerifyWatchHelloForTest(watchHello, replacementPsk) == null);

            byte[] pairedReplyBytes = buildPcHelloForTest(origPsk, pcUplinkPort, watchDownPort, pcNonce, watchNonce)
                    .getBytes(StandardCharsets.UTF_8);
            pcDiscSock.send(new DatagramPacket(pairedReplyBytes, pairedReplyBytes.length, loopback, watchDiscPort));

            TestSupport.waitUntil(() -> service.isConnected() && connectedCallback.get(),
                    2000, "watch should reconnect over Wi-Fi using original pairing after canceled re-pair");
        } finally {
            pairingExecutor.shutdownNow();
            service.stopBridge();
            service.onDestroy();
            pcDiscSock.close();
            watchDiscSock.close();
            watchDownSock.close();
            pcUplinkRx.close();
        }
    }

    private static String buildPcHelloForTest(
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

    private static byte[] parseAndVerifyWatchHelloForTest(String msg, byte[] psk) {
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
