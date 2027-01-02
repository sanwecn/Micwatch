package com.nomi.watchmic;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothManager;
import android.bluetooth.BluetoothServerSocket;
import android.bluetooth.BluetoothSocket;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.graphics.drawable.Icon;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.media.AudioTrack;
import android.media.MediaRecorder;
import android.net.Credentials;
import android.net.LocalServerSocket;
import android.net.LocalSocket;
import android.net.wifi.WifiManager;
import android.os.BatteryManager;
import android.os.Binder;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import android.os.Process;
import android.os.SystemClock;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.system.StructPollfd;
import android.util.Log;

import java.io.BufferedInputStream;
import java.io.Closeable;
import java.io.DataInputStream;
import java.io.FileDescriptor;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.InterfaceAddress;
import java.net.NetworkInterface;
import java.net.SocketTimeoutException;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.Enumeration;
import java.util.HashMap;
import java.util.Iterator;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.BooleanSupplier;
import java.util.function.LongSupplier;

/**
 * High-efficiency foreground audio bridge:
 * - Mode 1 (USB): Abstract LocalServerSocket (nomi_watchmic_usb, SHELL_UID/root verified),
 *   48kHz / 10ms low-latency frames, DTX on mute.
 * - Mode 2 (Wi-Fi Necklace): UDP 16kHz / 20ms full-duplex with AES-256-GCM AEAD + HKDF-SHA256,
 *   stop-broadcast-on-connect, reusable DatagramPacket (zero GC), seq ordering, DTX on mute/echo-interlock.
 * - Mode 3 (Bluetooth Pure Mic): Classic BT RFCOMM SPP, 16kHz / 20ms frames, DTX on mute.
 *
 * DSP: Exact sample-rate-calibrated 80Hz HPF + single-pass short[] AGC + PCM16 tanh LUT limiter.
 */
public class AudioBridgeService extends Service {
    private static final String TAG = "NomiAudioBridge";
    private static final String CHANNEL_ID = "nomi_mic_channel";
    static final String ALERT_CHANNEL_ID = "nomi_desk_alert_channel";
    private static final int NOTIF_ID = 1001;
    static final int ALERT_NOTIF_ID = 1004;
    static final int NOTIF_REQ_OPEN_APP = 0;
    static final int NOTIF_REQ_TOGGLE_MUTE = 1002;
    static final int NOTIF_REQ_STOP_BRIDGE = 1003;
    static final int NOTIF_REQ_OPEN_ALERT = 1004;
    static final String ACTION_TOGGLE_MUTE = "com.nomi.watchmic.action.TOGGLE_MUTE";
    static final String ACTION_STOP_BRIDGE = "com.nomi.watchmic.action.STOP_BRIDGE";
    private static final long DTX_HEARTBEAT_MS = 350L;
    static final long PEER_HEARTBEAT_TIMEOUT_MS = 6500L;
    static final long TELEMETRY_INITIAL_DELAY_MS = 1000L;
    static final long TELEMETRY_INTERVAL_MS = 15_000L;

    static final float DEFAULT_MIC_GAIN = 24.0f;
    static final float MIC_GAIN_MIN = 6.0f;
    static final float MIC_GAIN_MAX = 50.0f;
    static final long SPEAKER_VOLUME_CACHE_IDLE_REFRESH_MS = 5000L;
    static final int CTRL_STREAM_BUFFER_BYTES = 1024;
    static final int CTRL_PAYLOAD_SCRATCH_BYTES = 128;

    // 2049-entry (4 KiB) PCM16 tanh lookup table covering [-3.0f, 3.0f]
    private static final int TANH_LUT_SIZE = 2049;
    private static final int TANH_LUT_MAX_IDX = TANH_LUT_SIZE - 1;
    private static final int TANH_LUT_MID = TANH_LUT_MAX_IDX / 2;
    private static final float TANH_LUT_LIMIT = 3.0f;
    private static final float TANH_LUT_SCALE = TANH_LUT_MID / TANH_LUT_LIMIT;
    private static final short[] TANH_LUT = new short[TANH_LUT_SIZE];

    static {
        TANH_LUT[0] = -32767;
        TANH_LUT[TANH_LUT_MAX_IDX] = 32767;
        for (int i = 1; i < TANH_LUT_MAX_IDX; i++) {
            double x = (i - TANH_LUT_MID) * (TANH_LUT_LIMIT / (double) TANH_LUT_MID);
            TANH_LUT[i] = (short) Math.round(Math.tanh(x) * 32767.0);
        }
    }

    static final long WAKE_LOCK_TIMEOUT_MS = 5L * 60L * 1000L;
    static final long WAKE_LOCK_RENEW_INTERVAL_MS = 2L * 60L * 1000L;
    static final long WIFI_PEER_TIMEOUT_MS = 6500L;
    static final long WIFI_CONNECTED_PROBE_REPLY_COOLDOWN_MS = 300L;
    static final long WIFI_DISCOVERY_INITIAL_INTERVAL_MS = 1000L;
    static final long WIFI_DISCOVERY_MAX_INTERVAL_MS = 15_000L;
    static final int WIFI_DISCOVERY_MAX_TIMEOUT_MS = 30_000;
    static final long WIFI_NETWORK_SNAPSHOT_TTL_MS = 2000L;
    private static final InetAddress GLOBAL_BROADCAST_ADDRESS = createGlobalBroadcastAddress();
    static final long SPK_VIS_STALE_MS = 380L;
    static final long WIFI_KEY_MISMATCH_WINDOW_MS = 5000L;
    static final long WIFI_KEY_MISMATCH_EXPIRE_MS = 15_000L;
    static final int WIFI_KEY_MISMATCH_MAX_PEERS = 16;
    static final long WIFI_IDLE_TIMEOUT_MS = 10L * 60L * 1000L;
    static final long BT_IDLE_TIMEOUT_MS = 10L * 60L * 1000L;
    static final int BT_ACCEPT_MAX_TIMEOUT_MS = 30_000;
    static final long TEARDOWN_JOIN_DEADLINE_MS = 1500L;
    static final long CTRL_READER_JOIN_TIMEOUT_MS = 200L;
    static final long USB_PREEMPT_JOIN_TIMEOUT_MS = 500L;

    public interface BridgeCallback {
        void onConnectionChanged(boolean connected);
        void onAudioLevel(float level);
        void onMuteChanged(boolean muted);
        default void onLocalIpChanged(String ip) {}
        default void onBridgeError(BridgeError error, boolean recoverable) {}
        default void onBridgeErrorCleared() {}
        default void onSessionStopped(Mode stoppedMode) {}
        default void onWifiPairingChanged(boolean paired, String keyIdHex) {}
        default void onWifiPairingHandshakeConfirmed(long attemptId) {}
        default void onWifiDuplexChanged(boolean duplexActive) {}
        default void onWifiKeyMismatchHint(boolean active) {}
        default void onWifiPairingKeyMismatch(long attemptId) {}
        default void onEchoSuppressedChanged(boolean suppressed) {}
        default void onSpeakerVolumeChanged(float volume01) {}
        default void onDeskAlert(int kind, String label) {}
        default void onRoomCalibrationChanged(boolean active, float progress01) {}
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
    private volatile float micGain = DEFAULT_MIC_GAIN; // 6.0 .. 50.0 calibrated for Mi Watch -45dBFS MEMS mic
    private volatile boolean connected = false;
    private volatile boolean wifiDuplexActive = false;
    private volatile boolean echoSuppressed = false;
    private volatile BridgeError activeError = null;
    private volatile boolean activeErrorRecoverable = false;
    private volatile Mode lastFailedMode = Mode.NONE;
    private volatile float lastSpkVis = 0f;
    private volatile long lastSpkAudioMs = 0L;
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
    private final AtomicBoolean destroying = new AtomicBoolean(false);
    private final AtomicBoolean stopPending = new AtomicBoolean(false);
    private final AtomicInteger sessionGen = new AtomicInteger(0);
    private final AtomicLong controlRequestSeq = new AtomicLong(0L);
    private final ExecutorService controlExecutor = Executors.newSingleThreadExecutor();
    private final ExecutorService storageExecutor = createStorageExecutor();

    ExecutorService createStorageExecutor() {
        return Executors.newSingleThreadExecutor(r -> {
            Thread t = new Thread(r, "NomiStorage");
            t.setDaemon(true);
            return t;
        });
    }
    private static final long NO_USB_SESSION_TOKEN = 0L;
    private volatile Thread workerThread;
    private volatile Thread usbSessionThread;
    private volatile AtomicBoolean usbSessionAlive;
    private final AtomicLong usbSessionToken = new AtomicLong(0L);
    private final ThreadLocal<Long> currentUsbSessionToken = new ThreadLocal<>();
    private volatile Thread downlinkThread;
    private volatile Thread discoveryThread;

    // Active audio recorder handle (stop() signaled externally, release() strictly in owning worker finally)
    private final Object activeRecorderLock = new Object();
    private AudioRecord activeAudioRecord;

    // Active transport handles
    private final Object usbServerLock = new Object();
    private volatile LocalServerSocket usbServerSocket;
    private volatile LocalSocket usbClientSocket;
    private volatile BluetoothServerSocket btServerSocket;
    private volatile BluetoothSocket btClientSocket;
    private volatile DatagramSocket udpUplinkSocket;
    private volatile DatagramSocket udpDownlinkSocket;
    private volatile DatagramSocket udpDiscoverySocket;
    static final class WifiPeerSnapshot {
        final InetAddress address;
        final int uplinkPort;

        WifiPeerSnapshot(InetAddress address, int uplinkPort) {
            this.address = address;
            this.uplinkPort = uplinkPort;
        }
    }

    static final class WifiNetworkSnapshot {
        static final WifiNetworkSnapshot EMPTY = new WifiNetworkSnapshot("", Collections.<InetAddress>emptyList());

        final String localIpv4;
        final List<InetAddress> broadcastAddresses;

        WifiNetworkSnapshot(String localIpv4, List<InetAddress> broadcastAddresses) {
            this.localIpv4 = (localIpv4 != null) ? localIpv4 : "";
            if (broadcastAddresses == null || broadcastAddresses.isEmpty()) {
                this.broadcastAddresses = Collections.emptyList();
            } else {
                LinkedHashSet<InetAddress> dedup = new LinkedHashSet<>();
                for (InetAddress bcast : broadcastAddresses) {
                    if (bcast != null) {
                        dedup.add(bcast);
                    }
                }
                this.broadcastAddresses = dedup.isEmpty()
                        ? Collections.<InetAddress>emptyList()
                        : Collections.unmodifiableList(new ArrayList<>(dedup));
            }
        }
    }

    static final class WifiNetworkSnapshotBuilder {
        private String wlanSiteLocal = "";
        private String wlanGlobal = "";
        private String anySiteLocal = "";
        private String anyGlobal = "";
        private String fallback = "";
        private final LinkedHashSet<InetAddress> broadcastAddresses = new LinkedHashSet<>();

        void addAddress(String interfaceName, boolean loopback, boolean up, InetAddress address, InetAddress broadcast) {
            if (loopback || !up) {
                return;
            }
            if (address instanceof Inet4Address && !address.isLoopbackAddress()) {
                String host = address.getHostAddress();
                if (host != null && !host.isEmpty()) {
                    String name = (interfaceName != null) ? interfaceName.toLowerCase(Locale.US) : "";
                    boolean isWlan = name.startsWith("wlan") || name.startsWith("wifi");
                    if (address.isLinkLocalAddress()) {
                        if (fallback.isEmpty()) {
                            fallback = host;
                        }
                    } else if (isWlan && address.isSiteLocalAddress()) {
                        if (wlanSiteLocal.isEmpty()) {
                            wlanSiteLocal = host;
                        }
                    } else if (isWlan) {
                        if (wlanGlobal.isEmpty()) {
                            wlanGlobal = host;
                        }
                    } else if (address.isSiteLocalAddress()) {
                        if (anySiteLocal.isEmpty()) {
                            anySiteLocal = host;
                        }
                    } else if (anyGlobal.isEmpty()) {
                        anyGlobal = host;
                    }
                }
            }
            if (broadcast != null
                    && (GLOBAL_BROADCAST_ADDRESS == null || !GLOBAL_BROADCAST_ADDRESS.equals(broadcast))) {
                broadcastAddresses.add(broadcast);
            }
        }

        WifiNetworkSnapshot build() {
            String localIpv4;
            if (!wlanSiteLocal.isEmpty()) {
                localIpv4 = wlanSiteLocal;
            } else if (!wlanGlobal.isEmpty()) {
                localIpv4 = wlanGlobal;
            } else if (!anySiteLocal.isEmpty()) {
                localIpv4 = anySiteLocal;
            } else if (!anyGlobal.isEmpty()) {
                localIpv4 = anyGlobal;
            } else {
                localIpv4 = fallback;
            }
            return new WifiNetworkSnapshot(localIpv4, new ArrayList<>(broadcastAddresses));
        }
    }

    private volatile WifiPeerSnapshot wifiPeerSnapshot;
    private volatile String localWifiIp = "";
    private volatile long lastWifiPeerSeenMs = 0L;
    private final Object wifiNetworkSnapshotLock = new Object();
    private WifiNetworkSnapshot cachedWifiNetworkSnapshot;
    private long cachedWifiNetworkSnapshotAtMs = Long.MIN_VALUE;

    private final Object wifiPeerMonitor = new Object();
    private final Object wifiPlayerLock = new Object();
    private final Object wifiCryptoLock = new Object();
    private volatile AudioTrack wifiPlayer;
    static final long WIFI_PLAYER_RECOVERY_COOLDOWN_MS = 1000L;
    long wifiPlayerRecoveryCooldownMs = WIFI_PLAYER_RECOVERY_COOLDOWN_MS;
    private volatile long nextWifiPlayerCreateAllowedMs = 0L;
    private volatile boolean wifiPlayerRecoveryPending = false;
    private final AtomicLong wifiDownlinkSeqEpoch = new AtomicLong(0L);
    private WifiKeyStore wifiKeyStore;
    // Immutable byte[] snapshot once published so concurrent readers never observe zeroized bytes
    private volatile byte[] wifiPsk;
    private volatile boolean wifiPskPersisted = false;
    private volatile byte[] pendingWifiPsk;
    private volatile long pendingWifiPairingAttemptId = 0L;
    private long allocatedWifiPairingAttemptId = 0L;
    private long latestWifiPairingAttemptId = 0L;
    private final AtomicBoolean wifiPskReady = new AtomicBoolean(true);
    private volatile CountDownLatch wifiPskLoadLatch;
    private final AtomicLong wifiPskMutationEpoch = new AtomicLong(0L);
    private volatile byte[] wifiWatchNonce;
    private volatile byte[] wifiActivePcNonce;
    private volatile WifiCrypto.Session wifiCryptoSession;
    private final Object wifiMismatchLock = new Object();
    private final Map<String, MismatchPeerEntry> wifiMismatchPeers = new HashMap<>();
    private volatile boolean wifiMismatchPeersNonEmpty = false;
    private volatile boolean wifiKeyMismatchHintActive = false;

    private static final class MismatchPeerEntry {
        long lastMismatchMs;
        long activeUntilMs;
    }

    // Package-private tunable timings/caps for deterministic JVM unit tests
    long wifiIdleTimeoutMs = WIFI_IDLE_TIMEOUT_MS;
    long btIdleTimeoutMs = BT_IDLE_TIMEOUT_MS;
    int btAcceptMaxTimeoutMs = BT_ACCEPT_MAX_TIMEOUT_MS;
    long wifiPeerTimeoutMs = WIFI_PEER_TIMEOUT_MS;
    long wifiIdlePollMs = Long.MAX_VALUE;
    int wifiDiscoverySocketTimeoutMs = WIFI_DISCOVERY_MAX_TIMEOUT_MS;
    long wifiNetworkSnapshotTtlMs = WIFI_NETWORK_SNAPSHOT_TTL_MS;
    long wifiKeyMismatchExpireMs = WIFI_KEY_MISMATCH_EXPIRE_MS;
    long telemetryIntervalMs = TELEMETRY_INTERVAL_MS;
    long telemetryInitialDelayMs = TELEMETRY_INITIAL_DELAY_MS;
    long speakerVolumeIdleRefreshMs = SPEAKER_VOLUME_CACHE_IDLE_REFRESH_MS;

    private final AtomicInteger totalBridgeErrorCount = new AtomicInteger(0);
    private volatile int lastBridgeErrorOrdinal = 0xFF;
    private final AtomicInteger wifiHandshakeCount = new AtomicInteger(0);
    private volatile boolean wifiTrackLowLatency = false;
    private volatile int appVersionCode = 10;

    private AudioManager audioManager;
    private final Object speakerVolumeLock = new Object();
    private boolean speakerVolumeCacheValid = false;
    private int cachedSpeakerMaxVolume = 15;
    private int cachedSpeakerVolume = 7;
    private int lastAppliedSpeakerVolume = -1;
    private int pendingSpeakerVolume = -1;
    private int pendingSpeakerDeltaSinceIdle = 0;
    private boolean speakerVolumeApplyScheduled = false;
    private boolean speakerVolumeRefreshNeeded = false;
    private boolean speakerVolumeHudNotifyPending = false;
    private long lastSpeakerVolumeActivityMs = 0L;
    // Null until this service actually changes the route for duplex playback.
    private Integer savedAudioMode;
    private boolean savedSpeakerphone = false;
    private final Object lockStateMonitor = new Object();
    private final AtomicBoolean wakeLockRenewPending = new AtomicBoolean(false);
    private final AtomicBoolean wifiLockAcquired = new AtomicBoolean(false);
    private volatile long lastWakeLockRenewMs = 0L;
    private PowerManager.WakeLock wakeLock;
    private WifiManager.WifiLock wifiLock;

