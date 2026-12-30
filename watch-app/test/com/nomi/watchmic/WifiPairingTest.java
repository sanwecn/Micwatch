package com.nomi.watchmic;

import java.net.Inet4Address;
import java.net.InetAddress;
import java.util.concurrent.atomic.AtomicReference;

/**
 * JVM unit tests for watch Wi-Fi dynamic uplink port parsing and local IPv4 resolution.
 */
public class WifiPairingTest {
    public static void main(String[] args) throws Exception {
        TestSupport.resetPassed();
        testParseAdvertisedUplinkPortValid();
        testParseAdvertisedUplinkPortInvalid();
        testResolveLocalIpv4Address();
        testBridgeCallbackDefaultOnLocalIpChanged();
        System.out.println("WifiPairingTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static void testParseAdvertisedUplinkPortValid() {
        TestSupport.assertEquals("default port", 19679,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:19679:19680", Protocol.UDP_UPLINK_PORT));
        TestSupport.assertEquals("dynamic ephemeral port", 54321,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:54321:19680", Protocol.UDP_UPLINK_PORT));
        TestSupport.assertEquals("min boundary port 1024", 1024,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:1024:19680", Protocol.UDP_UPLINK_PORT));
        TestSupport.assertEquals("max boundary port 65535", 65535,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:65535:19680", Protocol.UDP_UPLINK_PORT));
        TestSupport.assertEquals("single port token without downlink colon", 24500,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:24500", Protocol.UDP_UPLINK_PORT));
        TestSupport.assertEquals("whitespace around port token", 31000,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE: 31000 :19680\n", Protocol.UDP_UPLINK_PORT));
    }

    private static void testParseAdvertisedUplinkPortInvalid() {
        TestSupport.assertEquals("null message", Protocol.UDP_UPLINK_PORT,
                AudioBridgeService.parseAdvertisedUplinkPort(null, Protocol.UDP_UPLINK_PORT));
        TestSupport.assertEquals("wrong prefix", Protocol.UDP_UPLINK_PORT,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_WATCH_HELLO:95:16", Protocol.UDP_UPLINK_PORT));
        TestSupport.assertEquals("empty payload", Protocol.UDP_UPLINK_PORT,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:", Protocol.UDP_UPLINK_PORT));
        TestSupport.assertEquals("below min 1023", Protocol.UDP_UPLINK_PORT,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:1023:19680", Protocol.UDP_UPLINK_PORT));
        TestSupport.assertEquals("port zero", Protocol.UDP_UPLINK_PORT,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:0:19680", Protocol.UDP_UPLINK_PORT));
        TestSupport.assertEquals("negative port", Protocol.UDP_UPLINK_PORT,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:-1:19680", Protocol.UDP_UPLINK_PORT));
        TestSupport.assertEquals("above max 65536", Protocol.UDP_UPLINK_PORT,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:65536:19680", Protocol.UDP_UPLINK_PORT));
        TestSupport.assertEquals("non-numeric port", Protocol.UDP_UPLINK_PORT,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:abc:19680", Protocol.UDP_UPLINK_PORT));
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
}
