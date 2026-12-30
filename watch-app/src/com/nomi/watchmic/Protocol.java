package com.nomi.watchmic;

import java.util.UUID;

public final class Protocol {
    public static final String USB_SOCKET_NAME = "nomi_watchmic_usb";
    // Android Process.SHELL_UID (AID_SHELL, used by adbd); defined explicitly for API 28 SDK compatibility.
    public static final int USB_SHELL_UID = 2000;
    public static final int UDP_DISCOVERY_PORT = 19678;
    public static final int UDP_UPLINK_PORT = 19679;
    public static final int UDP_DOWNLINK_PORT = 19680;

    public static final UUID BT_SPP_UUID =
            UUID.fromString("00001101-0000-1000-8000-00805F9B34FB");

    public static final byte MAGIC_0 = 0x4E; // 'N'
    public static final byte MAGIC_1 = 0x4D; // 'M'

    public static final byte TYPE_MIC_AUDIO = 0x01;
    public static final byte TYPE_SPK_AUDIO = 0x02;
    public static final byte TYPE_CTRL = 0x03;
    public static final byte TYPE_HEARTBEAT = 0x04; // Also used for DTX silence/mute keepalive
    public static final byte TYPE_KEY_SYNC = 0x05;  // USB loopback-only 256-bit Wi-Fi PSK sync
    public static final byte TYPE_TELEMETRY = 0x06; // Low-frequency compact binary watch telemetry summary
    public static final byte TYPE_PRESENCE_WAKE = 0x07; // Ambient light sudden-change PC display wake event

    public static final byte PRESENCE_WAKE_VERSION = 0x01;
    public static final int PRESENCE_WAKE_PAYLOAD_LEN = 6;
    public static final int PRESENCE_REASON_LIGHT_DROP = 0x01;
    public static final int PRESENCE_REASON_LIGHT_RISE = 0x02;

    public static final byte TELEMETRY_VERSION = 0x01;
    public static final int TELEMETRY_PAYLOAD_LEN = 24;
    public static final int TELEMETRY_FLAG_MUTED = 0x01;
    public static final int TELEMETRY_FLAG_DUPLEX = 0x02;
    public static final int TELEMETRY_FLAG_LOW_LATENCY_TRACK = 0x04;
    public static final int TELEMETRY_FLAG_ECHO_SUPPRESSED = 0x08;
    public static final int TELEMETRY_FLAG_PRESENCE_LIGHT_ACTIVE = 0x10;

    public static final byte FLAG_MUTED = 0x01;
    public static final byte FLAG_DUPLEX = 0x02;

    // Wi-Fi per-packet AES-256-GCM framing & handshake constants
    public static final byte WIFI_CRYPTO_VERSION = 0x01;
    public static final int WIFI_CRYPTO_HEADER_LEN = 10;       // version(1) + type(1) + counter(8) [AAD]
    public static final int WIFI_CRYPTO_INNER_HEADER_LEN = 5;  // flags(1) + batt(1) + srKhz(1) + seq(2)
    public static final int WIFI_CRYPTO_TAG_LEN = 16;          // 128-bit GCM authentication tag
    public static final int WIFI_CRYPTO_NONCE_LEN = 12;        // 4-byte direction salt + 8-byte counter BE
    public static final int WIFI_CRYPTO_KEY_LEN = 32;          // 256-bit AES / PSK
    public static final int WIFI_CRYPTO_SALT_LEN = 4;          // 32-bit per-direction nonce prefix
    public static final int WIFI_CRYPTO_HS_NONCE_LEN = 16;     // 128-bit random session handshake nonce
    public static final int WIFI_CRYPTO_HS_AUTH_LEN = 16;      // 128-bit truncated HMAC-SHA256 authenticator
    public static final int WIFI_CRYPTO_MIN_PACKET_LEN =
            WIFI_CRYPTO_HEADER_LEN + WIFI_CRYPTO_INNER_HEADER_LEN + WIFI_CRYPTO_TAG_LEN; // 31 bytes
    public static final long WIFI_CRYPTO_MAX_COUNTER = 0xFFFFFF00L; // Trigger fresh handshake well before wrap

    public static final int SR_USB = 48000;
    public static final int SR_WIFI = 16000;
    public static final int SR_BT = 16000;

    // 10ms frames on USB for ultra-low latency; 20ms frames on Wi-Fi/BT for wireless efficiency
    public static final int USB_FRAME_MS = 10;
    public static final int WIRELESS_FRAME_MS = 20;

    public static int frameSamples(int sampleRate, int frameMs) {
        return (sampleRate * frameMs) / 1000;
    }

    private static int clampU8(int value) {
        if (value < 0) return 0;
        if (value > 0xFF) return 0xFF;
        return value;
    }

