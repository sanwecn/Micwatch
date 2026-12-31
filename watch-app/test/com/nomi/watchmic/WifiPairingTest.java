package com.nomi.watchmic;

import android.media.AudioManager;
import android.media.AudioRecord;
import android.net.wifi.WifiManager;
import android.os.PowerManager;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.BlockingQueue;
import java.util.concurrent.LinkedBlockingQueue;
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
        testMultiPcUpsertUsbKeySyncAndSingleRemoval();
        testMultiKeyAutoDiscoveryAndMismatchHintPolicy();
        testPinnedPcDiscoveryAndBroadcastIsolation();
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
        AudioBridgeService.BridgeCallback legacyCb = new AudioBridgeService.BridgeCallback() {
            @Override public void onConnectionChanged(boolean connected) {}
            @Override public void onAudioLevel(float level) {}
            @Override public void onMuteChanged(boolean muted) {}
        };
        legacyCb.onLocalIpChanged("192.168.1.50"); // must not throw

        AudioBridgeService.BridgeCallback ipCb = new AudioBridgeService.BridgeCallback() {
            @Override public void onConnectionChanged(boolean connected) {}
            @Override public void onAudioLevel(float level) {}
            @Override public void onMuteChanged(boolean muted) {}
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
        service.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override public void onConnectionChanged(boolean connected) {}
            @Override public void onAudioLevel(float level) {}
            @Override public void onMuteChanged(boolean muted) {}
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

    private static byte[] buildKeySyncFrame(byte[] psk, String hostname) {
        byte[] labelBytes = (hostname != null) ? hostname.getBytes(StandardCharsets.UTF_8) : new byte[0];
        int payloadLen = psk.length + labelBytes.length;
        ByteArrayOutputStream baos = new ByteArrayOutputStream(8 + payloadLen);
        baos.write(Protocol.MAGIC_0);
        baos.write(Protocol.MAGIC_1);
        baos.write(Protocol.TYPE_KEY_SYNC);
        baos.write(0);
        baos.write(0);
        baos.write(48);
        baos.write((payloadLen >>> 8) & 0xFF);
        baos.write(payloadLen & 0xFF);
        baos.write(psk, 0, psk.length);
        if (labelBytes.length > 0) {
            baos.write(labelBytes, 0, labelBytes.length);
        }
        return baos.toByteArray();
    }

    private static void testMultiPcUpsertUsbKeySyncAndSingleRemoval() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        try {
            // Pair PC A via 6-digit code
            TestSupport.assertTrue("pair PC A via 6-digit code", service.setWifiPairingCode("123456"));
            TestSupport.assertEquals("1 PC paired after PC A", 1, service.getPairedPcs().size());
            String fpA = service.getPairedPcs().get(0).pcId;
            TestSupport.assertEquals("PC A defaults label to fingerprint", fpA, service.getPairedPcs().get(0).label);

            // Sync PC B over USB TYPE_KEY_SYNC with hostname -> must retain PC A AND add PC B with label
            byte[] pskB = new byte[Protocol.WIFI_CRYPTO_KEY_LEN];
            Arrays.fill(pskB, (byte) 0x42);
            String fpB = WifiCrypto.keyFingerprint(pskB);

            TestSupport.setField(service, "currentMode", Mode.USB);
            ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
            int gen = ((AtomicInteger) TestSupport.getField(service, "sessionGen")).incrementAndGet();

            byte[] frameB = buildKeySyncFrame(pskB, "Work-Laptop");
            AtomicBoolean alive = new AtomicBoolean(true);
            long[] lastRx = new long[]{0L};
            service.runStreamControlReaderLoop(
                    () -> {}, new ByteArrayInputStream(frameB), Protocol.SR_USB, gen, true, alive, lastRx);

            List<AudioBridgeService.PairedPcInfo> pcs = service.getPairedPcs();
            TestSupport.assertEquals("USB KEY_SYNC retains PC A and adds PC B", 2, pcs.size());
            TestSupport.assertEquals("PC A still present at index 0", fpA, pcs.get(0).pcId);
            TestSupport.assertEquals("PC B added at index 1", fpB, pcs.get(1).pcId);
            TestSupport.assertEquals("PC B label parsed from USB KEY_SYNC", "Work-Laptop", pcs.get(1).label);

            // Sync legacy 32-byte payload for PC C (no hostname) -> defaults label to fingerprint
            byte[] pskC = new byte[Protocol.WIFI_CRYPTO_KEY_LEN];
            Arrays.fill(pskC, (byte) 0x77);
            String fpC = WifiCrypto.keyFingerprint(pskC);
            byte[] frameC = buildKeySyncFrame(pskC, null);
            alive.set(true);
            service.runStreamControlReaderLoop(
                    () -> {}, new ByteArrayInputStream(frameC), Protocol.SR_USB, gen, true, alive, lastRx);

            pcs = service.getPairedPcs();
            TestSupport.assertEquals("3 PCs paired after legacy 32-byte KEY_SYNC", 3, pcs.size());
            TestSupport.assertEquals("PC C defaults label to 8-char fingerprint", fpC, pcs.get(2).label);

            // Pin PC B, then remove PC B -> pin clears to Auto, PC A and PC C remain
            TestSupport.assertTrue("pin PC B succeeds", service.setPinnedWifiPcId(fpB));
            TestSupport.assertEquals("pinned PC is PC B", fpB, service.getPinnedWifiPcId());
            TestSupport.assertTrue("removeWifiPc removes PC B", service.removeWifiPc(fpB));
            TestSupport.assertEquals("pin cleared to Auto after removing pinned PC", "", service.getPinnedWifiPcId());
            pcs = service.getPairedPcs();
            TestSupport.assertEquals("2 PCs remain after removing PC B", 2, pcs.size());
            TestSupport.assertEquals("PC A retained", fpA, pcs.get(0).pcId);
            TestSupport.assertEquals("PC C retained", fpC, pcs.get(1).pcId);
        } finally {
            service.stopBridge();
            service.onDestroy();
        }
    }

    private static void testMultiKeyAutoDiscoveryAndMismatchHintPolicy() throws Exception {
        byte[] pskA = WifiCrypto.derivePskFromPairingCode("111222");
        byte[] pskB = WifiCrypto.derivePskFromPairingCode("333444");
        byte[] pskUnknown = WifiCrypto.derivePskFromPairingCode("999888");
        String fpB = WifiCrypto.keyFingerprint(pskB);

        TestableMultiKeyDiscoveryService service = new TestableMultiKeyDiscoveryService();
        try {
            service.fakeClockMs.set(1000L);
            service.wifiDiscoverySocketTimeoutMs = 20;
            service.wifiIdlePollMs = 15L;
            TestSupport.assertTrue("pair PC A", service.setWifiPsk(pskA, "Home-PC"));
            TestSupport.assertTrue("pair PC B", service.setWifiPsk(pskB, "Office-PC"));
            TestSupport.assertEquals("Auto mode by default", "", service.getPinnedWifiPcId());

            AtomicBoolean mismatchHintFired = new AtomicBoolean(false);
            AtomicBoolean connected = new AtomicBoolean(false);
            service.setCallback(new AudioBridgeService.BridgeCallback() {
                @Override public void onConnectionChanged(boolean c) { connected.set(c); }
                @Override public void onAudioLevel(float level) {}
                @Override public void onMuteChanged(boolean muted) {}
                @Override public void onWifiKeyMismatchHint(boolean active) {
                    if (active) mismatchHintFired.set(true);
                }
            });

            service.startMode(Mode.WIFI_MIC);
            TestSupport.waitUntil(() -> service.discoverySocket != null
                    && service.discoverySocket.sentPayloads.size() >= 2,
                    2000, "Auto mode should broadcast watch hellos for both paired PCs");

            // Retrieve the service's current watchNonce
            byte[] watchNonce = (byte[]) TestSupport.getField(service, "wifiWatchNonce");
            byte[] pcNonceB = new byte[Protocol.WIFI_CRYPTO_HS_NONCE_LEN];
            Arrays.fill(pcNonceB, (byte) 0x5B);

            // Inject a paired PC B beacon -> Auto mode verifies across all keys and connects to PC B without mismatch hint
            String pcBHello = WifiCrypto.buildPcHello(pskB, Protocol.UDP_UPLINK_PORT, Protocol.UDP_DOWNLINK_PORT, pcNonceB, watchNonce);
            service.discoverySocket.enqueueReceive(pcBHello, InetAddress.getByName("192.168.1.20"), Protocol.UDP_DISCOVERY_PORT);

            TestSupport.waitUntil(connected::get, 2000, "Auto mode should connect to PC B");
            TestSupport.assertTrue("No false HMAC mismatch hint when PC B matches second key", !mismatchHintFired.get());
            TestSupport.assertEquals("Active PC fingerprint matches PC B", fpB, service.getWifiKeyIdHex());

            // Now disconnect and send repeated beacons from an unknown PC -> must raise mismatch hint
            service.stopBridge();
            connected.set(false);
            mismatchHintFired.set(false);
            service.discoverySocket = null;
            service.startMode(Mode.WIFI_MIC);
            TestSupport.waitUntil(() -> service.discoverySocket != null, 2000, "Discovery socket created");

            byte[] watchNonce2 = (byte[]) TestSupport.getField(service, "wifiWatchNonce");
            byte[] pcNonceUnknown = new byte[Protocol.WIFI_CRYPTO_HS_NONCE_LEN];
            Arrays.fill(pcNonceUnknown, (byte) 0x7E);
            String unknownHello = WifiCrypto.buildPcHello(
                    pskUnknown, Protocol.UDP_UPLINK_PORT, Protocol.UDP_DOWNLINK_PORT, pcNonceUnknown, watchNonce2);
            InetAddress rogueIp = InetAddress.getByName("192.168.1.99");
            service.discoverySocket.enqueueReceive(unknownHello, rogueIp, Protocol.UDP_DISCOVERY_PORT);
            service.discoverySocket.enqueueReceive(unknownHello, rogueIp, Protocol.UDP_DISCOVERY_PORT);

            TestSupport.waitUntil(mismatchHintFired::get, 2000,
                    "Repeated beacons failing all stored keys should trigger key mismatch hint");
            TestSupport.assertTrue("Must not connect to unknown PC", !connected.get());
        } finally {
            service.stopBridge();
            service.onDestroy();
        }
    }

    private static void testPinnedPcDiscoveryAndBroadcastIsolation() throws Exception {
        byte[] pskA = WifiCrypto.derivePskFromPairingCode("246810");
        byte[] pskB = WifiCrypto.derivePskFromPairingCode("135791");
        String fpA = WifiCrypto.keyFingerprint(pskA);
        String fpB = WifiCrypto.keyFingerprint(pskB);

        TestableMultiKeyDiscoveryService service = new TestableMultiKeyDiscoveryService();
        try {
            service.fakeClockMs.set(2000L);
            service.wifiDiscoverySocketTimeoutMs = 20;
            service.wifiIdlePollMs = 15L;
            TestSupport.assertTrue("pair PC A", service.setWifiPsk(pskA, "Desktop"));
            TestSupport.assertTrue("pair PC B", service.setWifiPsk(pskB, "Laptop"));
            TestSupport.assertTrue("pin PC A", service.setPinnedWifiPcId(fpA));

            AtomicBoolean connected = new AtomicBoolean(false);
            service.setCallback(new AudioBridgeService.BridgeCallback() {
                @Override public void onConnectionChanged(boolean c) { connected.set(c); }
                @Override public void onAudioLevel(float level) {}
                @Override public void onMuteChanged(boolean muted) {}
            });

            service.startMode(Mode.WIFI_MIC);
            TestSupport.waitUntil(() -> service.discoverySocket != null
                    && !service.discoverySocket.sentPayloads.isEmpty(),
                    2000, "Pinned mode should broadcast watch hello for PC A");

            // Verify all broadcast watch hellos authenticate ONLY with PC A, never PC B
            List<String> sent = new ArrayList<>(service.discoverySocket.sentPayloads);
            for (String hello : sent) {
                TestSupport.assertTrue("Pinned broadcast authenticates with PC A",
                        WifiCrypto.parseAndVerifyWatchHello(hello, pskA) != null);
                TestSupport.assertTrue("Pinned broadcast does NOT authenticate with PC B",
                        WifiCrypto.parseAndVerifyWatchHello(hello, pskB) == null);
            }

            // Inject PC B beacon while pinned to PC A -> must be rejected (no connection)
            byte[] watchNonce = (byte[]) TestSupport.getField(service, "wifiWatchNonce");
            byte[] pcNonceB = new byte[Protocol.WIFI_CRYPTO_HS_NONCE_LEN];
            Arrays.fill(pcNonceB, (byte) 0x6B);
            String pcBHello = WifiCrypto.buildPcHello(pskB, Protocol.UDP_UPLINK_PORT, Protocol.UDP_DOWNLINK_PORT, pcNonceB, watchNonce);
            service.discoverySocket.enqueueReceive(pcBHello, InetAddress.getByName("192.168.1.31"), Protocol.UDP_DISCOVERY_PORT);
            Thread.sleep(80);
            TestSupport.assertTrue("Pinned to PC A must reject PC B beacon", !connected.get());

            // Inject PC A beacon -> must connect to PC A
            byte[] pcNonceA = new byte[Protocol.WIFI_CRYPTO_HS_NONCE_LEN];
            Arrays.fill(pcNonceA, (byte) 0x6A);
            String pcAHello = WifiCrypto.buildPcHello(pskA, Protocol.UDP_UPLINK_PORT, Protocol.UDP_DOWNLINK_PORT, pcNonceA, watchNonce);
            service.discoverySocket.enqueueReceive(pcAHello, InetAddress.getByName("192.168.1.30"), Protocol.UDP_DISCOVERY_PORT);
            TestSupport.waitUntil(connected::get, 2000, "Pinned to PC A must accept PC A beacon");
            TestSupport.assertEquals("Connected key matches PC A", fpA, service.getWifiKeyIdHex());
            TestSupport.assertTrue("Connected key does not match PC B", !fpB.equals(service.getWifiKeyIdHex()));
        } finally {
            service.stopBridge();
            service.onDestroy();
        }
    }

    private static final class ScriptedDiscoverySocket extends DatagramSocket {
        final List<String> sentPayloads = Collections.synchronizedList(new ArrayList<String>());
        private final BlockingQueue<DatagramPacket> incoming = new LinkedBlockingQueue<>();

        ScriptedDiscoverySocket() throws IOException {
            super(0);
        }

        void enqueueReceive(String msg, InetAddress from, int port) {
            byte[] data = msg.getBytes(StandardCharsets.UTF_8);
            incoming.offer(new DatagramPacket(data, data.length, from, port));
        }

        @Override
        public void send(DatagramPacket p) throws IOException {
            sentPayloads.add(new String(p.getData(), p.getOffset(), p.getLength(), StandardCharsets.UTF_8));
        }

        @Override
        public void receive(DatagramPacket p) throws IOException {
            if (isClosed()) {
                throw new IOException("closed");
            }
            try {
                int timeout = Math.max(10, getSoTimeout());
                DatagramPacket next = incoming.poll(timeout, TimeUnit.MILLISECONDS);
                if (next == null) {
                    throw new java.net.SocketTimeoutException("timeout");
                }
                int len = Math.min(next.getLength(), p.getData().length);
                System.arraycopy(next.getData(), next.getOffset(), p.getData(), 0, len);
                p.setLength(len);
                p.setAddress(next.getAddress());
                p.setPort(next.getPort());
            } catch (InterruptedException e) {
                throw new IOException("interrupted");
            }
        }
    }

    private static final class TestableMultiKeyDiscoveryService extends AudioBridgeService {
        final PowerManager.WakeLock testWakeLock = new PowerManager().createTestWakeLock();
        final WifiManager.WifiLock testWifiLock = new WifiManager().createTestWifiLock();
        final AudioManager testAudioManager = new AudioManager();
        final AtomicLong fakeClockMs = new AtomicLong(0L);
        volatile ScriptedDiscoverySocket discoverySocket;

        TestableMultiKeyDiscoveryService() throws Exception {
            TestSupport.setField(this, "wakeLock", testWakeLock);
            TestSupport.setField(this, "wifiLock", testWifiLock);
            TestSupport.setField(this, "audioManager", testAudioManager);
        }

        @Override
        long clockElapsedMs() {
            return fakeClockMs.get();
        }

        @Override
        WifiNetworkSnapshot queryWifiNetworkSnapshot() {
            return new WifiNetworkSnapshot("192.168.1.50", Collections.<InetAddress>emptyList());
        }

        @Override
        DatagramSocket createUdpBoundSocket(int port, boolean broadcast, int timeoutMs, int gen) throws IOException {
            if (port == Protocol.UDP_DISCOVERY_PORT) {
                ScriptedDiscoverySocket sock = new ScriptedDiscoverySocket();
                sock.setSoTimeout(timeoutMs);
                discoverySocket = sock;
                return sock;
            }
            DatagramSocket sock = new DatagramSocket(0);
            sock.setSoTimeout(timeoutMs);
            return sock;
        }

        @Override
        AudioRecord createWifiAudioRecord(int sampleRate, int frameBytes, int gen) {
            return new AudioRecord(0, sampleRate, 0, 0, Math.max(frameBytes * 2, 1280)) {
                private volatile boolean stopped = false;

                @Override
                public void stop() {
                    stopped = true;
                    super.stop();
                }

                @Override
                public int read(short[] audioData, int offsetInShorts, int sizeInShorts) {
                    if (stopped) return 0;
                    try {
                        Thread.sleep(10);
                    } catch (InterruptedException e) {
                        return 0;
                    }
                    return stopped ? 0 : sizeInShorts;
                }
            };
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
        final PowerManager.WakeLock testWakeLock = new PowerManager().createTestWakeLock();
        final WifiManager.WifiLock testWifiLock = new WifiManager().createTestWifiLock();
        final AudioManager testAudioManager = new AudioManager();
        final AtomicLong fakeClockMs = new AtomicLong(0L);
        final AtomicInteger snapshotQueryCalls = new AtomicInteger(0);
        final AtomicReference<WifiNetworkSnapshot> nextSnapshot = new AtomicReference<>(WifiNetworkSnapshot.EMPTY);
        volatile RecordingDatagramSocket discoverySocket;

        TestableSnapshotWifiService() throws Exception {
            TestSupport.setField(this, "wakeLock", testWakeLock);
            TestSupport.setField(this, "wifiLock", testWifiLock);
            TestSupport.setField(this, "audioManager", testAudioManager);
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
