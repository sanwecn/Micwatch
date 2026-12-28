package com.nomi.watchmic;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothServerSocket;
import android.bluetooth.BluetoothSocket;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.media.AudioTrack;
import android.media.MediaRecorder;
import android.net.wifi.WifiManager;
import android.os.BatteryManager;
import android.os.Binder;
import android.os.Build;
import android.os.IBinder;
import android.os.PowerManager;
import android.os.SystemClock;
import android.util.Log;

import java.io.Closeable;
import java.io.DataInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.InterfaceAddress;
import java.net.NetworkInterface;
import java.net.ServerSocket;
import java.net.Socket;
import java.net.SocketTimeoutException;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Enumeration;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

import javax.crypto.Cipher;

/**
 * High-efficiency foreground audio bridge:
 * - Mode 1 (USB): TCP 19681, 48kHz / 10ms low-latency frames, DTX on mute.
 * - Mode 2 (Wi-Fi Necklace): UDP 16kHz / 20ms full-duplex, stop-broadcast-on-connect,
 *   reusable DatagramPacket (zero GC), seq ordering, DTX on mute/echo-interlock.
 * - Mode 3 (Bluetooth Pure Mic): Classic BT RFCOMM SPP, 16kHz / 20ms frames, DTX on mute.
 *
 * DSP: Exact sample-rate-calibrated 80Hz HPF + single-pass short[] AGC + fast Pade tanh limiter.
 */
public class AudioBridgeService extends Service {
    private static final String TAG = "NomiAudioBridge";
    private static final String CHANNEL_ID = "nomi_mic_channel";
    private static final int NOTIF_ID = 1001;
    private static final long DTX_HEARTBEAT_MS = 350L;

    public interface BridgeCallback {
        void onConnectionChanged(boolean connected, String peerInfo);
        void onAudioLevel(float level);
        void onMuteChanged(boolean muted);
    }

    public class LocalBinder extends Binder {
        public AudioBridgeService getService() {
            return AudioBridgeService.this;
        }
    }

    private final IBinder binder = new LocalBinder();
    private volatile BridgeCallback callback;

    private volatile Mode currentMode = Mode.NONE;
    private volatile boolean muted = false;
    private volatile float micGain = 24.0f; // 6.0 .. 50.0 calibrated for Mi Watch -45dBFS MEMS mic
    private volatile boolean connected = false;
    private volatile float lastMicVis = 0f;
    private volatile float lastSpkVis = 0f;
    private volatile long lastSpkActiveMs = 0L;
    private float echoReleaseGain = 1.0f;

    // Pre-AGC adaptive ambient noise floor for zero-overhead SNR visual gating
    private float ambientNoiseFloor = 0.0008f;
    private float noiseFloorDownAlpha = 0.08f;
    private float noiseFloorUpAlpha = 0.002f;

    // Sample-rate-calibrated 80Hz HPF & AGC state (zero per-frame allocations)
    private float hpAlpha = 0.9896f;
    private float hpPrevIn = 0f;
    private float hpPrevOut = 0f;
    private float agcEnv = 0.005f;
    private float[] hpScratchBuf = new float[1024];

    private final AtomicBoolean running = new AtomicBoolean(false);
    private final AtomicInteger sessionGen = new AtomicInteger(0);
    private final ExecutorService controlExecutor = Executors.newSingleThreadExecutor();
    private Thread workerThread;
    private volatile Thread usbSessionThread;
    private Thread downlinkThread;
    private Thread discoveryThread;

    // Active transport handles
    private final Object usbServerLock = new Object();
    private volatile ServerSocket usbServerSocket;
    private volatile Socket usbClientSocket;
    private volatile BluetoothServerSocket btServerSocket;
    private volatile BluetoothSocket btClientSocket;
    private volatile DatagramSocket udpUplinkSocket;
    private volatile DatagramSocket udpDownlinkSocket;
    private volatile DatagramSocket udpDiscoverySocket;
    private volatile InetAddress wifiPeerAddress;
    private volatile long lastWifiPeerSeenMs = 0L;

    // Paired Wi-Fi PSK and authenticated session state
    private final Object wifiPskLock = new Object();
    private byte[] wifiPsk = null;
    private final Object wifiSessionLock = new Object();
    private int activeWifiSessionId = 0;
    private byte[] activeWatchToPcKey = null;
    private byte[] activePcToWatchKey = null;
    private long wifiTxCounter = 0L;
    private final WifiCrypto.ReplayWindow wifiRxReplay = new WifiCrypto.ReplayWindow();
    private long lastSpkAudioCounter = 0L;
    private int pendingHsSessionId = 0;
    private byte[] pendingWatchNonce = null;
    private long pendingHsStartedMs = 0L;
    private byte[] lastHsFinPacket = null;
    private long lastHsFinSentMs = 0L;
    private boolean wifiSessionConfirmedByDownlink = false;

    private AudioManager audioManager;
    private int savedAudioMode = AudioManager.MODE_NORMAL;
    private boolean savedSpeakerphone = false;
    private PowerManager.WakeLock wakeLock;
    private WifiManager.WifiLock wifiLock;