    private static int clampU16(int value) {
        if (value < 0) return 0;
        if (value > 0xFFFF) return 0xFFFF;
        return value;
    }

    private static void putU16BE(byte[] dst, int offset, int value) {
        int clamped = clampU16(value);
        dst[offset] = (byte) ((clamped >>> 8) & 0xFF);
        dst[offset + 1] = (byte) (clamped & 0xFF);
    }

    /**
     * Encodes a 24-byte privacy-safe watch telemetry summary into dst[offset..offset+23].
     * Contains only aggregate operational counters (no audio, no IPs, no MACs, no serials).
     */
    public static int encodeTelemetryPayload(
            byte[] dst,
            int offset,
            int modeCode,
            int telemetryFlags,
            int batteryPct,
            int sampleRateHz,
            int sessionDurationSec,
            int audioReadErrors,
            int audioTrackUnderruns,
            int dtxPermille,
            int wifiRehandshakes,
            int bridgeErrorCount,
            int lastBridgeErrorOrdinal,
            int batteryDropPct,
            int micGainDeci,
            int watchVersionCode) {
        if (dst == null || offset < 0 || offset + TELEMETRY_PAYLOAD_LEN > dst.length) {
            throw new IllegalArgumentException("Telemetry buffer too small");
        }
        int clampedBatt = Math.max(0, Math.min(100, batteryPct));
        int clampedDrop = Math.max(0, Math.min(100, batteryDropPct));
        int clampedDtx = Math.max(0, Math.min(1000, dtxPermille));
        int srHundreds = Math.max(0, sampleRateHz / 100);

        dst[offset] = TELEMETRY_VERSION;
        dst[offset + 1] = (byte) clampU8(modeCode);
        dst[offset + 2] = (byte) clampU8(telemetryFlags);
        dst[offset + 3] = (byte) clampedBatt;
        putU16BE(dst, offset + 4, srHundreds);
        putU16BE(dst, offset + 6, sessionDurationSec);
        putU16BE(dst, offset + 8, audioReadErrors);
        putU16BE(dst, offset + 10, audioTrackUnderruns);
        putU16BE(dst, offset + 12, clampedDtx);
        putU16BE(dst, offset + 14, wifiRehandshakes);
        putU16BE(dst, offset + 16, bridgeErrorCount);
        dst[offset + 18] = (byte) clampU8(lastBridgeErrorOrdinal);
        dst[offset + 19] = (byte) clampedDrop;
        putU16BE(dst, offset + 20, micGainDeci);
        putU16BE(dst, offset + 22, watchVersionCode);
        return TELEMETRY_PAYLOAD_LEN;
    }

    /**
     * Encodes a 6-byte privacy-safe ambient-light presence wake event into dst[offset..offset+5]:
     *   [0] version (0x01)
     *   [1] reason (1=LIGHT_DROP, 2=LIGHT_RISE)
     *   [2..3] baselineLux (uint16 BE)
     *   [4..5] currentLux (uint16 BE)
     */
    public static int encodePresenceWakePayload(
            byte[] dst,
            int offset,
            int reason,
            int baselineLux,
            int currentLux) {
        if (dst == null || offset < 0 || offset + PRESENCE_WAKE_PAYLOAD_LEN > dst.length) {
            throw new IllegalArgumentException("Presence wake buffer too small");
        }
        dst[offset] = PRESENCE_WAKE_VERSION;
        dst[offset + 1] = (byte) clampU8(reason);
        putU16BE(dst, offset + 2, baselineLux);
        putU16BE(dst, offset + 4, currentLux);
        return PRESENCE_WAKE_PAYLOAD_LEN;
    }

    public static final String DISCOVER_WATCH_PREFIX = "NOMI_WATCH_HELLO:";
    public static final String DISCOVER_PC_PREFIX = "NOMI_PC_HERE:";

    // SPAKE2-P256 PAKE Wi-Fi pairing protocol (UDP 19678)
    public static final String PAIR_M1_PREFIX = "NOMI_PAIR_M1:";
    public static final String PAIR_M2_PREFIX = "NOMI_PAIR_M2:";
    public static final String PAIR_M3_PREFIX = "NOMI_PAIR_M3:";
    public static final String PAIR_M4_PREFIX = "NOMI_PAIR_M4:";
    public static final String PAIR_ERR_PREFIX = "NOMI_PAIR_ERR:";
    public static final String PAIR_PROTOCOL_VERSION = "v1";
    public static final int WIFI_PAKE_SESSION_ID_LEN = 16;
    public static final long WIFI_PAKE_WINDOW_MS = 120_000L; // 120-second pairing window
    public static final int WIFI_PAKE_MAX_ATTEMPTS = 5;      // Strict online attempt limit

    private Protocol() {}
}
