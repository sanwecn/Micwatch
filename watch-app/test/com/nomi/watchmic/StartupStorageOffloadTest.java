package com.nomi.watchmic;

import android.bluetooth.BluetoothAdapter;
import android.content.SharedPreferences;
import android.net.LocalServerSocket;

import java.io.IOException;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.util.Arrays;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

/**
 * Regression test suite verifying that AudioBridgeService.onCreate() and unpairWifi()/clearWifiPsk()
 * offload Keystore, SharedPreferences, and loopback socket I/O onto the dedicated daemon
 * storageExecutor without blocking the main thread, USB/BT startup, or onDestroy().
 */
public class StartupStorageOffloadTest {

    public static void main(String[] args) throws Exception {
        testOnCreateDoesNotRunKeystoreOrPrefsOnMainThread();
        testUnpairWifiDoesNotRunKeystoreOrSocketIoOnCallerThread();
        testUsbAndBluetoothStartWithoutWaitingOnStorageExecutor();
        testWifiAndWifiMicWaitForReadinessGateBeforeDiscovery();
        testConcurrentSetWifiPskAndUnpairDuringStartupPreventStaleOverwrite();
        testOnDestroyWithBlockedStorageExecutorIsNonBlocking();
        System.out.println("StartupStorageOffloadTest: ALL TESTS PASSED");
    }

    private static byte[] samplePsk(int seed) {
        byte[] psk = new byte[Protocol.WIFI_CRYPTO_KEY_LEN];
        for (int i = 0; i < psk.length; i++) {
            psk[i] = (byte) (seed + i);
        }
        return psk;
    }

    private static void testOnCreateDoesNotRunKeystoreOrPrefsOnMainThread() throws Exception {
        final Thread mainThread = Thread.currentThread();
        final byte[] savedPsk = samplePsk(0x11);
        final String expectedFp = WifiCrypto.keyFingerprint(savedPsk);
        final AtomicBoolean loadPskRanOnMain = new AtomicBoolean(false);
        final AtomicBoolean prefsRanOnMain = new AtomicBoolean(false);
        final AtomicReference<String> loadThreadName = new AtomicReference<>("");
        final AtomicInteger loadPskCalls = new AtomicInteger(0);
        final CountDownLatch callbackFired = new CountDownLatch(1);
        final AtomicBoolean callbackPaired = new AtomicBoolean(false);
        final AtomicReference<String> callbackKeyId = new AtomicReference<>("");

        WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO);
        AudioBridgeService svc = new AudioBridgeService() {
            @Override
            public synchronized SharedPreferences getSharedPreferences(String name, int mode) {
                if (WatchStrings.PREFS_NAME.equals(name) && Thread.currentThread() == mainThread) {
                    prefsRanOnMain.set(true);
                }
                return super.getSharedPreferences(name, mode);
            }

            @Override
            WifiKeyStore createWifiKeyStore() {
                return new WifiKeyStore(this) {
                    @Override
                    public synchronized byte[] loadPsk() {
                        loadPskCalls.incrementAndGet();
                        loadThreadName.set(Thread.currentThread().getName());
                        if (Thread.currentThread() == mainThread) {
                            loadPskRanOnMain.set(true);
                        }
                        try {
                            Thread.sleep(150);
                        } catch (InterruptedException ignored) {}
                        return Arrays.copyOf(savedPsk, savedPsk.length);
                    }
                };
            }
        };

        try {
            // Seed language preference before onCreate() (bypassing main-thread check via super would
            // trigger our flag, so seed on a helper thread).
            Thread seeder = new Thread(() -> svc.getSharedPreferences(WatchStrings.PREFS_NAME, 0)
                    .edit()
                    .putString(WatchStrings.PREF_LANGUAGE, WatchStrings.LangPref.EN.id)
                    .apply());
            seeder.start();
            seeder.join(2000);

            svc.setCallback(new AudioBridgeService.BridgeCallback() {
                @Override public void onConnectionChanged(boolean connected) {}
                @Override public void onAudioLevel(float level) {}
                @Override public void onMuteChanged(boolean muted) {}
                @Override
                public void onWifiPairingChanged(boolean paired, String keyIdHex) {
                    callbackPaired.set(paired);
                    callbackKeyId.set(keyIdHex);
                    callbackFired.countDown();
                }
            });

            long t0 = System.nanoTime();
            svc.onCreate();
            long onCreateMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - t0);