    private final Object btReceiverLock = new Object();
    private final AtomicBoolean waitingForBluetooth = new AtomicBoolean(false);
    private boolean btStateReceiverRegistered = false;
    private final BroadcastReceiver btStateReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            handleBluetoothStateIntent(intent);
        }
    };

    private volatile int cachedBatteryPct = 100;
    private boolean batteryReceiverRegistered = false;
    private final BroadcastReceiver batteryReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            updateBatteryFromIntent(intent);
        }
    };

    private SensorManager sensorManager;
    private volatile SensorManager cachedCapabilitySensorManager;
    private volatile boolean cachedHasLightSensor;
    private volatile boolean cachedHasPressureSensor;
    private final Object sensorThreadLock = new Object();
    private HandlerThread sensorHandlerThread;
    private Handler sensorHandler;
    private final Object sensorSnapshotPublishLock = new Object();
    private final PresenceLightDetector.Snapshot lightSnapshotScratch = new PresenceLightDetector.Snapshot();
    private final BarometerDoorDetector.Snapshot baroSnapshotScratch = new BarometerDoorDetector.Snapshot();
    private final byte[] sensorLiveEncodeScratch = new byte[Protocol.SENSOR_LIVE_PAYLOAD_LEN];
    private long lastSensorLivePublishMs = Long.MIN_VALUE;
    private int sensorLiveSnapshotBuildCount = 0;
    private volatile boolean lightLiveSamplePublished = false;
    private volatile boolean baroLiveSamplePublished = false;
    // Immutable 12-byte TYPE_SENSOR_LIVE payload published by sensor/lifecycle threads and read wait-free on audio loops
    private final AtomicReference<byte[]> latestSensorLiveSnapshot = new AtomicReference<>();

    private final Object presenceSensorLock = new Object();
    private volatile boolean presenceSensorRegistered = false;
    private final PresenceLightDetector presenceLightDetector = new PresenceLightDetector();
    private final AtomicReference<PresenceLightDetector.Event> pendingPresenceWake = new AtomicReference<>();
    private final SensorEventListener presenceLightListener = new SensorEventListener() {
        @Override
        public void onSensorChanged(SensorEvent event) {
            if (event == null || event.values == null || event.values.length == 0) return;
            onAmbientLightSample(event.values[0], clockElapsedMs());
        }

        @Override
        public void onAccuracyChanged(Sensor sensor, int accuracy) {}
    };

    // Barometer Door Sentinel (icp101xx 25 Hz, 0.010 mA)
    private final Object barometerLock = new Object();
    private volatile boolean barometerRegistered = false;
    private volatile boolean doorSentinelEnabled = false;
    private volatile boolean watchSensorsPaused = false;
    private final Object sensorPrefLock = new Object();
    private volatile boolean sensorPrefPending;
    private volatile boolean pcPresenceWakeKnown = false;
    private volatile boolean pcPresenceWakeRequested = false;
    private final BarometerDoorDetector barometerDoorDetector = new BarometerDoorDetector();
    private final AtomicReference<BarometerDoorDetector.Event> pendingDoorEvent = new AtomicReference<>();
    private final SensorEventListener barometerListener = new SensorEventListener() {
        @Override
        public void onSensorChanged(SensorEvent event) {
            if (event == null || event.values == null || event.values.length == 0) return;
            long sampleMs = (event.timestamp > 0L)
                    ? (event.timestamp / 1_000_000L)
                    : clockElapsedMs();
            onBarometerSample(event.values[0], sampleMs);
        }

        @Override
        public void onAccuracyChanged(Sensor sensor, int accuracy) {}
    };

    // 0.6s Acoustic RIR Calibration Sweep & 8 Hz visibility-gated sensor telemetry
    private final Object acousticEmitterLock = new Object();
    private volatile boolean acousticSweepRunning = false;
    private final AtomicInteger pendingAcousticCancelReason = new AtomicInteger(-1);
    private volatile boolean sensorLiveStreamEnabled = false;
    private static final long SENSOR_LIVE_INTERVAL_MS = 125L; // 8 Hz while PC main panel is visible
    private final AtomicBoolean requestRecorderReopen = new AtomicBoolean(false);
    private volatile boolean preferUnprocessedMic = false;
    private volatile Thread sweepTxThread;
    private volatile AudioTrack sweepTxTrack;

    @Override
    public void onCreate() {
        super.onCreate();
        audioManager = (AudioManager) getSystemService(Context.AUDIO_SERVICE);
        scheduleSpeakerVolumeCacheRefresh();
        sensorManager = (SensorManager) getSystemService(Context.SENSOR_SERVICE);
        cacheSensorCapabilities(sensorManager);
        PowerManager pm = (PowerManager) getSystemService(Context.POWER_SERVICE);
        if (pm != null) {
            wakeLock = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "NomiWatchMic::AudioBridge");
            wakeLock.setReferenceCounted(false);
        }
        WifiManager wm = (WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE);
        if (wm != null) {
            wifiLock = wm.createWifiLock(WifiManager.WIFI_MODE_FULL_HIGH_PERF, "NomiWatchMic::Wifi");
            wifiLock.setReferenceCounted(false);
        }
        try {
            Intent stickyBattery = registerReceiver(
                    batteryReceiver, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
            batteryReceiverRegistered = true;
            updateBatteryFromIntent(stickyBattery);
        } catch (Exception e) {
            Log.w(TAG, "Battery receiver register error: " + e.getMessage());
        }
        sensorPrefPending = true;
        final long loadEpoch;
        final CountDownLatch loadLatch = new CountDownLatch(1);
        synchronized (wifiCryptoLock) {
            loadEpoch = wifiPskMutationEpoch.get();
            wifiPskLoadLatch = loadLatch;
            wifiPskReady.set(false);
        }
        if (destroying.get() || storageExecutor.isShutdown()) {
            markWifiPskReady(loadLatch);
        } else {
            try {
                storageExecutor.execute(() -> loadStartupStorageState(loadEpoch, loadLatch));
            } catch (RejectedExecutionException ignored) {
                markWifiPskReady(loadLatch);
            }
        }
        createNotificationChannel();
        refreshSensorLiveSnapshot();
    }

    @Override
    public IBinder onBind(Intent intent) {
        return binder;
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        String action = (intent != null) ? intent.getAction() : null;
        if (destroying.get()) {
            return ACTION_STOP_BRIDGE.equals(action) ? START_NOT_STICKY : START_STICKY;
        }
        if (ACTION_TOGGLE_MUTE.equals(action)) {
            if (running.get() && currentMode != null && currentMode != Mode.NONE) {
                toggleMute();
            }
            return START_STICKY;
        }
        if (ACTION_STOP_BRIDGE.equals(action)) {
            Mode stoppedMode = currentMode;
            if (running.get() && stoppedMode != null && stoppedMode != Mode.NONE) {
                signalStopNonBlocking();
                stopBridge();
                enqueueStopSelfIfIdle(startId);
                BridgeCallback cb = callback;
                if (cb != null) {
                    cb.onSessionStopped(stoppedMode);
                }
            } else if (!running.get() && (stoppedMode == null || stoppedMode == Mode.NONE)) {
                stopSelf(startId);
            }
            return START_NOT_STICKY;
        }
        return START_STICKY;
    }

    @Override
    public void onDestroy() {
        destroying.set(true);
        markWifiPskReady(wifiPskLoadLatch);
        signalStopNonBlocking();
        unregisterBluetoothReceiver();
        if (batteryReceiverRegistered) {
            batteryReceiverRegistered = false;
            try {
                unregisterReceiver(batteryReceiver);
            } catch (IllegalArgumentException ignored) {}
        }
        stopForeground(STOP_FOREGROUND_REMOVE);
        enqueueStopBridge();
        controlExecutor.shutdown();
        storageExecutor.shutdown();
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

    public boolean isWifiDuplexActive() {
        return wifiDuplexActive;
    }

    public boolean isEchoSuppressed() {
        return echoSuppressed;
    }

    public boolean isWifiKeyMismatchHintActive() {
        return wifiKeyMismatchHintActive;
    }

    public String getLocalWifiIp() {
        return localWifiIp;
    }

    private byte[] getActiveWifiPsk() {
        byte[] pending = pendingWifiPsk;
        if (pending != null && pending.length == Protocol.WIFI_CRYPTO_KEY_LEN && pendingWifiPairingAttemptId > 0L) {
            return pending;
        }
        return wifiPsk;
    }

    public boolean hasWifiPsk() {
        byte[] psk = getActiveWifiPsk();
        return psk != null && psk.length == Protocol.WIFI_CRYPTO_KEY_LEN;
    }

    public boolean isWifiPskReady() {
        return wifiPskReady.get();
    }

    public boolean hasPendingWifiPsk() {
        byte[] pending = pendingWifiPsk;
        return pending != null && pending.length == Protocol.WIFI_CRYPTO_KEY_LEN && pendingWifiPairingAttemptId > 0L;
    }

    public long getPendingWifiPairingAttemptId() {
        return hasPendingWifiPsk() ? pendingWifiPairingAttemptId : 0L;
    }

    public boolean isWifiPaired() {
        byte[] psk = wifiPsk;
        return psk != null && psk.length == Protocol.WIFI_CRYPTO_KEY_LEN;
    }

    public boolean isWifiPskPersisted() {
        byte[] psk = wifiPsk;
        return psk != null && psk.length == Protocol.WIFI_CRYPTO_KEY_LEN && wifiPskPersisted;
    }

    /**
     * Allocates a strictly monotonic pairing attempt ID owned by this service instance so
     * recreated Activities/WifiPairingCoordinators never collide with prior attempts.
     */
    public long allocateWifiPairingAttemptId() {
        synchronized (wifiCryptoLock) {
            long next = Math.max(allocatedWifiPairingAttemptId, latestWifiPairingAttemptId) + 1L;
            allocatedWifiPairingAttemptId = next;
            return next;
        }
    }

    public String getWifiKeyIdHex() {
        byte[] psk = wifiPsk;
        return (psk != null && psk.length == Protocol.WIFI_CRYPTO_KEY_LEN)
                ? WifiCrypto.keyFingerprint(psk)
                : "";
    }

    WifiKeyStore createWifiKeyStore() {
        return new WifiKeyStore(this);
    }

    private WifiKeyStore getOrCreateWifiKeyStore() {
        synchronized (wifiCryptoLock) {
            if (wifiKeyStore == null) {
                wifiKeyStore = createWifiKeyStore();
            }
            return wifiKeyStore;
        }
    }

    private void markWifiPskReady(CountDownLatch latch) {
        synchronized (wifiCryptoLock) {
            if (latch == null || wifiPskLoadLatch == latch) {
                wifiPskReady.set(true);
            }
        }
        if (latch != null) {
            latch.countDown();
        }
    }

    private void loadStartupStorageState(long loadEpoch, CountDownLatch loadLatch) {
        boolean pairedNow = false;
        String keyIdNow = "";
        try {
            if (destroying.get()) {
                return;
            }
            SharedPreferences prefs = getSharedPreferences(WatchStrings.PREFS_NAME, MODE_PRIVATE);
            if (prefs != null) {
                boolean paused = prefs.getBoolean(WatchStrings.PREF_SENSORS_PAUSED, false);
                synchronized (sensorPrefLock) {
                    if (sensorPrefPending) {
                        watchSensorsPaused = paused;
                        sensorPrefPending = false;
                    }
                }
                if (!destroying.get() && running.get()) {
                    syncPresenceLightMonitorForMode(currentMode);
                    if (!watchSensorsPaused && doorSentinelEnabled) startBarometerMonitor();
                }
                refreshSensorLiveSnapshot();
                WatchStrings.LangPref prevLang = WatchStrings.getLanguagePref();
                WatchStrings.applyStoredPref(
                        prefs.getString(WatchStrings.PREF_LANGUAGE, WatchStrings.LangPref.AUTO.id));
                if (WatchStrings.getLanguagePref() != prevLang && !destroying.get()) {
                    refreshNotificationLanguage();
                }
            }
            if (destroying.get()) {
                return;
            }
            WifiKeyStore store = getOrCreateWifiKeyStore();
            byte[] savedPsk = store.loadPsk();
            synchronized (wifiCryptoLock) {
                if (wifiPskMutationEpoch.get() == loadEpoch) {
                    if (savedPsk != null && savedPsk.length == Protocol.WIFI_CRYPTO_KEY_LEN) {
                        wifiPsk = savedPsk;
                        wifiPskPersisted = true;
                        pairedNow = true;
                        keyIdNow = WifiCrypto.keyFingerprint(savedPsk);
                    } else {
                        if (savedPsk != null) {
                            Arrays.fill(savedPsk, (byte) 0);
                        }
                        wifiPsk = null;
                        wifiPskPersisted = false;
                        pairedNow = false;
                        keyIdNow = "";
                    }
                } else if (savedPsk != null) {
                    Arrays.fill(savedPsk, (byte) 0);
                }
            }
        } catch (Exception e) {
            Log.w(TAG, "Background startup storage load failed: " + e.getMessage());
        } finally {
            markWifiPskReady(loadLatch);
        }
        if (!destroying.get() && wifiPskMutationEpoch.get() == loadEpoch) {
            notifyWifiPairingChanged(pairedNow, keyIdNow);
        }
    }

    private boolean awaitWifiPskReady(int gen) {
        while (!wifiPskReady.get()) {
            if (!isSessionActive(gen) || destroying.get()) {
                return false;
            }
            CountDownLatch latch = wifiPskLoadLatch;
            if (latch == null) {
                break;
            }
            try {
                latch.await();
            } catch (InterruptedException e) {
                if (!isSessionActive(gen) || destroying.get()) {
                    return false;
                }
            }
        }
        return isSessionActive(gen) && !destroying.get();
    }

    boolean awaitStorageIdleForTest(long timeoutMs) throws InterruptedException {
        if (storageExecutor.isShutdown()) {
            return storageExecutor.awaitTermination(timeoutMs, TimeUnit.MILLISECONDS);
        }
        final CountDownLatch barrier = new CountDownLatch(1);
        try {
            storageExecutor.execute(barrier::countDown);
        } catch (RejectedExecutionException e) {
            return storageExecutor.awaitTermination(timeoutMs, TimeUnit.MILLISECONDS);
        }
        return barrier.await(timeoutMs, TimeUnit.MILLISECONDS);
    }

    public boolean setWifiPsk(byte[] psk) {
        return setWifiPsk(psk, null);
    }

    private boolean setWifiPsk(byte[] psk, BooleanSupplier isCanceled) {
        if (psk == null || psk.length != Protocol.WIFI_CRYPTO_KEY_LEN) {
            return false;
        }
        final byte[] copy = Arrays.copyOf(psk, Protocol.WIFI_CRYPTO_KEY_LEN);
        final long mutationEpoch;
        final CountDownLatch latchToOpen;
        synchronized (wifiCryptoLock) {
            if (isCanceled != null && isCanceled.getAsBoolean()) {
                Arrays.fill(copy, (byte) 0);
                return false;
            }
            mutationEpoch = wifiPskMutationEpoch.incrementAndGet();
            wifiPsk = copy;
            wifiPskPersisted = false;
            pendingWifiPsk = null;
            pendingWifiPairingAttemptId = 0L;
            wifiPskReady.set(true);
            latchToOpen = wifiPskLoadLatch;
        }
        if (latchToOpen != null) {
            latchToOpen.countDown();
        }
        if (!destroying.get() && !storageExecutor.isShutdown()) {
            try {
                storageExecutor.execute(() -> {
                    if (wifiPskMutationEpoch.get() != mutationEpoch) {
                        return;
                    }
                    WifiKeyStore store = getOrCreateWifiKeyStore();
                    if (store.savePsk(copy)) {
                        synchronized (wifiCryptoLock) {
                            if (wifiPskMutationEpoch.get() == mutationEpoch) {
                                wifiPskPersisted = true;
                            }
                        }
                    } else {
                        Log.w(TAG, "Wi-Fi PSK active in memory but failed to persist to storage");
                    }
                });
            } catch (RejectedExecutionException ignored) {}
        }
        resetWifiCryptoSession(true);
        resetWifiHmacMismatch();
        boolean hadPeer;
        synchronized (wifiPeerMonitor) {
            hadPeer = (wifiPeerSnapshot != null);
            wifiPeerSnapshot = null;
        }
        if (hadPeer) {
            wakeWifiDiscoverySocket();
        }
        String fp = WifiCrypto.keyFingerprint(copy);
        notifyWifiPairingChanged(true, fp);
        Log.i(TAG, "Wi-Fi PSK updated (fp=" + fp + ")");
        return true;
    }

    byte[] deriveWifiPairingPsk(String pairingCode) {
        return WifiCrypto.derivePskFromPairingCode(pairingCode);
    }

    public boolean setWifiPairingCode(String pairingCode) {
        return setWifiPairingCode(pairingCode, null);
    }

    public boolean setWifiPairingCode(String pairingCode, BooleanSupplier isCanceled) {
        if (isCanceled != null && isCanceled.getAsBoolean()) {
            return false;
        }
        try {
            byte[] derived = deriveWifiPairingPsk(pairingCode);
            try {
                return setWifiPsk(derived, isCanceled);
            } finally {
                Arrays.fill(derived, (byte) 0);
            }
        } catch (IllegalArgumentException e) {
            return false;
        }
    }

    /**
     * Loads a derived Wi-Fi PSK into memory transiently for the specified pairing attemptId
     * without writing to WifiKeyStore or overwriting any previously confirmed pairing key
     * until handshake confirmation succeeds via commitPendingWifiPsk(attemptId).
     */
    public boolean setPendingWifiPairingCode(long attemptId, String pairingCode) {
        if (attemptId <= 0L) {
            return false;
        }
        try {
            byte[] derived = WifiCrypto.derivePskFromPairingCode(pairingCode);
            try {
                return setPendingWifiPsk(attemptId, derived);
            } finally {
                Arrays.fill(derived, (byte) 0);
            }
        } catch (IllegalArgumentException e) {
            return false;
        }
    }

    public boolean setPendingWifiPsk(long attemptId, byte[] psk) {
        if (attemptId <= 0L || psk == null || psk.length != Protocol.WIFI_CRYPTO_KEY_LEN) {
            return false;
        }
        final byte[] copy = Arrays.copyOf(psk, Protocol.WIFI_CRYPTO_KEY_LEN);
        final CountDownLatch latchToOpen;
        synchronized (wifiCryptoLock) {
            if (attemptId <= latestWifiPairingAttemptId || attemptId < allocatedWifiPairingAttemptId) {
                Arrays.fill(copy, (byte) 0);
                return false;
            }
            if (attemptId > allocatedWifiPairingAttemptId) {
                allocatedWifiPairingAttemptId = attemptId;
            }
            latestWifiPairingAttemptId = attemptId;
            pendingWifiPsk = copy;
            pendingWifiPairingAttemptId = attemptId;
            wifiPskReady.set(true);
            latchToOpen = wifiPskLoadLatch;
        }
        if (latchToOpen != null) {
            latchToOpen.countDown();
        }
        resetWifiCryptoSession(true);
        resetWifiHmacMismatch();
        boolean hadPeer;
        synchronized (wifiPeerMonitor) {
            hadPeer = (wifiPeerSnapshot != null);
            wifiPeerSnapshot = null;
        }
        if (hadPeer) {
            wakeWifiDiscoverySocket();
        }
        return true;
    }

    /**
     * Commits the active transient Wi-Fi PSK for the specified attemptId after encrypted
     * handshake confirmation: promotes it to the confirmed key for the current connection and
     * queues off-thread persistence to WifiKeyStore. Only notifies pairing-persisted callbacks
     * once storage persistence actually succeeds. Returns false if attemptId does not match.
     */
    public boolean commitPendingWifiPsk(long attemptId) {
        if (attemptId <= 0L) {
            return false;
        }
        final byte[] pskToSave;
        final long mutationEpoch;
        final String fp;
        synchronized (wifiCryptoLock) {
            if (pendingWifiPairingAttemptId != attemptId
                    || pendingWifiPsk == null
                    || pendingWifiPsk.length != Protocol.WIFI_CRYPTO_KEY_LEN) {
                return false;
            }
            wifiPsk = pendingWifiPsk;
            wifiPskPersisted = false;
            pendingWifiPsk = null;
            pendingWifiPairingAttemptId = 0L;
            mutationEpoch = wifiPskMutationEpoch.incrementAndGet();
            pskToSave = Arrays.copyOf(wifiPsk, Protocol.WIFI_CRYPTO_KEY_LEN);
            fp = WifiCrypto.keyFingerprint(wifiPsk);
        }
        Log.i(TAG, "Pending Wi-Fi PSK handshake confirmed for current connection; queuing persistence (attempt="
                + attemptId + ", fp=" + fp + ")");
        if (!destroying.get() && !storageExecutor.isShutdown()) {
            try {
                storageExecutor.execute(() -> persistCommittedWifiPskOnStorage(attemptId, mutationEpoch, pskToSave, fp));
            } catch (RejectedExecutionException e) {
                Arrays.fill(pskToSave, (byte) 0);
                Log.w(TAG, "Confirmed Wi-Fi PSK active for current connection but persistence task rejected (attempt="
                        + attemptId + ", fp=" + fp + ")");
            }
        } else {
            Arrays.fill(pskToSave, (byte) 0);
            Log.w(TAG, "Confirmed Wi-Fi PSK active for current connection but storage unavailable for persistence (attempt="
                    + attemptId + ", fp=" + fp + ")");
        }
        return true;
    }

    private void persistCommittedWifiPskOnStorage(long attemptId, long mutationEpoch, byte[] pskToSave, String fp) {
        try {
            if (wifiPskMutationEpoch.get() != mutationEpoch) {
                return;
            }
            WifiKeyStore store = getOrCreateWifiKeyStore();
            boolean saved = store.savePsk(pskToSave);
            if (wifiPskMutationEpoch.get() != mutationEpoch) {
                return;
            }
            if (!saved) {
                Log.w(TAG, "Confirmed Wi-Fi PSK active for current connection but failed to persist to storage (attempt="
                        + attemptId + ", fp=" + fp + ")");
                return;
            }
            synchronized (wifiCryptoLock) {
                if (wifiPskMutationEpoch.get() != mutationEpoch) {
                    return;
                }
                wifiPskPersisted = true;
            }
            Log.i(TAG, "Confirmed Wi-Fi PSK persisted to storage (attempt=" + attemptId + ", fp=" + fp + ")");
            if (!destroying.get()) {
                notifyWifiPairingChanged(true, fp);
            }
        } finally {
            Arrays.fill(pskToSave, (byte) 0);
        }
    }

    /**
     * Clears the transient Wi-Fi PSK belonging to attemptId without touching WifiKeyStore,
     * any newer pairing attempt, or any previously confirmed paired key.
     */
    public void clearPendingWifiPsk(long attemptId) {
        if (attemptId <= 0L) {
            return;
        }
        synchronized (wifiCryptoLock) {
            if (attemptId > latestWifiPairingAttemptId) {
                latestWifiPairingAttemptId = attemptId;
            }
            if (attemptId > allocatedWifiPairingAttemptId) {
                allocatedWifiPairingAttemptId = attemptId;
            }
            if (pendingWifiPairingAttemptId != attemptId) {
                return;
            }
            pendingWifiPsk = null;
            pendingWifiPairingAttemptId = 0L;
            resetWifiCryptoSession(true);
        }
        resetWifiHmacMismatch();
        boolean hadPeer;
        synchronized (wifiPeerMonitor) {
            hadPeer = (wifiPeerSnapshot != null);
            wifiPeerSnapshot = null;
            lastWifiPeerSeenMs = 0L;
        }
        if (hadPeer) {
            wakeWifiDiscoverySocket();
        }
    }

    public void clearWifiPsk() {
        final long clearEpoch;
        final CountDownLatch latchToOpen;
        synchronized (wifiCryptoLock) {
            clearEpoch = wifiPskMutationEpoch.incrementAndGet();
            wifiPsk = null;
            wifiPskPersisted = false;
            pendingWifiPsk = null;
            pendingWifiPairingAttemptId = 0L;
            // Revoke the live session immediately, even when storage is busy.
            resetWifiCryptoSession(true);
            wifiPskReady.set(true);
            latchToOpen = wifiPskLoadLatch;
        }
        if (latchToOpen != null) {
            latchToOpen.countDown();
        }
        resetWifiHmacMismatch();
        final boolean hadPeer;
        synchronized (wifiPeerMonitor) {
            hadPeer = (wifiPeerSnapshot != null);
            wifiPeerSnapshot = null;
            lastWifiPeerSeenMs = 0L;
        }
        if (destroying.get() || storageExecutor.isShutdown()) {
            return;
        }
        try {
            storageExecutor.execute(() -> clearWifiPskOnStorage(clearEpoch, hadPeer));
        } catch (RejectedExecutionException ignored) {}
    }

    private void clearWifiPskOnStorage(long clearEpoch, boolean hadPeer) {
        if (wifiPskMutationEpoch.get() != clearEpoch) {
            return;
        }
        WifiKeyStore store = getOrCreateWifiKeyStore();
        store.clearPsk();
        if (wifiPskMutationEpoch.get() != clearEpoch) {
            return;
        }
        if (hadPeer) {
            wakeWifiDiscoverySocket();
        }
        if (currentMode == Mode.WIFI || currentMode == Mode.WIFI_MIC) {
            notifyConnected(false);
        }
        if (!destroying.get()) {
            notifyWifiPairingChanged(false, "");
        }
    }

    public void unpairWifi() {
        clearWifiPsk();
    }

    private void resetWifiCryptoSession(boolean rotateNonce) {
        synchronized (wifiCryptoLock) {
            WifiCrypto.Session old = wifiCryptoSession;
            wifiCryptoSession = null;
            wifiActivePcNonce = null;
            if (old != null) {
                old.close();
            }
            if (rotateNonce) {
                wifiWatchNonce = WifiCrypto.generateHandshakeNonce();
            }
            wifiDownlinkSeqEpoch.incrementAndGet();
        }
    }

    public BridgeError getActiveError() {
        return activeError;
    }

    public boolean isActiveErrorRecoverable() {
        return activeErrorRecoverable;
    }

    public Mode getLastFailedMode() {
        return lastFailedMode;
    }

    static float clampMicGain(float gain) {
        if (Float.isNaN(gain) || Float.isInfinite(gain)) {
            return DEFAULT_MIC_GAIN;
        }
        return Math.max(MIC_GAIN_MIN, Math.min(MIC_GAIN_MAX, gain));
    }

    public float getMicGain() {
        return micGain;
    }

    public float setMicGain(float gain) {
        micGain = clampMicGain(gain);
        return micGain;
    }

    public void setMuted(boolean m) {
        this.muted = m;
        if (m && acousticSweepRunning) {
            cancelAcousticSweepCalibration(Protocol.ACOUSTIC_CANCEL_REASON_MIC_MUTED, true);
        }
        BridgeCallback cb = callback;
        if (cb != null) cb.onMuteChanged(m);
        refreshForegroundNotification();
    }

    public boolean toggleMute() {
        setMuted(!muted);
        return muted;
    }

    public float adjustMicGain(float delta) {
        return setMicGain(micGain + delta);
    }

    /**
     * Adjusts speaker volume for a rotary crown step without performing AudioManager Binder IPCs
     * on the calling thread.
     *
     * When the in-memory volume cache is fresh, computes the clamped volume immediately for
     * instant HUD display (returning the current boundary value at min/max while skipping
     * redundant setStreamVolume calls) and coalesces background writes onto controlExecutor.
     *
     * When the cache is cold or stale (after the idle refresh window), defers to controlExecutor
     * to read the real system volume, apply the accumulated delta, and push the exact resulting
     * volume to the HUD via BridgeCallback.onSpeakerVolumeChanged(float).
     *
     * @return normalized speaker volume [0..1] when immediately available from a fresh cache,
     *         or Float.NaN while an asynchronous refresh is in flight (or service is destroying).
     */
    public float adjustSpeakerVolume(int direction) {
        if (audioManager == null) return 0.5f;
        if (destroying.get() || controlExecutor.isShutdown()) return Float.NaN;
        int delta = (direction > 0) ? 1 : -1;
        long now = clockElapsedMs();
        boolean shouldSubmit = false;
        float result;

        synchronized (speakerVolumeLock) {
            boolean stale = !speakerVolumeCacheValid
                    || speakerVolumeRefreshNeeded
                    || (now - lastSpeakerVolumeActivityMs) >= speakerVolumeIdleRefreshMs;
            lastSpeakerVolumeActivityMs = now;

            if (stale) {
                speakerVolumeRefreshNeeded = true;
                pendingSpeakerDeltaSinceIdle += delta;
                speakerVolumeHudNotifyPending = true;
                result = Float.NaN;
                if (!speakerVolumeApplyScheduled) {
                    speakerVolumeApplyScheduled = true;
                    shouldSubmit = true;
                }
            } else {
                int max = Math.max(1, cachedSpeakerMaxVolume);
                int cur = Math.max(0, Math.min(max, cachedSpeakerVolume));
                int next = Math.max(0, Math.min(max, cur + delta));
                result = next / (float) max;
                if (next != cur) {
                    cachedSpeakerVolume = next;
                    pendingSpeakerVolume = next;
                    if (!speakerVolumeApplyScheduled) {
                        speakerVolumeApplyScheduled = true;
                        shouldSubmit = true;
                    }
                }
            }
        }

        if (shouldSubmit) {
            submitSpeakerVolumeDrain();
        }
        return result;
    }

    public float getCachedSpeakerVolumeNormalized() {
        synchronized (speakerVolumeLock) {
            if (!speakerVolumeCacheValid) return Float.NaN;
            int max = Math.max(1, cachedSpeakerMaxVolume);
            return Math.max(0, Math.min(max, cachedSpeakerVolume)) / (float) max;
        }
    }

    void scheduleSpeakerVolumeCacheRefresh() {
        if (audioManager == null || destroying.get() || controlExecutor.isShutdown()) return;
        boolean shouldSubmit = false;
        synchronized (speakerVolumeLock) {
            speakerVolumeRefreshNeeded = true;
            if (!speakerVolumeApplyScheduled) {
                speakerVolumeApplyScheduled = true;
                shouldSubmit = true;
            }
        }
        if (shouldSubmit) {
            submitSpeakerVolumeDrain();
        }
    }

    private void resetSpeakerVolumeCacheLocked() {
        speakerVolumeApplyScheduled = false;
        pendingSpeakerVolume = -1;
        pendingSpeakerDeltaSinceIdle = 0;
        speakerVolumeRefreshNeeded = false;
        speakerVolumeHudNotifyPending = false;
    }

    private void resetSpeakerVolumeCache() {
        synchronized (speakerVolumeLock) {
            resetSpeakerVolumeCacheLocked();
        }
    }

    private void submitSpeakerVolumeDrain() {
        if (destroying.get() || controlExecutor.isShutdown()) {
            resetSpeakerVolumeCache();
            return;
        }
        try {
            controlExecutor.execute(this::drainPendingSpeakerVolume);
        } catch (RejectedExecutionException ignored) {
            resetSpeakerVolumeCache();
        }
    }

    private void drainPendingSpeakerVolume() {
        while (true) {
            final boolean doRefresh;
            final int targetToApply;
            final boolean hasTarget;
            synchronized (speakerVolumeLock) {
                if (destroying.get()) {
                    resetSpeakerVolumeCacheLocked();
                    return;
                }
                if (speakerVolumeRefreshNeeded) {
                    doRefresh = true;
                    targetToApply = -1;
                    hasTarget = false;
                } else if (pendingSpeakerVolume >= 0) {
                    doRefresh = false;
                    targetToApply = pendingSpeakerVolume;
                    pendingSpeakerVolume = -1;
                    hasTarget = (targetToApply != lastAppliedSpeakerVolume);
                } else {
                    speakerVolumeApplyScheduled = false;
                    return;
                }
            }

            AudioManager am = audioManager;
            if (am == null || destroying.get()) {
                resetSpeakerVolumeCache();
                return;
            }

            if (doRefresh) {
                int stream = AudioManager.STREAM_MUSIC;
                int max = Math.max(1, am.getStreamMaxVolume(stream));
                int actualCur = Math.max(0, Math.min(max, am.getStreamVolume(stream)));
                long now = clockElapsedMs();
                final boolean notifyHud;
                final float hudVolume;
                synchronized (speakerVolumeLock) {
                    cachedSpeakerMaxVolume = max;
                    speakerVolumeCacheValid = true;
                    speakerVolumeRefreshNeeded = false;
                    lastAppliedSpeakerVolume = actualCur;
                    int delta = pendingSpeakerDeltaSinceIdle;
                    pendingSpeakerDeltaSinceIdle = 0;
                    notifyHud = speakerVolumeHudNotifyPending;
                    speakerVolumeHudNotifyPending = false;
                    int target = Math.max(0, Math.min(max, actualCur + delta));
                    if (delta != 0) {
                        cachedSpeakerVolume = target;
                        if (target != actualCur) {
                            pendingSpeakerVolume = target;
                        }
                        lastSpeakerVolumeActivityMs = now;
                    } else if (pendingSpeakerVolume < 0) {
                        cachedSpeakerVolume = actualCur;
                        lastSpeakerVolumeActivityMs = now;
                    } else {
                        cachedSpeakerVolume = Math.max(0, Math.min(max, cachedSpeakerVolume));
                        pendingSpeakerVolume = Math.max(0, Math.min(max, pendingSpeakerVolume));
                    }
                    hudVolume = cachedSpeakerVolume / (float) max;
                }
                if (notifyHud && !destroying.get()) {
                    notifySpeakerVolumeChanged(hudVolume);
                }
                continue;
            }

            if (hasTarget) {
                am.setStreamVolume(AudioManager.STREAM_MUSIC, targetToApply, 0);
                synchronized (speakerVolumeLock) {
                    lastAppliedSpeakerVolume = targetToApply;
                }
            }
        }
    }

    public void startMode(final Mode mode) {
        if (destroying.get() || controlExecutor.isShutdown()) return;
        stopPending.set(false);
        final long reqSeq = controlRequestSeq.incrementAndGet();
        try {
            controlExecutor.execute(() -> startModeInternal(mode, reqSeq));
        } catch (RejectedExecutionException ignored) {}
    }

    public void stopBridge() {
        if (destroying.get()) return;
        enqueueStopBridge();
    }

    private void enqueueStopBridge() {
        if (controlExecutor.isShutdown() || !stopPending.compareAndSet(false, true)) return;
        controlRequestSeq.incrementAndGet();
        try {
            controlExecutor.execute(() -> {
                stopPending.set(false);
                stopBridgeInternal();
            });
        } catch (RejectedExecutionException ignored) {
            stopPending.set(false);
        }
    }

    private void enqueueStopSelfIfIdle(final int startId) {
        if (destroying.get() || controlExecutor.isShutdown()) return;
        try {
            controlExecutor.execute(() -> {
                if (!destroying.get() && !running.get()
                        && (currentMode == null || currentMode == Mode.NONE)) {
                    stopSelf(startId);
                }
            });
        } catch (RejectedExecutionException ignored) {}
    }

    /**
     * Drops any stale/half-open USB client socket immediately (e.g. on USB unplug/replug)
     * without tearing down the USB LocalServerSocket accept loop.
     */
    public void resetUsbClient() {
        if (currentMode != Mode.USB || destroying.get() || controlExecutor.isShutdown()) return;
        try {
            controlExecutor.execute(() -> {
                if (destroying.get() || currentMode != Mode.USB) return;
                AtomicBoolean activeUsbAlive = usbSessionAlive;
                if (activeUsbAlive != null) {
                    activeUsbAlive.set(false);
                }
                LocalSocket sock = usbClientSocket;
                if (sock != null) {
                    closeQuietly(sock);
                }
            });
        } catch (RejectedExecutionException ignored) {}
    }

    private boolean isSessionActive(int gen) {
        return running.get() && sessionGen.get() == gen;
    }

    private boolean isUsbSessionTokenActive(long sessionToken) {
        return sessionToken == NO_USB_SESSION_TOKEN || usbSessionToken.get() == sessionToken;
    }

    private long getCurrentThreadUsbSessionToken() {
        Long token = currentUsbSessionToken.get();
        return token != null ? token.longValue() : NO_USB_SESSION_TOKEN;
    }

    private boolean isStreamSessionAlive(int gen, AtomicBoolean sessionAlive, long sessionToken) {
        return isSessionActive(gen)
                && (sessionAlive == null || sessionAlive.get())
                && isUsbSessionTokenActive(sessionToken)
                && !Thread.currentThread().isInterrupted();
    }

    private synchronized void startModeInternal(Mode mode) {
        startModeInternal(mode, controlRequestSeq.get());
    }

    private synchronized void startModeInternal(Mode mode, final long sessionControlSeq) {
        if (destroying.get()) return;
        Mode previousMode = currentMode;
        stopBridgeInternal();
        if (destroying.get() || mode == Mode.NONE) return;

        final int gen = sessionGen.incrementAndGet();
        currentMode = mode;
        lastFailedMode = Mode.NONE;
        if (previousMode == Mode.NONE) {
            muted = false;
        }
        wifiDuplexActive = (mode == Mode.WIFI);
        if (wifiDuplexActive) {
            scheduleSpeakerVolumeCacheRefresh();
        }
        running.set(true);

        BridgeCallback cb = callback;
        if (cb != null) {
            cb.onMuteChanged(muted);
            cb.onWifiDuplexChanged(wifiDuplexActive);
        }

        boolean isMuted = muted;
        pcPresenceWakeKnown = false;
        pcPresenceWakeRequested = false;
        syncPresenceLightMonitorForMode(mode);
        startForeground(NOTIF_ID, buildNotification(
                formatNotificationText(mode, connected, isMuted, hasActiveWatchSensors(),
                        wifiDuplexActive, WatchStrings.getActiveLang()), isMuted));
        acquireWakeLockIfActive(gen);

        if (mode == Mode.USB) {
            workerThread = new Thread(() -> runUsbLoop(gen), "NomiUSB");
            workerThread.start();
        } else if (mode == Mode.WIFI) {
            workerThread = new Thread(() -> runWifiLoop(gen, true, sessionControlSeq), "NomiWiFi");
            workerThread.start();
        } else if (mode == Mode.WIFI_MIC) {
            workerThread = new Thread(() -> runWifiLoop(gen, false, sessionControlSeq), "NomiWiFiMic");
            workerThread.start();
        } else if (mode == Mode.BLUETOOTH) {
            workerThread = new Thread(() -> runBluetoothLoop(gen), "NomiBT");
            workerThread.start();
        }
    }

    private void acquireWakeLockIfActive(int gen) {
        synchronized (lockStateMonitor) {
            if (destroying.get() || !isSessionActive(gen) || wakeLock == null) return;
            wakeLock.acquire(WAKE_LOCK_TIMEOUT_MS);
            lastWakeLockRenewMs = clockElapsedMs();
        }
    }

    void maybeRenewWakeLock(final int gen) {
        if (!isSessionActive(gen) || wakeLock == null || destroying.get() || controlExecutor.isShutdown()) {
            return;
        }
        long now = clockElapsedMs();
        if (now - lastWakeLockRenewMs < WAKE_LOCK_RENEW_INTERVAL_MS) {
            return;
        }
        if (!wakeLockRenewPending.compareAndSet(false, true)) {
            return;
        }
        try {
            controlExecutor.execute(() -> {
                try {
                    if (destroying.get() || !isSessionActive(gen)) return;
                    acquireWakeLockIfActive(gen);
                } finally {
                    wakeLockRenewPending.set(false);
                }
            });
        } catch (RejectedExecutionException ignored) {
            wakeLockRenewPending.set(false);
        }
    }

    long computeRemainingWakeLockRenewMs(long nowMs) {
        if (wakeLock == null || destroying.get() || controlExecutor.isShutdown()) {
            return Long.MAX_VALUE;
        }
        if (wakeLockRenewPending.get()) {
            return WAKE_LOCK_RENEW_INTERVAL_MS;
        }
        long elapsed = nowMs - lastWakeLockRenewMs;
        if (elapsed < 0L) {
            return WAKE_LOCK_RENEW_INTERVAL_MS;
        }
        long remaining = WAKE_LOCK_RENEW_INTERVAL_MS - elapsed;
        return Math.max(1L, remaining);
    }

    private void acquireWifiLockIfActive(int gen) {
        if (wifiLock == null || wifiLockAcquired.get()) return;
        synchronized (lockStateMonitor) {
            if (destroying.get() || !isSessionActive(gen) || wifiPeerSnapshot == null
                    || wifiLock == null || wifiLockAcquired.get()) {
                return;
            }
            if (!wifiLock.isHeld()) {
                wifiLock.acquire();
            }
            wifiLockAcquired.set(true);
        }
    }

    private void releaseWifiLock() {
        if (!wifiLockAcquired.get()) {
            return;
        }
        synchronized (lockStateMonitor) {
            if (!wifiLockAcquired.getAndSet(false)) {
                return;
            }
            if (wifiLock != null && wifiLock.isHeld()) {
                wifiLock.release();
            }
        }
    }

    private void releaseLocks() {
        synchronized (lockStateMonitor) {
            wifiLockAcquired.set(false);
            if (wifiLock != null && wifiLock.isHeld()) {
                wifiLock.release();
            }
            if (wakeLock != null && wakeLock.isHeld()) {
                wakeLock.release();
            }
            lastWakeLockRenewMs = 0L;
        }
    }

    private boolean startAndTrackActiveRecorder(AudioRecord recorder, int gen, AtomicBoolean sessionAlive) {
        return startAndTrackActiveRecorder(recorder, gen, sessionAlive, NO_USB_SESSION_TOKEN);
    }

    boolean startAndTrackActiveRecorder(
            AudioRecord recorder, int gen, AtomicBoolean sessionAlive, long sessionToken) {
        synchronized (activeRecorderLock) {
            if (!isStreamSessionAlive(gen, sessionAlive, sessionToken)) {
                return false;
            }
            recorder.startRecording();
            activeAudioRecord = recorder;
            return true;
        }
    }

    private void stopActiveAudioRecord() {
        synchronized (activeRecorderLock) {
            AudioRecord recorder = activeAudioRecord;
            if (recorder != null) {
                try { recorder.stop(); } catch (Exception ignored) {}
            }
        }
    }

    private void stopAndReleaseRecorder(AudioRecord recorder) {
        if (recorder == null) return;
        synchronized (activeRecorderLock) {
            if (activeAudioRecord == recorder) {
                activeAudioRecord = null;
            }
            try { recorder.stop(); } catch (Exception ignored) {}
            try { recorder.release(); } catch (Exception ignored) {}
        }
    }

    private void closeActiveSockets() {
        AtomicBoolean activeUsbAlive = usbSessionAlive;
        usbSessionAlive = null;
        if (activeUsbAlive != null) {
            activeUsbAlive.set(false);
        }
        LocalSocket usbClient = usbClientSocket;
        usbClientSocket = null;
        closeQuietly(usbClient);
        synchronized (usbServerLock) {
            closeQuietly(usbServerSocket);
            usbServerSocket = null;
        }
        BluetoothSocket btClient = btClientSocket;
        btClientSocket = null;
        closeQuietly(btClient);
        BluetoothServerSocket btServer = btServerSocket;
        btServerSocket = null;
        closeQuietly(btServer);
        DatagramSocket uplink = udpUplinkSocket;
        udpUplinkSocket = null;
        closeQuietly(uplink);
        DatagramSocket downlink = udpDownlinkSocket;
        udpDownlinkSocket = null;
        closeQuietly(downlink);
        DatagramSocket discovery = udpDiscoverySocket;
        udpDiscoverySocket = null;
        closeQuietly(discovery);
    }

    private void interruptAllWorkers() {
        interruptQuietly(usbSessionThread);
        interruptQuietly(workerThread);
        interruptQuietly(downlinkThread);
        interruptQuietly(discoveryThread);
    }

    /**
     * Centralized fatal session failure path: guards against stale session generations,
     * preserves lastFailedMode for UI rebind retry, closes active sockets, releases locks,
     * stops foreground mode, and notifies UI.
     */
    void failSession(final int gen, final BridgeError error) {
        failSession(gen, error, error != null && error.defaultRecoverable);
    }

    void failSession(final int gen, final BridgeError error, final boolean recoverable) {
        if (destroying.get() || error == null) return;
        if (!sessionGen.compareAndSet(gen, gen + 1)) {
            return;
        }
        Mode failedMode = currentMode;
        running.set(false);
        currentMode = Mode.NONE;
        lastFailedMode = (failedMode != null) ? failedMode : Mode.NONE;
        waitingForBluetooth.set(false);
        unregisterBluetoothReceiver();

        stopActiveAudioRecord();
        closeActiveSockets();
        interruptAllWorkers();
        completeSessionTeardown(true);
        notifyConnected(false);
        notifyLevel(0f);
        notifyBridgeError(error, recoverable);
    }

    /**
     * Orders Wi-Fi worker failure reporting behind already-submitted stop/mode-switch control
     * requests on controlExecutor and checks the synchronously incremented controlRequestSeq so a
     * queued stop or mode switch is never misreported as a recording error.
     *
     * @return true when controlExecutor owns final session teardown (either via an already-queued
     *         stop/switch request or via the newly queued failSession task), so the worker's
     *         finally block must skip cleanupOnWorkerExit(gen).
     */
    private boolean deferWifiFailureToControl(
            final int gen,
            final long sessionControlSeq,
            final BridgeError error,
            final boolean recoverable,
            final String logMessage) {
        if (destroying.get() || error == null) {
            return false;
        }
        if (controlRequestSeq.get() != sessionControlSeq) {
            return true;
        }
        if (controlExecutor.isShutdown()) {
            return false;
        }
        try {
            controlExecutor.execute(() -> {
                if (isSessionActive(gen) && controlRequestSeq.get() == sessionControlSeq) {
                    Log.e(TAG, logMessage);
                    failSession(gen, error, recoverable);
                }
            });
            return true;
        } catch (RejectedExecutionException ignored) {
            return false;
        }
    }

    private void resetSpeakerVisualState() {
        lastSpkVis = 0f;
        lastSpkAudioMs = 0L;
        lastSpkActiveMs = 0L;
        notifyEchoSuppressed(false);
    }

    /**
     * Guarantees lock, socket, and foreground cleanup whenever a worker loop exits while still
     * owning the active session generation (e.g. idle timeout or unexpected exit without failSession).
     */
    private void cleanupOnWorkerExit(final int gen) {
        if (waitingForBluetooth.get()) {
            return;
        }
        if (!sessionGen.compareAndSet(gen, gen + 1)) {
            return;
        }
        Mode stoppedMode = currentMode;
        running.set(false);
        currentMode = Mode.NONE;
        wifiDuplexActive = false;
        resetSpeakerVisualState();
        notifyConnected(false);
        notifyLevel(0f);
        notifyLocalIp("");

        stopActiveAudioRecord();
        closeActiveSockets();
        interruptQuietly(usbSessionThread);
        interruptQuietly(downlinkThread);
        interruptQuietly(discoveryThread);
        completeSessionTeardown(false);
        BridgeCallback cb = callback;
        if (cb != null) {
            cb.onSessionStopped(stoppedMode);
        }
    }

    /**
     * Non-blocking stop signal safe for the Android main thread: invalidates the current session,
     * stops any tracked AudioRecord and acoustic emitters, closes active sockets to unblock I/O,
     * and interrupts worker threads without acquiring the service monitor lock or calling Thread.join().
     */
    private void signalStopNonBlocking() {
        sessionGen.incrementAndGet();
        running.set(false);
        currentMode = Mode.NONE;
        wifiDuplexActive = false;
        resetSpeakerVisualState();
        waitingForBluetooth.set(false);
        notifyConnected(false);
        notifyLevel(0f);
        notifyLocalIp("");

        stopActiveAudioRecord();
        closeActiveSockets();
        signalAcousticEmittersStopNonBlocking();
        interruptAllWorkers();
    }

    private synchronized void stopBridgeInternal() {
        signalStopNonBlocking();
        unregisterBluetoothReceiver();
        clearBridgeError();

        Thread sweepJoin = detachSweepTxThread();
        interruptAndJoinAllUntilDeadline(
                TEARDOWN_JOIN_DEADLINE_MS,
                usbSessionThread,
                workerThread,
                downlinkThread,
                discoveryThread,
                sweepJoin);
        usbSessionThread = null;
        workerThread = null;
        downlinkThread = null;
        discoveryThread = null;
        completeSessionTeardown(true);
    }

    private void completeSessionTeardown(boolean clearLocalIp) {
        stopPresenceLightMonitor();
        stopBarometerMonitor();
        if (destroying.get()) {
            stopSensorHandlerThread();
        }
        stopAcousticEmitters();
        resetWifiCryptoSession(true);
        wifiPeerSnapshot = null;
        if (clearLocalIp) {
            notifyLocalIp("");
        }
        restoreAudioRouting();
        releaseLocks();
        if (!destroying.get()) {
            stopForeground(STOP_FOREGROUND_REMOVE);
        }
    }

    // ==================== MODE 1: USB (ADB ABSTRACT LOCAL SOCKET, 10ms FRAMES) ====================

    LocalServerSocket createUsbServerSocket(String name) throws IOException {
        return new LocalServerSocket(name);
    }

    static boolean isAllowedUsbPeerUid(int uid) {
        return uid == Protocol.USB_SHELL_UID || uid == 0;
    }

    private void runUsbLoop(final int gen) {
        try {
            while (isSessionActive(gen)) {
                maybeRenewWakeLock(gen);
                LocalServerSocket ss = null;
                try {
                    if (!isSessionActive(gen)) {
                        break;
                    }
                    // Bind the abstract Unix socket and register usbServerSocket under lock
                    // so rapid mode switches/stopBridgeInternal() can NEVER leak the socket name.
                    ss = createUsbServerSocket(Protocol.USB_SOCKET_NAME);
                    synchronized (usbServerLock) {
                        if (!isSessionActive(gen)) {
                            closeQuietly(ss);
                            break;
                        }
                        usbServerSocket = ss;
                    }
                    notifyConnected(false);

                    FileDescriptor serverFd = ss.getFileDescriptor();
                    StructPollfd[] pollFds = null;
                    if (serverFd != null) {
                        StructPollfd pfd = new StructPollfd();
                        pfd.fd = serverFd;
                        pfd.events = (short) OsConstants.POLLIN;
                        pollFds = new StructPollfd[]{pfd};
                    }

                    while (isSessionActive(gen)) {
                        maybeRenewWakeLock(gen);
                        if (pollFds != null) {
                            pollFds[0].revents = 0;
                            try {
                                int ready = Os.poll(pollFds, 1000);
                                if (ready == 0) {
                                    continue;
                                }
                                if (ready < 0) {
                                    break;
                                }
                                int revents = pollFds[0].revents & 0xFFFF;
                                if ((revents & (OsConstants.POLLERR | OsConstants.POLLHUP | OsConstants.POLLNVAL)) != 0) {
                                    break;
                                }
                                if ((revents & OsConstants.POLLIN) == 0) {
                                    continue;
                                }
                            } catch (ErrnoException e) {
                                if (e.errno == OsConstants.EINTR) {
                                    continue;
                                }
                                break;
                            }
                        }

                        final LocalSocket sock = ss.accept();
                        if (sock == null) {
                            continue;
                        }
                        if (!isSessionActive(gen)) {
                            closeQuietly(sock);
                            break;
                        }
                        final Credentials peerCreds;
                        try {
                            peerCreds = sock.getPeerCredentials();
                        } catch (IOException e) {
                            Log.w(TAG, "Rejected USB peer without credentials: " + e.getMessage());
                            closeQuietly(sock);
                            continue;
                        }
                        if (peerCreds == null || !isAllowedUsbPeerUid(peerCreds.getUid())) {
                            Log.w(TAG, "Rejected unauthorized USB peer uid="
                                    + (peerCreds != null ? peerCreds.getUid() : -1));
                            closeQuietly(sock);
                            continue;
                        }

                        // Preempt any stale/half-open prior USB client immediately so new PC connections NEVER deadlock!
                        AtomicBoolean prevAlive = usbSessionAlive;
                        usbSessionAlive = null;
                        if (prevAlive != null) {
                            prevAlive.set(false);
                        }
                        final long sessionToken = usbSessionToken.incrementAndGet();
                        LocalSocket prevSock = usbClientSocket;
                        Thread prevSession = usbSessionThread;
                        if (prevSock != null) {
                            closeQuietly(prevSock);
                        }
                        stopActiveAudioRecord();
                        if (prevSession != null) {
                            interruptAndJoinQuietly(prevSession, USB_PREEMPT_JOIN_TIMEOUT_MS);
                        }
                        if (!isSessionActive(gen)) {
                            closeQuietly(sock);
                            break;
                        }

                        final AtomicBoolean sessionAlive = new AtomicBoolean(true);
                        usbSessionAlive = sessionAlive;
                        usbClientSocket = sock;

                        Thread session = new Thread(() -> {
                            notifyConnected(true);
                            try {
                                streamMicOverStreamSocket(
                                        sock,
                                        sock.getInputStream(),
                                        sock.getOutputStream(),
                                        Protocol.SR_USB,
                                        Protocol.USB_FRAME_MS,
                                        gen,
                                        true,
                                        sessionAlive,
                                        sessionToken);
                            } catch (Exception e) {
                                Log.w(TAG, "USB session err: " + e.getMessage());
                            } finally {
                                closeQuietly(sock);
                                if (usbSessionAlive == sessionAlive) {
                                    usbSessionAlive = null;
                                }
                                if (usbClientSocket == sock) {
                                    usbClientSocket = null;
                                    if (isSessionActive(gen)) {
                                        notifyConnected(false);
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
        } finally {
            cleanupOnWorkerExit(gen);
        }
    }

    // ==================== MODE 3: BLUETOOTH PURE MIC (SPP, 20ms FRAMES) ====================

    BluetoothAdapter getBluetoothAdapter() {
        BluetoothManager btManager = getSystemService(BluetoothManager.class);
        return btManager != null ? btManager.getAdapter() : null;
    }

    private void registerBluetoothReceiverLocked() {
        if (btStateReceiverRegistered || destroying.get()) return;
        try {
            registerReceiver(btStateReceiver, new IntentFilter(BluetoothAdapter.ACTION_STATE_CHANGED));
            btStateReceiverRegistered = true;
        } catch (Exception e) {
            Log.w(TAG, "BT state receiver register error: " + e.getMessage());
        }
    }

    private void unregisterBluetoothReceiver() {
        synchronized (btReceiverLock) {
            if (!btStateReceiverRegistered) return;
            btStateReceiverRegistered = false;
            try {
                unregisterReceiver(btStateReceiver);
            } catch (IllegalArgumentException ignored) {}
        }
    }

    /**
     * Releases power locks, stops foreground, and notifies BLUETOOTH_DISABLED BEFORE registering
     * btStateReceiver under btReceiverLock so an immediate STATE_ON can never have its newly
     * acquired WakeLock or foreground state clobbered by the exiting BT thread.
     */
    private void enterBluetoothWaitingState(final int gen, final BluetoothAdapter adapter) {
        synchronized (btReceiverLock) {
            if (!isSessionActive(gen) || destroying.get()) return;
            releaseLocks();
            waitingForBluetooth.set(true);
            if (!destroying.get()) {
                stopForeground(STOP_FOREGROUND_REMOVE);
            }
            notifyConnected(false);
            notifyLevel(0f);
            notifyBridgeError(BridgeError.BLUETOOTH_DISABLED, true);
            registerBluetoothReceiverLocked();
        }

        // Guard against Bluetooth turning on between initial check and receiver registration
        if (adapter != null && adapter.isEnabled()) {
            onBluetoothTurnedOn();
        }
    }

    void handleBluetoothStateIntent(Intent intent) {
        if (intent == null) return;
        int state = intent.getIntExtra(BluetoothAdapter.EXTRA_STATE, BluetoothAdapter.ERROR);
        if (state == BluetoothAdapter.STATE_ON) {
            onBluetoothTurnedOn();
        }
    }

    private void onBluetoothTurnedOn() {
        unregisterBluetoothReceiver();
        if (!destroying.get()
                && waitingForBluetooth.compareAndSet(true, false)
                && currentMode == Mode.BLUETOOTH) {
            clearBridgeError();
            startMode(Mode.BLUETOOTH);
        }
    }

    int computeBtAcceptTimeoutMs(long nowMs, long disconnectedSinceMs) {
        long remainingIdle = btIdleTimeoutMs - (nowMs - disconnectedSinceMs);
        if (remainingIdle <= 0L) {
            return 1;
        }
        long remainingWakeRenew = computeRemainingWakeLockRenewMs(nowMs);
        long capMs = Math.max(1, btAcceptMaxTimeoutMs);
        long bounded = Math.min(capMs, Math.min(remainingIdle, remainingWakeRenew));
        return (int) Math.max(1L, Math.min(Integer.MAX_VALUE, bounded));
    }

    void runBluetoothLoop(final int gen) {
        boolean handedOffToBtWait = false;
        try {
            BluetoothAdapter adapter = getBluetoothAdapter();
            if (adapter == null) {
                failSession(gen, BridgeError.BLUETOOTH_UNAVAILABLE, false);
                return;
            }
            if (!adapter.isEnabled()) {
                handedOffToBtWait = true;
                enterBluetoothWaitingState(gen, adapter);
                return;
            }

            long disconnectedSinceMs = clockElapsedMs();
            while (isSessionActive(gen)) {
                maybeRenewWakeLock(gen);
                if (clockElapsedMs() - disconnectedSinceMs >= btIdleTimeoutMs) {
                    Log.i(TAG, "Bluetooth disconnected idle timeout reached");
                    break;
                }
                BluetoothServerSocket server = null;
                try {
                    server = adapter.listenUsingRfcommWithServiceRecord(
                            "NomiWatchMic", Protocol.BT_SPP_UUID);
                    btServerSocket = server;
                    notifyConnected(false);

                    BluetoothSocket sock = null;
                    while (isSessionActive(gen) && sock == null) {
                        maybeRenewWakeLock(gen);
                        if (clockElapsedMs() - disconnectedSinceMs >= btIdleTimeoutMs) {
                            Log.i(TAG, "Bluetooth disconnected idle timeout reached during accept");
                            break;
                        }
                        long acceptStart = clockElapsedMs();
                        int acceptTimeoutMs = computeBtAcceptTimeoutMs(acceptStart, disconnectedSinceMs);
                        try {
                            sock = server.accept(acceptTimeoutMs);
                        } catch (IOException e) {
                            if (!isSessionActive(gen)) {
                                break;
                            }
                            if (!adapter.isEnabled()) {
                                closeQuietly(server);
                                btServerSocket = null;
                                server = null;
                                handedOffToBtWait = true;
                                enterBluetoothWaitingState(gen, adapter);
                                return;
                            }
                            if (clockElapsedMs() - disconnectedSinceMs >= btIdleTimeoutMs) {
                                break;
                            }
                            long elapsed = clockElapsedMs() - acceptStart;
                            if (elapsed < Math.min(50L, acceptTimeoutMs)) {
                                throw e;
                            }
                        }
                    }
                    closeQuietly(server);
                    btServerSocket = null;
                    server = null;

                    if (!isSessionActive(gen) || sock == null) {
                        closeQuietly(sock);
                        if (clockElapsedMs() - disconnectedSinceMs >= btIdleTimeoutMs) {
                            break;
                        }
                        continue;
                    }
                    btClientSocket = sock;

                    notifyConnected(true);
                    streamMicOverStreamSocket(
                            sock,
                            sock.getInputStream(),
                            sock.getOutputStream(),
                            Protocol.SR_BT,
                            Protocol.WIRELESS_FRAME_MS,
                            gen,
                            false,
                            new AtomicBoolean(true),
                            NO_USB_SESSION_TOKEN);

                    closeQuietly(sock);
                    btClientSocket = null;
                    if (isSessionActive(gen)) {
                        disconnectedSinceMs = clockElapsedMs();
                        notifyConnected(false);
                    }
                } catch (SecurityException e) {
                    if (isSessionActive(gen)) {
                        Log.w(TAG, "BT permission denied: " + e.getMessage());
                        failSession(gen, BridgeError.BLUETOOTH_UNAVAILABLE, false);
                    }
                    return;
                } catch (Exception e) {
                    if (isSessionActive(gen)) {
                        Log.w(TAG, "BT loop err: " + e.getMessage());
                        if (!adapter.isEnabled()) {
                            handedOffToBtWait = true;
                            enterBluetoothWaitingState(gen, adapter);
                            return;
                        }
                    }
                } finally {
                    closeQuietly(server);
                    if (btServerSocket == server) {
                        btServerSocket = null;
                    }
                }
                if (isSessionActive(gen)) {
                    if (clockElapsedMs() - disconnectedSinceMs >= btIdleTimeoutMs) {
                        break;
                    }
                    sleepQuietly(1000);
                }
            }
        } catch (SecurityException e) {
            if (isSessionActive(gen)) {
                Log.w(TAG, "BT permission denied: " + e.getMessage());
                failSession(gen, BridgeError.BLUETOOTH_UNAVAILABLE, false);
            }
        } finally {
            if (!handedOffToBtWait) {
                cleanupOnWorkerExit(gen);
            }
        }
    }

    static boolean isPeerHeartbeatTimedOut(
            boolean peerHeartbeatArmed, long lastPeerRxMs, long nowMs) {
        return peerHeartbeatArmed
                && lastPeerRxMs > 0L
                && (nowMs - lastPeerRxMs) > PEER_HEARTBEAT_TIMEOUT_MS;
    }

    void runStreamControlReaderLoop(
            Closeable sockRef,
            InputStream in,
            int sampleRate,
            int gen,
            boolean allowKeySync,
            AtomicBoolean sessionAlive,
            AtomicLong lastPeerRxMs) {
        runStreamControlReaderLoop(
                sockRef, in, sampleRate, gen, allowKeySync, sessionAlive, lastPeerRxMs, null);
    }

    void runStreamControlReaderLoop(
            Closeable sockRef,
            InputStream in,
            int sampleRate,
            int gen,
            boolean allowKeySync,
            AtomicBoolean sessionAlive,
            AtomicLong lastPeerRxMs,
            AtomicBoolean peerHeartbeatArmed) {
        DataInputStream dis = new DataInputStream(new BufferedInputStream(in, CTRL_STREAM_BUFFER_BYTES));
        byte[] payloadBuf = new byte[CTRL_PAYLOAD_SCRATCH_BYTES];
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
                if (allowKeySync && type == Protocol.TYPE_KEY_SYNC && len == Protocol.WIFI_CRYPTO_KEY_LEN) {
                    byte[] syncedKey = new byte[Protocol.WIFI_CRYPTO_KEY_LEN];
                    dis.readFully(syncedKey);
                    try {
                        setWifiPsk(syncedKey);
                    } finally {
                        Arrays.fill(syncedKey, (byte) 0);
                    }
                } else if (type == Protocol.TYPE_DESK_ALERT
                        && len >= Protocol.DESK_ALERT_HEADER_LEN
                        && len <= payloadBuf.length) {
                    dis.readFully(payloadBuf, 0, len);
                    handleDeskAlertPayload(payloadBuf, 0, len);
                } else if (type == Protocol.TYPE_ACOUSTIC_CMD
                        && len >= Protocol.ACOUSTIC_CMD_PAYLOAD_LEN
                        && len <= 64) {
                    dis.readFully(payloadBuf, 0, len);
                    handleAcousticCmdPayload(payloadBuf, 0, len, sampleRate == Protocol.SR_USB);
                } else if (len > 0) {
                    dis.skipBytes(len);
                }
                lastPeerRxMs.set(clockElapsedMs());
                if (type == Protocol.TYPE_HEARTBEAT && peerHeartbeatArmed != null) {
                    peerHeartbeatArmed.set(true);
                }
                if (type == Protocol.TYPE_CTRL) {
                    handleControlFlags(flags);
                }
            }
        } catch (IOException ignored) {
        } finally {
            // Peer closed or stream failed -> immediately terminate writer loop & close socket!
            sessionAlive.set(false);
            closeQuietly(sockRef);
        }
    }

    private void streamMicOverStreamSocket(
            final Closeable sockRef,
            InputStream in,
            OutputStream out,
            int sampleRate,
            int frameMs,
            final int gen,
            final boolean allowKeySync,
            final AtomicBoolean sessionAliveArg,
            final long sessionToken) {
        resetDspForRate(sampleRate, frameMs);
        final AtomicBoolean sessionAlive = sessionAliveArg != null ? sessionAliveArg : new AtomicBoolean(true);
        final AtomicLong lastPeerRxMs = new AtomicLong(0L);
        final AtomicBoolean peerHeartbeatArmed = new AtomicBoolean(false);

        Thread ctrlReader = new Thread(
                () -> runStreamControlReaderLoop(
                        sockRef,
                        in,
                        sampleRate,
                        gen,
                        allowKeySync,
                        sessionAlive,
                        lastPeerRxMs,
                        peerHeartbeatArmed),
                "NomiCtrlRead");
        ctrlReader.start();

        int samples = Protocol.frameSamples(sampleRate, frameMs);
        int frameBytes = samples * 2;

        AudioRecord recorder = null;
        DesktopCapture desktop = new DesktopCapture(audioManager, this::clockElapsedMs);
        if (sessionToken != NO_USB_SESSION_TOKEN) {
            currentUsbSessionToken.set(sessionToken);
        }
        try {
            setThreadPriorityQuietly(Process.THREAD_PRIORITY_URGENT_AUDIO);
            recorder = createAudioRecordWithRetry(sampleRate, frameBytes, gen, sessionAlive);
            if (recorder == null) {
                Log.e(TAG, "AudioRecord init failed for " + sampleRate + "Hz");
                if (isStreamSessionAlive(gen, sessionAlive, sessionToken)) {
                    failSession(gen, BridgeError.AUDIO_INIT_FAILED, true);
                }
                return;
            }

            try {
                if (!startAndTrackActiveRecorder(recorder, gen, sessionAlive, sessionToken)) {
                    return;
                }
            } catch (RuntimeException e) {
                Log.e(TAG, "AudioRecord startRecording failed: " + e.getMessage());
                if (isStreamSessionAlive(gen, sessionAlive, sessionToken)) {
                    failSession(gen, BridgeError.AUDIO_INIT_FAILED, true);
                }
                return;
            }

            short[] pcmShorts = new short[samples];
            byte[] audioPacket = allocateStreamPacket(Protocol.TYPE_MIC_AUDIO, sampleRate, frameBytes);
            byte[] hbPacket = allocateStreamPacket(Protocol.TYPE_HEARTBEAT, sampleRate, 0);
            byte[] telemetryPacket = allocateStreamPacket(
                    Protocol.TYPE_TELEMETRY, sampleRate, Protocol.TELEMETRY_PAYLOAD_LEN);
            byte[] presencePacket = allocateStreamPacket(
                    Protocol.TYPE_PRESENCE_WAKE, sampleRate, Protocol.PRESENCE_WAKE_PAYLOAD_LEN);
            byte[] doorPacket = allocateStreamPacket(
                    Protocol.TYPE_DOOR_EVENT, sampleRate, Protocol.DOOR_EVENT_PAYLOAD_LEN);
            byte[] acousticCancelPacket = allocateStreamPacket(
                    Protocol.TYPE_ACOUSTIC_CMD, sampleRate, Protocol.ACOUSTIC_CMD_PAYLOAD_LEN);
            byte[] sensorLivePacket = allocateStreamPacket(
                    Protocol.TYPE_SENSOR_LIVE, sampleRate, Protocol.SENSOR_LIVE_PAYLOAD_LEN);

            int battCounter = 0;
            int battInterval = Math.max(1, 3000 / frameMs);
            byte battPct = (byte) getBatteryPercent();
            final int startBattPct = battPct & 0xFF;
            final long sessionStartMs = clockElapsedMs();
            long lastTelemetryMs = 0L;
            long lastSensorLiveMs = 0L;
            long totalFrames = 0L;
            long dtxFrames = 0L;
            int audioReadErrors = 0;
            long lastDtxHbMs = 0L;
            // LocalSocket.getOutputStream() is unbuffered (writes directly to AF_UNIX via native send).
            // AOSP LocalSocketImpl.SocketOutputStream.flush() polls TIOCOUTQ with Thread.sleep(10) on
            // every call, stalling 10ms USB audio frames to >10.7ms and causing AudioFlinger overflows.
            final boolean shouldFlush = !(sockRef instanceof LocalSocket);

            while (isStreamSessionAlive(gen, sessionAlive, sessionToken)) {
                if (requestRecorderReopen.compareAndSet(true, false)) {
                    // Send a heartbeat so PC suppresses dropout counting during the brief UNPROCESSED switch
                    hbPacket[3] = muted ? Protocol.FLAG_MUTED : 0;
                    hbPacket[4] = battPct;
                    out.write(hbPacket);
                    if (shouldFlush) out.flush();
                    stopAndReleaseRecorder(recorder);
                    recorder = createAudioRecordWithRetry(sampleRate, frameBytes, gen, sessionAlive);
                    if (recorder == null || !startAndTrackActiveRecorder(recorder, gen, sessionAlive, sessionToken)) {
                        break;
                    }
                }
                desktop.updateFocus(!muted);
                int read = readExactShorts(recorder, pcmShorts, samples, gen, sessionAlive);
                if (!isStreamSessionAlive(gen, sessionAlive, sessionToken)) break;
                if (desktop.needsReopen(read, pcmShorts, frameMs)) {
                    audioReadErrors++;
                    stopAndReleaseRecorder(recorder);
                    recorder = null;
                    // Preserve the authenticated connection if telephony holds
                    // the device longer than the normal recorder retry budget.
                    while (isStreamSessionAlive(gen, sessionAlive, sessionToken) && desktop.callOwnsRoute()) {
                        long tick = clockElapsedMs();
                        if (isPeerHeartbeatTimedOut(peerHeartbeatArmed.get(), lastPeerRxMs.get(), tick)) break;
                        if (tick - lastDtxHbMs >= DTX_HEARTBEAT_MS) {
                            hbPacket[3] = muted ? Protocol.FLAG_MUTED : 0;
                            hbPacket[4] = battPct;
                            out.write(hbPacket);
                            if (shouldFlush) out.flush();
                            lastDtxHbMs = tick;
                        }
                        if (!sleepInterruptibly(100)) break;
                    }
                    desktop.clearRetryCooldown();
                    if (!isStreamSessionAlive(gen, sessionAlive, sessionToken)) break;
                    if (isPeerHeartbeatTimedOut(peerHeartbeatArmed.get(), lastPeerRxMs.get(), clockElapsedMs())) break;
                    recorder = reopenDesktopRecorder(
                            sampleRate, frameBytes, frameMs, gen, sessionAlive, sessionToken);
                    if (recorder == null) break;
                    continue;
                }
                if (read <= 0) {
                    if (read < 0) audioReadErrors++;
                    break;
                }

                long now = clockElapsedMs();
                maybeRenewWakeLock(gen);
                // If PC companion sends keepalive heartbeats, detect silent half-open drops within 6.5s
                if (isPeerHeartbeatTimedOut(peerHeartbeatArmed.get(), lastPeerRxMs.get(), now)) {
                    Log.i(TAG, "Peer heartbeat timeout, closing stream");
                    break;
                }

                if (++battCounter >= battInterval) {
                    battCounter = 0;
                    battPct = (byte) getBatteryPercent();
                }

                totalFrames++;
                byte flags = muted ? Protocol.FLAG_MUTED : 0;
                PresenceLightDetector.Event wakeEvt = pendingPresenceWake.getAndSet(null);
                if (wakeEvt != null) {
                    presencePacket[3] = flags;
                    presencePacket[4] = battPct;
                    Protocol.encodePresenceWakePayload(
                            presencePacket, 8, wakeEvt.reason, wakeEvt.baselineLux, wakeEvt.currentLux);
                    out.write(presencePacket);
                    if (shouldFlush) out.flush();
                }
                BarometerDoorDetector.Event doorEvt = pendingDoorEvent.getAndSet(null);
                if (doorEvt != null) {
                    doorPacket[3] = flags;
                    doorPacket[4] = battPct;
                    Protocol.encodeDoorEventPayload(
                            doorPacket, 8, doorEvt.kind, doorEvt.deltaDeciPa, doorEvt.noiseDeciPa, doorEvt.durationMs);
                    out.write(doorPacket);
                    if (shouldFlush) out.flush();
                }
                int cancelReason = pendingAcousticCancelReason.getAndSet(-1);
                if (cancelReason >= 0) {
                    acousticCancelPacket[3] = flags;
                    acousticCancelPacket[4] = battPct;
                    Protocol.encodeAcousticCmdPayload(
                            acousticCancelPacket, 8, Protocol.ACOUSTIC_CMD_CANCEL_RIR_SWEEP, cancelReason, 0);
                    out.write(acousticCancelPacket);
                    if (shouldFlush) out.flush();
                }
                if (sensorLiveStreamEnabled && (now - lastSensorLiveMs) >= SENSOR_LIVE_INTERVAL_MS) {
                    if (encodeCurrentSensorLivePayload(sensorLivePacket, 8)) {
                        lastSensorLiveMs = now;
                        sensorLivePacket[3] = flags;
                        sensorLivePacket[4] = battPct;
                        out.write(sensorLivePacket);
                        if (shouldFlush && muted) {
                            out.flush();
                        }
                    }
                }
                if (muted) {
                    dtxFrames++;
                    // DTX: send 8-byte heartbeat every 350ms instead of 96 KB/s zero PCM
                    notifyLevel(0f);
                    if (now - lastDtxHbMs >= DTX_HEARTBEAT_MS) {
                        lastDtxHbMs = now;
                        hbPacket[3] = flags;
                        hbPacket[4] = battPct;
                        out.write(hbPacket);
                        if (shouldFlush) out.flush();
                    }
                    lastTelemetryMs = maybeEmitStreamTelemetry(
                            out, telemetryPacket, flags, battPct, startBattPct, sampleRate,
                            now, sessionStartMs, lastTelemetryMs, audioReadErrors, totalFrames, dtxFrames,
                            shouldFlush);
                    continue;
                }

                float visLevel;
                if (acousticSweepRunning) {
                    // Linear raw gain during 0.6s RIR calibration sweep so AGC does not flatten room resonances
                    visLevel = processShortsLinearRawToLeBytes(pcmShorts, samples, audioPacket, 8, 8.0f);
                } else {
                    visLevel = processShortsToLeBytes(pcmShorts, samples, audioPacket, 8, micGain, 1.0f);
                }
                notifyLevel(visLevel);

                audioPacket[3] = flags;
                audioPacket[4] = battPct;
                out.write(audioPacket);
                lastTelemetryMs = maybeEmitStreamTelemetry(
                        out, telemetryPacket, flags, battPct, startBattPct, sampleRate,
                        now, sessionStartMs, lastTelemetryMs, audioReadErrors, totalFrames, dtxFrames,
                        false);
                if (shouldFlush) out.flush();
            }
        } catch (Exception e) {
            Log.i(TAG, "Stream socket ended: " + e.getMessage());
        } finally {
            setThreadPriorityQuietly(Process.THREAD_PRIORITY_DEFAULT);
            sessionAlive.set(false);
            closeQuietly(sockRef);
            interruptAndJoinQuietly(ctrlReader, CTRL_READER_JOIN_TIMEOUT_MS);
            stopAndReleaseRecorder(recorder);
            // Each session owns its focus request. Only the live session owns the meter.
            desktop.updateFocus(false);
            if (isSessionActive(gen) && isUsbSessionTokenActive(sessionToken)) {
                notifyLevel(0f);
            }
            if (sessionToken != NO_USB_SESSION_TOKEN) {
                currentUsbSessionToken.remove();
            }
        }
    }

    private static byte[] allocateStreamPacket(byte packetType, int sampleRate, int payloadLen) {
        byte[] packet = new byte[8 + payloadLen];
        packet[0] = Protocol.MAGIC_0;
        packet[1] = Protocol.MAGIC_1;
        packet[2] = packetType;
        packet[5] = (byte) (sampleRate / 1000);
        packet[6] = (byte) ((payloadLen >> 8) & 0xFF);
        packet[7] = (byte) (payloadLen & 0xFF);
        return packet;
    }

    private long maybeEmitStreamTelemetry(
            OutputStream out,
            byte[] telemetryPacket,
            byte flags,
            byte battPct,
            int startBattPct,
            int sampleRate,
            long now,
            long sessionStartMs,
            long lastTelemetryMs,
            int audioReadErrors,
            long totalFrames,
            long dtxFrames,
            boolean flushAfterWrite) throws IOException {
        if (!shouldEmitTelemetry(now, sessionStartMs, lastTelemetryMs)) {
            return lastTelemetryMs;
        }
        telemetryPacket[3] = flags;
        telemetryPacket[4] = battPct;
        encodeSessionTelemetry(
                telemetryPacket, 8, currentMode, muted, false, false, false,
                battPct & 0xFF, startBattPct, sampleRate, now - sessionStartMs,
                audioReadErrors, 0, totalFrames, dtxFrames, 0);
        out.write(telemetryPacket);
        if (flushAfterWrite) {
            out.flush();
        }
        return now;
    }

    // ==================== MODE 2 & 2B: WI-FI (FULL-DUPLEX NECKLACE / MIC-ONLY NO-SPEAKER, 16kHz / 20ms) ====================

    DatagramSocket createUdpUplinkSocket() throws IOException {
        DatagramSocket sock = new DatagramSocket();
        sock.setBroadcast(true);
        return sock;
    }

    DatagramSocket createUdpBoundSocket(int port, boolean broadcast, int timeoutMs, int gen) throws IOException {
        return bindDatagramSocketWithRetry(port, timeoutMs, broadcast, gen);
    }

    AudioRecord createWifiAudioRecord(int sampleRate, int frameBytes, int gen) {
        return createAudioRecordWithRetry(sampleRate, frameBytes, gen, null);
    }

    private void releaseWifiRecorder(AudioRecord recorder) {
        stopAndReleaseRecorder(recorder);
    }

    private void releaseWifiPlayer() {
        AudioTrack player;
        synchronized (wifiPlayerLock) {
            player = wifiPlayer;
            wifiPlayer = null;
        }
        stopAndReleaseWifiPlayer(player);
    }

    boolean releaseWifiPlayerIfMatch(AudioTrack expected) {
        if (expected == null) return false;
        AudioTrack player = null;
        synchronized (wifiPlayerLock) {
            if (wifiPlayer == expected) {
                player = wifiPlayer;
                wifiPlayer = null;
            }
        }
        if (player != null) {
            stopAndReleaseWifiPlayer(player);
            return true;
        }
        return false;
    }

    private void stopAndReleaseWifiPlayer(AudioTrack player) {
        if (player != null) {
            try {
                Log.i(TAG, "Wi-Fi AudioTrack stopping: perfMode=" + player.getPerformanceMode()
                        + " underruns=" + player.getUnderrunCount());
            } catch (Exception ignored) {}
            try { player.stop(); } catch (Exception ignored) {}
            try { player.release(); } catch (Exception ignored) {}
        }
    }

    void scheduleWifiPlayerRecovery(long nowMs) {
        long cooldownMs = Math.max(0L, wifiPlayerRecoveryCooldownMs);
        long nextAllowed = nowMs + cooldownMs;
        wifiPlayerRecoveryPending = true;
        if (nextAllowed > nextWifiPlayerCreateAllowedMs) {
            nextWifiPlayerCreateAllowedMs = nextAllowed;
        }
    }

    boolean canCreateWifiPlayer(long nowMs) {
        return nowMs >= nextWifiPlayerCreateAllowedMs;
    }

    private void clearWifiPlayerRecoveryState() {
        wifiPlayerRecoveryPending = false;
        nextWifiPlayerCreateAllowedMs = 0L;
    }

    private boolean teardownWifiDuplexPlayback(boolean duplexAudioRoutingActive) {
        clearWifiPlayerRecoveryState();
        if (wifiPlayer != null) {
            releaseWifiPlayer();
        }
        if (duplexAudioRoutingActive) {
            restoreAudioRouting();
        }
        resetSpeakerVisualState();
        return false;
    }

    private static final class WifiPeerAudioState {
        AudioRecord recorder;
        boolean duplexAudioRoutingActive;
        boolean peerWasActive;
        long disconnectedSinceMs;
        long nextDuplexRoutingRetryMs = Long.MIN_VALUE;
    }

    private void resetWifiPeerAudioState(WifiPeerAudioState state, boolean allowDuplex) {
        cleanupWifiPeerAudio(state.recorder, state.duplexAudioRoutingActive, allowDuplex);
        state.recorder = null;
        state.duplexAudioRoutingActive = false;
        state.peerWasActive = false;
        state.disconnectedSinceMs = clockElapsedMs();
        state.nextDuplexRoutingRetryMs = Long.MIN_VALUE;
        wakeWifiDiscoverySocket();
    }

    private void maybeSetupDuplexAudioRouting(WifiPeerAudioState peerState) {
        if (peerState.duplexAudioRoutingActive) return;
        long nowMs = clockElapsedMs();
        if (nowMs < peerState.nextDuplexRoutingRetryMs) return;
        if (setupDuplexAudioRouting()) {
            peerState.duplexAudioRoutingActive = true;
            peerState.nextDuplexRoutingRetryMs = Long.MIN_VALUE;
        } else {
            peerState.nextDuplexRoutingRetryMs = nowMs + DesktopCapture.FOCUS_RETRY_COOLDOWN_MS;
        }
    }

    private void cleanupWifiPeerAudio(AudioRecord recorder, boolean duplexAudioRoutingActive, boolean allowDuplex) {
        clearWifiPlayerRecoveryState();
        if (recorder != null || wifiPlayer != null) {
            releaseWifiRecorder(recorder);
            releaseWifiPlayer();
            setThreadPriorityQuietly(Process.THREAD_PRIORITY_DEFAULT);
        }
        if (duplexAudioRoutingActive) {
            restoreAudioRouting();
        }
        resetSpeakerVisualState();
        if (allowDuplex && !wifiDuplexActive) {
            wifiDuplexActive = true;
            scheduleSpeakerVolumeCacheRefresh();
            notifyWifiDuplexChanged(true);
            refreshForegroundNotification();
        }
        releaseWifiLock();
    }

    void onWifiPeerSeen(InetAddress addr, int advertisedUplinkPort, int gen) {
        if (addr == null || !isSessionActive(gen)) return;
        final boolean hasValidPort = (advertisedUplinkPort >= 1024 && advertisedUplinkPort <= 65535);
        WifiPeerSnapshot current = wifiPeerSnapshot;
        if (current != null
                && current.address.equals(addr)
                && (!hasValidPort || current.uplinkPort == advertisedUplinkPort)) {
            lastWifiPeerSeenMs = clockElapsedMs();
            if (!wifiLockAcquired.get()) {
                acquireWifiLockIfActive(gen);
            }
            if (!connected) {
                notifyConnected(true);
            }
            return;
        }

        boolean wasDisconnected;
        synchronized (wifiPeerMonitor) {
            if (!isSessionActive(gen)) return;
            current = wifiPeerSnapshot;
            wasDisconnected = (current == null);
            int nextPort = hasValidPort
                    ? advertisedUplinkPort
                    : (current != null ? current.uplinkPort : Protocol.UDP_UPLINK_PORT);
            if (current == null || !current.address.equals(addr) || current.uplinkPort != nextPort) {
                wifiPeerSnapshot = new WifiPeerSnapshot(addr, nextPort);
                wifiDownlinkSeqEpoch.incrementAndGet();
            }
            lastWifiPeerSeenMs = clockElapsedMs();
            if (wasDisconnected) {
                wifiPeerMonitor.notifyAll();
            }
        }
        if (!wifiLockAcquired.get()) {
            acquireWifiLockIfActive(gen);
        }
        if (!connected) {
            notifyConnected(true);
        }
    }

    static long nextDiscoveryBackoffMs(long currentIntervalMs) {
        if (currentIntervalMs <= 0L) {
            return WIFI_DISCOVERY_INITIAL_INTERVAL_MS;
        }
        if (currentIntervalMs >= WIFI_DISCOVERY_MAX_INTERVAL_MS) {
            return WIFI_DISCOVERY_MAX_INTERVAL_MS;
        }
        long doubled = currentIntervalMs * 2L;
        return Math.min(WIFI_DISCOVERY_MAX_INTERVAL_MS, doubled);
    }

    private void createAndStartWifiPlayer(int sampleRate, int frameBytes, int gen) {
        int minPlay = AudioTrack.getMinBufferSize(
                sampleRate, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT);
        int playBufBytes = Math.max(minPlay > 0 ? minPlay : frameBytes * 2, frameBytes * 2);
        AudioAttributes attrs = new AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_MEDIA)
                .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH)
                .build();
        AudioFormat playFmt = new AudioFormat.Builder()
                .setSampleRate(sampleRate)
                .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                .setChannelMask(AudioFormat.CHANNEL_OUT_MONO)
                .build();
        AudioTrack player = createWifiAudioTrack(attrs, playFmt, playBufBytes);
        if (player == null || player.getState() != AudioTrack.STATE_INITIALIZED) {
            throw new IllegalStateException("Wi-Fi AudioTrack not initialized");
        }
        wifiTrackLowLatency =
                (player.getPerformanceMode() == AudioTrack.PERFORMANCE_MODE_LOW_LATENCY);
        Log.i(TAG, "Wi-Fi AudioTrack ready: perfMode=" + player.getPerformanceMode()
                + " bufBytes=" + playBufBytes
                + " bufFrames=" + player.getBufferSizeInFrames());
        player.play();
        synchronized (wifiPlayerLock) {
            if (!wifiDuplexActive || !isSessionActive(gen)) {
                wifiTrackLowLatency = false;
                try { player.stop(); } catch (Exception ignored) {}
                try { player.release(); } catch (Exception ignored) {}
                return;
            }
            wifiPlayer = player;
        }
    }

    private void runWifiLoop(final int gen, final boolean allowDuplex, final long sessionControlSeq) {
        final int sampleRate = Protocol.SR_WIFI;
        final int samples = Protocol.frameSamples(sampleRate, Protocol.WIRELESS_FRAME_MS);
        final int frameBytes = samples * 2;
        resetDspForRate(sampleRate, Protocol.WIRELESS_FRAME_MS);
        resetWifiCryptoSession(true);
        clearWifiPlayerRecoveryState();
        wifiPeerSnapshot = null;
        if (wifiDuplexActive != allowDuplex) {
            wifiDuplexActive = allowDuplex;
            if (allowDuplex) {
                scheduleSpeakerVolumeCacheRefresh();
            }
            notifyWifiDuplexChanged(allowDuplex);
            refreshForegroundNotification();
        }
        notifyLocalIp(getWifiNetworkSnapshot(true).localIpv4);

        WifiPeerAudioState peerState = new WifiPeerAudioState();
        DesktopCapture desktop = new DesktopCapture(audioManager, this::clockElapsedMs);
        boolean failureDeferredToControl = false;

        try {
            if (!awaitWifiPskReady(gen)) {
                return;
            }
            try {
                udpUplinkSocket = createUdpUplinkSocket();
                udpDownlinkSocket = createUdpBoundSocket(Protocol.UDP_DOWNLINK_PORT, false, 0, gen);
                udpDiscoverySocket = createUdpBoundSocket(
                        Protocol.UDP_DISCOVERY_PORT, true, wifiDiscoverySocketTimeoutMs, gen);
            } catch (IOException e) {
                Log.e(TAG, "Wi-Fi UDP bind failed: " + e.getMessage());
                if (isSessionActive(gen)) {
                    failSession(gen, BridgeError.NETWORK_BIND_FAILED, true);
                }
                return;
            }

            discoveryThread = new Thread(() -> runWifiDiscoveryLoop(gen), "NomiWiFiDisc");
            discoveryThread.start();

            downlinkThread = new Thread(() -> runWifiDownlinkLoop(gen), "NomiWiFiDown");
            downlinkThread.start();

            // Pre-allocated zero-GC uplink buffers & reusable DatagramPacket
            short[] pcmShorts = new short[samples];
            byte[] pcmScratch = new byte[frameBytes];
            byte[] telemetryPayload = new byte[Protocol.TELEMETRY_PAYLOAD_LEN];
            byte[] presencePayload = new byte[Protocol.PRESENCE_WAKE_PAYLOAD_LEN];
            byte[] doorPayload = new byte[Protocol.DOOR_EVENT_PAYLOAD_LEN];
            byte[] sensorLivePayload = new byte[Protocol.SENSOR_LIVE_PAYLOAD_LEN];
            long lastWifiSensorLiveMs = 0L;
            int maxWireLen = Protocol.WIFI_CRYPTO_HEADER_LEN
                    + Protocol.WIFI_CRYPTO_INNER_HEADER_LEN
                    + frameBytes
                    + Protocol.WIFI_CRYPTO_TAG_LEN;
            byte[] wirePkt = new byte[maxWireLen];
            DatagramPacket audioDp = new DatagramPacket(wirePkt, wirePkt.length);
            DatagramPacket hbDp = new DatagramPacket(wirePkt, Protocol.WIFI_CRYPTO_MIN_PACKET_LEN);

            int seq = 0;
            int battCounter = 0;
            byte battPct = (byte) getBatteryPercent();
            int wifiStartBattPct = battPct & 0xFF;
            long wifiSessionStartMs = 0L;
            long lastTelemetryMs = 0L;
            long wifiTotalFrames = 0L;
            long wifiDtxFrames = 0L;
            int wifiAudioReadErrors = 0;
            int wifiHandshakesAtStart = wifiHandshakeCount.get();
            long lastDtxHbMs = 0L;
            peerState.disconnectedSinceMs = clockElapsedMs();

            while (isSessionActive(gen)) {
                maybeRenewWakeLock(gen);
                WifiPeerSnapshot peer = wifiPeerSnapshot;
                WifiCrypto.Session session = readActiveWifiSession();

                if (peer == null || session == null) {
                    synchronized (wifiPeerMonitor) {
                        peer = wifiPeerSnapshot;
                        session = readActiveWifiSession();
                    }
                }

                if (peer == null || session == null) {
                    if (peerState.peerWasActive
                            || peerState.recorder != null
                            || peerState.duplexAudioRoutingActive
                            || wifiLockAcquired.get()) {
                        desktop.updateFocus(false);
                        resetWifiPeerAudioState(peerState, allowDuplex);
                    }

                    long idleNow = clockElapsedMs();
                    long idleElapsed = idleNow - peerState.disconnectedSinceMs;
                    if (idleElapsed >= wifiIdleTimeoutMs) {
                        Log.i(TAG, "Wi-Fi disconnected idle timeout reached (" + idleElapsed + "ms)");
                        break;
                    }
                    synchronized (wifiPeerMonitor) {
                        WifiCrypto.Session curSess = readActiveWifiSession();
                        if (isSessionActive(gen)
                                && (wifiPeerSnapshot == null || curSess == null)) {
                            long waitMs = computeWifiIdleWaitMs(clockElapsedMs(), peerState.disconnectedSinceMs);
                            if (waitMs <= 0L) {
                                break;
                            }
                            try {
                                wifiPeerMonitor.wait(waitMs);
                            } catch (InterruptedException ignored) {}
                        }
                    }
                    continue;
                }

                peerState.peerWasActive = true;

                // Peer is active: lazily acquire Wi-Fi lock once and initialize audio hardware with retry
                if (!wifiLockAcquired.get()) {
                    acquireWifiLockIfActive(gen);
                }
                boolean duplexNow = allowDuplex && wifiDuplexActive;
                if (peerState.recorder == null) {
                    if (duplexNow) {
                        maybeSetupDuplexAudioRouting(peerState);
                    }
                    resetDspForRate(sampleRate, Protocol.WIRELESS_FRAME_MS);
                    peerState.recorder = createWifiAudioRecord(sampleRate, frameBytes, gen);
                    if (peerState.recorder == null) {
                        Log.e(TAG, "Wi-Fi AudioRecord init failed for " + sampleRate + "Hz");
                        if (isSessionActive(gen)) {
                            failSession(gen, BridgeError.AUDIO_INIT_FAILED, true);
                        }
                        return;
                    }
                    try {
                        if (duplexNow) {
                            createAndStartWifiPlayer(sampleRate, frameBytes, gen);
                        } else {
                            wifiTrackLowLatency = false;
                        }
                        if (!startAndTrackActiveRecorder(peerState.recorder, gen, null)) {
                            return;
                        }
                        wifiSessionStartMs = clockElapsedMs();
                        wifiStartBattPct = getBatteryPercent();
                        lastTelemetryMs = 0L;
                        wifiTotalFrames = 0L;
                        wifiDtxFrames = 0L;
                        wifiAudioReadErrors = 0;
                        wifiHandshakesAtStart = wifiHandshakeCount.get();
                        setThreadPriorityQuietly(Process.THREAD_PRIORITY_URGENT_AUDIO);
                    } catch (RuntimeException e) {
                        Log.e(TAG, "Wi-Fi audio init/start failed: " + e.getMessage());
                        if (isSessionActive(gen)) {
                            failSession(gen, BridgeError.AUDIO_INIT_FAILED, true);
                        }
                        return;
                    }
                } else if (!duplexNow) {
                    peerState.duplexAudioRoutingActive =
                            teardownWifiDuplexPlayback(peerState.duplexAudioRoutingActive);
                    peerState.nextDuplexRoutingRetryMs = Long.MIN_VALUE;
                } else {
                    maybeSetupDuplexAudioRouting(peerState);
                    if (wifiPlayer == null && canCreateWifiPlayer(clockElapsedMs())) {
                        boolean recovering = wifiPlayerRecoveryPending;
                        try {
                            createAndStartWifiPlayer(sampleRate, frameBytes, gen);
                            clearWifiPlayerRecoveryState();
                        } catch (RuntimeException e) {
                            if (recovering) {
                                Log.w(TAG, "Wi-Fi AudioTrack recovery re-init failed: " + e.getMessage());
                                scheduleWifiPlayerRecovery(clockElapsedMs());
                            } else {
                                Log.e(TAG, "Wi-Fi AudioTrack re-init failed: " + e.getMessage());
                                if (isSessionActive(gen)) {
                                    failSession(gen, BridgeError.AUDIO_INIT_FAILED, true);
                                }
                                return;
                            }
                        }
                    }
                }

                desktop.updateFocus(!muted);
                int read = readExactShorts(peerState.recorder, pcmShorts, samples, gen, null);
                if (!isSessionActive(gen)) break;
                if (desktop.needsReopen(read, pcmShorts, Protocol.WIRELESS_FRAME_MS)) {
                    wifiAudioReadErrors++;
                    releaseWifiRecorder(peerState.recorder);
                    peerState.recorder = null;
                    while (isSessionActive(gen) && desktop.callOwnsRoute()) {
                        WifiPeerSnapshot curPeer = wifiPeerSnapshot;
                        WifiCrypto.Session curSession = readActiveWifiSession();
                        if (curPeer == null || !curPeer.address.equals(peer.address) || curSession == null) {
                            break;
                        }
                        peer = curPeer;
                        session = curSession;
                        long tick = clockElapsedMs();
                        if (tick - lastWifiPeerSeenMs > wifiPeerTimeoutMs) break;
                        if (tick - lastDtxHbMs >= DTX_HEARTBEAT_MS) {
                            seq = (seq + 1) & 0xFFFF;
                            boolean hbDuplex = allowDuplex && wifiDuplexActive;
                            byte heartbeatFlags = (byte) ((muted ? Protocol.FLAG_MUTED : 0)
                                    | (hbDuplex ? Protocol.FLAG_DUPLEX : 0));
                            if (!sendEncryptedWifiUplink(session, peer, Protocol.TYPE_HEARTBEAT, heartbeatFlags,
                                    battPct, sampleRate, seq, null, 0, wirePkt, hbDp, true)) break;
                            lastDtxHbMs = tick;
                        }
                        sleepQuietly(100);
                    }
                    desktop.clearRetryCooldown();
                    peerState.nextDuplexRoutingRetryMs = Long.MIN_VALUE;
                    if (!isSessionActive(gen)) break;
                    WifiPeerSnapshot curPeer = wifiPeerSnapshot;
                    WifiCrypto.Session curSession = readActiveWifiSession();
                    if (curPeer == null || !curPeer.address.equals(peer.address) || curSession == null
                            || clockElapsedMs() - lastWifiPeerSeenMs > wifiPeerTimeoutMs) {
                        desktop.updateFocus(false);
                        resetWifiPeerAudioState(peerState, allowDuplex);
                        continue;
                    }
                    peer = curPeer;
                    session = curSession;
                    peerState.recorder = reopenDesktopRecorder(
                            sampleRate, frameBytes, Protocol.WIRELESS_FRAME_MS, gen, null);
                    if (peerState.recorder == null) {
                        if (isSessionActive(gen)) {
                            failureDeferredToControl = deferWifiFailureToControl(
                                    gen,
                                    sessionControlSeq,
                                    BridgeError.AUDIO_INIT_FAILED,
                                    true,
                                    "Wi-Fi AudioRecord reopen exhausted for " + sampleRate + "Hz");
                        }
                        break;
                    }
                    continue;
                }
                if (read <= 0) {
                    if (read < 0) wifiAudioReadErrors++;
                    if (isSessionActive(gen)) {
                        failureDeferredToControl = deferWifiFailureToControl(
                                gen,
                                sessionControlSeq,
                                BridgeError.AUDIO_INIT_FAILED,
                                true,
                                "Wi-Fi AudioRecord unrecoverable read error: " + read);
                    }
                    break;
                }

                if (++battCounter >= 150) {
                    battCounter = 0;
                    battPct = (byte) getBatteryPercent();
                }

                peer = wifiPeerSnapshot;
                session = readActiveWifiSession();
                long now = clockElapsedMs();
                if (peer != null && (session == null
                        || (now - lastWifiPeerSeenMs) > wifiPeerTimeoutMs)) {
                    synchronized (wifiPeerMonitor) {
                        WifiPeerSnapshot curPeer = wifiPeerSnapshot;
                        WifiCrypto.Session curSess = readActiveWifiSession();
                        long seenNow = clockElapsedMs();
                        if (curPeer == peer && (curSess == null
                                || (seenNow - lastWifiPeerSeenMs) > wifiPeerTimeoutMs)) {
                            wifiPeerSnapshot = null;
                            peer = null;
                        } else {
                            peer = curPeer;
                            session = curSess;
                        }
                    }
                    if (peer == null) {
                        resetWifiCryptoSession(true);
                        resetSpeakerVisualState();
                        notifyConnected(false);
                        notifyLevel(0f);
                    }
                }

                if (peer == null || session == null) {
                    // Peer timed out after 6.5s or session closed: immediately release audio hardware & Wi-Fi lock
                    desktop.updateFocus(false);
                    resetWifiPeerAudioState(peerState, allowDuplex);
                    continue;
                }

                duplexNow = allowDuplex && wifiDuplexActive;
                if (!duplexNow) {
                    notifyEchoSuppressed(false);
                    peerState.duplexAudioRoutingActive =
                            teardownWifiDuplexPlayback(peerState.duplexAudioRoutingActive);
                }

                long sinceSpk = now - lastSpkActiveMs;
                boolean echoSuppressedNow = duplexNow && (sinceSpk < 360L);
                notifyEchoSuppressed(echoSuppressedNow);
                byte flags = (byte) ((muted ? Protocol.FLAG_MUTED : 0) | (duplexNow ? Protocol.FLAG_DUPLEX : 0));
                wifiTotalFrames++;

                PresenceLightDetector.Event wakeEvt = pendingPresenceWake.getAndSet(null);
                if (wakeEvt != null) {
                    seq = (seq + 1) & 0xFFFF;
                    Protocol.encodePresenceWakePayload(
                            presencePayload, 0, wakeEvt.reason, wakeEvt.baselineLux, wakeEvt.currentLux);
                    sendEncryptedWifiUplink(
                            session, peer, Protocol.TYPE_PRESENCE_WAKE, flags, battPct, sampleRate, seq,
                            presencePayload, Protocol.PRESENCE_WAKE_PAYLOAD_LEN, wirePkt, hbDp, false);
                }

                BarometerDoorDetector.Event doorEvt = pendingDoorEvent.getAndSet(null);
                if (doorEvt != null) {
                    seq = (seq + 1) & 0xFFFF;
                    Protocol.encodeDoorEventPayload(
                            doorPayload, 0, doorEvt.kind, doorEvt.deltaDeciPa, doorEvt.noiseDeciPa, doorEvt.durationMs);
                    sendEncryptedWifiUplink(
                            session, peer, Protocol.TYPE_DOOR_EVENT, flags, battPct, sampleRate, seq,
                            doorPayload, Protocol.DOOR_EVENT_PAYLOAD_LEN, wirePkt, hbDp, false);
                }

                if (sensorLiveStreamEnabled && (now - lastWifiSensorLiveMs) >= SENSOR_LIVE_INTERVAL_MS) {
                    if (encodeCurrentSensorLivePayload(sensorLivePayload, 0)) {
                        lastWifiSensorLiveMs = now;
                        seq = (seq + 1) & 0xFFFF;
                        sendEncryptedWifiUplink(
                                session, peer, Protocol.TYPE_SENSOR_LIVE, flags, battPct, sampleRate, seq,
                                sensorLivePayload, Protocol.SENSOR_LIVE_PAYLOAD_LEN, wirePkt, hbDp, false);
                    }
                }

                if (muted || echoSuppressedNow) {
                    wifiDtxFrames++;
                    // DTX during mute or speaker echo-interlock: zero radio spam & freeze AGC
                    echoReleaseGain = 0f;
                    if (!muted && echoSuppressedNow) {
                        notifyLevel(readCurrentSpkVis(now));
                    } else {
                        notifyLevel(0f);
                    }
                    if ((now - lastDtxHbMs) >= DTX_HEARTBEAT_MS) {
                        lastDtxHbMs = now;
                        seq = (seq + 1) & 0xFFFF;
                        if (!sendEncryptedWifiUplink(
                                session, peer, Protocol.TYPE_HEARTBEAT, flags, battPct, sampleRate, seq,
                                null, 0, wirePkt, hbDp, true)) {
                            continue;
                        }
                    }
                    if (shouldEmitTelemetry(now, wifiSessionStartMs, lastTelemetryMs)) {
                        lastTelemetryMs = now;
                        seq = (seq + 1) & 0xFFFF;
                        emitWifiTelemetry(
                                session, peer, flags, battPct, sampleRate, seq, duplexNow, echoSuppressedNow,
                                wifiStartBattPct, now - wifiSessionStartMs, wifiAudioReadErrors,
                                wifiTotalFrames, wifiDtxFrames, wifiHandshakesAtStart,
                                telemetryPayload, wirePkt, hbDp);
                    }
                    continue;
                }

                if (echoReleaseGain < 0.99f) {
                    echoReleaseGain = Math.min(1.0f, echoReleaseGain + 0.5f);
                }
                float micVis = processShortsToLeBytes(pcmShorts, samples, pcmScratch, 0, micGain, echoReleaseGain);
                notifyLevel(micVis);

                seq = (seq + 1) & 0xFFFF;
                if (!sendEncryptedWifiUplink(
                        session, peer, Protocol.TYPE_MIC_AUDIO, flags, battPct, sampleRate, seq,
                        pcmScratch, frameBytes, wirePkt, audioDp, true)) {
                    continue;
                }

                if (shouldEmitTelemetry(now, wifiSessionStartMs, lastTelemetryMs)) {
                    lastTelemetryMs = now;
                    seq = (seq + 1) & 0xFFFF;
                    emitWifiTelemetry(
                            session, peer, flags, battPct, sampleRate, seq, duplexNow, false,
                            wifiStartBattPct, now - wifiSessionStartMs, wifiAudioReadErrors,
                            wifiTotalFrames, wifiDtxFrames, wifiHandshakesAtStart,
                            telemetryPayload, wirePkt, hbDp);
                }
            }
        } catch (Exception e) {
            Log.e(TAG, "Wi-Fi loop error: " + e.getMessage());
            if (isSessionActive(gen)) {
                failSession(gen, BridgeError.AUDIO_INIT_FAILED, true);
            }
        } finally {
            setThreadPriorityQuietly(Process.THREAD_PRIORITY_DEFAULT);
            desktop.updateFocus(false);
            releaseWifiRecorder(peerState.recorder);
            releaseWifiPlayer();
            if (peerState.duplexAudioRoutingActive) {
                restoreAudioRouting();
            }
            releaseWifiLock();
            if (!failureDeferredToControl) {
                cleanupOnWorkerExit(gen);
            }
        }
    }

    WifiCrypto.Session readActiveWifiSession() {
        WifiCrypto.Session session = wifiCryptoSession;
        while (session != null && session.isClosed()) {
            WifiCrypto.Session latest = wifiCryptoSession;
            if (latest == session) {
                return null;
            }
            session = latest;
        }
        return session;
    }

    private void resetWifiSessionOnEncryptFailure(WifiCrypto.Session failedSession) {
        if (wifiCryptoSession != failedSession) {
            return;
        }
        synchronized (wifiPeerMonitor) {
            if (wifiCryptoSession != failedSession) {
                return;
            }
            wifiPeerSnapshot = null;
        }
        resetWifiCryptoSession(true);
        notifyConnected(false);
    }

    private boolean sendEncryptedWifiUplink(
            WifiCrypto.Session session,
            WifiPeerSnapshot peer,
            byte packetType,
            byte flags,
            byte battPct,
            int sampleRate,
            int seq,
            byte[] payload,
            int payloadLen,
            byte[] wirePkt,
            DatagramPacket dp,
            boolean resetOnEncryptFailure) {
        int wireLen = session.encryptUplink(
                packetType,
                flags,
                battPct,
                (byte) (sampleRate / 1000),
                seq,
                payload,
                0,
                payloadLen,
                wirePkt);
        if (wireLen < 0) {
            WifiCrypto.Session current = readActiveWifiSession();
            if (current != null && current != session) {
                WifiPeerSnapshot latestPeer = wifiPeerSnapshot;
                if (latestPeer != null) {
                    peer = latestPeer;
                }
                wireLen = current.encryptUplink(
                        packetType,
                        flags,
                        battPct,
                        (byte) (sampleRate / 1000),
                        seq,
                        payload,
                        0,
                        payloadLen,
                        wirePkt);
                session = current;
            }
            if (wireLen < 0) {
                if (resetOnEncryptFailure) {
                    resetWifiSessionOnEncryptFailure(session);
                }
                return false;
            }
        }
        if (wireLen > 0) {
            dp.setData(wirePkt, 0, wireLen);
            dp.setAddress(peer.address);
            dp.setPort(peer.uplinkPort);
            try {
                DatagramSocket uplink = udpUplinkSocket;
                if (uplink != null) uplink.send(dp);
            } catch (IOException ignored) {}
        }
        return true;
    }

    private void emitWifiTelemetry(
            WifiCrypto.Session session,
            WifiPeerSnapshot peer,
            byte flags,
            byte battPct,
            int sampleRate,
            int seq,
            boolean duplexNow,
            boolean echoSuppressed,
            int wifiStartBattPct,
            long sessionElapsedMs,
            int wifiAudioReadErrors,
            long wifiTotalFrames,
            long wifiDtxFrames,
            int wifiHandshakesAtStart,
            byte[] telemetryPayload,
            byte[] wirePkt,
            DatagramPacket hbDp) {
        int underruns = readWifiPlayerUnderruns();
        int rehandshakes = Math.max(0, wifiHandshakeCount.get() - wifiHandshakesAtStart);
        encodeSessionTelemetry(
                telemetryPayload, 0, currentMode, muted, duplexNow,
                wifiTrackLowLatency, echoSuppressed, battPct & 0xFF, wifiStartBattPct,
                sampleRate, sessionElapsedMs, wifiAudioReadErrors, underruns,
                wifiTotalFrames, wifiDtxFrames, rehandshakes);
        sendEncryptedWifiUplink(
                session, peer, Protocol.TYPE_TELEMETRY, flags, battPct, sampleRate, seq,
                telemetryPayload, Protocol.TELEMETRY_PAYLOAD_LEN, wirePkt, hbDp, false);
    }

    float readCurrentSpkVis(long nowMs) {
        float vis = lastSpkVis;
        if (vis == 0f) {
            return 0f;
        }
        long lastAudio = lastSpkAudioMs;
        if (lastAudio <= 0L || (nowMs - lastAudio) > SPK_VIS_STALE_MS) {
            lastSpkVis = 0f;
            return 0f;
        }
        return vis;
    }

    long computeWifiIdleWaitMs(long nowMs, long disconnectedSinceMs) {
        long remainingIdle = wifiIdleTimeoutMs - (nowMs - disconnectedSinceMs);
        if (remainingIdle <= 0L) {
            return 0L;
        }
        long remainingWakeRenew = computeRemainingWakeLockRenewMs(nowMs);
        long deadlineMs = Math.min(remainingIdle, remainingWakeRenew);
        if (wifiIdlePollMs > 0L && wifiIdlePollMs < deadlineMs) {
            deadlineMs = wifiIdlePollMs;
        }
        return Math.max(1L, deadlineMs);
    }

    boolean recordWifiHmacMismatch(String sourceIp, long nowMs) {
        if (sourceIp == null || sourceIp.isEmpty()) {
            return false;
        }
        boolean active;
        synchronized (wifiMismatchLock) {
            pruneExpiredWifiMismatchesLocked(nowMs);
            MismatchPeerEntry entry = wifiMismatchPeers.get(sourceIp);
            if (entry != null) {
                if (nowMs >= entry.lastMismatchMs && (nowMs - entry.lastMismatchMs) <= WIFI_KEY_MISMATCH_WINDOW_MS) {
                    entry.activeUntilMs = nowMs + wifiKeyMismatchExpireMs;
                }
                entry.lastMismatchMs = nowMs;
            } else {
                if (wifiMismatchPeers.size() >= WIFI_KEY_MISMATCH_MAX_PEERS) {
                    String oldestKey = null;
                    long oldestMs = Long.MAX_VALUE;
                    for (Map.Entry<String, MismatchPeerEntry> e : wifiMismatchPeers.entrySet()) {
                        if (e.getValue().lastMismatchMs < oldestMs) {
                            oldestMs = e.getValue().lastMismatchMs;
                            oldestKey = e.getKey();
                        }
                    }
                    if (oldestKey != null) {
                        wifiMismatchPeers.remove(oldestKey);
                    }
                }
                MismatchPeerEntry created = new MismatchPeerEntry();
                created.lastMismatchMs = nowMs;
                created.activeUntilMs = 0L;
                wifiMismatchPeers.put(sourceIp, created);
            }
            wifiMismatchPeersNonEmpty = !wifiMismatchPeers.isEmpty();
            active = hasActiveWifiMismatchLocked(nowMs);
        }
        return active;
    }

    boolean expireWifiHmacMismatchIfNeeded(long nowMs) {
        if (!wifiMismatchPeersNonEmpty) {
            if (wifiKeyMismatchHintActive) {
                notifyWifiKeyMismatchHint(false);
                return true;
            }
            return false;
        }
        boolean stillActive;
        synchronized (wifiMismatchLock) {
            pruneExpiredWifiMismatchesLocked(nowMs);
            wifiMismatchPeersNonEmpty = !wifiMismatchPeers.isEmpty();
            stillActive = hasActiveWifiMismatchLocked(nowMs);
        }
        if (!stillActive && wifiKeyMismatchHintActive) {
            notifyWifiKeyMismatchHint(false);
            return true;
        }
        return false;
    }

    private long computeNextWifiMismatchExpiryRemainingMs(long nowMs) {
        if (!wifiMismatchPeersNonEmpty) {
            return Long.MAX_VALUE;
        }
        long earliest = Long.MAX_VALUE;
        synchronized (wifiMismatchLock) {
            for (MismatchPeerEntry e : wifiMismatchPeers.values()) {
                if (e.activeUntilMs > nowMs && e.activeUntilMs < earliest) {
                    earliest = e.activeUntilMs;
                }
            }
        }
        return (earliest == Long.MAX_VALUE) ? Long.MAX_VALUE : Math.max(1L, earliest - nowMs);
    }

    int computeWifiDiscoveryTimeoutMs(
            boolean disconnected,
            long nowMs,
            long lastHelloMs,
            long helloIntervalMs,
            boolean hasBroadcastSinceDisconnect) {
        long capMs = Math.max(1, wifiDiscoverySocketTimeoutMs);
        long targetMs = capMs;
        if (disconnected) {
            if (!hasBroadcastSinceDisconnect) {
                targetMs = 1L;
            } else {
                long nextBroadcastAt = lastHelloMs + helloIntervalMs;
                long untilBroadcast = Math.max(1L, nextBroadcastAt - nowMs);
                targetMs = Math.min(targetMs, untilBroadcast);
            }
        }
        long untilMismatchExpiry = computeNextWifiMismatchExpiryRemainingMs(nowMs);
        if (untilMismatchExpiry < targetMs) {
            targetMs = untilMismatchExpiry;
        }
        return (int) Math.max(1L, Math.min(Integer.MAX_VALUE, targetMs));
    }

    private void wakeWifiDiscoverySocket() {
        DatagramSocket discSock = udpDiscoverySocket;
        if (discSock == null || discSock.isClosed()) {
            return;
        }
        int port = discSock.getLocalPort();
        if (port <= 0) {
            return;
        }
        DatagramSocket sender = udpUplinkSocket;
        if (sender == null || sender.isClosed()) {
            sender = discSock;
        }
        try {
            byte[] wake = new byte[]{0};
            sender.send(new DatagramPacket(wake, wake.length, InetAddress.getLoopbackAddress(), port));
        } catch (Exception ignored) {}
    }

    private void pruneExpiredWifiMismatchesLocked(long nowMs) {
        Iterator<Map.Entry<String, MismatchPeerEntry>> it = wifiMismatchPeers.entrySet().iterator();
        while (it.hasNext()) {
            MismatchPeerEntry e = it.next().getValue();
            boolean active = e.activeUntilMs > nowMs;
            boolean recent = nowMs >= e.lastMismatchMs && (nowMs - e.lastMismatchMs) <= WIFI_KEY_MISMATCH_WINDOW_MS;
            if (!active && !recent) {
                it.remove();
            }
        }
    }

    private boolean hasActiveWifiMismatchLocked(long nowMs) {
        for (MismatchPeerEntry e : wifiMismatchPeers.values()) {
            if (e.activeUntilMs > nowMs) {
                return true;
            }
        }
        return false;
    }

    void resetWifiHmacMismatch() {
        synchronized (wifiMismatchLock) {
            wifiMismatchPeers.clear();
            wifiMismatchPeersNonEmpty = false;
        }
        if (wifiKeyMismatchHintActive) {
            notifyWifiKeyMismatchHint(false);
        }
    }

    private void runWifiDiscoveryLoop(final int gen) {
        byte[] rxBuf = new byte[512];
        DatagramPacket rx = new DatagramPacket(rxBuf, rxBuf.length);
        long lastHelloMs = 0L;
        long lastConnectedProbeReplyMs = Long.MIN_VALUE;
        long helloIntervalMs = WIFI_DISCOVERY_INITIAL_INTERVAL_MS;
        boolean hasBroadcastSinceDisconnect = false;
        int lastAppliedTimeoutMs = -1;
        resetWifiHmacMismatch();
        while (isSessionActive(gen)) {
            long loopNow = clockElapsedMs();
            expireWifiHmacMismatchIfNeeded(loopNow);
            // Stop ALL discovery broadcasts once connected! Only broadcast while disconnected.
            boolean disconnected = (wifiPeerSnapshot == null);
            if (disconnected) {
                lastConnectedProbeReplyMs = Long.MIN_VALUE;
                if (!hasBroadcastSinceDisconnect || (loopNow - lastHelloMs) >= helloIntervalMs) {
                    lastHelloMs = loopNow;
                    String ip = getWifiNetworkSnapshot(false).localIpv4;
                    if (!ip.equals(localWifiIp)) {
                        notifyLocalIp(ip);
                    }
                    sendDiscoveryBroadcast();
                    if (hasBroadcastSinceDisconnect) {
                        helloIntervalMs = nextDiscoveryBackoffMs(helloIntervalMs);
                    } else {
                        hasBroadcastSinceDisconnect = true;
                        helloIntervalMs = WIFI_DISCOVERY_INITIAL_INTERVAL_MS;
                    }
                }
            } else {
                hasBroadcastSinceDisconnect = false;
                helloIntervalMs = WIFI_DISCOVERY_INITIAL_INTERVAL_MS;
            }
            DatagramSocket discSock = udpDiscoverySocket;
            if (discSock == null) break;
            try {
                int timeoutMs = computeWifiDiscoveryTimeoutMs(
                        disconnected, clockElapsedMs(), lastHelloMs, helloIntervalMs, hasBroadcastSinceDisconnect);
                if (timeoutMs != lastAppliedTimeoutMs) {
                    discSock.setSoTimeout(timeoutMs);
                    lastAppliedTimeoutMs = timeoutMs;
                }
                rx.setLength(rxBuf.length);
                discSock.receive(rx);
                String msg = new String(rx.getData(), 0, rx.getLength(), StandardCharsets.UTF_8);
                if (msg.startsWith(Protocol.DISCOVER_PC_PREFIX)) {
                    WifiPeerSnapshot lockedPeer = wifiPeerSnapshot;
                    if (lockedPeer != null && !lockedPeer.address.equals(rx.getAddress())) {
                        // Peer-IP locked while connected: reject discovery packets from other hosts
                        continue;
                    }
                    final byte[] psk;
                    final long pskAttemptId;
                    final byte[] watchNonce;
                    synchronized (wifiCryptoLock) {
                        if (pendingWifiPsk != null
                                && pendingWifiPsk.length == Protocol.WIFI_CRYPTO_KEY_LEN
                                && pendingWifiPairingAttemptId > 0L) {
                            psk = pendingWifiPsk;
                            pskAttemptId = pendingWifiPairingAttemptId;
                        } else {
                            psk = wifiPsk;
                            pskAttemptId = 0L;
                        }
                        watchNonce = wifiWatchNonce;
                    }
                    if (psk == null || watchNonce == null) {
                        continue;
                    }
                    WifiCrypto.PcHelloVerification ver = WifiCrypto.verifyPcHello(msg, psk, watchNonce);
                    if (ver.status == WifiCrypto.PcHelloStatus.HMAC_MISMATCH) {
                        if (lockedPeer == null && rx.getAddress() != null) {
                            String sourceIp = rx.getAddress().getHostAddress();
                            if (recordWifiHmacMismatch(sourceIp, clockElapsedMs()) && !wifiKeyMismatchHintActive) {
                                Log.w(TAG, "Repeated Wi-Fi discovery HMAC mismatch from " + sourceIp
                                        + " (non-blocking diagnostic hint)");
                                notifyWifiKeyMismatchHint(true);
                                if (pskAttemptId > 0L) {
                                    notifyWifiPairingKeyMismatch(pskAttemptId);
                                }
                            }
                        }
                        continue;
                    }
                    if (ver.status != WifiCrypto.PcHelloStatus.OK || ver.result == null) {
                        continue;
                    }
                    resetWifiHmacMismatch();
                    WifiCrypto.PcHelloResult hs = ver.result;
                    if (!hs.hasPairAuth) {
                        long probeNowMs = Long.MIN_VALUE;
                        if (lockedPeer != null) {
                            final boolean sameSession;
                            synchronized (wifiCryptoLock) {
                                sameSession = wifiCryptoSession != null
                                        && !wifiCryptoSession.isClosed()
                                        && wifiActivePcNonce != null
                                        && MessageDigest.isEqual(wifiActivePcNonce, hs.pcNonce);
                            }
                            if (sameSession) {
                                continue;
                            }
                            probeNowMs = clockElapsedMs();
                            if (lastConnectedProbeReplyMs != Long.MIN_VALUE
                                    && probeNowMs >= lastConnectedProbeReplyMs
                                    && (probeNowMs - lastConnectedProbeReplyMs)
                                            < WIFI_CONNECTED_PROBE_REPLY_COOLDOWN_MS) {
                                continue;
                            }
                        }
                        // Authenticated unsolicited PC probe: unicast our watch hello so PC completes pairAuth
                        try {
                            String hello = WifiCrypto.buildWatchHello(psk, getBatteryPercent(), watchNonce);
                            byte[] helloBytes = hello.getBytes(StandardCharsets.UTF_8);
                            int replyPort = (rx.getPort() > 0) ? rx.getPort() : Protocol.UDP_DISCOVERY_PORT;
                            discSock.send(new DatagramPacket(helloBytes, helloBytes.length, rx.getAddress(), replyPort));
                            if (lockedPeer != null) {
                                lastConnectedProbeReplyMs = probeNowMs;
                            }
                        } catch (Exception ignored) {}
                        continue;
                    }
                    long confirmedPairingAttemptId = 0L;
                    boolean sessionRotated = false;
                    synchronized (wifiCryptoLock) {
                        byte[] activePsk;
                        long activeAttemptId;
                        if (pendingWifiPsk != null
                                && pendingWifiPsk.length == Protocol.WIFI_CRYPTO_KEY_LEN
                                && pendingWifiPairingAttemptId > 0L) {
                            activePsk = pendingWifiPsk;
                            activeAttemptId = pendingWifiPairingAttemptId;
                        } else {
                            activePsk = wifiPsk;
                            activeAttemptId = 0L;
                        }
                        if (psk != activePsk || pskAttemptId != activeAttemptId || watchNonce != wifiWatchNonce) {
                            continue;
                        }
                        boolean sameSession = wifiCryptoSession != null
                                && !wifiCryptoSession.isClosed()
                                && wifiActivePcNonce != null
                                && MessageDigest.isEqual(wifiActivePcNonce, hs.pcNonce);
                        if (!sameSession) {
                            WifiCrypto.Session prev = wifiCryptoSession;
                            wifiCryptoSession = new WifiCrypto.Session(psk, watchNonce, hs.pcNonce);
                            wifiActivePcNonce = Arrays.copyOf(hs.pcNonce, hs.pcNonce.length);
                            wifiDownlinkSeqEpoch.incrementAndGet();
                            wifiHandshakeCount.incrementAndGet();
                            sessionRotated = true;
                            if (prev != null) {
                                prev.close();
                            }
                        }
                        if (pskAttemptId > 0L) {
                            confirmedPairingAttemptId = pskAttemptId;
                        }
                    }
                    if (sessionRotated) {
                        lastConnectedProbeReplyMs = Long.MIN_VALUE;
                    }
                    onWifiPeerSeen(rx.getAddress(), hs.uplinkPort, gen);
                    if (confirmedPairingAttemptId > 0L && isSessionActive(gen)) {
                        notifyWifiPairingHandshakeConfirmed(confirmedPairingAttemptId);
                    }
                }
            } catch (SocketTimeoutException ignored) {
            } catch (IOException e) {
                if (!isSessionActive(gen)) break;
            }
        }
    }

    void sendDiscoveryBroadcast() {
        DatagramSocket sock = udpDiscoverySocket;
        if (sock == null) return;
        byte[] psk = getActiveWifiPsk();
        byte[] watchNonce = wifiWatchNonce;
        if (psk == null || psk.length != Protocol.WIFI_CRYPTO_KEY_LEN
                || watchNonce == null || watchNonce.length != Protocol.WIFI_CRYPTO_HS_NONCE_LEN) {
            return;
        }
        String payload = WifiCrypto.buildWatchHello(psk, getBatteryPercent(), watchNonce);
        byte[] data = payload.getBytes(StandardCharsets.UTF_8);
        DatagramPacket packet = new DatagramPacket(data, data.length);
        boolean sendFailed = false;

        InetAddress globalBcast = GLOBAL_BROADCAST_ADDRESS;
        if (globalBcast != null) {
            packet.setAddress(globalBcast);
            packet.setPort(Protocol.UDP_DISCOVERY_PORT);
            try {
                sock.send(packet);
            } catch (IOException e) {
                sendFailed = true;
            } catch (Exception ignored) {}
        }

        WifiNetworkSnapshot snapshot = getWifiNetworkSnapshot(false);
        List<InetAddress> broadcastAddresses = snapshot.broadcastAddresses;
        for (int i = 0; i < broadcastAddresses.size(); i++) {
            InetAddress bcast = broadcastAddresses.get(i);
            if (bcast == null || (globalBcast != null && globalBcast.equals(bcast))) {
                continue;
            }
            packet.setAddress(bcast);
            packet.setPort(Protocol.UDP_DISCOVERY_PORT);
            try {
                sock.send(packet);
            } catch (IOException e) {
                sendFailed = true;
            } catch (Exception ignored) {}
        }

        if (sendFailed) {
            invalidateWifiNetworkSnapshot();
        }
    }

    static final class WifiDownlinkSeqFilter {
        private WifiCrypto.Session lastSession;
        private long lastEpoch = -1L;
        private int lastSeq = -1;

        boolean accept(WifiCrypto.Session session, long epoch, int seq) {
            if (session != lastSession || epoch != lastEpoch) {
                lastSession = session;
                lastEpoch = epoch;
                lastSeq = -1;
            }
            if (lastSeq >= 0) {
                int diff = (short) (seq - lastSeq);
                if (diff <= 0 && diff > -64) {
                    return false;
                }
            }
            lastSeq = seq;
            return true;
        }

        int getLastSeq() {
            return lastSeq;
        }
    }

    int writeWifiSpeakerFrame(AudioTrack activePlayer, byte[] pcm, int offset, int pcmLen, long nowMs) {
        int written;
        boolean fatalError = false;
        // Never hold wifiPlayerLock across AudioTrack.write so releaseWifiPlayer() can stop() immediately
        try {
            written = activePlayer.write(pcm, offset, pcmLen, AudioTrack.WRITE_NON_BLOCKING);
            if (written == AudioTrack.ERROR_DEAD_OBJECT) {
                fatalError = true;
            }
        } catch (IllegalStateException e) {
            written = AudioTrack.ERROR_INVALID_OPERATION;
            fatalError = true;
        }

        if (written > 0) {
            float spkRms = computeSpkRms(pcm, offset, pcmLen);
            lastSpkVis = spkRms > 0.015f
                    ? Math.min(1.0f, (float) Math.sqrt((spkRms - 0.015f) / 0.14f))
                    : 0f;
            long afterWriteMs = clockElapsedMs();
            long activeMs = Math.max(nowMs, afterWriteMs);
            lastSpkAudioMs = activeMs;
            if (spkRms > 0.012f) {
                lastSpkActiveMs = activeMs;
            }
        } else {
            lastSpkVis = 0f;
            if (fatalError) {
                Log.w(TAG, "Wi-Fi AudioTrack write failed (written=" + written + "), releasing for recovery");
                // Record recovery cooldown before clearing wifiPlayer so runWifiLoop always observes it
                scheduleWifiPlayerRecovery(nowMs);
                releaseWifiPlayerIfMatch(activePlayer);
            }
        }
        return written;
    }

    private void runWifiDownlinkLoop(final int gen) {
        if (currentMode == Mode.WIFI) {
            setThreadPriorityQuietly(Process.THREAD_PRIORITY_URGENT_AUDIO);
        }
        byte[] rxBuf = new byte[2048];
        DatagramPacket rx = new DatagramPacket(rxBuf, rxBuf.length);
        WifiCrypto.DecryptedPacket decrypted = new WifiCrypto.DecryptedPacket(2048);
        WifiDownlinkSeqFilter seqFilter = new WifiDownlinkSeqFilter();

        while (isSessionActive(gen)) {
            DatagramSocket downSock = udpDownlinkSocket;
            if (downSock == null) break;
            try {
                rx.setLength(rxBuf.length);
                downSock.receive(rx);
                int len = rx.getLength();
                if (len < Protocol.WIFI_CRYPTO_MIN_PACKET_LEN) continue;

                WifiPeerSnapshot lockedPeer = wifiPeerSnapshot;
                if (lockedPeer == null || !lockedPeer.address.equals(rx.getAddress())) {
                    // Reject downlink packets when unpaired/disconnected or from a mismatched IP
                    continue;
                }
                WifiCrypto.Session session = readActiveWifiSession();
                if (session == null) {
                    continue;
                }
                if (!session.decryptDownlink(rxBuf, len, decrypted)) {
                    // Reject and drop unencrypted, malformed, replayed, or tag-failing datagrams
                    continue;
                }

                onWifiPeerSeen(rx.getAddress(), -1, gen);
                long nowMs = clockElapsedMs();

                byte type = decrypted.type;
                byte flags = decrypted.flags;
                int seq = decrypted.seq;

                if (type == Protocol.TYPE_SPK_AUDIO && decrypted.payloadLen > 0) {
                    AudioTrack activePlayer = wifiPlayer;
                    if (!wifiDuplexActive || activePlayer == null) {
                        // Wi-Fi mic-only mode or player not ready: never play speaker audio or trigger echo interlock
                        continue;
                    }
                    // Drop duplicate or out-of-order stale UDP audio packets within the same session/epoch
                    if (!seqFilter.accept(session, wifiDownlinkSeqEpoch.get(), seq)) {
                        continue;
                    }

                    writeWifiSpeakerFrame(activePlayer, decrypted.payload, 0, decrypted.payloadLen, nowMs);
                } else if (type == Protocol.TYPE_CTRL) {
                    handleControlFlags(flags);
                } else if (type == Protocol.TYPE_DESK_ALERT && decrypted.payloadLen >= Protocol.DESK_ALERT_HEADER_LEN) {
                    handleDeskAlertPayload(decrypted.payload, 0, decrypted.payloadLen);
                } else if (type == Protocol.TYPE_ACOUSTIC_CMD && decrypted.payloadLen >= Protocol.ACOUSTIC_CMD_PAYLOAD_LEN) {
                    handleAcousticCmdPayload(decrypted.payload, 0, decrypted.payloadLen, false);
                } else if (type == Protocol.TYPE_HEARTBEAT) {
                    if (nowMs - lastSpkAudioMs > SPK_VIS_STALE_MS) {
                        lastSpkVis = 0f;
                    }
                }
            } catch (SocketTimeoutException ignored) {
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

    synchronized boolean setupDuplexAudioRouting() {
        if (audioManager == null) return false;
        if (savedAudioMode != null) return true;
        try {
            int mode = audioManager.getMode();
            if (mode == AudioManager.MODE_IN_CALL
                    || mode == AudioManager.MODE_RINGTONE
                    || mode == AudioManager.MODE_IN_COMMUNICATION) {
                return false;
            }
            savedSpeakerphone = audioManager.isSpeakerphoneOn();
            audioManager.setMode(AudioManager.MODE_NORMAL);
            savedAudioMode = mode;
            return true;
        } catch (Exception e) {
            Log.w(TAG, "Audio routing error: " + e.getMessage());
            return false;
        }
    }

    private synchronized void restoreAudioRouting() {
        if (audioManager == null || savedAudioMode == null) return;
        int previous = savedAudioMode;
        savedAudioMode = null;
        try {
            // Another owner (for example Telecom) may have taken over.
            if (audioManager.getMode() != AudioManager.MODE_NORMAL) return;
            audioManager.setSpeakerphoneOn(savedSpeakerphone);
            audioManager.setMode(previous);
        } catch (Exception ignored) {}
    }

    AudioRecord instantiateAudioRecord(int audioSource, int sampleRate, int bufSize) {
        return new AudioRecord(
                audioSource,
                sampleRate,
                AudioFormat.CHANNEL_IN_MONO,
                AudioFormat.ENCODING_PCM_16BIT,
                bufSize);
    }

    int getMinAudioRecordBufferSize(int sampleRate) {
        return AudioRecord.getMinBufferSize(
                sampleRate, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT);
    }

    /**
     * Shared AudioRecord initialization helper with STATE_INITIALIZED validation,
     * up to 3 retry attempts, and MediaRecorder.AudioSource.DEFAULT fallback.
     */
    AudioRecord createAudioRecordWithRetry(
            int sampleRate, int frameBytes, int gen, AtomicBoolean sessionAlive) {
        int minBuf = getMinAudioRecordBufferSize(sampleRate);
        // Generous kernel overrun cushion (~160 ms USB / ~320 ms wireless) with zero added latency
        // because readExactShorts() still drains each 10ms/20ms frame immediately as it arrives.
        int bufSize = Math.max(minBuf > 0 ? minBuf * 4 : frameBytes * 16, frameBytes * 16);
        long sessionToken = getCurrentThreadUsbSessionToken();
        for (int attempt = 0; attempt < 3 && isStreamSessionAlive(gen, sessionAlive, sessionToken); attempt++) {
            AudioRecord candidate = null;
            if (preferUnprocessedMic && sampleRate == Protocol.SR_USB) {
                candidate = tryInstantiateInitializedAudioRecord(
                        MediaRecorder.AudioSource.UNPROCESSED, "UNPROCESSED", sampleRate, bufSize, attempt);
            }
            if (candidate == null) {
                candidate = tryInstantiateInitializedAudioRecord(
                        MediaRecorder.AudioSource.MIC, "MIC", sampleRate, bufSize, attempt);
            }
            if (candidate == null) {
                candidate = tryInstantiateInitializedAudioRecord(
                        MediaRecorder.AudioSource.DEFAULT, "DEFAULT", sampleRate, bufSize, attempt);
            }
            if (candidate != null) {
                return candidate;
            }
            if (attempt < 2) {
                if (!sleepInterruptibly(120)) {
                    return null;
                }
            }
        }
        return null;
    }

    private AudioRecord tryInstantiateInitializedAudioRecord(
            int audioSource, String sourceLabel, int sampleRate, int bufSize, int attempt) {
        AudioRecord candidate = null;
        try {
            candidate = instantiateAudioRecord(audioSource, sampleRate, bufSize);
        } catch (RuntimeException e) {
            Log.w(TAG, "AudioRecord(" + sourceLabel + ") attempt " + (attempt + 1) + " threw: " + e.getMessage());
        }
        if (candidate != null && candidate.getState() == AudioRecord.STATE_INITIALIZED) {
            return candidate;
        }
        if (candidate != null) {
            try { candidate.release(); } catch (Exception ignored) {}
        }
        return null;
    }

    private DatagramSocket bindDatagramSocketWithRetry(
            int port, int soTimeoutMs, boolean broadcast, int gen) throws IOException {
        IOException lastErr = null;
        for (int attempt = 0; attempt < 3 && isSessionActive(gen); attempt++) {
            DatagramSocket sock = null;
            try {
                sock = new DatagramSocket(null);
                sock.setReuseAddress(true);
                sock.bind(new InetSocketAddress(port));
                if (broadcast) {
                    sock.setBroadcast(true);
                }
                sock.setSoTimeout(soTimeoutMs);
                return sock;
            } catch (IOException e) {
                closeQuietly(sock);
                lastErr = e;
                Log.w(TAG, "UDP bind port " + port + " attempt " + (attempt + 1) + " failed: " + e.getMessage());
                if (attempt < 2 && isSessionActive(gen)) {
                    sleepQuietly(120);
                }
            }
        }
        throw (lastErr != null) ? lastErr : new IOException("UDP bind cancelled on port " + port);
    }

    AudioTrack createWifiAudioTrack(AudioAttributes attrs, AudioFormat format, int bufferSizeInBytes) {
        AudioTrack track = null;
        try {
            track = buildStreamingAudioTrack(attrs, format, bufferSizeInBytes, AudioTrack.PERFORMANCE_MODE_LOW_LATENCY);
            if (track.getState() == AudioTrack.STATE_INITIALIZED) {
                return track;
            }
            Log.w(TAG, "Low-latency AudioTrack not initialized (state=" + track.getState()
                    + "), falling back to PERFORMANCE_MODE_NONE");
        } catch (RuntimeException e) {
            Log.w(TAG, "Low-latency AudioTrack failed (" + e.getMessage()
                    + "), falling back to PERFORMANCE_MODE_NONE");
        }
        if (track != null) {
            try { track.release(); } catch (Exception ignored) {}
        }

        AudioTrack fallback = buildStreamingAudioTrack(
                attrs, format, bufferSizeInBytes, AudioTrack.PERFORMANCE_MODE_NONE);
        int fallbackState = fallback.getState();
        if (fallbackState != AudioTrack.STATE_INITIALIZED) {
            try { fallback.release(); } catch (Exception ignored) {}
            throw new IllegalStateException("AudioTrack init failed (state=" + fallbackState + ")");
        }
        return fallback;
    }

    private AudioTrack buildStreamingAudioTrack(
            AudioAttributes attrs, AudioFormat format, int bufferSizeInBytes, int performanceMode) {
        return new AudioTrack.Builder()
                .setAudioAttributes(attrs)
                .setAudioFormat(format)
                .setBufferSizeInBytes(bufferSizeInBytes)
                .setTransferMode(AudioTrack.MODE_STREAM)
                .setSessionId(AudioManager.AUDIO_SESSION_ID_GENERATE)
                .setPerformanceMode(performanceMode)
                .build();
    }

    private void notifyWifiDuplexChanged(boolean duplexActive) {
        BridgeCallback cb = callback;
        if (cb != null) {
            cb.onWifiDuplexChanged(duplexActive);
        }
    }

    private void handleControlFlags(int flags) {
        boolean remoteMute = (flags & Protocol.FLAG_MUTED) != 0;
        if (remoteMute != muted) {
            setMuted(remoteMute);
        }
        if (currentMode == Mode.WIFI) {
            boolean remoteDuplex = (flags & Protocol.FLAG_DUPLEX) != 0;
            if (remoteDuplex != wifiDuplexActive) {
                wifiDuplexActive = remoteDuplex;
                if (remoteDuplex) {
                    scheduleSpeakerVolumeCacheRefresh();
                } else {
                    resetSpeakerVisualState();
                    releaseWifiPlayer();
                }
                notifyWifiDuplexChanged(remoteDuplex);
                refreshForegroundNotification();
            }
        }
    }

    // Owned by one streaming worker. Focus is advisory. Never change system
    // DND, ringer, routing or volume, or try to take focus back during a call.
    static final class DesktopCapture {
        static final long FOCUS_RETRY_COOLDOWN_MS = 1000L;

        private final AudioManager manager;
        private final LongSupplier clockMs;
        private final Object focusLock = new Object();
        private AudioFocusRequest request;
        private volatile boolean requested;
        private volatile boolean hasFocusState;
        private boolean focusLostOrFailed;
        private long nextFocusRetryMs = Long.MIN_VALUE;
        private final AtomicBoolean resumed = new AtomicBoolean();
        private int checkSilenceMs;
        private int attempts;

        DesktopCapture(AudioManager manager) {
            this(manager, SystemClock::elapsedRealtime);
        }

        DesktopCapture(AudioManager manager, LongSupplier clockMs) {
            this.manager = manager;
            this.clockMs = clockMs;
        }

        boolean isFocusRequested() {
            synchronized (focusLock) {
                return requested;
            }
        }

        void clearRetryCooldown() {
            synchronized (focusLock) {
                nextFocusRetryMs = Long.MIN_VALUE;
            }
        }

        private void onFocusChange(AudioFocusRequest source, int change) {
            synchronized (focusLock) {
                if (source != null && request != source) {
                    return;
                }
                if (change == AudioManager.AUDIOFOCUS_GAIN) {
                    focusLostOrFailed = false;
                    resumed.set(true);
                    hasFocusState = true;
                } else if (change == AudioManager.AUDIOFOCUS_LOSS) {
                    request = null;
                    requested = false;
                    focusLostOrFailed = true;
                    nextFocusRetryMs = clockMs.getAsLong() + FOCUS_RETRY_COOLDOWN_MS;
                    hasFocusState = true;
                }
            }
        }

        void updateFocus(boolean capture) {
            if (manager == null) return;
            if (!capture) {
                if (!hasFocusState) return;
                AudioFocusRequest toAbandon;
                synchronized (focusLock) {
                    toAbandon = request;
                    request = null;
                    requested = false;
                    focusLostOrFailed = false;
                    nextFocusRetryMs = Long.MIN_VALUE;
                    resumed.set(false);
                    checkSilenceMs = 0;
                    hasFocusState = false;
                }
                if (toAbandon != null) {
                    try { manager.abandonAudioFocusRequest(toAbandon); }
                    catch (RuntimeException e) { Log.w(TAG, "Focus release failed"); }
                }
                return;
            }
            if (requested) return;
            long nowMs = clockMs.getAsLong();
            synchronized (focusLock) {
                if (requested || nowMs < nextFocusRetryMs) return;
            }
            if (callOwnsRoute()) {
                synchronized (focusLock) {
                    if (!requested) {
                        nextFocusRetryMs = nowMs + FOCUS_RETRY_COOLDOWN_MS;
                        hasFocusState = true;
                    }
                }
                return;
            }
            try {
                final AudioFocusRequest[] holder = new AudioFocusRequest[1];
                AudioFocusRequest candidate = new AudioFocusRequest.Builder(
                        AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_EXCLUSIVE)
                        .setAudioAttributes(new AudioAttributes.Builder()
                                .setUsage(AudioAttributes.USAGE_MEDIA)
                                .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH).build())
                        .setAcceptsDelayedFocusGain(true)
                        .setOnAudioFocusChangeListener(change -> onFocusChange(holder[0], change))
                        .build();
                holder[0] = candidate;
                int result = manager.requestAudioFocus(candidate);
                synchronized (focusLock) {
                    if (result == AudioManager.AUDIOFOCUS_REQUEST_FAILED) {
                        request = null;
                        requested = false;
                        focusLostOrFailed = true;
                        nextFocusRetryMs = clockMs.getAsLong() + FOCUS_RETRY_COOLDOWN_MS;
                        hasFocusState = true;
                    } else {
                        request = candidate;
                        nextFocusRetryMs = Long.MIN_VALUE;
                        hasFocusState = true;
                        requested = true;
                        if (focusLostOrFailed && result == AudioManager.AUDIOFOCUS_REQUEST_GRANTED) {
                            focusLostOrFailed = false;
                            resumed.set(true);
                        }
                    }
                }
            } catch (RuntimeException e) {
                synchronized (focusLock) {
                    request = null;
                    requested = false;
                    focusLostOrFailed = true;
                    nextFocusRetryMs = clockMs.getAsLong() + FOCUS_RETRY_COOLDOWN_MS;
                    hasFocusState = true;
                }
                Log.w(TAG, "Desktop capture continuing without audio focus");
            }
        }

        // Only consulted after a real read failure. A notification taking
        // focus alone must never pause a healthy input stream.
        boolean callOwnsRoute() {
            if (manager == null) return false;
            try {
                int mode = manager.getMode();
                return mode == AudioManager.MODE_RINGTONE || mode == AudioManager.MODE_IN_CALL
                        || mode == AudioManager.MODE_IN_COMMUNICATION;
            } catch (RuntimeException unavailable) {
                return false;
            }
        }

        boolean needsReopen(int read, short[] pcm, int frameMs) {
            if (read <= 0) {
                if (read == AudioRecord.ERROR_BAD_VALUE) return false;
                return ++attempts <= 3;
            }
            attempts = 0;
            // A route change can leave a running recorder stuck at digital
            // zero. Check once on focus return, never gate ordinary quiet audio.
            if (resumed.getAndSet(false)) checkSilenceMs = 300;
            if (checkSilenceMs <= 0) return false;
            for (short sample : pcm) {
                if (sample != 0) {
                    checkSilenceMs = 0;
                    return false;
                }
            }
            checkSilenceMs -= frameMs;
            return checkSilenceMs <= 0;
        }
    }

    AudioRecord reopenDesktopRecorder(int sampleRate, int frameBytes, int frameMs, int gen,
                                     AtomicBoolean sessionAlive) {
        return reopenDesktopRecorder(
                sampleRate, frameBytes, frameMs, gen, sessionAlive, NO_USB_SESSION_TOKEN);
    }

    AudioRecord reopenDesktopRecorder(int sampleRate, int frameBytes, int frameMs, int gen,
                                     AtomicBoolean sessionAlive, long sessionToken) {
        // Replace only the invalid recorder. Keep the socket, Wi-Fi peer,
        // sequence numbers and key material in the current session.
        Long prevThreadToken = currentUsbSessionToken.get();
        boolean boundToken = sessionToken != NO_USB_SESSION_TOKEN
                && (prevThreadToken == null || prevThreadToken.longValue() != sessionToken);
        if (boundToken) {
            currentUsbSessionToken.set(sessionToken);
        }
        try {
            for (int attempt = 0; attempt < 3; ++attempt) {
                if (!isStreamSessionAlive(gen, sessionAlive, sessionToken)) return null;
                if (attempt > 0 && !sleepInterruptibly(80L * attempt)) return null;
                if (!isStreamSessionAlive(gen, sessionAlive, sessionToken)) return null;
                AudioRecord next = sessionAlive != null
                        ? createAudioRecordWithRetry(sampleRate, frameBytes, gen, sessionAlive)
                        : createWifiAudioRecord(sampleRate, frameBytes, gen);
                if (next == null) continue;
                try {
                    if (startAndTrackActiveRecorder(next, gen, sessionAlive, sessionToken)) {
                        resetDspForRate(sampleRate, frameMs);
                        return next;
                    }
                } catch (RuntimeException e) {
                    Log.w(TAG, "Recorder not available after route change");
                }
                stopAndReleaseRecorder(next);
            }
            return null;
        } finally {
            if (boundToken) {
                if (prevThreadToken != null) {
                    currentUsbSessionToken.set(prevThreadToken);
                } else {
                    currentUsbSessionToken.remove();
                }
            }
        }
    }

    private int readExactShorts(AudioRecord recorder, short[] buf, int count, int gen, AtomicBoolean sessionAlive) {
        int off = 0;
        while (off < count && isSessionActive(gen) && (sessionAlive == null || sessionAlive.get())
                && !Thread.currentThread().isInterrupted()) {
            int n;
            try {
                n = recorder.read(buf, off, count - off);
            } catch (IllegalStateException e) {
                return AudioRecord.ERROR_INVALID_OPERATION;
            }
            if (n <= 0) return n;
            off += n;
        }
        return off == count ? off : 0;
    }

    /**
     * Sample-rate-calibrated 80Hz HPF + smooth AGC + PCM16 tanh lookup-table soft-limiter.
     * Writes little-endian PCM16 directly into dst[dstOffset..], zero per-frame allocations.
     */
    float processShortsToLeBytes(short[] src, int samples, byte[] dst, int dstOffset, float baseGain, float postScale) {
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
            float raw = src[s];
            float hp = alpha * (prevOut + raw - prevIn);
            prevIn = raw;
            prevOut = hp;
            hpBuf[s] = hp;
            rawSumSq += hp * hp;
        }
        hpPrevIn = prevIn;
        hpPrevOut = prevOut;

        float rawRms = (float) Math.sqrt(rawSumSq / samples) * inv32768;
        if (rawRms > agcEnv) {
            agcEnv += (rawRms - agcEnv) * 0.45f;
        } else if (rawRms > 0.0008f) {
            agcEnv += (rawRms - agcEnv) * 0.03f;
        }

        float targetGain = 0.18f / Math.max(0.0022f, agcEnv);
        float maxAllowed = Math.min(55.0f, baseGain * 1.8f);
        float minAllowed = Math.max(2.0f, baseGain * 0.25f);
        float effGain = Math.max(minAllowed, Math.min(maxAllowed, targetGain));
        final Mode mode = currentMode;
        final boolean wifiMicOnly = mode == Mode.WIFI_MIC || (mode == Mode.WIFI && !wifiDuplexActive);
        if (wifiMicOnly) {
            // With 20 ms mic-only frames the old hard knee could alternate
            // between 0.5x and 1.8x gain on adjacent frames of steady noise.
            // Keep the quiet cap and blend continuously into the normal AGC.
            float quietGain = Math.min(effGain, baseGain * 0.5f);
            float t = Math.min(1f, Math.max(0f, (rawRms - 0.0004f) / 0.0008f));
            effGain = quietGain + (effGain - quietGain) * t * t * (3f - 2f * t);
        } else if (rawRms < 0.0005f) {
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

        final short[] lut = TANH_LUT;
        final float lutGain = effGain * (TANH_LUT_SCALE * inv32768);
        final float lutMid = TANH_LUT_MID + 0.5f;
        int o = dstOffset;
        if ((mode == Mode.USB || wifiMicOnly) && rawRms < 0.0012f && postScale == 1.0f) {
            // Adjacent LUT entries around zero are 96 PCM counts apart.
            // Interpolate quiet mic frames so soft consonants do not round to silence.
            for (int s = 0; s < samples; s++) {
                float pos = Math.max(0f, Math.min((float) TANH_LUT_MAX_IDX, hpBuf[s] * lutGain + TANH_LUT_MID));
                int idx = Math.min((int) pos, TANH_LUT_MAX_IDX - 1);
                int outS = Math.round(lut[idx] + (pos - idx) * (lut[idx + 1] - lut[idx]));
                dst[o++] = (byte) (outS & 0xFF);
                dst[o++] = (byte) ((outS >> 8) & 0xFF);
            }
        } else if (postScale == 1.0f) {
            for (int s = 0; s < samples; s++) {
                int idx = Math.max(0, Math.min(TANH_LUT_MAX_IDX, (int) (hpBuf[s] * lutGain + lutMid)));
                int outS = lut[idx];
                dst[o++] = (byte) (outS & 0xFF);
                dst[o++] = (byte) ((outS >> 8) & 0xFF);
            }
        } else if (postScale >= -1.0f && postScale <= 1.0f) {
            for (int s = 0; s < samples; s++) {
                int idx = Math.max(0, Math.min(TANH_LUT_MAX_IDX, (int) (hpBuf[s] * lutGain + lutMid)));
                int outS = (int) (lut[idx] * postScale);
                dst[o++] = (byte) (outS & 0xFF);
                dst[o++] = (byte) ((outS >> 8) & 0xFF);
            }
        } else {
            for (int s = 0; s < samples; s++) {
                int idx = Math.max(0, Math.min(TANH_LUT_MAX_IDX, (int) (hpBuf[s] * lutGain + lutMid)));
                int outS = (int) (lut[idx] * postScale);
                if (outS > 32767) outS = 32767;
                else if (outS < -32768) outS = -32768;
                dst[o++] = (byte) (outS & 0xFF);
                dst[o++] = (byte) ((outS >> 8) & 0xFF);
            }
        }

        // Visual energy derived strictly from pre-AGC SNR excess above ambient noise floor (zero extra DSP)
        float snrGate = Math.max(0.0016f, ambientNoiseFloor * 2.3f + 0.0008f);
        float excess = rawRms - snrGate;
        if (excess <= 0f) return 0f;
        float span = Math.max(0.012f, ambientNoiseFloor * 8.0f);
        return Math.min(1.0f, (float) Math.sqrt(excess / span));
    }

    float computeSpkRms(byte[] buf, int offset, int len) {
        long sumSq = 0L;
        int samples = Math.max(1, len / 2);
        for (int i = offset; i < offset + len - 1; i += 2) {
            int lo = buf[i] & 0xFF;
            int hi = buf[i + 1];
            int s = (hi << 8) | lo;
            sumSq += (long) s * s;
        }
        return (float) (Math.sqrt((double) sumSq / samples) * (1.0 / 32768.0));
    }

    static int parseBatteryPercent(int level, int scale, int fallback) {
        if (level < 0 || scale <= 0) return fallback;
        long pct = (level * 100L) / scale;
        if (pct > 100L) return 100;
        return (int) pct;
    }

    static int parseBatteryPercent(Intent bi, int fallback) {
        if (bi == null) return fallback;
        int level = bi.getIntExtra(BatteryManager.EXTRA_LEVEL, -1);
        int scale = bi.getIntExtra(BatteryManager.EXTRA_SCALE, 100);
        return parseBatteryPercent(level, scale, fallback);
    }

    void updateBatteryFromIntent(Intent bi) {
        cachedBatteryPct = parseBatteryPercent(bi, cachedBatteryPct);
    }

    int getBatteryPercent() {
        return cachedBatteryPct;
    }

    private static InetAddress createGlobalBroadcastAddress() {
        try {
            return InetAddress.getByAddress(new byte[] {(byte) 255, (byte) 255, (byte) 255, (byte) 255});
        } catch (Exception ignored) {
            return null;
        }
    }

    static WifiNetworkSnapshot collectWifiNetworkSnapshot() {
        WifiNetworkSnapshotBuilder builder = new WifiNetworkSnapshotBuilder();
        try {
            Enumeration<NetworkInterface> ifaces = NetworkInterface.getNetworkInterfaces();
            while (ifaces != null && ifaces.hasMoreElements()) {
                NetworkInterface ni = ifaces.nextElement();
                if (ni == null) continue;
                try {
                    boolean loopback = ni.isLoopback();
                    boolean up = ni.isUp();
                    if (loopback || !up) continue;
                    String name = ni.getName();
                    List<InterfaceAddress> ifaceAddrs = ni.getInterfaceAddresses();
                    if (ifaceAddrs == null || ifaceAddrs.isEmpty()) continue;
                    for (int i = 0; i < ifaceAddrs.size(); i++) {
                        InterfaceAddress ia = ifaceAddrs.get(i);
                        if (ia == null) continue;
                        builder.addAddress(name, loopback, up, ia.getAddress(), ia.getBroadcast());
                    }
                } catch (Exception ignored) {
                    // Continue scanning remaining interfaces if one interface fails or disappears.
                }
            }
        } catch (Exception ignored) {}
        return builder.build();
    }

    WifiNetworkSnapshot queryWifiNetworkSnapshot() {
        return collectWifiNetworkSnapshot();
    }

    WifiNetworkSnapshot getWifiNetworkSnapshot(boolean forceRefresh) {
        long nowMs = clockElapsedMs();
        long ttlMs = wifiNetworkSnapshotTtlMs;
        if (!forceRefresh && ttlMs > 0L) {
            synchronized (wifiNetworkSnapshotLock) {
                if (cachedWifiNetworkSnapshot != null
                        && nowMs >= cachedWifiNetworkSnapshotAtMs
                        && (nowMs - cachedWifiNetworkSnapshotAtMs) < ttlMs) {
                    return cachedWifiNetworkSnapshot;
                }
            }
        }
        WifiNetworkSnapshot fresh = queryWifiNetworkSnapshot();
        if (fresh == null) {
            fresh = WifiNetworkSnapshot.EMPTY;
        }
        long fetchedAtMs = clockElapsedMs();
        synchronized (wifiNetworkSnapshotLock) {
            cachedWifiNetworkSnapshot = fresh;
            cachedWifiNetworkSnapshotAtMs = fetchedAtMs;
        }
        return fresh;
    }

    void invalidateWifiNetworkSnapshot() {
        synchronized (wifiNetworkSnapshotLock) {
            cachedWifiNetworkSnapshot = null;
            cachedWifiNetworkSnapshotAtMs = Long.MIN_VALUE;
        }
    }

    public static String resolveLocalIpv4Address() {
        return collectWifiNetworkSnapshot().localIpv4;
    }

    private void notifyConnected(boolean conn) {
        this.connected = conn;
        if (!conn) {
            notifyEchoSuppressed(false);
        }
        BridgeCallback cb = callback;
        if (cb != null) cb.onConnectionChanged(conn);
        refreshForegroundNotification();
    }

    private void notifyEchoSuppressed(boolean suppressed) {
        if (this.echoSuppressed == suppressed) {
            return;
        }
        this.echoSuppressed = suppressed;
        BridgeCallback cb = callback;
        if (cb != null) {
            cb.onEchoSuppressedChanged(suppressed);
        }
    }

    private void notifyLevel(float level) {
        BridgeCallback cb = callback;
        if (cb != null) cb.onAudioLevel(level);
    }

    private void notifyLocalIp(String ip) {
        String normalized = (ip != null) ? ip : "";
        this.localWifiIp = normalized;
        BridgeCallback cb = callback;
        if (cb != null) cb.onLocalIpChanged(normalized);
    }

    private void notifySpeakerVolumeChanged(float volume01) {
        BridgeCallback cb = callback;
        if (cb != null) cb.onSpeakerVolumeChanged(volume01);
    }

    private void notifyBridgeError(BridgeError error, boolean recoverable) {
        if (error != null) {
            totalBridgeErrorCount.incrementAndGet();
            lastBridgeErrorOrdinal = error.wireCode;
        }
        this.activeError = error;
        this.activeErrorRecoverable = recoverable;
        BridgeCallback cb = callback;
        if (cb != null) cb.onBridgeError(error, recoverable);
    }

    boolean shouldEmitTelemetry(long nowMs, long sessionStartMs, long lastTelemetryMs) {
        if (sessionStartMs <= 0L || nowMs < sessionStartMs) {
            return false;
        }
        if (lastTelemetryMs == 0L) {
            return (nowMs - sessionStartMs) >= telemetryInitialDelayMs;
        }
        return (nowMs - lastTelemetryMs) >= telemetryIntervalMs;
    }

    private int readWifiPlayerUnderruns() {
        AudioTrack player = wifiPlayer;
        if (player == null) return 0;
        try {
            return Math.max(0, player.getUnderrunCount());
        } catch (Exception ignored) {
            return 0;
        }
    }

    int encodeSessionTelemetry(
            byte[] dst,
            int offset,
            Mode mode,
            boolean isMuted,
            boolean isDuplex,
            boolean lowLatencyTrack,
            boolean echoSuppressed,
            int currentBattPct,
            int startBattPct,
            int sampleRateHz,
            long sessionDurationMs,
            int audioReadErrors,
            int audioTrackUnderruns,
            long totalFrames,
            long dtxFrames,
            int wifiRehandshakes) {
        int modeCode = (mode != null) ? mode.wireCode : Mode.NONE.wireCode;
        int tFlags = (isMuted ? Protocol.TELEMETRY_FLAG_MUTED : 0)
                | (isDuplex ? Protocol.TELEMETRY_FLAG_DUPLEX : 0)
                | (lowLatencyTrack ? Protocol.TELEMETRY_FLAG_LOW_LATENCY_TRACK : 0)
                | (echoSuppressed ? Protocol.TELEMETRY_FLAG_ECHO_SUPPRESSED : 0)
                | (isPresenceLightActive() ? Protocol.TELEMETRY_FLAG_PRESENCE_LIGHT_ACTIVE : 0)
                | (hasLightSensorHardware() ? Protocol.TELEMETRY_FLAG_HAS_LIGHT : 0)
                | (hasPressureSensorHardware() ? Protocol.TELEMETRY_FLAG_HAS_PRESSURE : 0)
                | (watchSensorsPaused ? Protocol.TELEMETRY_FLAG_PAUSED_ON_WATCH : 0);
        int durationSec = (int) Math.max(0L, Math.min(65535L, sessionDurationMs / 1000L));
        int dtxPermille = (totalFrames > 0L)
                ? (int) Math.max(0L, Math.min(1000L, (dtxFrames * 1000L) / totalFrames))
                : 0;
        int battDrop = Math.max(0, startBattPct - currentBattPct);
        int micGainDeci = Math.max(0, Math.round(micGain * 10.0f));
        return Protocol.encodeTelemetryPayload(
                dst,
                offset,
                modeCode,
                tFlags,
                currentBattPct,
                sampleRateHz,
                durationSec,
                audioReadErrors,
                audioTrackUnderruns,
                dtxPermille,
                wifiRehandshakes,
                totalBridgeErrorCount.get(),
                lastBridgeErrorOrdinal,
                battDrop,
                micGainDeci,
                appVersionCode);
    }

    private void clearBridgeError() {
        boolean hadError = (this.activeError != null);
        this.activeError = null;
        this.activeErrorRecoverable = false;
        this.lastFailedMode = Mode.NONE;
        if (hadError) {
            BridgeCallback cb = callback;
            if (cb != null) cb.onBridgeErrorCleared();
        }
    }

    private void notifyWifiPairingChanged(boolean paired, String keyIdHex) {
        BridgeCallback cb = callback;
        if (cb != null) {
            cb.onWifiPairingChanged(paired, keyIdHex != null ? keyIdHex : "");
        }
    }

    private void notifyWifiPairingHandshakeConfirmed(long attemptId) {
        BridgeCallback cb = callback;
        if (cb != null) {
            cb.onWifiPairingHandshakeConfirmed(attemptId);
        }
    }

    private void notifyWifiKeyMismatchHint(boolean active) {
        this.wifiKeyMismatchHintActive = active;
        BridgeCallback cb = callback;
        if (cb != null) {
            cb.onWifiKeyMismatchHint(active);
        }
    }

    private void notifyWifiPairingKeyMismatch(long attemptId) {
        BridgeCallback cb = callback;
        if (cb != null) {
            cb.onWifiPairingKeyMismatch(attemptId);
        }
    }

    private void createNotificationChannel() {
        NotificationManager nm = getSystemService(NotificationManager.class);
        if (nm == null) return;
        NotificationChannel ch = new NotificationChannel(
                CHANNEL_ID, WatchStrings.notifChannelName(), NotificationManager.IMPORTANCE_LOW);
        nm.createNotificationChannel(ch);
        NotificationChannel alertCh = new NotificationChannel(
                ALERT_CHANNEL_ID, WatchStrings.alertNotifChannelName(), NotificationManager.IMPORTANCE_HIGH);
        nm.createNotificationChannel(alertCh);
    }

    public void refreshNotificationLanguage() {
        createNotificationChannel();
        refreshForegroundNotification();
    }

    static String formatNotificationText(Mode mode, boolean isConnected, boolean isMuted) {
        return formatNotificationText(mode, isConnected, isMuted, false, true, WatchStrings.getActiveLang());
    }

    static String formatNotificationText(
            Mode mode, boolean isConnected, boolean isMuted, WatchStrings.Lang lang) {
        return formatNotificationText(mode, isConnected, isMuted, false, true, lang);
    }

    static String formatNotificationText(
            Mode mode, boolean isConnected, boolean isMuted, boolean sensorsActive, WatchStrings.Lang lang) {
        return formatNotificationText(mode, isConnected, isMuted, sensorsActive, true, lang);
    }

    static String formatNotificationText(
            Mode mode,
            boolean isConnected,
            boolean isMuted,
            boolean sensorsActive,
            boolean wifiDuplexActive,
            WatchStrings.Lang lang) {
        if (mode == null || mode == Mode.NONE) {
            return Mode.NONE.getLabel(lang);
        }
        boolean wifiDowngraded = (mode == Mode.WIFI && !wifiDuplexActive);
        String base;
        if (isConnected) {
            String modeTitle = wifiDowngraded
                    ? (mode.getLabel(lang) + WatchStrings.notifWifiMicOnlyParen(lang))
                    : mode.getLabel(lang);
            base = isMuted
                    ? (modeTitle + WatchStrings.notifMutedSuffix(lang))
                    : (modeTitle + WatchStrings.notifLiveSuffix(lang));
        } else {
            String waiting = mode.getWaitingLabel(lang);
            base = isMuted ? (waiting + WatchStrings.notifMutedParen(lang)) : waiting;
        }
        return sensorsActive ? (base + WatchStrings.notifSensorsActiveSuffix(lang)) : base;
    }

    private void refreshForegroundNotification() {
        Mode mode = currentMode;
        if (destroying.get() || !running.get() || waitingForBluetooth.get()
                || mode == null || mode == Mode.NONE || controlExecutor.isShutdown()) {
            return;
        }
        final int gen = sessionGen.get();
        try {
            controlExecutor.execute(() -> postForegroundNotificationIfActive(gen));
        } catch (RejectedExecutionException ignored) {}
    }

    private void postForegroundNotificationIfActive(int gen) {
        Mode mode = currentMode;
        if (destroying.get() || !isSessionActive(gen) || waitingForBluetooth.get()
                || mode == null || mode == Mode.NONE) {
            return;
        }
        boolean isConnected = connected;
        boolean isMuted = muted;
        boolean isWifiDuplex = wifiDuplexActive;
        NotificationManager nm = getSystemService(NotificationManager.class);
        if (nm != null) {
            nm.notify(NOTIF_ID, buildNotification(
                    formatNotificationText(mode, isConnected, isMuted, hasActiveWatchSensors(),
                            isWifiDuplex, WatchStrings.getActiveLang()), isMuted));
        }
    }

    Notification buildNotification(String text) {
        return buildNotification(text, muted);
    }

    private Notification buildNotification(String text, boolean isMuted) {
        Intent intent = new Intent(this, MainActivity.class);
        PendingIntent pi = PendingIntent.getActivity(
                this, NOTIF_REQ_OPEN_APP, intent, PendingIntent.FLAG_UPDATE_CURRENT);

        Intent muteIntent = new Intent(this, AudioBridgeService.class).setAction(ACTION_TOGGLE_MUTE);
        PendingIntent mutePi = PendingIntent.getService(
                this, NOTIF_REQ_TOGGLE_MUTE, muteIntent, PendingIntent.FLAG_UPDATE_CURRENT);
        String muteLabel = WatchStrings.notifActionMute(isMuted);
        Notification.Action muteAction = new Notification.Action.Builder((Icon) null, muteLabel, mutePi).build();

        Intent stopIntent = new Intent(this, AudioBridgeService.class).setAction(ACTION_STOP_BRIDGE);
        PendingIntent stopPi = PendingIntent.getService(
                this, NOTIF_REQ_STOP_BRIDGE, stopIntent, PendingIntent.FLAG_UPDATE_CURRENT);
        Notification.Action stopAction = new Notification.Action.Builder((Icon) null, WatchStrings.notifActionStop(), stopPi).build();

        return new Notification.Builder(this, CHANNEL_ID)
                .setContentTitle(WatchStrings.appName())
                .setContentText(text)
                .setSmallIcon(R.drawable.ic_launcher)
                .setContentIntent(pi)
                .setOngoing(true)
                .setOnlyAlertOnce(true)
                .addAction(muteAction)
                .addAction(stopAction)
                .build();
    }

    private static void closeQuietly(Closeable c) {
        if (c instanceof LocalSocket) {
            closeQuietly((LocalSocket) c);
            return;
        }
        if (c != null) try { c.close(); } catch (Exception ignored) {}
    }

    private static void closeQuietly(LocalSocket sock) {
        if (sock == null) return;
        try { sock.shutdownInput(); } catch (Exception ignored) {}
        try { sock.shutdownOutput(); } catch (Exception ignored) {}
        try { sock.close(); } catch (Exception ignored) {}
    }

    private static void closeQuietly(LocalServerSocket ss) {
        if (ss == null) return;
        try {
            FileDescriptor fd = ss.getFileDescriptor();
            if (fd != null) {
                Os.shutdown(fd, OsConstants.SHUT_RDWR);
            }
        } catch (Throwable ignored) {}
        try { ss.close(); } catch (Exception ignored) {}
    }

    private static void interruptQuietly(Thread t) {
        if (t != null && t != Thread.currentThread()) {
            t.interrupt();
        }
    }

    private static void interruptAndJoinQuietly(Thread t, long timeoutMs) {
        if (t != null && t != Thread.currentThread()) {
            t.interrupt();
            try { t.join(timeoutMs); } catch (InterruptedException ignored) {}
        }
    }

    private static void interruptAndJoinAllUntilDeadline(long totalTimeoutMs, Thread... threads) {
        long deadlineNs = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(Math.max(0L, totalTimeoutMs));
        for (Thread t : threads) {
            interruptQuietly(t);
        }
        for (Thread t : threads) {
            joinUntilDeadlineQuietly(t, deadlineNs);
        }
    }

    private static void joinUntilDeadlineQuietly(Thread t, long deadlineNs) {
        if (t == null || t == Thread.currentThread() || !t.isAlive()) {
            return;
        }
        long remainingNs = deadlineNs - System.nanoTime();
        if (remainingNs <= 0L) {
            return;
        }
        long remainingMs = remainingNs / 1_000_000L;
        int extraNanos = (int) (remainingNs % 1_000_000L);
        if (remainingMs == 0L && extraNanos == 0) {
            return;
        }
        try {
            t.join(remainingMs, extraNanos);
        } catch (InterruptedException ignored) {}
    }

    private static void setThreadPriorityQuietly(int priority) {
        try {
            Process.setThreadPriority(priority);
        } catch (RuntimeException e) {
            Log.w(TAG, "Failed to set thread priority " + priority + ": " + e.getMessage());
        }
    }

    public boolean isWatchSensorsPaused() {
        return watchSensorsPaused;
    }

    public void setWatchSensorsPaused(boolean paused) {
        synchronized (sensorPrefLock) {
            sensorPrefPending = false;
            watchSensorsPaused = paused;
        }
        if (paused) {
            stopPresenceLightMonitor();
            stopBarometerMonitor();
        } else if (running.get()) {
            syncPresenceLightMonitorForMode(currentMode);
            if (doorSentinelEnabled) {
                startBarometerMonitor();
            }
        }
        refreshSensorLiveSnapshot();
        refreshForegroundNotification();
    }

    private void cacheSensorCapabilities(SensorManager sm) {
        if (sm == null) {
            cachedHasLightSensor = false;
            cachedHasPressureSensor = false;
            cachedCapabilitySensorManager = null;
            return;
        }
        boolean hasLight = sm.getDefaultSensor(Sensor.TYPE_LIGHT, true) != null
                || sm.getDefaultSensor(Sensor.TYPE_LIGHT, false) != null
                || sm.getDefaultSensor(Sensor.TYPE_LIGHT) != null;
        boolean hasPressure = sm.getDefaultSensor(Sensor.TYPE_PRESSURE) != null;
        cachedHasLightSensor = hasLight;
        cachedHasPressureSensor = hasPressure;
        cachedCapabilitySensorManager = sm;
    }

    private SensorManager ensureSensorCapabilitiesCached() {
        SensorManager sm = sensorManager;
        if (sm == null) {
            return null;
        }
        if (sm != cachedCapabilitySensorManager) {
            cacheSensorCapabilities(sm);
        }
        return sm;
    }

    boolean hasLightSensorHardware() {
        if (ensureSensorCapabilitiesCached() == null) return false;
        return cachedHasLightSensor;
    }

    boolean hasPressureSensorHardware() {
        if (ensureSensorCapabilitiesCached() == null) return false;
        return cachedHasPressureSensor;
    }

    boolean hasActiveWatchSensors() {
        return !watchSensorsPaused && (isPresenceLightActive() || barometerRegistered || sensorLiveStreamEnabled);
    }

    private void syncPresenceLightMonitorForMode(Mode mode) {
        if (destroying.get() || !running.get() || sensorPrefPending || watchSensorsPaused || mode == null || mode == Mode.NONE) {
            stopPresenceLightMonitor();
            return;
        }
        if (mode == Mode.USB) {
            if (!pcPresenceWakeKnown || pcPresenceWakeRequested) {
                startPresenceLightMonitor(true);
            } else {
                stopPresenceLightMonitor();
            }
        } else if (pcPresenceWakeRequested) {
            // Wireless modes (WIFI, WIFI_MIC, BLUETOOTH): non-wake-up light listener only when PC requests Presence Wake
            startPresenceLightMonitor(false);
        } else {
            stopPresenceLightMonitor();
        }
    }

    private Handler ensureSensorHandler() {
        synchronized (sensorThreadLock) {
            if (destroying.get()) {
                return null;
            }
            if (sensorHandler != null && sensorHandlerThread != null && sensorHandlerThread.isAlive()) {
                return sensorHandler;
            }
            HandlerThread thread = new HandlerThread("NomiSensorThread", Process.THREAD_PRIORITY_BACKGROUND);
            thread.start();
            Looper looper = thread.getLooper();
            if (looper == null) {
                return null;
            }
            sensorHandlerThread = thread;
            sensorHandler = new Handler(looper);
            return sensorHandler;
        }
    }

    private void stopSensorHandlerThread() {
        HandlerThread thread;
        synchronized (sensorThreadLock) {
            thread = sensorHandlerThread;
            sensorHandlerThread = null;
            sensorHandler = null;
        }
        if (thread != null) {
            thread.quitSafely();
        }
    }

    void startPresenceLightMonitor() {
        startPresenceLightMonitor(true);
    }

    private void startPresenceLightMonitor(boolean allowWakeUp) {
        synchronized (presenceSensorLock) {
            presenceLightDetector.reset();
            lightLiveSamplePublished = false;
            pendingPresenceWake.set(null);
            if (!presenceSensorRegistered && sensorManager != null && !destroying.get() && !watchSensorsPaused) {
                Sensor light;
                if (allowWakeUp) {
                    light = sensorManager.getDefaultSensor(Sensor.TYPE_LIGHT, true);
                    if (light == null) {
                        light = sensorManager.getDefaultSensor(Sensor.TYPE_LIGHT);
                    }
                } else {
                    light = sensorManager.getDefaultSensor(Sensor.TYPE_LIGHT, false);
                    if (light == null) {
                        Sensor fallback = sensorManager.getDefaultSensor(Sensor.TYPE_LIGHT);
                        if (fallback != null && !fallback.isWakeUpSensor()) {
                            light = fallback;
                        }
                    }
                }
                if (light != null) {
                    Handler handler = ensureSensorHandler();
                    if (handler != null) {
                        try {
                            boolean ok = sensorManager.registerListener(
                                    presenceLightListener, light, SensorManager.SENSOR_DELAY_NORMAL, handler);
                            presenceSensorRegistered = ok;
                            if (ok) {
                                Log.i(TAG, "Presence light monitor started (wakeUp=" + light.isWakeUpSensor() + ")");
                            }
                        } catch (Exception e) {
                            Log.w(TAG, "Presence light monitor register error: " + e.getMessage());
                        }
                    }
                }
            }
        }
        refreshSensorLiveSnapshot();
    }

    void stopPresenceLightMonitor() {
        synchronized (presenceSensorLock) {
            pendingPresenceWake.set(null);
            presenceLightDetector.reset();
            lightLiveSamplePublished = false;
            if (presenceSensorRegistered) {
                presenceSensorRegistered = false;
                if (sensorManager != null) {
                    try {
                        sensorManager.unregisterListener(presenceLightListener);
                    } catch (Exception ignored) {}
                }
            }
        }
        refreshSensorLiveSnapshot();
    }

    private boolean isPresenceLightActive() {
        return presenceSensorRegistered;
    }

    void onAmbientLightSample(float lux, long nowMs) {
        PresenceLightDetector.Event evt = presenceLightDetector.onSample(lux, nowMs);
        boolean force = !lightLiveSamplePublished || evt != null;
        if (maybeRefreshSensorLiveSnapshot(nowMs, force)) {
            lightLiveSamplePublished = true;
        }
        if (evt != null && connected && running.get()) {
            pendingPresenceWake.set(evt);
            Log.i(TAG, "Presence light event: reason=" + evt.reason
                    + " base=" + evt.baselineLux + "lux cur=" + evt.currentLux + "lux");
        }
    }

    PresenceLightDetector.Event takePendingPresenceWakeForTest() {
        return pendingPresenceWake.getAndSet(null);
    }

    private float processShortsLinearRawToLeBytes(short[] src, int samples, byte[] dst, int dstOffset, float gain) {
        if (samples <= 0) return 0f;
        float sumSq = 0f;
        int o = dstOffset;
        for (int s = 0; s < samples; s++) {
            int v = Math.round(src[s] * gain);
            if (v > 32767) v = 32767;
            else if (v < -32768) v = -32768;
            dst[o++] = (byte) (v & 0xFF);
            dst[o++] = (byte) ((v >> 8) & 0xFF);
            float f = v / 32768.0f;
            sumSq += f * f;
        }
        return Math.min(1.0f, (float) Math.sqrt(sumSq / samples) * 3.0f);
    }

    void handleDeskAlertPayload(byte[] data, int offset, int len) {
        Protocol.DeskAlertPayload alert = Protocol.parseDeskAlertPayload(data, offset, len);
        if (alert == null) return;
        BridgeCallback cb = callback;
        // MainActivity stays bound while the alert covers it. Route the next
        // message to the same window even if it came from a legacy client.
        if (cb != null) {
            cb.onDeskAlert(alert.kind, alert.label);
            return;
        }
        postBackgroundDeskAlert(alert.kind, alert.label);
    }

    private void postBackgroundDeskAlert(int kind, String label) {
        if (destroying.get()) return;
        String title = WatchStrings.deskAlertNotifTitle(kind);
        String body = (label != null) ? label.trim() : "";
        if (body.isEmpty()) {
            body = title;
        }
        try {
            NotificationManager nm = getSystemService(NotificationManager.class);
            if (nm != null) {
                Intent intent = new Intent(this, MainActivity.class);
                PendingIntent pi = PendingIntent.getActivity(
                        this, NOTIF_REQ_OPEN_ALERT, intent, PendingIntent.FLAG_UPDATE_CURRENT);
                Notification notif = new Notification.Builder(this, ALERT_CHANNEL_ID)
                        .setContentTitle(title)
                        .setContentText(body)
                        .setSmallIcon(R.drawable.ic_launcher)
                        .setContentIntent(pi)
                        .setAutoCancel(true)
                        .build();
                nm.notify(ALERT_NOTIF_ID, notif);
            }
        } catch (RuntimeException e) {
            Log.w(TAG, "Background alert notification failed: " + e);
        }
        try {
            Vibrator vibrator = getSystemService(Vibrator.class);
            if (vibrator != null && vibrator.hasVibrator()) vibrator.vibrate(alertVibration());
        } catch (RuntimeException e) {
            Log.w(TAG, "Background alert vibration failed: " + e);
        }
    }

    static VibrationEffect alertVibration() {
        return VibrationEffect.createWaveform(new long[]{0, 55, 45, 55}, new int[]{0, 255, 0, 255}, -1);
    }

    void handleAcousticCmdPayload(byte[] data, int offset, int len, boolean usb48kSession) {
        Protocol.AcousticCmdPayload cmd = Protocol.parseAcousticCmdPayload(data, offset, len);
        if (cmd == null) return;
        if (cmd.cmd == Protocol.ACOUSTIC_CMD_SET_DOOR_SENTINEL) {
            boolean enable = (cmd.arg0 != 0);
            doorSentinelEnabled = enable;
            barometerDoorDetector.setSensitivityCode(cmd.arg1);
            if (enable && running.get() && !sensorPrefPending && !watchSensorsPaused) {
                startBarometerMonitor();
            } else {
                stopBarometerMonitor();
            }
            refreshSensorLiveSnapshot();
            refreshForegroundNotification();
        } else if (cmd.cmd == Protocol.ACOUSTIC_CMD_SET_PRESENCE_WAKE) {
            pcPresenceWakeKnown = true;
            pcPresenceWakeRequested = (cmd.arg0 != 0);
            syncPresenceLightMonitorForMode(currentMode);
            refreshForegroundNotification();
        } else if (cmd.cmd == Protocol.ACOUSTIC_CMD_START_RIR_SWEEP) {
            int rejectReason = checkAcousticSweepPreflight(usb48kSession);
            if (rejectReason >= 0) {
                pendingAcousticCancelReason.set(rejectReason);
                return;
            }
            startAcousticSweepPlayback();
        } else if (cmd.cmd == Protocol.ACOUSTIC_CMD_CANCEL_RIR_SWEEP) {
            cancelAcousticSweepCalibration(Protocol.ACOUSTIC_CANCEL_REASON_USER, false);
        } else if (cmd.cmd == Protocol.ACOUSTIC_CMD_SET_SENSOR_LIVE) {
            boolean enable = (cmd.arg0 != 0);
            boolean wasEnabled = sensorLiveStreamEnabled;
            sensorLiveStreamEnabled = enable;
            if (enable && !wasEnabled) {
                refreshSensorLiveSnapshot();
            }
            refreshForegroundNotification();
        }
    }

    static int evaluateAcousticSweepPreflight(
            boolean usb48kSession, Mode mode, boolean sessionRunning, boolean micMuted, boolean speakerAudible) {
        if (!usb48kSession || mode != Mode.USB || !sessionRunning) {
            return Protocol.ACOUSTIC_CANCEL_REASON_NOT_USB;
        }
        if (micMuted) {
            return Protocol.ACOUSTIC_CANCEL_REASON_MIC_MUTED;
        }
        if (!speakerAudible) {
            return Protocol.ACOUSTIC_CANCEL_REASON_SPEAKER_MUTED;
        }
        return -1;
    }

    /**
     * Preflight guard before starting watch-side RIR sweep playback.
     * Returns -1 when all prerequisites are met, or a Protocol.ACOUSTIC_CANCEL_REASON_* code.
     */
    int checkAcousticSweepPreflight(boolean usb48kSession) {
        return evaluateAcousticSweepPreflight(
                usb48kSession, currentMode, running.get(), muted, isWatchSpeakerAudible());
    }

    boolean isWatchSpeakerAudible() {
        AudioManager am = audioManager;
        if (am == null) {
            return true;
        }
        try {
            return am.getStreamVolume(AudioManager.STREAM_MUSIC) > 0;
        } catch (Exception ignored) {
            return true;
        }
    }

    public boolean isRoomCalibrationActive() {
        return acousticSweepRunning;
    }

    public void cancelAcousticSweepCalibration() {
        cancelAcousticSweepCalibration(Protocol.ACOUSTIC_CANCEL_REASON_USER, true);
    }

    void cancelAcousticSweepCalibration(int reason, boolean notifyPc) {
        stopAcousticSweepNonBlocking(true, true, notifyPc, reason);
    }

    private void stopAcousticSweepNonBlocking(
            boolean reopenRecorderIfUnprocessed,
            boolean detachThread,
            boolean updateCancelReason,
            int cancelReason) {
        boolean wasRunning;
        Thread sweepJoin;
        AudioTrack sweepTrack;
        synchronized (acousticEmitterLock) {
            wasRunning = acousticSweepRunning;
            acousticSweepRunning = false;
            if (reopenRecorderIfUnprocessed) {
                if (preferUnprocessedMic) {
                    preferUnprocessedMic = false;
                    requestRecorderReopen.set(true);
                }
            } else {
                preferUnprocessedMic = false;
                requestRecorderReopen.set(false);
            }
            sweepJoin = sweepTxThread;
            if (detachThread) {
                sweepTxThread = null;
            }
            sweepTrack = sweepTxTrack;
            sweepTxTrack = null;
        }
        if (sweepTrack != null) {
            try { sweepTrack.stop(); } catch (Exception ignored) {}
        }
        if (sweepJoin != null && sweepJoin != Thread.currentThread()) {
            interruptQuietly(sweepJoin);
        }
        if (updateCancelReason) {
            pendingAcousticCancelReason.set(cancelReason);
        }
        if (wasRunning) {
            notifyRoomCalibrationChanged(false, 0f);
        }
    }

    private void notifyRoomCalibrationChanged(boolean active, float progress01) {
        BridgeCallback cb = callback;
        if (cb != null) {
            cb.onRoomCalibrationChanged(active, Math.max(0f, Math.min(1f, progress01)));
        }
    }

    private void refreshSensorLiveSnapshot() {
        synchronized (sensorSnapshotPublishLock) {
            refreshSensorLiveSnapshotLocked();
            lastSensorLivePublishMs = Long.MIN_VALUE;
        }
    }

    private boolean maybeRefreshSensorLiveSnapshot(long nowMs, boolean force) {
        if (!sensorLiveStreamEnabled) {
            return false;
        }
        synchronized (sensorSnapshotPublishLock) {
            if (!sensorLiveStreamEnabled) {
                return false;
            }
            if (!force
                    && lastSensorLivePublishMs != Long.MIN_VALUE
                    && nowMs >= lastSensorLivePublishMs
                    && (nowMs - lastSensorLivePublishMs) < SENSOR_LIVE_INTERVAL_MS) {
                return false;
            }
            refreshSensorLiveSnapshotLocked();
            lastSensorLivePublishMs = nowMs;
            return true;
        }
    }

    private void refreshSensorLiveSnapshotLocked() {
        sensorLiveSnapshotBuildCount++;
        int sFlags = Protocol.SENSOR_LIVE_CAP_KNOWN;
        if (hasLightSensorHardware()) {
            sFlags |= Protocol.SENSOR_LIVE_HW_HAS_LIGHT;
        }
        if (hasPressureSensorHardware()) {
            sFlags |= Protocol.SENSOR_LIVE_HW_HAS_PRESSURE;
        }
        if (watchSensorsPaused) {
            sFlags |= Protocol.SENSOR_LIVE_PAUSED_ON_WATCH;
        }
        int curLux = 0;
        int baseLux = 0;
        if (!watchSensorsPaused && isPresenceLightActive()) {
            presenceLightDetector.readSnapshot(lightSnapshotScratch);
            if (lightSnapshotScratch.initialized) {
                sFlags |= Protocol.SENSOR_LIVE_HAS_LIGHT;
                curLux = Math.round(lightSnapshotScratch.currentLux);
                baseLux = Math.round(lightSnapshotScratch.baselineLux);
            }
        }
        barometerDoorDetector.readSnapshot(baroSnapshotScratch);
        int baroDeltaDpa = 0;
        int baroThreshDpa = (int) Math.round(baroSnapshotScratch.currentThresholdPa * 10.0);
        int baroBaseOffset = 0;
        if (!watchSensorsPaused && barometerRegistered && baroSnapshotScratch.initialized) {
            sFlags |= Protocol.SENSOR_LIVE_HAS_BARO;
            baroDeltaDpa = (int) Math.round(baroSnapshotScratch.currentDeltaPa * 10.0);
            double baseHpa = baroSnapshotScratch.baselinePa / 100.0;
            baroBaseOffset = (int) Math.max(
                    0L, Math.min(65535L, Math.round((baseHpa - Protocol.SENSOR_LIVE_BARO_BASE_HPA) * 100.0)));
        }
        Protocol.encodeSensorLivePayload(
                sensorLiveEncodeScratch, 0, sFlags, curLux, baseLux, baroDeltaDpa, baroThreshDpa, baroBaseOffset);
        byte[] previous = latestSensorLiveSnapshot.get();
        if (previous == null || !Arrays.equals(previous, sensorLiveEncodeScratch)) {
            latestSensorLiveSnapshot.set(Arrays.copyOf(sensorLiveEncodeScratch, Protocol.SENSOR_LIVE_PAYLOAD_LEN));
        }
    }

    int getSensorLiveSnapshotBuildCountForTest() {
        synchronized (sensorSnapshotPublishLock) {
            return sensorLiveSnapshotBuildCount;
        }
    }

    boolean encodeCurrentSensorLivePayload(byte[] dst, int offset) {
        if (dst == null || offset < 0 || offset + Protocol.SENSOR_LIVE_PAYLOAD_LEN > dst.length) {
            throw new IllegalArgumentException("Sensor live buffer too small");
        }
        byte[] snapshot = latestSensorLiveSnapshot.get();
        if (snapshot == null) {
            refreshSensorLiveSnapshot();
            snapshot = latestSensorLiveSnapshot.get();
            if (snapshot == null) {
                return false;
            }
        }
        System.arraycopy(snapshot, 0, dst, offset, Protocol.SENSOR_LIVE_PAYLOAD_LEN);
        return true;
    }

    void startBarometerMonitor() {
        synchronized (barometerLock) {
            barometerDoorDetector.reset();
            baroLiveSamplePublished = false;
            pendingDoorEvent.set(null);
            if (!barometerRegistered && sensorManager != null && !destroying.get() && !watchSensorsPaused) {
                Sensor pressure = sensorManager.getDefaultSensor(Sensor.TYPE_PRESSURE);
                if (pressure != null) {
                    Handler handler = ensureSensorHandler();
                    if (handler != null) {
                        try {
                            // 40,000 us = 25 Hz (empirically verified icp101xx minDelayUs, 0.010 mA)
                            // Cap FIFO batching latency at 200 ms (5 samples) when hardware FIFO is available
                            int fifoMax = pressure.getFifoMaxEventCount();
                            int maxReportLatencyUs = (fifoMax > 0)
                                    ? (int) Math.min(200_000L, (long) fifoMax * 40_000L)
                                    : 0;
                            boolean ok = sensorManager.registerListener(
                                    barometerListener, pressure, 40_000, maxReportLatencyUs, handler);
                            barometerRegistered = ok;
                            if (ok) {
                                Log.i(TAG, "Barometer door sentinel started (25 Hz, maxLatencyUs="
                                        + maxReportLatencyUs + ", fifoMax=" + fifoMax + ")");
                            }
                        } catch (Exception e) {
                            Log.w(TAG, "Barometer register error: " + e.getMessage());
                        }
                    }
                }
            }
        }
        refreshSensorLiveSnapshot();
    }

    void stopBarometerMonitor() {
        synchronized (barometerLock) {
            pendingDoorEvent.set(null);
            barometerDoorDetector.reset();
            baroLiveSamplePublished = false;
            if (barometerRegistered) {
                barometerRegistered = false;
                if (sensorManager != null) {
                    try {
                        sensorManager.unregisterListener(barometerListener);
                    } catch (Exception ignored) {}
                }
            }
        }
        refreshSensorLiveSnapshot();
    }

    void onBarometerSample(float pressureHpa, long nowMs) {
        if (!doorSentinelEnabled || !connected || !running.get()) return;
        BarometerDoorDetector.Event evt = barometerDoorDetector.onSampleHpa(pressureHpa, nowMs);
        boolean force = !baroLiveSamplePublished || evt != null;
        if (maybeRefreshSensorLiveSnapshot(nowMs, force)) {
            baroLiveSamplePublished = true;
        }
        if (evt != null) {
            pendingDoorEvent.set(evt);
            Log.i(TAG, "Barometer door pulse: kind=" + evt.kind + " delta=" + evt.deltaDeciPa + "dPa");
        }
    }

    private AudioTrack build48kPlaybackTrack(int bufferBytes) {
        AudioAttributes attrs = new AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_MEDIA)
                .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                .build();
        AudioFormat fmt = new AudioFormat.Builder()
                .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                .setSampleRate(Protocol.SR_USB)
                .setChannelMask(AudioFormat.CHANNEL_OUT_MONO)
                .build();
        return buildStreamingAudioTrack(attrs, fmt, bufferBytes, AudioTrack.PERFORMANCE_MODE_NONE);
    }

    static final double RIR_SWEEP_MARKER_HZ = 4000.0;
    static final double RIR_SWEEP_MARKER_SEC = 0.060;
    static final double RIR_SWEEP_GAP_SEC = 0.040;
    static final double RIR_SWEEP_DURATION_SEC = 0.600;
    static final double RIR_SWEEP_START_HZ = 250.0;
    static final double RIR_SWEEP_END_HZ = 12000.0;

    static byte[] synthesizeRirSweepPcm16Le(int sr) {
        final int markerN = (int) Math.round(RIR_SWEEP_MARKER_SEC * sr);
        final int gapN = (int) Math.round(RIR_SWEEP_GAP_SEC * sr);
        final int sweepN = (int) Math.round(RIR_SWEEP_DURATION_SEC * sr);
        final int tailN = (int) Math.round(0.080 * sr);
        final int totalN = markerN + gapN + sweepN + tailN;
        byte[] pcmBytes = new byte[totalN * 2];

        final double amp = 0.22 * 32767.0;
        final int fadeN = 240; // 5 ms cosine fade-in/out prevents speaker clicks
        final double fadeStep = Math.PI / fadeN;
        final double markerOmega = 2.0 * Math.PI * RIR_SWEEP_MARKER_HZ / sr;
        // 4 kHz start marker
        for (int i = 0; i < markerN; i++) {
            double env = 1.0;
            if (i < fadeN) env = 0.5 - 0.5 * Math.cos(fadeStep * i);
            else if (i > markerN - fadeN) env = 0.5 - 0.5 * Math.cos(fadeStep * (markerN - i));
            int v = (int) Math.round(amp * env * Math.sin(markerOmega * i));
            pcmBytes[i * 2] = (byte) (v & 0xFF);
            pcmBytes[i * 2 + 1] = (byte) ((v >> 8) & 0xFF);
        }
        // 600 ms log-sine sweep 250 Hz -> 12,000 Hz
        final double f0 = RIR_SWEEP_START_HZ;
        final double f1 = RIR_SWEEP_END_HZ;
        final double dur = RIR_SWEEP_DURATION_SEC;
        final double logRatio = Math.log(f1 / f0);
        final double phaseScale = 2.0 * Math.PI * (dur * f0 / logRatio);
        final double expStep = Math.exp(logRatio / (dur * sr));
        final int sweepStart = markerN + gapN;
        double expVal = 1.0;
        for (int i = 0; i < sweepN; i++) {
            double phase = phaseScale * (expVal - 1.0);
            expVal *= expStep;
            double env = 1.0;
            if (i < fadeN) env = 0.5 - 0.5 * Math.cos(fadeStep * i);
            else if (i > sweepN - fadeN) env = 0.5 - 0.5 * Math.cos(fadeStep * (sweepN - i));
            int v = (int) Math.round(amp * env * Math.sin(phase));
            int idx = (sweepStart + i) * 2;
            pcmBytes[idx] = (byte) (v & 0xFF);
            pcmBytes[idx + 1] = (byte) ((v >> 8) & 0xFF);
        }
        return pcmBytes;
    }

    private void startAcousticSweepPlayback() {
        synchronized (acousticEmitterLock) {
            if (acousticSweepRunning) return;
            if (checkAcousticSweepPreflight(true) >= 0) {
                return;
            }
            acousticSweepRunning = true;
            if (!preferUnprocessedMic) {
                preferUnprocessedMic = true;
                requestRecorderReopen.set(true);
            }
            notifyRoomCalibrationChanged(true, 0.05f);
            final int gen = sessionGen.get();
            Thread t = new Thread(() -> {
                AudioTrack track = null;
                try {
                    // Brief settle so UNPROCESSED AudioRecord reopens and PC collects ambient noise floor
                    sleepQuietly(180);
                    if (!isSessionActive(gen) || !acousticSweepRunning || muted) return;
                    notifyRoomCalibrationChanged(true, 0.15f);

                    final int sr = Protocol.SR_USB;
                    byte[] pcmBytes = synthesizeRirSweepPcm16Le(sr);

                    int minBuf = AudioTrack.getMinBufferSize(
                            sr, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT);
                    track = build48kPlaybackTrack(Math.max(minBuf * 2, 16384));
                    if (track.getState() != AudioTrack.STATE_INITIALIZED) {
                        return;
                    }
                    synchronized (acousticEmitterLock) {
                        if (sweepTxThread != Thread.currentThread() || !acousticSweepRunning) return;
                        sweepTxTrack = track;
                    }
                    track.play();
                    int off = 0;
                    while (off < pcmBytes.length
                            && isSessionActive(gen)
                            && acousticSweepRunning
                            && !muted
                            && !Thread.currentThread().isInterrupted()) {
                        int chunk = Math.min(4096, pcmBytes.length - off);
                        int written = track.write(pcmBytes, off, chunk, AudioTrack.WRITE_BLOCKING);
                        if (written <= 0) break;
                        off += written;
                        float prog = 0.15f + 0.80f * (off / (float) pcmBytes.length);
                        notifyRoomCalibrationChanged(true, prog);
                    }
                    if (acousticSweepRunning && !muted && !Thread.currentThread().isInterrupted()) {
                        notifyRoomCalibrationChanged(true, 1.0f);
                        sleepQuietly(150);
                    }
                } catch (Exception e) {
                    Log.w(TAG, "RIR sweep playback error: " + e.getMessage());
                } finally {
                    boolean notifyEnded;
                    synchronized (acousticEmitterLock) {
                        if (sweepTxTrack == track) {
                            sweepTxTrack = null;
                        }
                        // A canceled worker can finish after a replacement sweep has started.
                        notifyEnded = sweepTxThread == Thread.currentThread() && acousticSweepRunning;
                        if (sweepTxThread == Thread.currentThread()) {
                            sweepTxThread = null;
                            acousticSweepRunning = false;
                            if (preferUnprocessedMic) {
                                preferUnprocessedMic = false;
                                requestRecorderReopen.set(true);
                            }
                        }
                    }
                    if (track != null) {
                        try { track.stop(); } catch (Exception ignored) {}
                        try { track.release(); } catch (Exception ignored) {}
                    }
                    if (notifyEnded) {
                        notifyRoomCalibrationChanged(false, 0f);
                    }
                }
            }, "NomiRirSweepTx");
            sweepTxThread = t;
            t.start();
        }
    }

    private void signalAcousticEmittersStopNonBlocking() {
        sensorLiveStreamEnabled = false;
        pcPresenceWakeKnown = false;
        pcPresenceWakeRequested = false;
        pendingAcousticCancelReason.set(-1);
        stopAcousticSweepNonBlocking(false, false, false, -1);
    }

    private Thread detachSweepTxThread() {
        synchronized (acousticEmitterLock) {
            Thread sweepThread = sweepTxThread;
            sweepTxThread = null;
            return sweepThread;
        }
    }

    private void stopAcousticEmitters() {
        signalAcousticEmittersStopNonBlocking();
        detachSweepTxThread();
    }

    long clockElapsedMs() {
        return SystemClock.elapsedRealtime();
    }

    private static boolean sleepInterruptibly(long ms) {
        try {
            Thread.sleep(ms);
            return true;
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return false;
        }
    }

    private static void sleepQuietly(long ms) {
        sleepInterruptibly(ms);
    }
}
