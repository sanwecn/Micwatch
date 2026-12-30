package com.nomi.watchmic;

import java.net.Inet4Address;
import java.net.InetAddress;
import java.util.concurrent.atomic.AtomicReference;

/**
 * JVM unit tests for watch Wi-Fi local IPv4 resolution and BridgeCallback defaults.
 */
public class WifiPairingTest {
    private static int passed = 0;

    private static void assertTrue(String name, boolean cond) {
        if (!cond) {
            throw new AssertionError("Assertion failed: " + name);
        }
        passed++;
    }

    public static void main(String[] args) throws Exception {
        testResolveLocalIpv4Address();
        testBridgeCallbackDefaultOnLocalIpChanged();
        System.out.println("WifiPairingTest: all " + passed + " assertions passed.");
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
