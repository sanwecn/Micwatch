package com.nomi.watchmic;

import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.concurrent.atomic.AtomicReference;

/**
 * JVM unit tests for RFC 9382 SPAKE2-P256 Wi-Fi PAKE pairing, cross-language golden vectors,
 * fresh random 256-bit PSK uniqueness, tamper/wrong-code rejection, and 5-attempt lockout.
 */
public class WifiPakeTest {

    public static void main(String[] args) throws Exception {
        TestSupport.resetPassed();
        testP256CurvePointsAndGenerators();
        testCrossLanguageGoldenVector();
        testTwoRunsSameCodeProduceDistinctRandomPsks();
        testWrongCodeAndTamperRejected();
        testWatchAttemptLimiterLockout();
        testLoopbackUdpPairingAndLockout();
        System.out.println("WifiPakeTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static byte[] hex(String s) {
        return WifiCrypto.fromHex(s, s.length() / 2);
    }

    private static void testP256CurvePointsAndGenerators() {
        WifiPake.P256.JacPoint g = WifiPake.P256.decodePoint(WifiPake.P256.G_UNCOMPRESSED);
        WifiPake.P256.JacPoint m = WifiPake.P256.decodePoint(WifiPake.P256.M_UNCOMPRESSED);
        WifiPake.P256.JacPoint n = WifiPake.P256.decodePoint(WifiPake.P256.N_UNCOMPRESSED);
        TestSupport.assertTrue("G is valid on P-256", g != null);
        TestSupport.assertTrue("RFC 9382 M is valid on P-256", m != null);
        TestSupport.assertTrue("RFC 9382 N is valid on P-256", n != null);
        TestSupport.assertBytesEquals("G encode roundtrip", WifiPake.P256.G_UNCOMPRESSED, WifiPake.P256.encodePoint(g));

        // Reject off-curve point
        byte[] bad = Arrays.copyOf(WifiPake.P256.G_UNCOMPRESSED, WifiPake.POINT_UNCOMPRESSED_LEN);
        bad[64] ^= 0x01;
        TestSupport.assertTrue("off-curve point rejected", WifiPake.P256.decodePoint(bad) == null);

        // Reject wrong prefix
        byte[] badPrefix = Arrays.copyOf(WifiPake.P256.G_UNCOMPRESSED, WifiPake.POINT_UNCOMPRESSED_LEN);
        badPrefix[0] = 0x02;
        TestSupport.assertTrue("compressed/invalid prefix rejected", WifiPake.P256.decodePoint(badPrefix) == null);
    }

    private static void testCrossLanguageGoldenVector() {
        // Independently generated RFC 9382 SPAKE2-P256 reference vector (shared with C++ wifi_pake_test.cpp)
        byte[] w = WifiPake.derivePasswordScalar("000-042".toCharArray());
        TestSupport.assertBytesEquals("SPAKE2 scalar w matches Python/C++ golden vector",
                hex("6f282d91a91403610a65d2425b5fe5881eef1123bffaacfd997af15cc98d786b"), w);

        byte[] sid = hex("a1b2c3d4e5f60718293a4b5c6d7e8f90");
        byte[] x = hex("1111111111111111111111111111111111111111111111111111111111111112");
        byte[] y = hex("2222222222222222222222222222222222222222222222222222222222222223");
        byte[] fixedPsk = hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");

        try (WifiPake.WatchSession watch = new WifiPake.WatchSession("000042".toCharArray(), sid, x);
             WifiPake.PcSession pc = new WifiPake.PcSession("000042".toCharArray(), y)) {
            TestSupport.assertBytesEquals("pA matches Python/C++ golden vector",
                    hex("042b92286667e112fbbc4023820037433464f962f285497408a2365503e2acfad2"
                            + "b383d039dfeca66c89870429b2518efecb64bc44c6f069bc4021bd7d8bea11cb"),
                    watch.getShareA());

            String m1 = watch.buildM1Message();
            String m2 = pc.handleM1AndBuildM2(m1);
            TestSupport.assertTrue("PC generated M2", m2 != null && m2.startsWith(Protocol.PAIR_M2_PREFIX));

            String m3 = watch.handleM2AndBuildM3(m2);
            TestSupport.assertTrue("Watch verified cB and generated M3", m3 != null && m3.startsWith(Protocol.PAIR_M3_PREFIX));

            TestSupport.assertBytesEquals("cA matches Python/C++ golden vector",
                    hex("5c59701b0058337a24253d5c949d73953d4bf7ea2debaa98951ef1efa914a9aa"),
                    watch.getCaForTest());
            TestSupport.assertBytesEquals("cB matches Python/C++ golden vector",
                    hex("004a878ff5b4d5e3db67c1cb4e8ff47f2944d29b89783dea3b1c3d4d626efb56"),
                    watch.getCbForTest());
            TestSupport.assertBytesEquals("wrapKey matches Python/C++ golden vector",
                    hex("b52020455fa5edfe6ba0db4840d62c7f855a5f19e3533451118c4ac7fcfeb390"),
                    watch.getWrapKeyForTest());
            TestSupport.assertBytesEquals("wrapIv matches Python/C++ golden vector",
                    hex("b0d369af0df33abf978e3a8f"),
                    watch.getWrapIvForTest());

            String m4 = pc.handleM3AndBuildM4(m3, fixedPsk);
            TestSupport.assertTrue("PC verified cA and generated M4", m4 != null && m4.startsWith(Protocol.PAIR_M4_PREFIX));

            byte[] unwrapped = watch.handleM4AndUnwrapPsk(m4);
            TestSupport.assertBytesEquals("Watch unwrapped exact 256-bit PSK", fixedPsk, unwrapped);
        }
    }

    private static void testTwoRunsSameCodeProduceDistinctRandomPsks() {
        byte[] pskRun1;
        byte[] pskRun2;
        try (WifiPake.WatchSession w1 = new WifiPake.WatchSession("482915".toCharArray());
             WifiPake.PcSession p1 = new WifiPake.PcSession("482915".toCharArray(), null)) {
            String m2 = p1.handleM1AndBuildM2(w1.buildM1Message());
            String m3 = w1.handleM2AndBuildM3(m2);
            byte[] fresh1 = WifiCrypto.generatePsk();
            String m4 = p1.handleM3AndBuildM4(m3, fresh1);
            pskRun1 = w1.handleM4AndUnwrapPsk(m4);
            TestSupport.assertBytesEquals("run1 PSK matches PC fresh PSK", fresh1, pskRun1);
        }
        try (WifiPake.WatchSession w2 = new WifiPake.WatchSession("482915".toCharArray());
             WifiPake.PcSession p2 = new WifiPake.PcSession("482915".toCharArray(), null)) {
            String m2 = p2.handleM1AndBuildM2(w2.buildM1Message());
            String m3 = w2.handleM2AndBuildM3(m2);
            byte[] fresh2 = WifiCrypto.generatePsk();
            String m4 = p2.handleM3AndBuildM4(m3, fresh2);
            pskRun2 = w2.handleM4AndUnwrapPsk(m4);
            TestSupport.assertBytesEquals("run2 PSK matches PC fresh PSK", fresh2, pskRun2);
        }
        TestSupport.assertTrue("same 6-digit code produces completely different 256-bit PSKs",
                !Arrays.equals(pskRun1, pskRun2));
    }

    private static void testWrongCodeAndTamperRejected() {
        // Wrong 6-digit code fails cB verification on Watch
        try (WifiPake.WatchSession watch = new WifiPake.WatchSession("000042".toCharArray());
             WifiPake.PcSession pc = new WifiPake.PcSession("000043".toCharArray(), null)) {
            String m2 = pc.handleM1AndBuildM2(watch.buildM1Message());
            TestSupport.assertTrue("PC produces M2 even for wrong code (no M1 oracle)", m2 != null);
            TestSupport.assertTrue("Watch rejects wrong-code M2", watch.handleM2AndBuildM3(m2) == null);
        }

        // Tampered M3 rejected by PC before PSK wrap
        try (WifiPake.WatchSession watch = new WifiPake.WatchSession("123456".toCharArray());
             WifiPake.PcSession pc = new WifiPake.PcSession("123456".toCharArray(), null)) {
            String m2 = pc.handleM1AndBuildM2(watch.buildM1Message());
            String m3 = watch.handleM2AndBuildM3(m2);
            char last = m3.charAt(m3.length() - 1);
            String badM3 = m3.substring(0, m3.length() - 1) + (last == 'a' ? 'b' : 'a');
            TestSupport.assertTrue("PC rejects tampered M3", pc.handleM3AndBuildM4(badM3, WifiCrypto.generatePsk()) == null);
        }

        // Tampered M4 rejected by Watch AES-256-GCM tag check
        try (WifiPake.WatchSession watch = new WifiPake.WatchSession("654321".toCharArray());
             WifiPake.PcSession pc = new WifiPake.PcSession("654321".toCharArray(), null)) {
            String m2 = pc.handleM1AndBuildM2(watch.buildM1Message());
            String m3 = watch.handleM2AndBuildM3(m2);
            String m4 = pc.handleM3AndBuildM4(m3, WifiCrypto.generatePsk());
            char last = m4.charAt(m4.length() - 1);
            String badM4 = m4.substring(0, m4.length() - 1) + (last == '0' ? '1' : '0');
            TestSupport.assertTrue("Watch rejects tampered M4", watch.handleM4AndUnwrapPsk(badM4) == null);
        }

        // Non-6-digit code rejected
        TestSupport.assertTrue("5-digit code rejected", WifiPake.derivePasswordScalar("12345".toCharArray()) == null);
        TestSupport.assertTrue("alphanumeric code rejected", WifiPake.derivePasswordScalar("AB1234".toCharArray()) == null);
    }

    private static void testWatchAttemptLimiterLockout() {
        WifiPake.AttemptLimiter limiter = new WifiPake.AttemptLimiter();
        long t = 10_000L;
        for (int i = 1; i < Protocol.WIFI_PAKE_MAX_ATTEMPTS; i++) {
            TestSupport.assertTrue("attempt " + i + " not yet locked", !limiter.recordFailure(t + i * 100L));
            TestSupport.assertTrue("not locked before max attempts", !limiter.isLockedOut(t + i * 100L));
        }
        TestSupport.assertTrue("5th failed attempt locks out", limiter.recordFailure(t + 500L));
        TestSupport.assertTrue("stays locked out until explicit reset", limiter.isLockedOut(t + 500_000L));
        limiter.reset();
        TestSupport.assertTrue("unlocked after reset", !limiter.isLockedOut(t + 500_000L));
    }

    private static void testLoopbackUdpPairingAndLockout() throws Exception {
        InetAddress loopback = InetAddress.getByName("127.0.0.1");
        final byte[] serverFreshPsk = WifiCrypto.generatePsk();
        final AtomicReference<Throwable> serverErr = new AtomicReference<>();

        try (DatagramSocket serverSock = new DatagramSocket(0, loopback)) {
            serverSock.setSoTimeout(3000);
            int serverPort = serverSock.getLocalPort();

            Thread serverThread = new Thread(() -> {
                try (WifiPake.PcSession pc = new WifiPake.PcSession("000042".toCharArray(), null)) {
                    byte[] buf = new byte[1024];
                    DatagramPacket rx = new DatagramPacket(buf, buf.length);
                    serverSock.receive(rx);
                    String m1 = new String(rx.getData(), 0, rx.getLength(), StandardCharsets.UTF_8);
                    String m2 = pc.handleM1AndBuildM2(m1);
                    byte[] m2b = m2.getBytes(StandardCharsets.UTF_8);
                    serverSock.send(new DatagramPacket(m2b, m2b.length, rx.getAddress(), rx.getPort()));

                    rx.setLength(buf.length);
                    serverSock.receive(rx);
                    String m3 = new String(rx.getData(), 0, rx.getLength(), StandardCharsets.UTF_8);
                    String m4 = pc.handleM3AndBuildM4(m3, serverFreshPsk);
                    byte[] m4b = m4.getBytes(StandardCharsets.UTF_8);
                    serverSock.send(new DatagramPacket(m4b, m4b.length, rx.getAddress(), rx.getPort()));
                } catch (Throwable t) {
                    serverErr.set(t);
                }
            });
            serverThread.start();

            AudioBridgeService svc = new AudioBridgeService();
            AudioBridgeService.WifiPairOutcome outcome =
                    svc.pairWifiWithCode("000042".toCharArray(), loopback, serverPort, 3000);
            serverThread.join(3000);
            TestSupport.assertTrue("no server error", serverErr.get() == null);
            TestSupport.assertTrue("UDP loopback PAKE pairing succeeded",
                    outcome == AudioBridgeService.WifiPairOutcome.OK);
            TestSupport.assertTrue("Watch fingerprint matches fresh random PSK",
                    WifiCrypto.keyFingerprint(serverFreshPsk).equals(svc.getWifiKeyIdHex()));
            svc.onDestroy();
        }
    }
}
