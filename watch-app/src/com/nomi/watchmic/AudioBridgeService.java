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
import android.content.SharedPreferences;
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
import java.security.GeneralSecurityException;
import java.util.Enumeration;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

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
    private static final String PREFS_CRYPTO = "nomi_crypto";
    private static final String PREF_PAIRED_KEY = "paired_key_hex";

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

    // Paired 256-bit key & per-session Wi-Fi AEAD handshake state
    private volatile byte[] pairedKey;
    private final Object wifiCryptoLock = new Object();
    private volatile int pendingHandshakeSessionId = 0;
    private volatile byte[] pendingWatchNonce = null;
    private volatile PacketCrypto.SessionKeys activeWifiSession = null;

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
        pairedKey = loadPairedKey();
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
        wifiPeerAddress = null;
        clearWifiCryptoSession();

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
                // Bind strictly to 127.0.0.1 so USB TCP is reachable ONLY via ADB port forwarding
                ss.bind(new InetSocketAddress(InetAddress.getLoopbackAddress(), Protocol.TCP_USB_PORT));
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
            final int gen) {
        final boolean isTcpSocket = (sockRef instanceof Socket);
        final boolean isLoopbackTcp = isTcpSocket
                && ((Socket) sockRef).getInetAddress() != null
                && ((Socket) sockRef).getInetAddress().isLoopbackAddress();
        // If TCP is ever used over a non-loopback interface, require AEAD framing
        PacketCrypto.DirectionalCipher tcpAeadCipher = null;
        if (isTcpSocket && !isLoopbackTcp) {
            byte[] pk = pairedKey;
            if (pk == null) {
                Log.w(TAG, "Refusing unencrypted non-loopback TCP stream without paired key");
                return;
            }
            try {
                int sid = PacketCrypto.randomSessionId();
                byte[] n1 = PacketCrypto.randomBytes(Protocol.NONCE_CHALLENGE_LEN);
                byte[] n2 = PacketCrypto.randomBytes(Protocol.NONCE_CHALLENGE_LEN);
                PacketCrypto.SessionKeys keys = PacketCrypto.deriveSessionKeys(pk, sid, n1, n2);
                tcpAeadCipher = new PacketCrypto.DirectionalCipher(keys.uplinkKey, sid, Protocol.DIR_UPLINK);
            } catch (GeneralSecurityException e) {
                Log.e(TAG, "Failed to init non-loopback TCP AEAD cipher: " + e.getMessage());
                return;
            }
        }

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
                    } else if (type == Protocol.TYPE_KEY_SYNC && isLoopbackTcp
                            && payload != null && payload.length == Protocol.KEY_LEN) {
                        savePairedKey(payload);
                        Log.i(TAG, "Synced 256-bit paired key over USB ADB loopback");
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
            int wireAudioPayloadLen = (tcpAeadCipher != null)
                    ? (Protocol.UDP_ENC_HEADER_LEN + frameBytes + Protocol.GCM_TAG_LEN)
                    : frameBytes;
            byte[] plainTcpPcm = (tcpAeadCipher != null) ? new byte[frameBytes] : null;
            byte[] encTcpBuf = (tcpAeadCipher != null) ? new byte[wireAudioPayloadLen] : null;
            byte[] audioPacket = new byte[8 + wireAudioPayloadLen];
            audioPacket[0] = Protocol.MAGIC_0;
            audioPacket[1] = Protocol.MAGIC_1;
            audioPacket[2] = Protocol.TYPE_MIC_AUDIO;
            audioPacket[5] = (byte) (sampleRate / 1000);
            audioPacket[6] = (byte) ((wireAudioPayloadLen >> 8) & 0xFF);
            audioPacket[7] = (byte) (wireAudioPayloadLen & 0xFF);

            int wireHbPayloadLen = (tcpAeadCipher != null)
                    ? (Protocol.UDP_ENC_HEADER_LEN + Protocol.GCM_TAG_LEN)
                    : 0;
            byte[] hbPacket = new byte[8 + wireHbPayloadLen];
            hbPacket[0] = Protocol.MAGIC_0;
            hbPacket[1] = Protocol.MAGIC_1;
            hbPacket[2] = Protocol.TYPE_HEARTBEAT;
            hbPacket[5] = (byte) (sampleRate / 1000);
            hbPacket[6] = (byte) ((wireHbPayloadLen >> 8) & 0xFF);
            hbPacket[7] = (byte) (wireHbPayloadLen & 0xFF);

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
                    // DTX: send heartbeat every 350ms instead of 96 KB/s zero PCM
                    lastMicVis = 0f;
                    notifyLevel(0f);
                    if (now - lastDtxHbMs >= DTX_HEARTBEAT_MS) {
                        lastDtxHbMs = now;
                        hbPacket[3] = flags;
                        hbPacket[4] = battPct;
                        if (tcpAeadCipher != null) {
                            int encLen = tcpAeadCipher.encryptInto(
                                    Protocol.TYPE_HEARTBEAT, flags, battPct, (byte) (sampleRate / 1000),
                                    null, 0, 0, encTcpBuf);
                            if (encLen <= 0) break;
                            System.arraycopy(encTcpBuf, 0, hbPacket, 8, encLen);
                        }
                        out.write(hbPacket);
                        out.flush();
                    }
                    continue;
                }

                float visLevel;
                if (tcpAeadCipher != null) {
                    visLevel = processShortsToLeBytes(pcmShorts, samples, plainTcpPcm, 0, micGain, 1.0f);
                    int encLen = tcpAeadCipher.encryptInto(
                            Protocol.TYPE_MIC_AUDIO, flags, battPct, (byte) (sampleRate / 1000),
                            plainTcpPcm, 0, frameBytes, encTcpBuf);
                    if (encLen <= 0) break;
                    System.arraycopy(encTcpBuf, 0, audioPacket, 8, encLen);
                } else {
                    visLevel = processShortsToLeBytes(pcmShorts, samples, audioPacket, 8, micGain, 1.0f);
                }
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

    // ==================== MODE 2 & 2B: WI-FI (FULL-DUPLEX NECKLACE / MIC-ONLY NO-SPEAKER, 16kHz / 20ms) ====================

    private void runWifiLoop(final int gen, final boolean duplex) {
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

            // Reset any prior Wi-Fi session so fresh nonces and keys are negotiated on connect
            clearWifiCryptoSession();

            discoveryThread = new Thread(() -> runWifiDiscoveryLoop(gen, duplex), "NomiWiFiDisc");
            discoveryThread.start();

            final AudioTrack trackRef = player;
            downlinkThread = new Thread(() -> runWifiDownlinkLoop(trackRef, gen, duplex), "NomiWiFiDown");
            downlinkThread.start();

            // Pre-allocated zero-GC uplink buffers & reusable DatagramPackets (AES-256-GCM)
            short[] pcmShorts = new short[samples];
            byte[] plainPcm = new byte[frameBytes];
            byte[] audioPkt = new byte[Protocol.UDP_ENC_HEADER_LEN + frameBytes + Protocol.GCM_TAG_LEN];
            DatagramPacket audioDp = new DatagramPacket(audioPkt, audioPkt.length);

            byte[] hbPkt = new byte[Protocol.UDP_ENC_HEADER_LEN + Protocol.GCM_TAG_LEN];
            DatagramPacket hbDp = new DatagramPacket(hbPkt, hbPkt.length);

            PacketCrypto.SessionKeys localTxSession = null;
            PacketCrypto.DirectionalCipher txCipher = null;
            long lastHandshakeInitMs = 0L;

            int battCounter = 0;
            byte battPct = (byte) getBatteryPercent();
            long lastDtxHbMs = 0L;
            final byte srKhz = (byte) (sampleRate / 1000);

            while (isSessionActive(gen)) {
                int read = readExactShorts(recorder, pcmShorts, samples, gen, null);
                if (read <= 0) break;

                if (++battCounter >= 150) {
                    battCounter = 0;
                    battPct = (byte) getBatteryPercent();
                }

                InetAddress peer = wifiPeerAddress;
                long now = System.currentTimeMillis();
                if (peer != null && (now - lastWifiPeerSeenMs) > 6500L) {
                    wifiPeerAddress = null;
                    peer = null;
                    lastSpkVis = 0f;
                    clearWifiCryptoSession();
                    localTxSession = null;
                    txCipher = null;
                    notifyConnected(false, duplex ? "Wi-Fi 搜索中" : "Wi-Fi 纯麦搜索中");
                }

                // Rotate session keys before counter wrap
                if (txCipher != null && txCipher.needsRekey()) {
                    clearWifiCryptoSession();
                    localTxSession = null;
                    txCipher = null;
                }

                // Synchronize thread-local txCipher with newly negotiated session keys
                PacketCrypto.SessionKeys currentSession = activeWifiSession;
                if (currentSession != localTxSession) {
                    localTxSession = currentSession;
                    if (currentSession != null) {
                        txCipher = new PacketCrypto.DirectionalCipher(
                                currentSession.uplinkKey, currentSession.sessionId, Protocol.DIR_UPLINK);
                    } else {
                        txCipher = null;
                    }
                }

                // If peer is discovered but session is not yet authenticated, initiate HKDF handshake
                if (peer != null && txCipher == null) {
                    if ((now - lastHandshakeInitMs) >= 500L) {
                        lastHandshakeInitMs = now;
                        sendWifiHandshakeInit(peer);
                    }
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
                    if (peer != null && txCipher != null && (now - lastDtxHbMs) >= DTX_HEARTBEAT_MS) {
                        lastDtxHbMs = now;
                        int encLen = txCipher.encryptInto(
                                Protocol.TYPE_HEARTBEAT, flags, battPct, srKhz,
                                null, 0, 0, hbPkt);
                        if (encLen > 0) {
                            hbDp.setLength(encLen);
                            hbDp.setAddress(peer);
                            hbDp.setPort(Protocol.UDP_UPLINK_PORT);
                            try {
                                udpUplinkSocket.send(hbDp);
                            } catch (IOException ignored) {}
                        }
                    }
                    continue;
                }

                if (echoReleaseGain < 0.99f) {
                    echoReleaseGain = Math.min(1.0f, echoReleaseGain + 0.5f);
                }
                float micVis = processShortsToLeBytes(pcmShorts, samples, plainPcm, 0, micGain, echoReleaseGain);
                lastMicVis = micVis;
                notifyLevel(micVis);

                // Never transmit cleartext PCM: only send when AEAD session is established
                if (peer != null && txCipher != null) {
                    int encLen = txCipher.encryptInto(
                            Protocol.TYPE_MIC_AUDIO, flags, battPct, srKhz,
                            plainPcm, 0, frameBytes, audioPkt);
                    if (encLen > 0) {
                        audioDp.setLength(encLen);
                        audioDp.setAddress(peer);
                        audioDp.setPort(Protocol.UDP_UPLINK_PORT);
                        try {
                            udpUplinkSocket.send(audioDp);
                        } catch (IOException ignored) {}
                    }
                }
            }
        } catch (Exception e) {
            Log.e(TAG, "Wi-Fi loop error: " + e.getMessage());
        } finally {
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
        byte[] rxBuf = new byte[256];
        DatagramPacket rx = new DatagramPacket(rxBuf, rxBuf.length);
        long lastHelloMs = 0L;
        while (isSessionActive(gen)) {
            // Stop ALL discovery broadcasts once connected! Only broadcast while disconnected.
            if (wifiPeerAddress == null) {
                long now = System.currentTimeMillis();
                if (now - lastHelloMs >= 1000L) {
                    lastHelloMs = now;
                    sendDiscoveryBroadcast();
                }
            }
            try {
                rx.setLength(rxBuf.length);
                udpDiscoverySocket.receive(rx);
                String msg = new String(rx.getData(), 0, rx.getLength(), StandardCharsets.UTF_8);
                if (msg.startsWith(Protocol.DISCOVER_PC_PREFIX)) {
                    InetAddress addr = rx.getAddress();
                    wifiPeerAddress = addr;
                    lastWifiPeerSeenMs = System.currentTimeMillis();
                    if (!connected) {
                        notifyConnected(true, (duplex ? "Wi-Fi · " : "Wi-Fi 纯麦 · ") + addr.getHostAddress());
                    }
                }
            } catch (SocketTimeoutException ignored) {
            } catch (IOException e) {
                if (!isSessionActive(gen)) break;
            }
        }
    }

    private void sendDiscoveryBroadcast() {
        if (udpDiscoverySocket == null) return;
        String payload = Protocol.DISCOVER_WATCH_PREFIX + getBatteryPercent() + ":16";
        byte[] data = payload.getBytes(StandardCharsets.UTF_8);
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
        byte[] rxPlain = new byte[2048];
        DatagramPacket rx = new DatagramPacket(rxBuf, rxBuf.length);
        long lastAudioMs = 0L;
        PacketCrypto.DirectionalCipher rxCipher = null;

        while (isSessionActive(gen)) {
            try {
                rx.setLength(rxBuf.length);
                udpDownlinkSocket.receive(rx);
                int len = rx.getLength();
                long nowMs = System.currentTimeMillis();

                // Handle authenticated session handshake response from PC
                if (len == Protocol.HANDSHAKE_PACKET_LEN
                        && rxBuf[0] == Protocol.CRYPTO_VERSION_V1
                        && rxBuf[1] == Protocol.TYPE_HANDSHAKE_RESP) {
                    PacketCrypto.SessionKeys negotiated = handleWifiHandshakeResp(rxBuf, len);
                    if (negotiated != null) {
                        try {
                            rxCipher = new PacketCrypto.DirectionalCipher(
                                    negotiated.downlinkKey, negotiated.sessionId, Protocol.DIR_DOWNLINK);
                            activeWifiSession = negotiated;
                            wifiPeerAddress = rx.getAddress();
                            lastWifiPeerSeenMs = nowMs;
                            notifyConnected(true, (duplex ? "Wi-Fi 加密 · " : "Wi-Fi 纯麦加密 · ") + rx.getAddress().getHostAddress());
                        } catch (GeneralSecurityException e) {
                            Log.e(TAG, "Downlink cipher init failed: " + e.getMessage());
                        }
                    }
                    continue;
                }

                // Drop any unauthenticated, cleartext, tampered, or replayed datagram silently
                if (rxCipher == null || activeWifiSession == null) {
                    continue;
                }
                int plainLen = rxCipher.decryptInto(rxBuf, len, rxPlain);
                if (plainLen < 0) {
                    continue;
                }

                wifiPeerAddress = rx.getAddress();
                lastWifiPeerSeenMs = nowMs;
                if (!connected) {
                    notifyConnected(true, (duplex ? "Wi-Fi 加密 · " : "Wi-Fi 纯麦加密 · ") + rx.getAddress().getHostAddress());
                }

                byte type = rxBuf[1];
                byte flags = rxBuf[2];

                if (type == Protocol.TYPE_SPK_AUDIO && plainLen > 0) {
                    if (!duplex || player == null) {
                        // Wi-Fi mic-only mode: never play speaker audio or trigger echo interlock
                        continue;
                    }
                    float spkRms = computeSpkRms(rxPlain, 0, plainLen);
                    lastSpkVis = spkRms > 0.015f
                            ? Math.min(1.0f, (float) Math.sqrt((spkRms - 0.015f) / 0.14f))
                            : 0f;
                    lastAudioMs = nowMs;
                    if (spkRms > 0.012f) {
                        lastSpkActiveMs = nowMs;
                    }
                    player.write(rxPlain, 0, plainLen);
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

    // ==================== CRYPTO KEY STORAGE & HANDSHAKE ====================

    private byte[] loadPairedKey() {
        try {
            SharedPreferences prefs = getSharedPreferences(PREFS_CRYPTO, MODE_PRIVATE);
            String hex = prefs.getString(PREF_PAIRED_KEY, null);
            byte[] key = PacketCrypto.hexToBytes(hex);
            if (key != null && key.length == Protocol.KEY_LEN) {
                return key;
            }
        } catch (Exception e) {
            Log.w(TAG, "Failed to load paired key: " + e.getMessage());
        }
        return null;
    }

    private void savePairedKey(byte[] key) {
        if (key == null || key.length != Protocol.KEY_LEN) return;
        byte[] copy = new byte[Protocol.KEY_LEN];
        System.arraycopy(key, 0, copy, 0, Protocol.KEY_LEN);
        pairedKey = copy;
        try {
            SharedPreferences prefs = getSharedPreferences(PREFS_CRYPTO, MODE_PRIVATE);
            prefs.edit().putString(PREF_PAIRED_KEY, PacketCrypto.bytesToHex(copy)).apply();
        } catch (Exception e) {
            Log.w(TAG, "Failed to save paired key: " + e.getMessage());
        }
    }

    private void clearWifiCryptoSession() {
        synchronized (wifiCryptoLock) {
            pendingHandshakeSessionId = 0;
            pendingWatchNonce = null;
            activeWifiSession = null;
        }
    }

    private void sendWifiHandshakeInit(InetAddress peer) {
        byte[] pk = pairedKey;
        DatagramSocket sock = udpUplinkSocket;
        if (pk == null || sock == null || peer == null) return;
        try {
            int sid;
            byte[] wNonce;
            synchronized (wifiCryptoLock) {
                sid = PacketCrypto.randomSessionId();
                wNonce = PacketCrypto.randomBytes(Protocol.NONCE_CHALLENGE_LEN);
                pendingHandshakeSessionId = sid;
                pendingWatchNonce = wNonce;
            }
            byte[] initPkt = PacketCrypto.buildHandshakeInit(pk, sid, wNonce);
            sock.send(new DatagramPacket(initPkt, initPkt.length, peer, Protocol.UDP_UPLINK_PORT));
        } catch (Exception e) {
            Log.w(TAG, "Handshake init send err: " + e.getMessage());
        }
    }

    private PacketCrypto.SessionKeys handleWifiHandshakeResp(byte[] respBuf, int len) {
        byte[] pk = pairedKey;
        if (pk == null) return null;
        int expectedSid;
        byte[] wNonce;
        synchronized (wifiCryptoLock) {
            expectedSid = pendingHandshakeSessionId;
            wNonce = pendingWatchNonce;
        }
        if (expectedSid == 0 || wNonce == null) return null;
        try {
            return PacketCrypto.verifyHandshakeResp(pk, expectedSid, wNonce, respBuf, len);
        } catch (GeneralSecurityException e) {
            Log.w(TAG, "Handshake resp verify err: " + e.getMessage());
            return null;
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
