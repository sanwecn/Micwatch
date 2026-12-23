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
import android.media.audiofx.AcousticEchoCanceler;
import android.media.audiofx.AutomaticGainControl;
import android.media.audiofx.NoiseSuppressor;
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
 * Foreground audio bridge supporting:
 * 1. USB Mode: TCP server on 45681 (via ADB forward), 48kHz mono mic uplink.
 * 2. Wi-Fi Necklace Mode: UDP auto-discovery + 16kHz full-duplex mic + speaker with hardware AEC/NS.
 * 3. Bluetooth Pure Mic Mode: Classic BT RFCOMM SPP server, 16kHz mono mic uplink.
 */
public class AudioBridgeService extends Service {
    private static final String TAG = "NomiAudioBridge";
    private static final String CHANNEL_ID = "nomi_mic_channel";
    private static final int NOTIF_ID = 1001;

    public interface BridgeCallback {
        void onConnectionChanged(boolean connected, String peerInfo);
        void onAudioLevels(float micRms, float spkRms);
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
    private volatile float micGain = 24.0f; // Base preamp gain (6.0 .. 50.0) calibrated for Mi Watch -45dBFS MEMS mic
    private volatile boolean connected = false;
    private volatile float lastMicRms = 0f;
    private volatile float lastSpkRms = 0f;
    private volatile long lastSpkActiveMs = 0L;
    private float echoReleaseGain = 1.0f;
    private float hpPrevIn = 0f;
    private float hpPrevOut = 0f;
    private float agcEnv = 0.005f; // Smooth speech RMS envelope for auto-leveling
    private float[] hpScratchBuf = new float[1024];

    private final AtomicBoolean running = new AtomicBoolean(false);
    private final ExecutorService controlExecutor = Executors.newSingleThreadExecutor();
    private Thread workerThread;
    private Thread downlinkThread;
    private Thread discoveryThread;

    // Active transport handles to close on stop
    private volatile ServerSocket usbServerSocket;
    private volatile Socket usbClientSocket;
    private volatile BluetoothServerSocket btServerSocket;
    private volatile BluetoothSocket btClientSocket;
    private volatile DatagramSocket udpUplinkSocket;
    private volatile DatagramSocket udpDownlinkSocket;
    private volatile DatagramSocket udpDiscoverySocket;
    private volatile InetAddress wifiPeerAddress;
    private volatile long lastWifiPeerSeenMs = 0L;

    // Audio handles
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
        notifyLevels(0f, 0f);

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

    // ==================== MODE 1: USB (ADB TCP TUNNEL) ====================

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

                    streamMicOverStreamSocket(sock.getInputStream(), sock.getOutputStream(), Protocol.SR_USB, false);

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

    // ==================== MODE 3: BLUETOOTH PURE MIC (SPP) ====================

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
                streamMicOverStreamSocket(sock.getInputStream(), sock.getOutputStream(), Protocol.SR_BT, false);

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