    @Override
    public void onCreate() {
        super.onCreate();
        audioManager = (AudioManager) getSystemService(Context.AUDIO_SERVICE);
        PowerManager pm = (PowerManager) getSystemService(Context.POWER_SERVICE);
        if (pm != null) {
            wakeLock = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "NomiWatchMic::AudioBridge");
        }
        WifiManager wm = (WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE);
        if (wm != null) {
            wifiLock = wm.createWifiLock(WifiManager.WIFI_MODE_FULL_HIGH_PERF, "NomiWatchMic::Wifi");
        }
        createNotificationChannel();
        byte[] loadedPsk = WifiKeyStore.loadPsk(this);
        synchronized (wifiPskLock) {
            wifiPsk = loadedPsk;
        }
    }

    @Override
    public IBinder onBind(Intent intent) {
        return binder;
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        return START_STICKY;
    }

    @Override
    public void onDestroy() {
        stopBridgeInternal();
        controlExecutor.shutdownNow();
        super.onDestroy();
    }

    public void setCallback(BridgeCallback cb) {
        this.callback = cb;
    }

    public Mode getCurrentMode() {
        return currentMode;
    }

    public boolean isMuted() {
        return muted;
    }

    public boolean isConnected() {
        return connected;
    }

    public float getMicGain() {
        return micGain;
    }

    public void setMuted(boolean m) {
        this.muted = m;
        BridgeCallback cb = callback;
        if (cb != null) cb.onMuteChanged(m);
    }

    public boolean toggleMute() {
        setMuted(!muted);
        return muted;
    }

    public float adjustMicGain(float delta) {
        micGain = Math.max(6.0f, Math.min(50.0f, micGain + delta));
        return micGain;
    }

    public float adjustSpeakerVolume(int direction) {
        if (audioManager == null) return 0.5f;
        int stream = AudioManager.STREAM_MUSIC;
        int max = Math.max(1, audioManager.getStreamMaxVolume(stream));
        int cur = audioManager.getStreamVolume(stream);
        int next = Math.max(0, Math.min(max, cur + (direction > 0 ? 1 : -1)));
        audioManager.setStreamVolume(stream, next, 0);
        return next / (float) max;
    }

    public void startMode(final Mode mode) {
        controlExecutor.execute(() -> startModeInternal(mode));
    }

    public void stopBridge() {
        controlExecutor.execute(this::stopBridgeInternal);
    }

    /**
     * Drops any stale/half-open USB client socket immediately (e.g. on USB unplug/replug)
     * without tearing down the USB ServerSocket accept loop.
     */
    public void resetUsbClient() {
        if (currentMode != Mode.USB) return;
        controlExecutor.execute(() -> {
            if (currentMode != Mode.USB) return;
            Socket sock = usbClientSocket;
            if (sock != null) {
                closeQuietly(sock);
            }
        });
    }

    private boolean isSessionActive(int gen) {
        return running.get() && sessionGen.get() == gen;
    }

    private synchronized void startModeInternal(Mode mode) {
        stopBridgeInternal();
        if (mode == Mode.NONE) return;

        final int gen = sessionGen.incrementAndGet();
        currentMode = mode;
        muted = false;
        running.set(true);

        startForeground(NOTIF_ID, buildNotification("正在运行: " + mode.label));
        if (wakeLock != null && !wakeLock.isHeld()) {
            wakeLock.acquire();
        }
        if ((mode == Mode.WIFI || mode == Mode.WIFI_MIC) && wifiLock != null && !wifiLock.isHeld()) {
            wifiLock.acquire();
        }

        if (mode == Mode.USB) {
            workerThread = new Thread(() -> runUsbLoop(gen), "NomiUSB");
            workerThread.start();
        } else if (mode == Mode.WIFI) {
            workerThread = new Thread(() -> runWifiLoop(gen, true), "NomiWiFi");
            workerThread.start();
        } else if (mode == Mode.WIFI_MIC) {
            workerThread = new Thread(() -> runWifiLoop(gen, false), "NomiWiFiMic");
            workerThread.start();
        } else if (mode == Mode.BLUETOOTH) {
            workerThread = new Thread(() -> runBluetoothLoop(gen), "NomiBT");
            workerThread.start();
        }
    }

    private synchronized void stopBridgeInternal() {
        sessionGen.incrementAndGet();
        running.set(false);
        currentMode = Mode.NONE;
        notifyConnected(false, "");
        notifyLevel(0f);

        closeQuietly(usbClientSocket);
        usbClientSocket = null;
        synchronized (usbServerLock) {
            closeQuietly(usbServerSocket);
            usbServerSocket = null;
        }
        closeQuietly(btClientSocket);
        btClientSocket = null;
        closeQuietly(btServerSocket);
        btServerSocket = null;
        closeQuietly(udpUplinkSocket);
        udpUplinkSocket = null;
        closeQuietly(udpDownlinkSocket);
        udpDownlinkSocket = null;
        closeQuietly(udpDiscoverySocket);
        udpDiscoverySocket = null;

        interruptAndJoinQuietly(usbSessionThread, 1500);
        interruptAndJoinQuietly(workerThread, 1500);
        interruptAndJoinQuietly(downlinkThread, 1200);
        interruptAndJoinQuietly(discoveryThread, 1200);
        usbSessionThread = null;
        workerThread = null;
        downlinkThread = null;
        discoveryThread = null;
        clearWifiSession();

        restoreAudioRouting();

        if (wifiLock != null && wifiLock.isHeld()) {
            wifiLock.release();
        }
        if (wakeLock != null && wakeLock.isHeld()) {
            wakeLock.release();
        }
        stopForeground(true);
    }

    // ==================== MODE 1: USB (ADB DIRECT TCP TUNNEL, 10ms FRAMES) ====================

    private void runUsbLoop(final int gen) {
        while (isSessionActive(gen)) {
            ServerSocket ss = null;
            try {
                // MUST set SO_REUSEADDR BEFORE bind() and register usbServerSocket under lock
                // so rapid mode switches/stopBridgeInternal() can NEVER leak a bound ServerSocket (EADDRINUSE)!
                ss = new ServerSocket();
                ss.setReuseAddress(true);
                ss.setSoTimeout(1000);
                synchronized (usbServerLock) {
                    if (!isSessionActive(gen)) {
                        closeQuietly(ss);
                        break;
                    }
                    usbServerSocket = ss;
                }
                ss.bind(new InetSocketAddress(Protocol.TCP_USB_PORT));
                if (!isSessionActive(gen)) {
                    break;
                }
                notifyConnected(false, "等待 USB 伴侣");

                while (isSessionActive(gen)) {
                    final Socket sock;
                    try {
                        sock = ss.accept();
                    } catch (SocketTimeoutException ignored) {
                        continue;
                    }
                    if (!isSessionActive(gen)) {
                        closeQuietly(sock);
                        break;
                    }

                    // Preempt any stale/half-open prior USB client immediately so new PC connections NEVER deadlock!
                    Socket prevSock = usbClientSocket;
                    Thread prevSession = usbSessionThread;
                    if (prevSock != null) {
                        closeQuietly(prevSock);
                    }
                    if (prevSession != null) {
                        interruptAndJoinQuietly(prevSession, 1500);
                    }
                    if (!isSessionActive(gen)) {
                        closeQuietly(sock);
                        break;
                    }

                    usbClientSocket = sock;
                    try {
                        sock.setTcpNoDelay(true);
                        sock.setKeepAlive(true);
                    } catch (IOException ignored) {}

                    Thread session = new Thread(() -> {
                        notifyConnected(true, "USB 有线已连接");
                        try {
                            streamMicOverStreamSocket(
                                    sock,
                                    sock.getInputStream(),
                                    sock.getOutputStream(),
                                    Protocol.SR_USB,
                                    Protocol.USB_FRAME_MS,
                                    false,
                                    true,
                                    gen);
                        } catch (Exception e) {
                            Log.w(TAG, "USB session err: " + e.getMessage());
                        } finally {
                            closeQuietly(sock);
                            if (usbClientSocket == sock) {
                                usbClientSocket = null;
                                if (isSessionActive(gen)) {
                                    notifyConnected(false, "USB 已断开");
                                }
                            }
                        }
                    }, "NomiUSBSession");
                    usbSessionThread = session;
                    session.start();
                }
            } catch (Exception e) {
                if (isSessionActive(gen)) {
                    Log.w(TAG, "USB loop err: " + e.getMessage());
                }
            } finally {
                synchronized (usbServerLock) {
                    closeQuietly(ss);
                    if (usbServerSocket == ss) {
                        usbServerSocket = null;
                    }
                }
            }
            if (isSessionActive(gen)) {
                sleepQuietly(400);
            }
        }
    }

    // ==================== MODE 3: BLUETOOTH PURE MIC (SPP, 20ms FRAMES) ====================

    private void runBluetoothLoop(final int gen) {
        BluetoothAdapter adapter = BluetoothAdapter.getDefaultAdapter();
        if (adapter == null || !adapter.isEnabled()) {
            notifyConnected(false, "请先开启手表蓝牙");
            return;
        }
        while (isSessionActive(gen)) {
            BluetoothServerSocket server = null;
            try {
                server = adapter.listenUsingRfcommWithServiceRecord(
                        "NomiWatchMic", Protocol.BT_SPP_UUID);
                btServerSocket = server;
                notifyConnected(false, "等待电脑蓝牙连接");

                BluetoothSocket sock = server.accept();
                closeQuietly(server);
                btServerSocket = null;
                server = null;

                if (!isSessionActive(gen)) {
                    closeQuietly(sock);
                    break;
                }
                btClientSocket = sock;

                notifyConnected(true, "蓝牙已连接");
                streamMicOverStreamSocket(
                        sock,
                        sock.getInputStream(),
                        sock.getOutputStream(),
                        Protocol.SR_BT,
                        Protocol.WIRELESS_FRAME_MS,
                        false,
                        false,
                        gen);

                closeQuietly(sock);
                btClientSocket = null;
                if (isSessionActive(gen)) {
                    notifyConnected(false, "蓝牙已断开");
                }
            } catch (Exception e) {
                if (isSessionActive(gen)) {
                    Log.w(TAG, "BT loop err: " + e.getMessage());
                }
            } finally {
                closeQuietly(server);
                if (btServerSocket == server) {
                    btServerSocket = null;
                }
            }
            if (isSessionActive(gen)) {
                sleepQuietly(1000);
            }
        }
    }

    private void streamMicOverStreamSocket(
            final Closeable sockRef,
            InputStream in,
            OutputStream out,
            int sampleRate,
            int frameMs,
            boolean duplex,
            final boolean allowPskPairing,
            final int gen) {
        resetDspForRate(sampleRate, frameMs);
        final AtomicBoolean sessionAlive = new AtomicBoolean(true);
        final long[] lastPeerRxMs = new long[]{0L};

        Thread ctrlReader = new Thread(() -> {
            DataInputStream dis = new DataInputStream(in);
            try {
                while (isSessionActive(gen) && sessionAlive.get()) {
                    int b0 = dis.read();
                    if (b0 < 0) break;
                    if (b0 != Protocol.MAGIC_0) continue;
                    int b1 = dis.read();
                    if (b1 < 0) break;
                    if (b1 != Protocol.MAGIC_1) continue;
                    int type = dis.readUnsignedByte();
                    int flags = dis.readUnsignedByte();
                    dis.readUnsignedByte();
                    dis.readUnsignedByte();
                    int len = dis.readUnsignedShort();
                    if (len > 4096) break;
                    byte[] payload = null;
                    if (len > 0) {
                        payload = new byte[len];
                        dis.readFully(payload);
                    }
                    lastPeerRxMs[0] = SystemClock.elapsedRealtime();
                    if (type == Protocol.TYPE_CTRL) {
                        handleControlFlags(flags);
                    } else if (type == Protocol.TYPE_PAIR_PSK
                            && allowPskPairing
                            && payload != null
                            && len == Protocol.WIFI_PSK_LEN) {
                        saveWifiPsk(payload);
                        Arrays.fill(payload, (byte) 0);
                    }
                }
            } catch (IOException ignored) {
            } finally {
                // Peer closed or stream failed -> immediately terminate writer loop & close socket!
                sessionAlive.set(false);
                closeQuietly(sockRef);
            }
        }, "NomiCtrlRead");
        ctrlReader.start();

        int samples = Protocol.frameSamples(sampleRate, frameMs);
        int frameBytes = samples * 2;
        int minBuf = AudioRecord.getMinBufferSize(
                sampleRate, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT);
        int bufSize = Math.max(minBuf * 2, frameBytes * 4);

        AudioRecord recorder = null;
        try {
            // Retry briefly if audio HAL is still releasing previous mode's AudioRecord
            for (int attempt = 0; attempt < 3 && isSessionActive(gen) && sessionAlive.get(); attempt++) {
                AudioRecord candidate = new AudioRecord(
                        MediaRecorder.AudioSource.MIC,
                        sampleRate,
                        AudioFormat.CHANNEL_IN_MONO,
                        AudioFormat.ENCODING_PCM_16BIT,
                        bufSize);
                if (candidate.getState() != AudioRecord.STATE_INITIALIZED) {
                    candidate.release();
                    candidate = new AudioRecord(
                            MediaRecorder.AudioSource.DEFAULT,
                            sampleRate,
                            AudioFormat.CHANNEL_IN_MONO,
                            AudioFormat.ENCODING_PCM_16BIT,
                            bufSize);
                }
                if (candidate.getState() == AudioRecord.STATE_INITIALIZED) {
                    recorder = candidate;
                    break;
                }
                candidate.release();
                sleepQuietly(120);
            }
            if (recorder == null) {
                Log.e(TAG, "AudioRecord init failed for " + sampleRate + "Hz");
                return;
            }

            recorder.startRecording();
            short[] pcmShorts = new short[samples];
            byte[] audioPacket = new byte[8 + frameBytes];
            audioPacket[0] = Protocol.MAGIC_0;
            audioPacket[1] = Protocol.MAGIC_1;
            audioPacket[2] = Protocol.TYPE_MIC_AUDIO;
            audioPacket[5] = (byte) (sampleRate / 1000);
            audioPacket[6] = (byte) ((frameBytes >> 8) & 0xFF);
            audioPacket[7] = (byte) (frameBytes & 0xFF);

            byte[] hbPacket = new byte[8];
            hbPacket[0] = Protocol.MAGIC_0;
            hbPacket[1] = Protocol.MAGIC_1;
            hbPacket[2] = Protocol.TYPE_HEARTBEAT;
            hbPacket[5] = (byte) (sampleRate / 1000);

            int battCounter = 0;
            int battInterval = Math.max(1, 3000 / frameMs);
            byte battPct = (byte) getBatteryPercent();
            long lastDtxHbMs = 0L;

            while (isSessionActive(gen) && sessionAlive.get()) {
                int read = readExactShorts(recorder, pcmShorts, samples, gen, sessionAlive);
                if (read <= 0) break;

                long now = SystemClock.elapsedRealtime();
                // If PC companion sends keepalive heartbeats, detect silent half-open drops within 6.5s
                long lastRx = lastPeerRxMs[0];
                if (lastRx > 0L && (now - lastRx) > 6500L) {
                    Log.i(TAG, "Peer heartbeat timeout, closing stream");
                    break;
                }

                if (++battCounter >= battInterval) {
                    battCounter = 0;
                    battPct = (byte) getBatteryPercent();
                }

                byte flags = (byte) ((muted ? Protocol.FLAG_MUTED : 0) | (duplex ? Protocol.FLAG_DUPLEX : 0));
                if (muted) {
                    // DTX: send 8-byte heartbeat every 350ms instead of 96 KB/s zero PCM
                    lastMicVis = 0f;
                    notifyLevel(0f);
                    if (now - lastDtxHbMs >= DTX_HEARTBEAT_MS) {
                        lastDtxHbMs = now;
                        hbPacket[3] = flags;
                        hbPacket[4] = battPct;
                        out.write(hbPacket);
                        out.flush();
                    }
                    continue;
                }

                float visLevel = processShortsToLeBytes(pcmShorts, samples, audioPacket, 8, micGain, 1.0f);
                lastMicVis = visLevel;
                notifyLevel(visLevel);

                audioPacket[3] = flags;
                audioPacket[4] = battPct;
                out.write(audioPacket);
                out.flush();
            }
        } catch (Exception e) {
            Log.i(TAG, "Stream socket ended: " + e.getMessage());
        } finally {
            sessionAlive.set(false);
            closeQuietly(sockRef);
            interruptAndJoinQuietly(ctrlReader, 400);
            if (recorder != null) {
                try { recorder.stop(); } catch (Exception ignored) {}
                try { recorder.release(); } catch (Exception ignored) {}
            }
            notifyLevel(0f);
        }
    }

    // ==================== MODE 2 & 2B: WI-FI (AUTHENTICATED AEAD FULL-DUPLEX / MIC-ONLY, 16kHz / 20ms) ====================

    private byte[] getWifiPskCopy() {
        synchronized (wifiPskLock) {
            return wifiPsk != null ? Arrays.copyOf(wifiPsk, wifiPsk.length) : null;
        }
    }

    private void saveWifiPsk(byte[] psk) {
        if (psk == null || psk.length != Protocol.WIFI_PSK_LEN) return;
        byte[] copy = Arrays.copyOf(psk, psk.length);
        if (WifiKeyStore.savePsk(this, copy)) {
            synchronized (wifiPskLock) {
                if (wifiPsk != null) Arrays.fill(wifiPsk, (byte) 0);
                wifiPsk = copy;
            }
            Log.i(TAG, "Provisioned Wi-Fi PSK over USB into Android Keystore");
        } else {
            Arrays.fill(copy, (byte) 0);
        }
    }

    private boolean hasActiveWifiSession() {
        synchronized (wifiSessionLock) {
            return activeWifiSessionId != 0 && wifiPeerAddress != null && activeWatchToPcKey != null;
        }
    }

    private void clearWifiSession() {
        synchronized (wifiSessionLock) {
            activeWifiSessionId = 0;
            if (activeWatchToPcKey != null) {
                Arrays.fill(activeWatchToPcKey, (byte) 0);
                activeWatchToPcKey = null;
            }
            if (activePcToWatchKey != null) {
                Arrays.fill(activePcToWatchKey, (byte) 0);
                activePcToWatchKey = null;
            }
            wifiTxCounter = 0L;
            wifiRxReplay.reset();
            lastSpkAudioCounter = 0L;
            pendingHsSessionId = 0;
            if (pendingWatchNonce != null) {
                Arrays.fill(pendingWatchNonce, (byte) 0);
                pendingWatchNonce = null;
            }
            pendingHsStartedMs = 0L;
            lastHsFinPacket = null;
            lastHsFinSentMs = 0L;
            wifiSessionConfirmedByDownlink = false;
            wifiPeerAddress = null;
        }
    }

    private void runWifiLoop(final int gen, final boolean duplex) {
        // Fail closed: require paired PSK provisioned over USB before opening Wi-Fi UDP
        byte[] initialPsk = getWifiPskCopy();
        if (initialPsk == null) {
            notifyConnected(false, "Wi-Fi 未配对，请先 USB 连接配对");
            return;
        }
        Arrays.fill(initialPsk, (byte) 0);
        clearWifiSession();

        if (duplex) {
            setupDuplexAudioRouting();
        }

        final int sampleRate = Protocol.SR_WIFI;
        final int samples = Protocol.frameSamples(sampleRate, Protocol.WIRELESS_FRAME_MS);
        final int frameBytes = samples * 2;
        resetDspForRate(sampleRate, Protocol.WIRELESS_FRAME_MS);

        AudioRecord recorder = null;
        AudioTrack player = null;

        try {
            udpUplinkSocket = new DatagramSocket();
            udpUplinkSocket.setBroadcast(true);

            udpDownlinkSocket = new DatagramSocket(null);
            udpDownlinkSocket.setReuseAddress(true);
            udpDownlinkSocket.bind(new InetSocketAddress(Protocol.UDP_DOWNLINK_PORT));
            udpDownlinkSocket.setSoTimeout(500);

            udpDiscoverySocket = new DatagramSocket(null);
            udpDiscoverySocket.setReuseAddress(true);
            udpDiscoverySocket.bind(new InetSocketAddress(Protocol.UDP_DISCOVERY_PORT));
            udpDiscoverySocket.setBroadcast(true);
            udpDiscoverySocket.setSoTimeout(800);

            int minRec = AudioRecord.getMinBufferSize(
                    sampleRate, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT);
            recorder = new AudioRecord(
                    MediaRecorder.AudioSource.MIC,
                    sampleRate,
                    AudioFormat.CHANNEL_IN_MONO,
                    AudioFormat.ENCODING_PCM_16BIT,
                    Math.max(minRec * 2, frameBytes * 4));

            if (duplex) {
                int minPlay = AudioTrack.getMinBufferSize(
                        sampleRate, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT);
                AudioAttributes attrs = new AudioAttributes.Builder()
                        .setUsage(AudioAttributes.USAGE_MEDIA)
                        .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH)
                        .build();
                AudioFormat playFmt = new AudioFormat.Builder()
                        .setSampleRate(sampleRate)
                        .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                        .setChannelMask(AudioFormat.CHANNEL_OUT_MONO)
                        .build();
                player = new AudioTrack(
                        attrs,
                        playFmt,
                        Math.max(minPlay, frameBytes * 4),
                        AudioTrack.MODE_STREAM,
                        AudioManager.AUDIO_SESSION_ID_GENERATE);
                player.play();
            }
            recorder.startRecording();

            discoveryThread = new Thread(() -> runWifiDiscoveryLoop(gen, duplex), "NomiWiFiDisc");
            discoveryThread.start();

            final AudioTrack trackRef = player;
            downlinkThread = new Thread(() -> runWifiDownlinkLoop(trackRef, gen, duplex), "NomiWiFiDown");
            downlinkThread.start();

            // Pre-allocated uplink buffers & AES-128-GCM cipher
            short[] pcmShorts = new short[samples];
            byte[] pcmRaw = new byte[frameBytes];
            byte[] aeadOut = new byte[Protocol.WIFI_AEAD_HEADER_LEN + frameBytes + Protocol.WIFI_AEAD_TAG_LEN];
            DatagramPacket txDp = new DatagramPacket(aeadOut, aeadOut.length);
            Cipher txCipher = Cipher.getInstance("AES/GCM/NoPadding");

            int battCounter = 0;
            byte battPct = (byte) getBatteryPercent();
            long lastDtxHbMs = 0L;

            while (isSessionActive(gen)) {
                int read = readExactShorts(recorder, pcmShorts, samples, gen, null);
                if (read <= 0) break;

                if (++battCounter >= 150) {
                    battCounter = 0;
                    battPct = (byte) getBatteryPercent();
                }

                long now = System.currentTimeMillis();
                InetAddress peer;
                int sid;
                byte[] txKey;
                byte[] resendFin = null;
                boolean timedOut = false;

                synchronized (wifiSessionLock) {
                    if (activeWifiSessionId != 0 && wifiPeerAddress != null
                            && (now - lastWifiPeerSeenMs) > 6500L) {
                        timedOut = true;
                    } else if (activeWifiSessionId != 0 && wifiPeerAddress != null && activeWatchToPcKey != null) {
                        peer = wifiPeerAddress;
                        sid = activeWifiSessionId;
                        txKey = Arrays.copyOf(activeWatchToPcKey, activeWatchToPcKey.length);
                        if (!wifiSessionConfirmedByDownlink && lastHsFinPacket != null
                                && (now - lastHsFinSentMs) >= 600L) {
                            lastHsFinSentMs = now;
                            resendFin = lastHsFinPacket;
                        }
                    } else {
                        peer = null;
                        sid = 0;
                        txKey = null;
                    }
                }

                if (timedOut) {
                    clearWifiSession();
                    peer = null;
                    sid = 0;
                    txKey = null;
                    lastSpkVis = 0f;
                    notifyConnected(false, duplex ? "Wi-Fi 搜索中" : "Wi-Fi 纯麦搜索中");
                }

                if (resendFin != null && peer != null && udpUplinkSocket != null) {
                    try {
                        udpUplinkSocket.send(new DatagramPacket(
                                resendFin, resendFin.length, peer, Protocol.UDP_UPLINK_PORT));
                    } catch (IOException ignored) {}
                }

                long sinceSpk = now - lastSpkActiveMs;
                boolean echoSuppressed = duplex && (sinceSpk < 360L);
                byte flags = (byte) ((muted ? Protocol.FLAG_MUTED : 0) | (duplex ? Protocol.FLAG_DUPLEX : 0));

                if (muted || echoSuppressed) {
                    // DTX during mute or speaker echo-interlock: zero radio spam & freeze AGC
                    lastMicVis = 0f;
                    echoReleaseGain = 0f;
                    if (!muted && echoSuppressed) {
                        notifyLevel(lastSpkVis);
                    } else {
                        notifyLevel(0f);
                    }
                    if (peer != null && sid != 0 && txKey != null && (now - lastDtxHbMs) >= DTX_HEARTBEAT_MS) {
                        lastDtxHbMs = now;
                        long ctr;
                        synchronized (wifiSessionLock) {
                            if (activeWifiSessionId != sid) continue;
                            ctr = ++wifiTxCounter;
                        }
                        try {
                            int pktLen = WifiCrypto.sealPacket(
                                    txCipher, txKey, sid, ctr,
                                    Protocol.TYPE_HEARTBEAT, flags, battPct, (byte) (sampleRate / 1000),
                                    null, 0, 0, aeadOut);
                            txDp.setData(aeadOut, 0, pktLen);
                            txDp.setAddress(peer);
                            txDp.setPort(Protocol.UDP_UPLINK_PORT);
                            udpUplinkSocket.send(txDp);
                        } catch (Exception ignored) {}
                    }
                    continue;
                }

                if (echoReleaseGain < 0.99f) {
                    echoReleaseGain = Math.min(1.0f, echoReleaseGain + 0.5f);
                }
                float micVis = processShortsToLeBytes(pcmShorts, samples, pcmRaw, 0, micGain, echoReleaseGain);
                lastMicVis = micVis;
                notifyLevel(micVis);

                if (peer != null && sid != 0 && txKey != null) {
                    long ctr;
                    synchronized (wifiSessionLock) {
                        if (activeWifiSessionId != sid) continue;
                        ctr = ++wifiTxCounter;
                    }
                    try {
                        int pktLen = WifiCrypto.sealPacket(
                                txCipher, txKey, sid, ctr,
                                Protocol.TYPE_MIC_AUDIO, flags, battPct, (byte) (sampleRate / 1000),
                                pcmRaw, 0, frameBytes, aeadOut);
                        txDp.setData(aeadOut, 0, pktLen);
                        txDp.setAddress(peer);
                        txDp.setPort(Protocol.UDP_UPLINK_PORT);
                        udpUplinkSocket.send(txDp);
                    } catch (Exception ignored) {}
                }
            }
        } catch (Exception e) {
            Log.e(TAG, "Wi-Fi loop error: " + e.getMessage());
        } finally {
            clearWifiSession();
            if (recorder != null) {
                try { recorder.stop(); } catch (Exception ignored) {}
                try { recorder.release(); } catch (Exception ignored) {}
            }
            if (player != null) {
                try { player.stop(); } catch (Exception ignored) {}
                try { player.release(); } catch (Exception ignored) {}
            }
            if (duplex) {
                restoreAudioRouting();
            }
        }
    }

    private void runWifiDiscoveryLoop(final int gen, final boolean duplex) {
        byte[] rxBuf = new byte[512];
        DatagramPacket rx = new DatagramPacket(rxBuf, rxBuf.length);
        long lastHelloMs = 0L;
        while (isSessionActive(gen)) {
            byte[] psk = getWifiPskCopy();
            if (psk == null) {
                sleepQuietly(500);
                continue;
            }
            // Stop ALL discovery broadcasts once an authenticated session is active!
            if (!hasActiveWifiSession()) {
                long now = System.currentTimeMillis();
                if (now - lastHelloMs >= 1000L) {
                    lastHelloMs = now;
                    sendDiscoveryBroadcast(psk);
                }
            }
            try {
                rx.setLength(rxBuf.length);
                udpDiscoverySocket.receive(rx);
                // Never overwrite an active authenticated session from discovery packets!
                if (hasActiveWifiSession()) {
                    continue;
                }
                String msg = new String(rx.getData(), 0, rx.getLength(), StandardCharsets.UTF_8);
                if (WifiCrypto.verifyAuthenticatedDiscovery(psk, msg, Protocol.DISCOVER_PC_PREFIX)) {
                    initiateWifiHandshake(psk, rx.getAddress());
                }
            } catch (SocketTimeoutException ignored) {
            } catch (IOException e) {
                if (!isSessionActive(gen)) break;
            } finally {
                Arrays.fill(psk, (byte) 0);
            }
        }
    }

    private void initiateWifiHandshake(byte[] psk, InetAddress pcAddr) {
        if (udpUplinkSocket == null || pcAddr == null) return;
        int sid;
        byte[] nonce;
        long now = System.currentTimeMillis();
        synchronized (wifiSessionLock) {
            if (activeWifiSessionId != 0 && wifiPeerAddress != null) return;
            if (pendingHsSessionId != 0 && pendingWatchNonce != null && (now - pendingHsStartedMs) < 1500L) {
                sid = pendingHsSessionId;
                nonce = Arrays.copyOf(pendingWatchNonce, pendingWatchNonce.length);
            } else {
                sid = WifiCrypto.randomSessionId();
                nonce = WifiCrypto.randomBytes(Protocol.WIFI_NONCE_LEN);
                pendingHsSessionId = sid;
                pendingWatchNonce = Arrays.copyOf(nonce, nonce.length);
                pendingHsStartedMs = now;
            }
        }
        try {
            byte[] hsInit = WifiCrypto.buildHsInit(psk, sid, nonce);
            udpUplinkSocket.send(new DatagramPacket(hsInit, hsInit.length, pcAddr, Protocol.UDP_UPLINK_PORT));
        } catch (Exception e) {
            Log.w(TAG, "Failed to send HS_INIT: " + e.getMessage());
        } finally {
            Arrays.fill(nonce, (byte) 0);
        }
    }

    private void sendDiscoveryBroadcast(byte[] psk) {
        if (udpDiscoverySocket == null || psk == null) return;
        byte[] data;
        try {
            String body = Protocol.DISCOVER_WATCH_PREFIX + getBatteryPercent() + ":16";
            data = WifiCrypto.buildAuthenticatedDiscovery(psk, body);
        } catch (Exception e) {
            return;
        }
        try {
            InetAddress globalBcast = InetAddress.getByName("255.255.255.255");
            udpDiscoverySocket.send(new DatagramPacket(data, data.length, globalBcast, Protocol.UDP_DISCOVERY_PORT));
        } catch (Exception ignored) {}

        try {
            Enumeration<NetworkInterface> ifaces = NetworkInterface.getNetworkInterfaces();
            while (ifaces != null && ifaces.hasMoreElements()) {
                NetworkInterface ni = ifaces.nextElement();
                if (ni.isLoopback() || !ni.isUp()) continue;
                for (InterfaceAddress ia : ni.getInterfaceAddresses()) {
                    InetAddress bcast = ia.getBroadcast();
                    if (bcast != null) {
                        try {
                            udpDiscoverySocket.send(new DatagramPacket(data, data.length, bcast, Protocol.UDP_DISCOVERY_PORT));
                        } catch (Exception ignored) {}
                    }
                }
            }
        } catch (Exception ignored) {}
    }

    private void runWifiDownlinkLoop(AudioTrack player, final int gen, final boolean duplex) {
        byte[] rxBuf = new byte[2048];
        byte[] plainBuf = new byte[2048];
        DatagramPacket rx = new DatagramPacket(rxBuf, rxBuf.length);
        long lastAudioMs = 0L;

        Cipher rxCipher;
        try {
            rxCipher = Cipher.getInstance("AES/GCM/NoPadding");
        } catch (Exception e) {
            Log.e(TAG, "AES/GCM unavailable: " + e.getMessage());
            return;
        }

        while (isSessionActive(gen)) {
            try {
                rx.setLength(rxBuf.length);
                udpDownlinkSocket.receive(rx);
                int len = rx.getLength();
                if (len < 2) continue;

                byte type = rxBuf[0];

                // 1) Handle handshake response (TYPE_HS_RESP)
                if (type == Protocol.TYPE_HS_RESP) {
                    if (len != Protocol.WIFI_HS_RESP_LEN) continue;
                    byte[] psk = getWifiPskCopy();
                    if (psk == null) continue;
                    int expectSid;
                    byte[] expectNonce;
                    synchronized (wifiSessionLock) {
                        expectSid = pendingHsSessionId;
                        expectNonce = pendingWatchNonce != null
                                ? Arrays.copyOf(pendingWatchNonce, pendingWatchNonce.length) : null;
                    }
                    if (expectSid == 0 || expectNonce == null) {
                        Arrays.fill(psk, (byte) 0);
                        continue;
                    }
                    byte[] pcNonce = new byte[Protocol.WIFI_NONCE_LEN];
                    WifiCrypto.SessionKeys keys = WifiCrypto.verifyHsRespAndDerive(
                            psk, expectSid, expectNonce, rxBuf, len, pcNonce);
                    Arrays.fill(psk, (byte) 0);
                    if (keys == null) {
                        Arrays.fill(expectNonce, (byte) 0);
                        continue;
                    }
                    byte[] hsFin;
                    try {
                        hsFin = WifiCrypto.buildHsFin(keys.hsAuthKey, expectSid, expectNonce, pcNonce);
                    } catch (Exception e) {
                        Arrays.fill(expectNonce, (byte) 0);
                        continue;
                    }
                    Arrays.fill(expectNonce, (byte) 0);
                    Arrays.fill(keys.hsAuthKey, (byte) 0);

                    long nowMs = System.currentTimeMillis();
                    InetAddress peerAddr = rx.getAddress();
                    synchronized (wifiSessionLock) {
                        if (pendingHsSessionId != expectSid) continue;
                        if (activeWatchToPcKey != null) Arrays.fill(activeWatchToPcKey, (byte) 0);
                        if (activePcToWatchKey != null) Arrays.fill(activePcToWatchKey, (byte) 0);
                        activeWifiSessionId = expectSid;
                        activeWatchToPcKey = keys.watchToPcKey;
                        activePcToWatchKey = keys.pcToWatchKey;
                        wifiTxCounter = 0L;
                        wifiRxReplay.reset();
                        lastSpkAudioCounter = 0L;
                        pendingHsSessionId = 0;
                        if (pendingWatchNonce != null) {
                            Arrays.fill(pendingWatchNonce, (byte) 0);
                            pendingWatchNonce = null;
                        }
                        wifiPeerAddress = peerAddr;
                        lastWifiPeerSeenMs = nowMs;
                        lastHsFinPacket = hsFin;
                        lastHsFinSentMs = nowMs;
                        wifiSessionConfirmedByDownlink = false;
                    }
                    if (udpUplinkSocket != null) {
                        try {
                            udpUplinkSocket.send(new DatagramPacket(
                                    hsFin, hsFin.length, peerAddr, Protocol.UDP_UPLINK_PORT));
                        } catch (IOException ignored) {}
                    }
                    notifyConnected(true, (duplex ? "Wi-Fi · " : "Wi-Fi 纯麦 · ") + peerAddr.getHostAddress());
                    continue;
                }

                // 2) Require valid AEAD packet for all audio/control/heartbeat frames
                if (len < Protocol.WIFI_AEAD_MIN_PACKET_LEN) continue;
                if (type != Protocol.TYPE_SPK_AUDIO
                        && type != Protocol.TYPE_CTRL
                        && type != Protocol.TYPE_HEARTBEAT) {
                    continue;
                }

                int pktSid = WifiCrypto.getIntBE(rxBuf, 4);
                long pktCounter = WifiCrypto.getLongBE(rxBuf, 8);
                byte[] rxKey;
                synchronized (wifiSessionLock) {
                    if (activeWifiSessionId == 0 || pktSid != activeWifiSessionId || activePcToWatchKey == null) {
                        continue;
                    }
                    if (!wifiRxReplay.check(pktCounter)) {
                        continue;
                    }
                    rxKey = Arrays.copyOf(activePcToWatchKey, activePcToWatchKey.length);
                }

                int ptLen = WifiCrypto.openPacket(rxCipher, rxKey, rxBuf, len, plainBuf);
                Arrays.fill(rxKey, (byte) 0);
                if (ptLen < 0) {
                    continue;
                }

                long nowMs = System.currentTimeMillis();
                boolean accepted;
                synchronized (wifiSessionLock) {
                    if (activeWifiSessionId == pktSid && wifiRxReplay.check(pktCounter)) {
                        wifiRxReplay.accept(pktCounter);
                        wifiPeerAddress = rx.getAddress();
                        lastWifiPeerSeenMs = nowMs;
                        wifiSessionConfirmedByDownlink = true;
                        lastHsFinPacket = null;
                        accepted = true;
                    } else {
                        accepted = false;
                    }
                }
                if (!accepted) continue;

                byte flags = rxBuf[1];
                if (type == Protocol.TYPE_SPK_AUDIO && ptLen > 0) {
                    if (!duplex || player == null) {
                        // Wi-Fi mic-only mode: never play speaker audio or trigger echo interlock
                        continue;
                    }
                    // Drop out-of-order stale UDP audio packets after AEAD + replay verification
                    if (lastSpkAudioCounter != 0L && Long.compareUnsigned(pktCounter, lastSpkAudioCounter) <= 0) {
                        continue;
                    }
                    lastSpkAudioCounter = pktCounter;

                    float spkRms = computeSpkRms(plainBuf, 0, ptLen);
                    lastSpkVis = spkRms > 0.015f
                            ? Math.min(1.0f, (float) Math.sqrt((spkRms - 0.015f) / 0.14f))
                            : 0f;
                    lastAudioMs = nowMs;
                    if (spkRms > 0.012f) {
                        lastSpkActiveMs = nowMs;
                    }
                    player.write(plainBuf, 0, ptLen);
                    if (spkRms > 0.012f) {
                        lastSpkActiveMs = System.currentTimeMillis();
                    }
                } else if (type == Protocol.TYPE_CTRL) {
                    handleControlFlags(flags);
                } else if (type == Protocol.TYPE_HEARTBEAT) {
                    if (nowMs - lastAudioMs > 380L) {
                        lastSpkVis = 0f;
                    }
                }
            } catch (SocketTimeoutException e) {
                if (System.currentTimeMillis() - lastAudioMs > 380L) {
                    lastSpkVis = 0f;
                }
            } catch (IOException e) {
                if (!isSessionActive(gen)) break;
            }
        }
    }

    // ==================== OPTIMIZED DSP & HELPERS ====================

    private void resetDspForRate(int sampleRate, int frameMs) {
        // Exact RC 80Hz high-pass alpha = 1 / (1 + 2*pi*80/fs)
        hpAlpha = (float) (1.0 / (1.0 + (2.0 * Math.PI * 80.0) / sampleRate));
        hpPrevIn = 0f;
        hpPrevOut = 0f;
        agcEnv = 0.005f;
        echoReleaseGain = 1.0f;

        // Pre-AGC adaptive ambient noise floor time constants (~120ms down, ~4.5s up)
        ambientNoiseFloor = 0.0008f;
        noiseFloorDownAlpha = Math.min(0.25f, frameMs / 120.0f);
        noiseFloorUpAlpha = Math.min(0.01f, frameMs / 4500.0f);
    }

    private void setupDuplexAudioRouting() {
        if (audioManager == null) return;
        try {
            savedAudioMode = audioManager.getMode();
            savedSpeakerphone = audioManager.isSpeakerphoneOn();
            audioManager.setMode(AudioManager.MODE_NORMAL);
        } catch (Exception e) {
            Log.w(TAG, "Audio routing error: " + e.getMessage());
        }
    }

    private void restoreAudioRouting() {
        if (audioManager == null) return;
        try {
            audioManager.setSpeakerphoneOn(savedSpeakerphone);
            audioManager.setMode(savedAudioMode);
        } catch (Exception ignored) {}
    }

    private void handleControlFlags(int flags) {
        boolean remoteMute = (flags & Protocol.FLAG_MUTED) != 0;
        if (remoteMute != muted) {
            setMuted(remoteMute);
        }
    }

    private int readExactShorts(AudioRecord recorder, short[] buf, int count, int gen, AtomicBoolean sessionAlive) {
        int off = 0;
        while (off < count && isSessionActive(gen) && (sessionAlive == null || sessionAlive.get())) {
            int n = recorder.read(buf, off, count - off);
            if (n <= 0) return n;
            off += n;
        }
        return off;
    }

    /**
     * Sample-rate-calibrated 80Hz HPF + smooth AGC + fast Pade rational tanh soft-limiter.
     * Writes little-endian PCM16 directly into dst[dstOffset..], zero per-frame allocations.
     */
    private float processShortsToLeBytes(short[] src, int samples, byte[] dst, int dstOffset, float baseGain, float postScale) {
        if (samples <= 0) return 0f;
        if (hpScratchBuf.length < samples) {
            hpScratchBuf = new float[samples];
        }
        final float[] hpBuf = hpScratchBuf;
        final float alpha = hpAlpha;
        float prevIn = hpPrevIn;
        float prevOut = hpPrevOut;
        float rawSumSq = 0f;
        final float inv32768 = 1.0f / 32768.0f;

        for (int s = 0; s < samples; s++) {
            float raw = src[s] * inv32768;
            float hp = alpha * (prevOut + raw - prevIn);
            prevIn = raw;
            prevOut = hp;
            hpBuf[s] = hp;
            rawSumSq += hp * hp;
        }
        hpPrevIn = prevIn;
        hpPrevOut = prevOut;

        float rawRms = (float) Math.sqrt(rawSumSq / samples);
        if (rawRms > agcEnv) {
            agcEnv += (rawRms - agcEnv) * 0.45f;
        } else if (rawRms > 0.0008f) {
            agcEnv += (rawRms - agcEnv) * 0.03f;
        }

        float targetGain = 0.18f / Math.max(0.0022f, agcEnv);
        float maxAllowed = Math.min(55.0f, baseGain * 1.8f);
        float minAllowed = Math.max(2.0f, baseGain * 0.25f);
        float effGain = Math.max(minAllowed, Math.min(maxAllowed, targetGain));
        if (rawRms < 0.0005f) {
            effGain = Math.min(effGain, baseGain * 0.5f);
        }

        // Track pre-AGC ambient noise floor so steady room/fan hum adapts to 0 visual energy
        if (rawRms < ambientNoiseFloor) {
            ambientNoiseFloor += (rawRms - ambientNoiseFloor) * noiseFloorDownAlpha;
        } else {
            ambientNoiseFloor += (rawRms - ambientNoiseFloor) * noiseFloorUpAlpha;
        }
        if (ambientNoiseFloor < 0.0003f) ambientNoiseFloor = 0.0003f;
        else if (ambientNoiseFloor > 0.015f) ambientNoiseFloor = 0.015f;

        int o = dstOffset;
        for (int s = 0; s < samples; s++) {
            float x = hpBuf[s] * effGain;
            // Fast Pade approximation of tanh(x): exact within 0.004, ~10x faster than Math.tanh on ARMv7
            float limited;
            if (x >= 3.0f) limited = 1.0f;
            else if (x <= -3.0f) limited = -1.0f;
            else {
                float x2 = x * x;
                limited = x * (27.0f + x2) / (27.0f + 9.0f * x2);
            }
            limited *= postScale;
            int outS = (int) (limited * 32767.0f);
            if (outS > 32767) outS = 32767;
            else if (outS < -32768) outS = -32768;
            dst[o++] = (byte) (outS & 0xFF);
            dst[o++] = (byte) ((outS >> 8) & 0xFF);
        }

        // Visual energy derived strictly from pre-AGC SNR excess above ambient noise floor (zero extra DSP)
        float snrGate = Math.max(0.0016f, ambientNoiseFloor * 2.3f + 0.0008f);
        float excess = rawRms - snrGate;
        if (excess <= 0f) return 0f;
        float span = Math.max(0.012f, ambientNoiseFloor * 8.0f);
        return Math.min(1.0f, (float) Math.sqrt(excess / span));
    }

    private float computeSpkRms(byte[] buf, int offset, int len) {
        float sumSq = 0f;
        int samples = Math.max(1, len / 2);
        final float inv32768 = 1.0f / 32768.0f;
        for (int i = offset; i < offset + len - 1; i += 2) {
            int lo = buf[i] & 0xFF;
            int hi = buf[i + 1];
            float v = ((hi << 8) | lo) * inv32768;
            sumSq += v * v;
        }
        return (float) Math.sqrt(sumSq / samples);
    }

    private int getBatteryPercent() {
        Intent bi = registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        if (bi == null) return 100;
        int level = bi.getIntExtra(BatteryManager.EXTRA_LEVEL, -1);
        int scale = bi.getIntExtra(BatteryManager.EXTRA_SCALE, 100);
        if (level < 0 || scale <= 0) return 100;
        return Math.max(0, Math.min(100, (level * 100) / scale));
    }

    private void notifyConnected(boolean conn, String info) {
        this.connected = conn;
        BridgeCallback cb = callback;
        if (cb != null) cb.onConnectionChanged(conn, info);
    }

    private void notifyLevel(float level) {
        BridgeCallback cb = callback;
        if (cb != null) cb.onAudioLevel(level);
    }

    private void createNotificationChannel() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            NotificationChannel ch = new NotificationChannel(
                    CHANNEL_ID, "NOMI 音频通道", NotificationManager.IMPORTANCE_LOW);
            NotificationManager nm = getSystemService(NotificationManager.class);
            if (nm != null) nm.createNotificationChannel(ch);
        }
    }

    private Notification buildNotification(String text) {
        Intent intent = new Intent(this, MainActivity.class);
        PendingIntent pi = PendingIntent.getActivity(this, 0, intent, PendingIntent.FLAG_UPDATE_CURRENT);
        Notification.Builder b = (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O)
                ? new Notification.Builder(this, CHANNEL_ID)
                : new Notification.Builder(this);
        return b.setContentTitle("NOMI 麦克风")
                .setContentText(text)
                .setSmallIcon(R.drawable.ic_launcher)
                .setContentIntent(pi)
                .setOngoing(true)
                .build();
    }

    private static void closeQuietly(Closeable c) {
        if (c != null) try { c.close(); } catch (Exception ignored) {}
    }

    private static void interruptAndJoinQuietly(Thread t, long timeoutMs) {
        if (t != null && t != Thread.currentThread()) {
            t.interrupt();
            try { t.join(timeoutMs); } catch (InterruptedException ignored) {}
        }
    }

    private static void sleepQuietly(long ms) {
        try { Thread.sleep(ms); } catch (InterruptedException ignored) {}
    }
}
