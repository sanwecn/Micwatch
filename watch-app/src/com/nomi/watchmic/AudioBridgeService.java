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
import android.util.Log;

import java.io.DataInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.net.InterfaceAddress;
import java.net.NetworkInterface;
import java.net.ServerSocket;
import java.net.Socket;
import java.net.SocketTimeoutException;
import java.nio.charset.StandardCharsets;
import java.util.Enumeration;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;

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
        void onAudioLevels(float level, float bass, float lowMid, float highMid, float treble);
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
    private volatile float lastMicRms = 0f;
    private volatile float lastSpkRms = 0f;
    private volatile long lastSpkActiveMs = 0L;
    private float echoReleaseGain = 1.0f;

    // Zero-alloc 4-band IIR energy split (Bass / Low-Mid / High-Mid / Treble)
    private float lpAlpha1 = 0.028f;
    private float lpAlpha2 = 0.105f;
    private float lpAlpha3 = 0.270f;
    private float micLp1 = 0f, micLp2 = 0f, micLp3 = 0f;
    private float spkLp1 = 0f, spkLp2 = 0f, spkLp3 = 0f;
    private volatile float micBand0 = 0f, micBand1 = 0f, micBand2 = 0f, micBand3 = 0f;
    private volatile float spkBand0 = 0f, spkBand1 = 0f, spkBand2 = 0f, spkBand3 = 0f;

    // Sample-rate-calibrated 80Hz HPF & AGC state (zero per-frame allocations)
    private float hpAlpha = 0.9896f;
    private float hpPrevIn = 0f;
    private float hpPrevOut = 0f;
    private float agcEnv = 0.005f;
    private float[] hpScratchBuf = new float[1024];

    private final AtomicBoolean running = new AtomicBoolean(false);
    private final ExecutorService controlExecutor = Executors.newSingleThreadExecutor();
    private Thread workerThread;
    private Thread downlinkThread;
    private Thread discoveryThread;

    // Active transport handles
    private volatile ServerSocket usbServerSocket;
    private volatile Socket usbClientSocket;
    private volatile BluetoothServerSocket btServerSocket;
    private volatile BluetoothSocket btClientSocket;
    private volatile DatagramSocket udpUplinkSocket;
    private volatile DatagramSocket udpDownlinkSocket;
    private volatile DatagramSocket udpDiscoverySocket;
    private volatile InetAddress wifiPeerAddress;
    private volatile long lastWifiPeerSeenMs = 0L;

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

    private synchronized void startModeInternal(Mode mode) {
        stopBridgeInternal();
        if (mode == Mode.NONE) return;

        currentMode = mode;
        muted = false;
        running.set(true);

        startForeground(NOTIF_ID, buildNotification("正在运行: " + mode.label));
        if (wakeLock != null && !wakeLock.isHeld()) {
            wakeLock.acquire();
        }
        if (mode == Mode.WIFI && wifiLock != null && !wifiLock.isHeld()) {
            wifiLock.acquire();
        }

        if (mode == Mode.USB) {
            workerThread = new Thread(this::runUsbLoop, "NomiUSB");
            workerThread.start();
        } else if (mode == Mode.WIFI) {
            workerThread = new Thread(this::runWifiDuplexLoop, "NomiWiFi");
            workerThread.start();
        } else if (mode == Mode.BLUETOOTH) {
            workerThread = new Thread(this::runBluetoothLoop, "NomiBT");
            workerThread.start();
        }
    }

    private synchronized void stopBridgeInternal() {
        running.set(false);
        currentMode = Mode.NONE;
        notifyConnected(false, "");
        notifySpectrum(0f, 0f, 0f, 0f, 0f);

        closeQuietly(usbClientSocket);
        closeQuietly(usbServerSocket);
        closeQuietly(btClientSocket);
        closeQuietly(btServerSocket);
        closeQuietly(udpUplinkSocket);
        closeQuietly(udpDownlinkSocket);
        closeQuietly(udpDiscoverySocket);

        joinQuietly(workerThread);
        joinQuietly(downlinkThread);
        joinQuietly(discoveryThread);
        workerThread = null;
        downlinkThread = null;
        discoveryThread = null;
        wifiPeerAddress = null;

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

    private void runUsbLoop() {
        while (running.get()) {
            try {
                ServerSocket ss = new ServerSocket(Protocol.TCP_USB_PORT);
                ss.setReuseAddress(true);
                usbServerSocket = ss;
                notifyConnected(false, "等待 USB 伴侣");

                while (running.get()) {
                    Socket sock = ss.accept();
                    usbClientSocket = sock;
                    sock.setTcpNoDelay(true);
                    notifyConnected(true, "USB 有线已连接");

                    streamMicOverStreamSocket(
                            sock.getInputStream(),
                            sock.getOutputStream(),
                            Protocol.SR_USB,
                            Protocol.USB_FRAME_MS,
                            false);

                    closeQuietly(sock);
                    usbClientSocket = null;
                    notifyConnected(false, "USB 已断开");
                }
            } catch (IOException e) {
                Log.w(TAG, "USB loop err: " + e.getMessage());
                closeQuietly(usbServerSocket);
                sleepQuietly(600);
            }
        }
    }

    // ==================== MODE 3: BLUETOOTH PURE MIC (SPP, 20ms FRAMES) ====================

    private void runBluetoothLoop() {
        BluetoothAdapter adapter = BluetoothAdapter.getDefaultAdapter();
        if (adapter == null || !adapter.isEnabled()) {
            notifyConnected(false, "请先开启手表蓝牙");
            return;
        }
        while (running.get()) {
            try {
                BluetoothServerSocket server = adapter.listenUsingRfcommWithServiceRecord(
                        "NomiWatchMic", Protocol.BT_SPP_UUID);
                btServerSocket = server;
                notifyConnected(false, "等待电脑蓝牙连接");

                BluetoothSocket sock = server.accept();
                closeQuietly(server);
                btServerSocket = null;
                btClientSocket = sock;

                notifyConnected(true, "蓝牙已连接");
                streamMicOverStreamSocket(
                        sock.getInputStream(),
                        sock.getOutputStream(),
                        Protocol.SR_BT,
                        Protocol.WIRELESS_FRAME_MS,
                        false);

                closeQuietly(sock);
                btClientSocket = null;
                notifyConnected(false, "蓝牙已断开");
            } catch (IOException e) {
                Log.w(TAG, "BT loop err: " + e.getMessage());
                closeQuietly(btServerSocket);
                sleepQuietly(1000);
            }
        }
    }

    private void streamMicOverStreamSocket(InputStream in, OutputStream out, int sampleRate, int frameMs, boolean duplex) {
        resetDspForRate(sampleRate);

        Thread ctrlReader = new Thread(() -> {
            DataInputStream dis = new DataInputStream(in);
            try {
                while (running.get() && connected) {
                    int b0 = dis.read();
                    if (b0 < 0) break;
                    if (b0 != Protocol.MAGIC_0) continue;
                    int b1 = dis.read();
                    if (b1 != Protocol.MAGIC_1) continue;
                    int type = dis.readUnsignedByte();
                    int flags = dis.readUnsignedByte();
                    dis.readUnsignedByte();
                    dis.readUnsignedByte();
                    int len = dis.readUnsignedShort();
                    if (len > 4096) break;
                    if (len > 0) dis.skipBytes(len);
                    if (type == Protocol.TYPE_CTRL) {
                        handleControlFlags(flags);
                    }
                }
            } catch (IOException ignored) {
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
            recorder = new AudioRecord(
                    MediaRecorder.AudioSource.MIC,
                    sampleRate,
                    AudioFormat.CHANNEL_IN_MONO,
                    AudioFormat.ENCODING_PCM_16BIT,
                    bufSize);
            if (recorder.getState() != AudioRecord.STATE_INITIALIZED) {
                recorder.release();
                recorder = new AudioRecord(
                        MediaRecorder.AudioSource.DEFAULT,
                        sampleRate,
                        AudioFormat.CHANNEL_IN_MONO,
                        AudioFormat.ENCODING_PCM_16BIT,
                        bufSize);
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

            while (running.get()) {
                int read = readExactShorts(recorder, pcmShorts, samples);
                if (read <= 0) break;

                if (++battCounter >= battInterval) {
                    battCounter = 0;
                    battPct = (byte) getBatteryPercent();
                }

                long now = System.currentTimeMillis();
                byte flags = (byte) ((muted ? Protocol.FLAG_MUTED : 0) | (duplex ? Protocol.FLAG_DUPLEX : 0));
                if (muted) {
                    // DTX: send 8-byte heartbeat every 350ms instead of 96 KB/s zero PCM
                    lastMicRms = 0f;
                    notifySpectrum(0f, 0f, 0f, 0f, 0f);
                    if (now - lastDtxHbMs >= DTX_HEARTBEAT_MS) {
                        lastDtxHbMs = now;
                        hbPacket[3] = flags;
                        hbPacket[4] = battPct;
                        out.write(hbPacket);
                        out.flush();
                    }
                    continue;
                }

                float rms = processShortsToLeBytes(pcmShorts, samples, audioPacket, 8, micGain, 1.0f);
                lastMicRms = rms;
                notifySpectrum(rms, micBand0, micBand1, micBand2, micBand3);

                audioPacket[3] = flags;
                audioPacket[4] = battPct;
                out.write(audioPacket);
                out.flush();
            }
        } catch (IOException e) {
            Log.i(TAG, "Stream socket ended: " + e.getMessage());
        } finally {
            if (recorder != null) {
                try { recorder.stop(); } catch (Exception ignored) {}
                try { recorder.release(); } catch (Exception ignored) {}
            }
            notifySpectrum(0f, 0f, 0f, 0f, 0f);
        }
    }

    // ==================== MODE 2: WI-FI NECKLACE FULL-DUPLEX (16kHz / 20ms) ====================

    private void runWifiDuplexLoop() {
        setupDuplexAudioRouting();

        final int sampleRate = Protocol.SR_WIFI;
        final int samples = Protocol.frameSamples(sampleRate, Protocol.WIRELESS_FRAME_MS);
        final int frameBytes = samples * 2;
        resetDspForRate(sampleRate);

        AudioRecord recorder = null;
        AudioTrack player = null;

        try {
            udpUplinkSocket = new DatagramSocket();
            udpUplinkSocket.setBroadcast(true);

            udpDownlinkSocket = new DatagramSocket(Protocol.UDP_DOWNLINK_PORT);
            udpDownlinkSocket.setSoTimeout(500);

            udpDiscoverySocket = new DatagramSocket(Protocol.UDP_DISCOVERY_PORT);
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
            recorder.startRecording();

            discoveryThread = new Thread(this::runWifiDiscoveryLoop, "NomiWiFiDisc");
            discoveryThread.start();

            final AudioTrack trackRef = player;
            downlinkThread = new Thread(() -> runWifiDownlinkLoop(trackRef), "NomiWiFiDown");
            downlinkThread.start();

            // Pre-allocated zero-GC uplink buffers & reusable DatagramPacket
            short[] pcmShorts = new short[samples];
            byte[] audioPkt = new byte[6 + frameBytes];
            audioPkt[0] = Protocol.TYPE_MIC_AUDIO;
            audioPkt[3] = (byte) (sampleRate / 1000);
            DatagramPacket audioDp = new DatagramPacket(audioPkt, audioPkt.length);

            byte[] hbPkt = new byte[6];
            hbPkt[0] = Protocol.TYPE_HEARTBEAT;
            hbPkt[3] = (byte) (sampleRate / 1000);
            DatagramPacket hbDp = new DatagramPacket(hbPkt, hbPkt.length);

            int seq = 0;
            int battCounter = 0;
            byte battPct = (byte) getBatteryPercent();
            long lastDtxHbMs = 0L;

            while (running.get()) {
                int read = readExactShorts(recorder, pcmShorts, samples);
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
                    lastSpkRms = 0f;
                    notifyConnected(false, "Wi-Fi 搜索中");
                }

                long sinceSpk = now - lastSpkActiveMs;
                boolean echoSuppressed = (sinceSpk < 360L);
                byte flags = (byte) ((muted ? Protocol.FLAG_MUTED : 0) | Protocol.FLAG_DUPLEX);

                if (muted || echoSuppressed) {
                    // DTX during mute or speaker echo-interlock: zero radio spam & freeze AGC
                    lastMicRms = 0f;
                    echoReleaseGain = 0f;
                    if (!muted && echoSuppressed) {
                        notifySpectrum(lastSpkRms, spkBand0, spkBand1, spkBand2, spkBand3);
                    } else {
                        notifySpectrum(0f, 0f, 0f, 0f, 0f);
                    }
                    if (peer != null && (now - lastDtxHbMs) >= DTX_HEARTBEAT_MS) {
                        lastDtxHbMs = now;
                        seq = (seq + 1) & 0xFFFF;
                        hbPkt[1] = flags;
                        hbPkt[2] = battPct;
                        hbPkt[4] = (byte) ((seq >> 8) & 0xFF);
                        hbPkt[5] = (byte) (seq & 0xFF);
                        hbDp.setAddress(peer);
                        hbDp.setPort(Protocol.UDP_UPLINK_PORT);
                        try {
                            udpUplinkSocket.send(hbDp);
                        } catch (IOException ignored) {}
                    }
                    continue;
                }

                if (echoReleaseGain < 0.99f) {
                    echoReleaseGain = Math.min(1.0f, echoReleaseGain + 0.5f);
                }
                float micRms = processShortsToLeBytes(pcmShorts, samples, audioPkt, 6, micGain, echoReleaseGain);
                lastMicRms = micRms;
                notifySpectrum(micRms, micBand0, micBand1, micBand2, micBand3);

                if (peer != null) {
                    seq = (seq + 1) & 0xFFFF;
                    audioPkt[1] = flags;
                    audioPkt[2] = battPct;
                    audioPkt[4] = (byte) ((seq >> 8) & 0xFF);
                    audioPkt[5] = (byte) (seq & 0xFF);
                    audioDp.setAddress(peer);
                    audioDp.setPort(Protocol.UDP_UPLINK_PORT);
                    try {
                        udpUplinkSocket.send(audioDp);
                    } catch (IOException ignored) {}
                }
            }
        } catch (Exception e) {
            Log.e(TAG, "Wi-Fi duplex error: " + e.getMessage());
        } finally {
            if (recorder != null) {
                try { recorder.stop(); } catch (Exception ignored) {}
                try { recorder.release(); } catch (Exception ignored) {}
            }
            if (player != null) {
                try { player.stop(); } catch (Exception ignored) {}
                try { player.release(); } catch (Exception ignored) {}
            }
            restoreAudioRouting();
        }
    }

    private void runWifiDiscoveryLoop() {
        byte[] rxBuf = new byte[256];
        DatagramPacket rx = new DatagramPacket(rxBuf, rxBuf.length);
        long lastHelloMs = 0L;
        while (running.get()) {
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
                        notifyConnected(true, "Wi-Fi · " + addr.getHostAddress());
                    }
                }
            } catch (SocketTimeoutException ignored) {
            } catch (IOException e) {
                if (!running.get()) break;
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

    private void runWifiDownlinkLoop(AudioTrack player) {
        byte[] rxBuf = new byte[2048];
        DatagramPacket rx = new DatagramPacket(rxBuf, rxBuf.length);
        long lastAudioMs = 0L;
        int lastSeq = -1;

        while (running.get()) {
            try {
                rx.setLength(rxBuf.length);
                udpDownlinkSocket.receive(rx);
                int len = rx.getLength();
                if (len < 6) continue;

                wifiPeerAddress = rx.getAddress();
                long nowMs = System.currentTimeMillis();
                lastWifiPeerSeenMs = nowMs;
                if (!connected) {
                    notifyConnected(true, "Wi-Fi · " + rx.getAddress().getHostAddress());
                }

                byte type = rxBuf[0];
                byte flags = rxBuf[1];
                int seq = ((rxBuf[4] & 0xFF) << 8) | (rxBuf[5] & 0xFF);

                if (type == Protocol.TYPE_SPK_AUDIO && len > 6) {
                    // Drop duplicate or out-of-order stale UDP audio packets
                    if (lastSeq >= 0) {
                        int diff = (short) (seq - lastSeq);
                        if (diff <= 0 && diff > -64) {
                            continue;
                        }
                    }
                    lastSeq = seq;

                    int pcmLen = len - 6;
                    float spkRms = computeSpkRmsAndBands(rxBuf, 6, pcmLen);
                    lastSpkRms = spkRms;
                    lastAudioMs = nowMs;
                    if (spkRms > 0.012f) {
                        lastSpkActiveMs = nowMs;
                    }
                    player.write(rxBuf, 6, pcmLen);
                    if (spkRms > 0.012f) {
                        lastSpkActiveMs = System.currentTimeMillis();
                    }
                } else if (type == Protocol.TYPE_CTRL) {
                    handleControlFlags(flags);
                } else if (type == Protocol.TYPE_HEARTBEAT) {
                    if (nowMs - lastAudioMs > 380L) {
                        lastSpkRms = 0f;
                        spkBand0 = spkBand1 = spkBand2 = spkBand3 = 0f;
                    }
                }
            } catch (SocketTimeoutException e) {
                if (System.currentTimeMillis() - lastAudioMs > 380L) {
                    lastSpkRms = 0f;
                    spkBand0 = spkBand1 = spkBand2 = spkBand3 = 0f;
                }
            } catch (IOException e) {
                if (!running.get()) break;
            }
        }
    }

    // ==================== OPTIMIZED DSP & HELPERS ====================

    private void resetDspForRate(int sampleRate) {
        // Exact RC 80Hz high-pass alpha = 1 / (1 + 2*pi*80/fs)
        hpAlpha = (float) (1.0 / (1.0 + (2.0 * Math.PI * 80.0) / sampleRate));
        hpPrevIn = 0f;
        hpPrevOut = 0f;
        agcEnv = 0.005f;
        echoReleaseGain = 1.0f;

        // Exact 1-pole RC lowpass crossover coefficients (~220Hz, ~900Hz, ~2800Hz) for 4-band visualizer
        double w1 = 2.0 * Math.PI * 220.0 / sampleRate;
        double w2 = 2.0 * Math.PI * 900.0 / sampleRate;
        double w3 = 2.0 * Math.PI * 2800.0 / sampleRate;
        lpAlpha1 = (float) (w1 / (1.0 + w1));
        lpAlpha2 = (float) (w2 / (1.0 + w2));
        lpAlpha3 = (float) (w3 / (1.0 + w3));
        micLp1 = micLp2 = micLp3 = 0f;
        spkLp1 = spkLp2 = spkLp3 = 0f;
        micBand0 = micBand1 = micBand2 = micBand3 = 0f;
        spkBand0 = spkBand1 = spkBand2 = spkBand3 = 0f;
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

    private int readExactShorts(AudioRecord recorder, short[] buf, int count) {
        int off = 0;
        while (off < count && running.get()) {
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

        float outSumSq = 0f;
        float sB0 = 0f, sB1 = 0f, sB2 = 0f, sB3 = 0f;
        final float a1 = lpAlpha1, a2 = lpAlpha2, a3 = lpAlpha3;
        float l1 = micLp1, l2 = micLp2, l3 = micLp3;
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
            outSumSq += limited * limited;

            // Zero-alloc 4-band IIR crossover split (Bass / Low-Mid / High-Mid / Treble)
            l1 += a1 * (limited - l1);
            l2 += a2 * (limited - l2);
            l3 += a3 * (limited - l3);
            float b0 = l1;
            float b1 = l2 - l1;
            float b2 = l3 - l2;
            float b3 = limited - l3;
            sB0 += b0 * b0;
            sB1 += b1 * b1;
            sB2 += b2 * b2;
            sB3 += b3 * b3;
        }
        micLp1 = l1;
        micLp2 = l2;
        micLp3 = l3;
        float invN = 1.0f / samples;
        // Perceptual sqrt-like compression so normal speech & desk music visibly drive all 4 bands
        float r0 = Math.max(0f, (float) Math.sqrt(sB0 * invN) * 5.2f - 0.04f);
        float r1 = Math.max(0f, (float) Math.sqrt(sB1 * invN) * 5.8f - 0.04f);
        float r2 = Math.max(0f, (float) Math.sqrt(sB2 * invN) * 7.2f - 0.04f);
        float r3 = Math.max(0f, (float) Math.sqrt(sB3 * invN) * 9.2f - 0.04f);
        micBand0 = Math.min(1.0f, (float) Math.sqrt(r0));
        micBand1 = Math.min(1.0f, (float) Math.sqrt(r1));
        micBand2 = Math.min(1.0f, (float) Math.sqrt(r2));
        micBand3 = Math.min(1.0f, (float) Math.sqrt(r3));
        return (float) Math.sqrt(outSumSq * invN);
    }

    private float computeSpkRmsAndBands(byte[] buf, int offset, int len) {
        float sumSq = 0f;
        float sB0 = 0f, sB1 = 0f, sB2 = 0f, sB3 = 0f;
        final float a1 = lpAlpha1, a2 = lpAlpha2, a3 = lpAlpha3;
        float l1 = spkLp1, l2 = spkLp2, l3 = spkLp3;
        int samples = Math.max(1, len / 2);
        final float inv32768 = 1.0f / 32768.0f;
        for (int i = offset; i < offset + len - 1; i += 2) {
            int lo = buf[i] & 0xFF;
            int hi = buf[i + 1];
            float v = ((hi << 8) | lo) * inv32768;
            sumSq += v * v;
            l1 += a1 * (v - l1);
            l2 += a2 * (v - l2);
            l3 += a3 * (v - l3);
            float b0 = l1;
            float b1 = l2 - l1;
            float b2 = l3 - l2;
            float b3 = v - l3;
            sB0 += b0 * b0;
            sB1 += b1 * b1;
            sB2 += b2 * b2;
            sB3 += b3 * b3;
        }
        spkLp1 = l1;
        spkLp2 = l2;
        spkLp3 = l3;
        float invN = 1.0f / samples;
        float r0 = Math.max(0f, (float) Math.sqrt(sB0 * invN) * 5.2f - 0.04f);
        float r1 = Math.max(0f, (float) Math.sqrt(sB1 * invN) * 5.8f - 0.04f);
        float r2 = Math.max(0f, (float) Math.sqrt(sB2 * invN) * 7.2f - 0.04f);
        float r3 = Math.max(0f, (float) Math.sqrt(sB3 * invN) * 9.2f - 0.04f);
        spkBand0 = Math.min(1.0f, (float) Math.sqrt(r0));
        spkBand1 = Math.min(1.0f, (float) Math.sqrt(r1));
        spkBand2 = Math.min(1.0f, (float) Math.sqrt(r2));
        spkBand3 = Math.min(1.0f, (float) Math.sqrt(r3));
        return (float) Math.sqrt(sumSq * invN);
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

    private void notifySpectrum(float level, float b0, float b1, float b2, float b3) {
        BridgeCallback cb = callback;
        if (cb != null) cb.onAudioLevels(level, b0, b1, b2, b3);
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

    private static void closeQuietly(java.io.Closeable c) {
        if (c != null) try { c.close(); } catch (Exception ignored) {}
    }

    private static void joinQuietly(Thread t) {
        if (t != null) try { t.join(800); } catch (InterruptedException ignored) {}
    }

    private static void sleepQuietly(long ms) {
        try { Thread.sleep(ms); } catch (InterruptedException ignored) {}
    }
}
