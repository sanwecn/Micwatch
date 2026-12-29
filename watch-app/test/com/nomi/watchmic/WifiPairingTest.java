package com.nomi.watchmic;

import java.net.Inet4Address;
import java.net.InetAddress;
import java.util.concurrent.atomic.AtomicReference;

/**
 * JVM unit tests for watch Wi-Fi dynamic uplink port parsing and local IPv4 resolution.
 */
public class WifiPairingTest {
    private static int passed = 0;

    private static void assertEquals(String name, int expected, int actual) {
        if (expected != actual) {
            throw new AssertionError(name + ": expected " + expected + ", got " + actual);
        }
        passed++;
    }

    private static void assertTrue(String name, boolean cond) {
        if (!cond) {
            throw new AssertionError("Assertion failed: " + name);
        }
        passed++;
    }

    public static void main(String[] args) throws Exception {
        testParseAdvertisedUplinkPortValid();
        testParseAdvertisedUplinkPortInvalid();
        testResolveLocalIpv4Address();
        testBridgeCallbackDefaultOnLocalIpChanged();
        System.out.println("WifiPairingTest: all " + passed + " assertions passed.");
    }

    private static void testParseAdvertisedUplinkPortValid() {
        assertEquals("default port", 19679,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:19679:19680", Protocol.UDP_UPLINK_PORT));
        assertEquals("dynamic ephemeral port", 54321,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:54321:19680", Protocol.UDP_UPLINK_PORT));
        assertEquals("min boundary port 1024", 1024,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:1024:19680", Protocol.UDP_UPLINK_PORT));
        assertEquals("max boundary port 65535", 65535,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:65535:19680", Protocol.UDP_UPLINK_PORT));
        assertEquals("single port token without downlink colon", 24500,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:24500", Protocol.UDP_UPLINK_PORT));
        assertEquals("whitespace around port token", 31000,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE: 31000 :19680\n", Protocol.UDP_UPLINK_PORT));
    }

    private static void testParseAdvertisedUplinkPortInvalid() {
        assertEquals("null message", Protocol.UDP_UPLINK_PORT,
                AudioBridgeService.parseAdvertisedUplinkPort(null, Protocol.UDP_UPLINK_PORT));
        assertEquals("wrong prefix", Protocol.UDP_UPLINK_PORT,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_WATCH_HELLO:95:16", Protocol.UDP_UPLINK_PORT));
        assertEquals("empty payload", Protocol.UDP_UPLINK_PORT,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:", Protocol.UDP_UPLINK_PORT));
        assertEquals("below min 1023", Protocol.UDP_UPLINK_PORT,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:1023:19680", Protocol.UDP_UPLINK_PORT));
        assertEquals("port zero", Protocol.UDP_UPLINK_PORT,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:0:19680", Protocol.UDP_UPLINK_PORT));
        assertEquals("negative port", Protocol.UDP_UPLINK_PORT,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:-1:19680", Protocol.UDP_UPLINK_PORT));
        assertEquals("above max 65536", Protocol.UDP_UPLINK_PORT,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:65536:19680", Protocol.UDP_UPLINK_PORT));
        assertEquals("non-numeric port", Protocol.UDP_UPLINK_PORT,
                AudioBridgeService.parseAdvertisedUplinkPort("NOMI_PC_HERE:abc:19680", Protocol.UDP_UPLINK_PORT));
    }

    private static void testResolveLocalIpv4Address() throws Exception {
        String ip = AudioBridgeService.resolveLocalIpv4Address();
        assertTrue("resolveLocalIpv4Address never returns null", ip != null);
        if (!ip.isEmpty()) {
            InetAddress parsed = InetAddress.getByName(ip);
            assertTrue("resolved address is IPv4", parsed instanceof Inet4Address);
            assertTrue("resolved address is non-loopback", !parsed.isLoopbackAddress());
            assertTrue("resolved address does not start with 127.", !ip.startsWith("127."));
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
        assertTrue("callback received IP", "10.0.0.42".equals(received.get()));
    }
}