            TestSupport.assertTrue("onCreate() must not run WifiKeyStore.loadPsk on main thread",
                    !loadPskRanOnMain.get());
            TestSupport.assertTrue("onCreate() must not read WatchStrings.PREFS_NAME on main thread",
                    !prefsRanOnMain.get());
            TestSupport.assertTrue("onCreate() must return quickly under 150ms Keystore latency, was " + onCreateMs + " ms",
                    onCreateMs < 50);
            TestSupport.assertTrue("wifiPskReady must be false while background load is in flight",
                    !svc.isWifiPskReady());

            TestSupport.assertTrue("onWifiPairingChanged should fire once background load finishes",
                    callbackFired.await(3, TimeUnit.SECONDS));
            TestSupport.assertTrue("wifiPskReady must be true once load completes", svc.isWifiPskReady());
            TestSupport.assertTrue("service must report paired after startup load", svc.isWifiPaired());
            TestSupport.assertTrue("callback must report paired=true", callbackPaired.get());
            TestSupport.assertTrue("callback must report matching fingerprint",
                    expectedFp.equals(callbackKeyId.get()));
            TestSupport.assertTrue("loadPsk must run on NomiStorage thread, was " + loadThreadName.get(),
                    "NomiStorage".equals(loadThreadName.get()));
            TestSupport.assertTrue("loadPsk must have been called once", loadPskCalls.get() == 1);
            TestSupport.assertTrue("stored language preference must be applied in background",
                    WatchStrings.getLanguagePref() == WatchStrings.LangPref.EN);
            System.out.println("PASS testOnCreateDoesNotRunKeystoreOrPrefsOnMainThread (onCreate=" + onCreateMs + " ms)");
        } finally {
            svc.onDestroy();
            WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO);
        }
    }

    private static void testUnpairWifiDoesNotRunKeystoreOrSocketIoOnCallerThread() throws Exception {
        final Thread callerThread = Thread.currentThread();
        final AtomicBoolean clearPskRanOnCaller = new AtomicBoolean(false);
        final AtomicBoolean socketSendRanOnCaller = new AtomicBoolean(false);
        final AtomicInteger clearPskCalls = new AtomicInteger(0);
        final AtomicInteger socketSendCalls = new AtomicInteger(0);
        final AtomicReference<String> clearThreadName = new AtomicReference<>("");
        final AtomicReference<String> sendThreadName = new AtomicReference<>("");
        final CountDownLatch unpairedCallback = new CountDownLatch(1);

        AudioBridgeService svc = new AudioBridgeService() {
            @Override
            WifiKeyStore createWifiKeyStore() {
                return new WifiKeyStore(this) {
                    @Override
                    public synchronized void clearPsk() {
                        clearPskCalls.incrementAndGet();
                        clearThreadName.set(Thread.currentThread().getName());
                        if (Thread.currentThread() == callerThread) {
                            clearPskRanOnCaller.set(true);
                        }
                        try {
                            Thread.sleep(150);
                        } catch (InterruptedException ignored) {}
                        super.clearPsk();
                    }
                };
            }
        };

        DatagramSocket discSock = new DatagramSocket(0, InetAddress.getLoopbackAddress());
        DatagramSocket trackingUplink = new DatagramSocket(0, InetAddress.getLoopbackAddress()) {
            @Override
            public void send(DatagramPacket p) throws IOException {
                socketSendCalls.incrementAndGet();
                sendThreadName.set(Thread.currentThread().getName());
                if (Thread.currentThread() == callerThread) {
                    socketSendRanOnCaller.set(true);
                }
                super.send(p);
            }
        };

        try {
            byte[] psk = samplePsk(0x22);
            TestSupport.assertTrue("setWifiPsk succeeds", svc.setWifiPsk(psk));
            TestSupport.assertTrue("storage idle after save", svc.awaitStorageIdleForTest(3000L));

            // Install active peer and UDP sockets so unpairWifi() exercises wakeWifiDiscoverySocket()
            TestSupport.setField(svc, "udpDiscoverySocket", discSock);
            TestSupport.setField(svc, "udpUplinkSocket", trackingUplink);
            TestSupport.setField(svc, "wifiPeerSnapshot",
                    new AudioBridgeService.WifiPeerSnapshot(InetAddress.getLoopbackAddress(), 19679));

            svc.setCallback(new AudioBridgeService.BridgeCallback() {
                @Override public void onConnectionChanged(boolean connected) {}
                @Override public void onAudioLevel(float level) {}
                @Override public void onMuteChanged(boolean muted) {}
                @Override
                public void onWifiPairingChanged(boolean paired, String keyIdHex) {
                    if (!paired && "".equals(keyIdHex)) {
                        unpairedCallback.countDown();
                    }
                }
            });

            long t0 = System.nanoTime();
            svc.unpairWifi();
            long unpairMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - t0);

            TestSupport.assertTrue("unpairWifi() must return immediately under 150ms clearPsk latency, was " + unpairMs + " ms",
                    unpairMs < 50);
            TestSupport.assertTrue("isWifiPaired() must immediately reflect unpaired state", !svc.isWifiPaired());
            TestSupport.assertTrue("Active peer must be cleared before background deletion finishes",
                    TestSupport.getField(svc, "wifiPeerSnapshot") == null);
            TestSupport.assertTrue("unpairWifi() must not run WifiKeyStore.clearPsk on caller thread",
                    !clearPskRanOnCaller.get());
            TestSupport.assertTrue("unpairWifi() must not run DatagramSocket.send on caller thread",
                    !socketSendRanOnCaller.get());

            TestSupport.assertTrue("unpair callback must fire on background completion",
                    unpairedCallback.await(3, TimeUnit.SECONDS));
            TestSupport.assertTrue("storageExecutor must finish unpair task", svc.awaitStorageIdleForTest(3000L));
            TestSupport.assertTrue("clearPsk must run on NomiStorage thread, was " + clearThreadName.get(),
                    clearPskCalls.get() == 1 && "NomiStorage".equals(clearThreadName.get()));
            TestSupport.assertTrue("wakeWifiDiscoverySocket DatagramSocket.send must run on NomiStorage thread, was " + sendThreadName.get(),
                    socketSendCalls.get() == 1 && "NomiStorage".equals(sendThreadName.get()));
            TestSupport.assertTrue("wifiPeerSnapshot must be cleared", TestSupport.getField(svc, "wifiPeerSnapshot") == null);
            System.out.println("PASS testUnpairWifiDoesNotRunKeystoreOrSocketIoOnCallerThread (unpairWifi=" + unpairMs + " ms)");
        } finally {
            svc.onDestroy();
            discSock.close();
            trackingUplink.close();
        }
    }

    private static void testUsbAndBluetoothStartWithoutWaitingOnStorageExecutor() throws Exception {
        final CountDownLatch loadEntered = new CountDownLatch(1);
        final CountDownLatch releaseLoad = new CountDownLatch(1);
        final CountDownLatch usbEntered = new CountDownLatch(1);
        final CountDownLatch btEntered = new CountDownLatch(1);

        AudioBridgeService svc = new AudioBridgeService() {
            @Override
            WifiKeyStore createWifiKeyStore() {
                return new WifiKeyStore(this) {
                    @Override
                    public synchronized byte[] loadPsk() {
                        loadEntered.countDown();
                        try {
                            releaseLoad.await(5, TimeUnit.SECONDS);
                        } catch (InterruptedException ignored) {}
                        return null;
                    }
                };
            }

            @Override
            LocalServerSocket createUsbServerSocket(String name) throws IOException {
                usbEntered.countDown();
                throw new IOException("stop-after-entry");
            }

            @Override
            BluetoothAdapter getBluetoothAdapter() {
                btEntered.countDown();
                return null;
            }
        };

        try {
            svc.onCreate();
            TestSupport.assertTrue("startup load should enter storageExecutor",
                    loadEntered.await(2, TimeUnit.SECONDS));
            TestSupport.assertTrue("wifiPskReady must still be false while load is blocked",
                    !svc.isWifiPskReady());

            // USB mode must start immediately without waiting for storageExecutor
            svc.startMode(Mode.USB);
            TestSupport.assertTrue("Mode.USB must start without waiting on storageExecutor",
                    usbEntered.await(1, TimeUnit.SECONDS));

            // Bluetooth mode must start immediately without waiting for storageExecutor
            svc.startMode(Mode.BLUETOOTH);
            TestSupport.assertTrue("Mode.BLUETOOTH must start without waiting on storageExecutor",
                    btEntered.await(1, TimeUnit.SECONDS));

            TestSupport.assertTrue("wifiPskReady still false until load released", !svc.isWifiPskReady());
            System.out.println("PASS testUsbAndBluetoothStartWithoutWaitingOnStorageExecutor");
        } finally {
            releaseLoad.countDown();
            svc.onDestroy();
        }
    }

    private static void testWifiAndWifiMicWaitForReadinessGateBeforeDiscovery() throws Exception {
        verifyWifiModeWaitsForReadinessGate(Mode.WIFI);
        verifyWifiModeWaitsForReadinessGate(Mode.WIFI_MIC);
        System.out.println("PASS testWifiAndWifiMicWaitForReadinessGateBeforeDiscovery");
    }

    private static void verifyWifiModeWaitsForReadinessGate(Mode mode) throws Exception {
        final byte[] savedPsk = samplePsk(mode == Mode.WIFI ? 0x33 : 0x44);
        final CountDownLatch loadEntered = new CountDownLatch(1);
        final CountDownLatch releaseLoad = new CountDownLatch(1);
        final CountDownLatch wifiBindEntered = new CountDownLatch(1);
        final AtomicBoolean sawPairedAtBind = new AtomicBoolean(false);
        final AtomicBoolean sawReadyAtBind = new AtomicBoolean(false);

        AudioBridgeService svc = new AudioBridgeService() {
            @Override
            WifiKeyStore createWifiKeyStore() {
                return new WifiKeyStore(this) {
                    @Override
                    public synchronized byte[] loadPsk() {
                        loadEntered.countDown();
                        try {
                            releaseLoad.await(5, TimeUnit.SECONDS);
                        } catch (InterruptedException ignored) {}
                        return Arrays.copyOf(savedPsk, savedPsk.length);
                    }
                };
            }

            @Override
            DatagramSocket createUdpUplinkSocket() throws IOException {
                sawReadyAtBind.set(isWifiPskReady());
                sawPairedAtBind.set(isWifiPaired());
                wifiBindEntered.countDown();
                throw new IOException("stop-after-gate-check");
            }
        };

        try {
            svc.onCreate();
            TestSupport.assertTrue("startup load entered for " + mode, loadEntered.await(2, TimeUnit.SECONDS));

            svc.startMode(mode);
            TestSupport.assertTrue(mode + " must wait for wifiPskReady before binding/discovery",
                    !wifiBindEntered.await(150, TimeUnit.MILLISECONDS));

            releaseLoad.countDown();
            TestSupport.assertTrue(mode + " must proceed once wifiPskReady opens",
                    wifiBindEntered.await(2, TimeUnit.SECONDS));
            TestSupport.assertTrue(mode + " must observe wifiPskReady=true before discovery",
                    sawReadyAtBind.get());
            TestSupport.assertTrue(mode + " must observe loaded wifiPsk before discovery",
                    sawPairedAtBind.get());
        } finally {
            releaseLoad.countDown();
            svc.onDestroy();
        }
    }

    private static void testConcurrentSetWifiPskAndUnpairDuringStartupPreventStaleOverwrite() throws Exception {
        // Case 1: setWifiPsk during slow startup load prevents old savedPsk from overwriting newPsk
        final byte[] oldPsk = samplePsk(0x55);
        final byte[] newPsk = samplePsk(0x66);
        final String newFp = WifiCrypto.keyFingerprint(newPsk);
        final CountDownLatch load1Entered = new CountDownLatch(1);
        final CountDownLatch releaseLoad1 = new CountDownLatch(1);
        final AtomicReference<byte[]> savedInStore = new AtomicReference<>();

        AudioBridgeService svc1 = new AudioBridgeService() {
            @Override
            WifiKeyStore createWifiKeyStore() {
                return new WifiKeyStore(this) {
                    @Override
                    public synchronized byte[] loadPsk() {
                        load1Entered.countDown();
                        try {
                            releaseLoad1.await(5, TimeUnit.SECONDS);
                        } catch (InterruptedException ignored) {}
                        return Arrays.copyOf(oldPsk, oldPsk.length);
                    }

                    @Override
                    public synchronized boolean savePsk(byte[] psk) {
                        savedInStore.set(Arrays.copyOf(psk, psk.length));
                        return true;
                    }
                };
            }
        };

        try {
            svc1.onCreate();
            TestSupport.assertTrue("load1 entered", load1Entered.await(2, TimeUnit.SECONDS));
            TestSupport.assertTrue("setWifiPsk succeeds during startup load", svc1.setWifiPsk(newPsk));
            TestSupport.assertTrue("wifiPskReady immediately true after setWifiPsk", svc1.isWifiPskReady());
            TestSupport.assertTrue("fingerprint matches newPsk before load finishes",
                    newFp.equals(svc1.getWifiKeyIdHex()));

            releaseLoad1.countDown();
            TestSupport.assertTrue("storageExecutor drains cleanly", svc1.awaitStorageIdleForTest(3000L));
            TestSupport.assertTrue("stale startup load must NOT overwrite newer setWifiPsk",
                    newFp.equals(svc1.getWifiKeyIdHex()));
            TestSupport.assertBytesEquals("persisted key must match newPsk", newPsk, savedInStore.get());
        } finally {
            releaseLoad1.countDown();
            svc1.onDestroy();
        }

        // Case 2: unpairWifi during slow startup load prevents old savedPsk from repopulating wifiPsk
        final CountDownLatch load2Entered = new CountDownLatch(1);
        final CountDownLatch releaseLoad2 = new CountDownLatch(1);
        final AtomicInteger clearCalls = new AtomicInteger(0);

        AudioBridgeService svc2 = new AudioBridgeService() {
            @Override
            WifiKeyStore createWifiKeyStore() {
                return new WifiKeyStore(this) {
                    @Override
                    public synchronized byte[] loadPsk() {
                        load2Entered.countDown();
                        try {
                            releaseLoad2.await(5, TimeUnit.SECONDS);
                        } catch (InterruptedException ignored) {}
                        return Arrays.copyOf(oldPsk, oldPsk.length);
                    }

                    @Override
                    public synchronized void clearPsk() {
                        clearCalls.incrementAndGet();
                    }
                };
            }
        };

        try {
            svc2.onCreate();
            TestSupport.assertTrue("load2 entered", load2Entered.await(2, TimeUnit.SECONDS));
            svc2.unpairWifi();
            TestSupport.assertTrue("wifiPskReady immediately true after unpairWifi", svc2.isWifiPskReady());
            TestSupport.assertTrue("unpaired immediately after unpairWifi", !svc2.isWifiPaired());

            releaseLoad2.countDown();
            TestSupport.assertTrue("storageExecutor drains cleanly", svc2.awaitStorageIdleForTest(3000L));
            TestSupport.assertTrue("stale startup load must NOT overwrite concurrent unpairWifi",
                    !svc2.isWifiPaired() && svc2.getWifiKeyIdHex().isEmpty());
            TestSupport.assertTrue("clearPsk must run on storageExecutor", clearCalls.get() == 1);
        } finally {
            releaseLoad2.countDown();
            svc2.onDestroy();
        }

        System.out.println("PASS testConcurrentSetWifiPskAndUnpairDuringStartupPreventStaleOverwrite");
    }

    private static void testOnDestroyWithBlockedStorageExecutorIsNonBlocking() throws Exception {
        final CountDownLatch loadEntered = new CountDownLatch(1);
        final CountDownLatch releaseLoad = new CountDownLatch(1);

        AudioBridgeService svc = new AudioBridgeService() {
            @Override
            WifiKeyStore createWifiKeyStore() {
                return new WifiKeyStore(this) {
                    @Override
                    public synchronized byte[] loadPsk() {
                        loadEntered.countDown();
                        try {
                            releaseLoad.await(5, TimeUnit.SECONDS);
                        } catch (InterruptedException ignored) {}
                        return null;
                    }
                };
            }
        };

        try {
            svc.onCreate();
            TestSupport.assertTrue("load entered storageExecutor", loadEntered.await(2, TimeUnit.SECONDS));

            // Start Wi-Fi mode so workerThread blocks on wifiPskLoadLatch
            svc.startMode(Mode.WIFI);
            Thread.sleep(30);

            long t0 = System.nanoTime();
            svc.onDestroy();
            long destroyMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - t0);

            TestSupport.assertTrue("onDestroy() with blocked storageExecutor must return in < 50 ms, was " + destroyMs + " ms",
                    destroyMs < 50);
            ExecutorService storageExec = (ExecutorService) TestSupport.getField(svc, "storageExecutor");
            ExecutorService controlExec = (ExecutorService) TestSupport.getField(svc, "controlExecutor");
            TestSupport.assertTrue("storageExecutor must be shut down by onDestroy()", storageExec.isShutdown());
            TestSupport.assertTrue("controlExecutor must terminate cleanly even while storageExecutor is blocked",
                    controlExec.awaitTermination(2, TimeUnit.SECONDS));

            releaseLoad.countDown();
            TestSupport.assertTrue("storageExecutor terminates once unblocked",
                    storageExec.awaitTermination(2, TimeUnit.SECONDS));
            System.out.println("PASS testOnDestroyWithBlockedStorageExecutorIsNonBlocking (onDestroy=" + destroyMs + " ms)");
        } finally {
            releaseLoad.countDown();
        }
    }
}