    private void streamMicOverStreamSocket(InputStream in, OutputStream out, int sampleRate, boolean duplex) {
        // Start control reader thread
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
                    dis.readUnsignedByte(); // battery/reserved
                    dis.readUnsignedByte(); // sr
                    int len = dis.readUnsignedShort();
                    if (len > 4096) break;
                    byte[] payload = new byte[len];
                    if (len > 0) dis.readFully(payload);
                    if (type == Protocol.TYPE_CTRL) {
                        handleControlFlags(flags);
                    }
                }
            } catch (IOException ignored) {
            }
        }, "NomiCtrlRead");
        ctrlReader.start();

        int frameBytes = Protocol.frameBytes(sampleRate);
        int minBuf = AudioRecord.getMinBufferSize(
                sampleRate, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT);
        int bufSize = Math.max(minBuf * 2, frameBytes * 4);

        AudioRecord recorder = null;
        NoiseSuppressor ns = null;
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
            if (NoiseSuppressor.isAvailable()) {
                ns = NoiseSuppressor.create(recorder.getAudioSessionId());
                if (ns != null) ns.setEnabled(true);
            }

            recorder.startRecording();
            byte[] pcm = new byte[frameBytes];
            byte[] packet = new byte[8 + frameBytes];
            packet[0] = Protocol.MAGIC_0;
            packet[1] = Protocol.MAGIC_1;
            packet[2] = Protocol.TYPE_MIC_AUDIO;
            packet[5] = (byte) (sampleRate / 1000);
            packet[6] = (byte) ((frameBytes >> 8) & 0xFF);
            packet[7] = (byte) (frameBytes & 0xFF);

            int battCounter = 0;
            byte battPct = (byte) getBatteryPercent();

            while (running.get()) {
                int read = readExact(recorder, pcm, frameBytes);
                if (read <= 0) break;

                if (++battCounter >= 150) {
                    battCounter = 0;
                    battPct = (byte) getBatteryPercent();
                }

                float rms;
                if (muted) {
                    java.util.Arrays.fill(pcm, (byte) 0);
                    rms = 0f;
                } else {
                    rms = applyGainAndComputeRms(pcm, frameBytes, micGain);
                }
                lastMicRms = rms;
                notifyLevels(rms, 0f);

                byte flags = (byte) ((muted ? Protocol.FLAG_MUTED : 0) | (duplex ? Protocol.FLAG_DUPLEX : 0));
                packet[3] = flags;
                packet[4] = battPct;
                System.arraycopy(pcm, 0, packet, 8, frameBytes);

                out.write(packet);
                out.flush();
            }
        } catch (IOException e) {
            Log.i(TAG, "Stream socket ended: " + e.getMessage());
        } finally {
            if (ns != null) try { ns.release(); } catch (Exception ignored) {}
            if (recorder != null) {
                try { recorder.stop(); } catch (Exception ignored) {}
                try { recorder.release(); } catch (Exception ignored) {}
            }
            notifyLevels(0f, 0f);
        }
    }

    // ==================== MODE 2: WI-FI NECKLACE FULL-DUPLEX ====================

    private void runWifiDuplexLoop() {
        setupDuplexAudioRouting();

        final int sampleRate = Protocol.SR_WIFI; // 16kHz optimal for HAL hardware AEC
        final int frameBytes = Protocol.frameBytes(sampleRate); // 640 bytes = 20ms

        AudioRecord recorder = null;
        AudioTrack player = null;
        AcousticEchoCanceler aec = null;
        NoiseSuppressor ns = null;
        AutomaticGainControl agc = null;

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

            int sessionId = recorder.getAudioSessionId();
            if (AcousticEchoCanceler.isAvailable()) {
                aec = AcousticEchoCanceler.create(sessionId);
                if (aec != null) aec.setEnabled(true);
            }
            if (NoiseSuppressor.isAvailable()) {
                ns = NoiseSuppressor.create(sessionId);
                if (ns != null) ns.setEnabled(true);
            }
            if (AutomaticGainControl.isAvailable()) {
                agc = AutomaticGainControl.create(sessionId);
                if (agc != null) agc.setEnabled(true);
            }
            Log.i(TAG, "Wi-Fi MIC AEC=" + (aec != null) + " NS=" + (ns != null) + " AGC=" + (agc != null));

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

            // 1. Discovery thread (broadcast hello + listen for PC beacon)
            discoveryThread = new Thread(this::runWifiDiscoveryLoop, "NomiWiFiDisc");
            discoveryThread.start();

            // 2. Downlink speaker thread (PC -> Watch speaker)
            final AudioTrack trackRef = player;
            downlinkThread = new Thread(() -> runWifiDownlinkLoop(trackRef), "NomiWiFiDown");
            downlinkThread.start();

            // 3. Uplink mic loop (Watch mic -> PC)
            byte[] pcm = new byte[frameBytes];
            byte[] pkt = new byte[6 + frameBytes];
            pkt[0] = Protocol.TYPE_MIC_AUDIO;
            pkt[3] = (byte) (sampleRate / 1000);
            int seq = 0;
            int battCounter = 0;
            byte battPct = (byte) getBatteryPercent();

            while (running.get()) {
                int read = readExact(recorder, pcm, frameBytes);
                if (read <= 0) break;

                if (++battCounter >= 150) {
                    battCounter = 0;
                    battPct = (byte) getBatteryPercent();
                }

                // Check peer timeout (6s without PC beacon/downlink)
                InetAddress peer = wifiPeerAddress;
                if (peer != null && (System.currentTimeMillis() - lastWifiPeerSeenMs) > 6500L) {
                    wifiPeerAddress = null;
                    peer = null;
                    lastSpkRms = 0f;
                    notifyConnected(false, "Wi-Fi 搜索中");
                }

                long sinceSpk = System.currentTimeMillis() - lastSpkActiveMs;
                boolean echoSuppressed = (sinceSpk < 360L); // 360ms acoustic hangover kills AudioTrack + room echo tail
                float micRms;
                if (muted || echoSuppressed) {
                    java.util.Arrays.fill(pcm, (byte) 0);
                    micRms = 0f;
                    echoReleaseGain = 0f;
                } else {
                    micRms = applyGainAndComputeRms(pcm, frameBytes, micGain);
                    if (echoReleaseGain < 0.99f) {
                        echoReleaseGain = Math.min(1.0f, echoReleaseGain + 0.5f);
                        scalePcmInPlace(pcm, frameBytes, echoReleaseGain);
                        micRms *= echoReleaseGain;
                    }
                }
                lastMicRms = micRms;
                notifyLevels(lastMicRms, lastSpkRms);

                if (peer != null) {
                    seq = (seq + 1) & 0xFFFF;
                    pkt[1] = (byte) ((muted ? Protocol.FLAG_MUTED : 0) | Protocol.FLAG_DUPLEX);
                    pkt[2] = battPct;
                    pkt[4] = (byte) ((seq >> 8) & 0xFF);
                    pkt[5] = (byte) (seq & 0xFF);
                    System.arraycopy(pcm, 0, pkt, 6, frameBytes);
                    DatagramPacket dp = new DatagramPacket(pkt, pkt.length, peer, Protocol.UDP_UPLINK_PORT);
                    try {
                        udpUplinkSocket.send(dp);
                    } catch (IOException ignored) {
                    }
                }
            }
        } catch (Exception e) {
            Log.e(TAG, "Wi-Fi duplex error: " + e.getMessage());
        } finally {
            if (aec != null) try { aec.release(); } catch (Exception ignored) {}
            if (ns != null) try { ns.release(); } catch (Exception ignored) {}
            if (agc != null) try { agc.release(); } catch (Exception ignored) {}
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
        long lastHelloMs = 0L;
        while (running.get()) {
            long now = System.currentTimeMillis();
            long interval = (wifiPeerAddress == null) ? 1000L : 3000L;
            if (now - lastHelloMs >= interval) {
                lastHelloMs = now;
                sendDiscoveryBroadcast();
            }
            try {
                DatagramPacket rx = new DatagramPacket(rxBuf, rxBuf.length);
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
        byte[] rxBuf = new byte[4096];
        long lastAudioMs = 0L;
        while (running.get()) {
            try {
                DatagramPacket rx = new DatagramPacket(rxBuf, rxBuf.length);
                udpDownlinkSocket.receive(rx);
                int len = rx.getLength();
                if (len < 6) continue;

                // Learning peer from downlink packet as fallback
                wifiPeerAddress = rx.getAddress();
                lastWifiPeerSeenMs = System.currentTimeMillis();
                if (!connected) {
                    notifyConnected(true, "Wi-Fi · " + rx.getAddress().getHostAddress());
                }

                byte type = rxBuf[0];
                byte flags = rxBuf[1];
                if (type == Protocol.TYPE_SPK_AUDIO && len > 6) {
                    int pcmLen = len - 6;
                    float spkRms = computeRms(rxBuf, 6, pcmLen);
                    lastSpkRms = spkRms;
                    long nowMs = System.currentTimeMillis();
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
                    // Keepalive received
                    if (System.currentTimeMillis() - lastAudioMs > 250L) {
                        lastSpkRms = 0f;
                    }
                }
            } catch (SocketTimeoutException e) {
                if (System.currentTimeMillis() - lastAudioMs > 250L) {
                    lastSpkRms = 0f;
                }
            } catch (IOException e) {
                if (!running.get()) break;
            }
        }
    }

    // ==================== HELPERS ====================

    private void setupDuplexAudioRouting() {
        if (audioManager == null) return;
        try {
            savedAudioMode = audioManager.getMode();
            savedSpeakerphone = audioManager.isSpeakerphoneOn();
            // Keep MODE_NORMAL so Mi Watch routes AudioTrack(USAGE_MEDIA) to loudspeaker reliably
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

    private int readExact(AudioRecord recorder, byte[] buf, int count) {
        int off = 0;
        while (off < count && running.get()) {
            int n = recorder.read(buf, off, count - off);
            if (n <= 0) return n;
            off += n;
        }
        return off;
    }

    private float applyGainAndComputeRms(byte[] pcm, int len, float baseGain) {
        int samples = len / 2;
        if (samples <= 0) return 0f;

        // Pass 1: DC/low-rumble high-pass filter & measure raw frame RMS (zero-allocation reuse)
        if (hpScratchBuf.length < samples) {
            hpScratchBuf = new float[samples];
        }
        float[] hpBuf = hpScratchBuf;
        float prevIn = hpPrevIn;
        float prevOut = hpPrevOut;
        double rawSumSq = 0.0;
        for (int s = 0, i = 0; s < samples; s++, i += 2) {
            int lo = pcm[i] & 0xFF;
            int hi = pcm[i + 1];
            float raw = ((hi << 8) | lo) / 32768.0f;
            float hp = 0.988f * (prevOut + raw - prevIn);
            prevIn = raw;
            prevOut = hp;
            hpBuf[s] = hp;
            rawSumSq += (double) hp * hp;
        }
        hpPrevIn = prevIn;
        hpPrevOut = prevOut;

        float rawRms = (float) Math.sqrt(rawSumSq / samples);
        // Smooth AGC envelope: fast attack on loud transients (button tap/close shout), slow release on speech
        if (rawRms > agcEnv) {
            agcEnv += (rawRms - agcEnv) * 0.45f;
        } else if (rawRms > 0.0008f) {
            agcEnv += (rawRms - agcEnv) * 0.03f;
        }
        // Target clean broadcast RMS ~0.18 (-15 dBFS), bounded around user's baseGain
        float targetGain = 0.18f / Math.max(0.0022f, agcEnv);
        float maxAllowed = Math.min(55.0f, baseGain * 1.8f);
        float minAllowed = Math.max(2.0f, baseGain * 0.25f);
        float effGain = Math.max(minAllowed, Math.min(maxAllowed, targetGain));
        // If room is purely silent (below noise floor), don't pump hiss
        if (rawRms < 0.0005f) {
            effGain = Math.min(effGain, baseGain * 0.5f);
        }

        // Pass 2: Apply smooth gain + warm tanh soft-limiter
        double outSumSq = 0.0;
        for (int s = 0, i = 0; s < samples; s++, i += 2) {
            float boosted = hpBuf[s] * effGain;
            float limited = (float) Math.tanh(boosted);
            int outS = Math.round(limited * 32767.0f);
            if (outS > 32767) outS = 32767;
            else if (outS < -32768) outS = -32768;
            pcm[i] = (byte) (outS & 0xFF);
            pcm[i + 1] = (byte) ((outS >> 8) & 0xFF);
            outSumSq += (double) limited * limited;
        }
        return (float) Math.sqrt(outSumSq / samples);
    }

    private void scalePcmInPlace(byte[] pcm, int len, float factor) {
        for (int i = 0; i < len - 1; i += 2) {
            int lo = pcm[i] & 0xFF;
            int hi = pcm[i + 1];
            int s = Math.round(((hi << 8) | lo) * factor);
            if (s > 32767) s = 32767;
            else if (s < -32768) s = -32768;
            pcm[i] = (byte) (s & 0xFF);
            pcm[i + 1] = (byte) ((s >> 8) & 0xFF);
        }
    }

    private float computeRms(byte[] buf, int offset, int len) {
        double sumSq = 0.0;
        int samples = len / 2;
        for (int i = offset; i < offset + len - 1; i += 2) {
            int lo = buf[i] & 0xFF;
            int hi = buf[i + 1];
            int s = (hi << 8) | lo;
            double norm = s / 32768.0;
            sumSq += norm * norm;
        }
        return (float) Math.sqrt(sumSq / Math.max(1, samples));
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

    private void notifyLevels(float mic, float spk) {
        BridgeCallback cb = callback;
        if (cb != null) cb.onAudioLevels(mic, spk);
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
