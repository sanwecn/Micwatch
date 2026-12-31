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
    public static final byte TYPE_DOOR_EVENT = 0x08;    // Barometer room door pressure-pulse event (Watch -> PC)
    public static final byte TYPE_DESK_ALERT = 0x09;    // AI Agent / Build / Door desk alert (PC -> Watch)
    public static final byte TYPE_ACOUSTIC_CMD = 0x0A;  // Room EQ sweep / Door sentinel / live sensor control (PC -> Watch)
    public static final byte TYPE_SENSOR_LIVE = 0x0B;   // Visibility-gated 8 Hz live sensor snapshot (Watch -> PC)

    public static final byte PRESENCE_WAKE_VERSION = 0x01;
    public static final int PRESENCE_WAKE_PAYLOAD_LEN = 6;
    public static final int PRESENCE_REASON_LIGHT_DROP = 0x01;
    public static final int PRESENCE_REASON_LIGHT_RISE = 0x02;

    public static final byte DOOR_EVENT_VERSION = 0x01;
    public static final int DOOR_EVENT_PAYLOAD_LEN = 8;
    public static final int DOOR_KIND_OPEN_DROP = 0x01;
    public static final int DOOR_KIND_CLOSE_RISE = 0x02;
    public static final int DOOR_KIND_SURGE = 0x03;

    public static final byte DESK_ALERT_VERSION = 0x01;
    public static final int DESK_ALERT_HEADER_LEN = 3;
    public static final int DESK_ALERT_MAX_LABEL_BYTES = 64;
    public static final int DESK_ALERT_SUCCESS = 0x01;
    public static final int DESK_ALERT_ERROR = 0x02;
    public static final int DESK_ALERT_INFO = 0x03;
    public static final int DESK_ALERT_DOOR = 0x04;

    public static final byte ACOUSTIC_CMD_VERSION = 0x01;
    public static final int ACOUSTIC_CMD_PAYLOAD_LEN = 4;
    public static final int ACOUSTIC_CMD_START_RIR_SWEEP = 0x01;
    public static final int ACOUSTIC_CMD_CANCEL_RIR_SWEEP = 0x02;
    public static final int ACOUSTIC_CMD_SET_DOOR_SENTINEL = 0x03;
    public static final int ACOUSTIC_CMD_SET_SENSOR_LIVE = 0x04;
    public static final int ACOUSTIC_CMD_SET_PRESENCE_WAKE = 0x05;

    public static final int DOOR_SENSITIVITY_MEDIUM = 0x00; // 3.2 Pa (default, wire-compatible with arg1=0)
    public static final int DOOR_SENSITIVITY_LOW = 0x01;    // 5.0 Pa
    public static final int DOOR_SENSITIVITY_HIGH = 0x02;   // 2.0 Pa

    public static final int ACOUSTIC_CANCEL_REASON_USER = 0x00;
    public static final int ACOUSTIC_CANCEL_REASON_MIC_MUTED = 0x01;
    public static final int ACOUSTIC_CANCEL_REASON_SPEAKER_MUTED = 0x02;
    public static final int ACOUSTIC_CANCEL_REASON_NOT_USB = 0x03;

    public static final byte SENSOR_LIVE_VERSION = 0x01;
    public static final int SENSOR_LIVE_PAYLOAD_LEN = 12;
    public static final int SENSOR_LIVE_HAS_LIGHT = 0x01;
    public static final int SENSOR_LIVE_HAS_BARO = 0x02;
    public static final int SENSOR_LIVE_CAP_KNOWN = 0x04;
    public static final int SENSOR_LIVE_HW_HAS_LIGHT = 0x08;
    public static final int SENSOR_LIVE_HW_HAS_PRESSURE = 0x10;
    public static final int SENSOR_LIVE_PAUSED_ON_WATCH = 0x20;

    public static final byte TELEMETRY_VERSION = 0x01;
    public static final int TELEMETRY_PAYLOAD_LEN = 24;
    public static final int MIN_COMPATIBLE_WATCH_VERSION_CODE = 8; // v1.8.0 extension protocol baseline
    public static final int EXPECTED_WATCH_VERSION_CODE = 9;       // v1.8.1 current companion target
    public static final int TELEMETRY_FLAG_MUTED = 0x01;
    public static final int TELEMETRY_FLAG_DUPLEX = 0x02;
    public static final int TELEMETRY_FLAG_LOW_LATENCY_TRACK = 0x04;
    public static final int TELEMETRY_FLAG_ECHO_SUPPRESSED = 0x08;
    public static final int TELEMETRY_FLAG_PRESENCE_LIGHT_ACTIVE = 0x10;
    public static final int TELEMETRY_FLAG_HAS_LIGHT = 0x20;
    public static final int TELEMETRY_FLAG_HAS_PRESSURE = 0x40;
    public static final int TELEMETRY_FLAG_PAUSED_ON_WATCH = 0x80;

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

    // 10ms frames for ultra-low-latency USB, 20ms frames for wireless stability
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

    private static int clampI16(int value) {
        if (value < -32767) return -32767;
        if (value > 32767) return 32767;
        return value;
    }

    private static void putI16BE(byte[] dst, int offset, int value) {
        int clamped = clampI16(value);
        dst[offset] = (byte) ((clamped >>> 8) & 0xFF);
        dst[offset + 1] = (byte) (clamped & 0xFF);
    }

    /**
     * Encodes an 8-byte barometer door pressure-pulse event into dst[offset..offset+7]:
     *   [0] version (0x01)
     *   [1] kind (1=OPEN_DROP, 2=CLOSE_RISE, 3=SURGE)
     *   [2..3] deltaDeciPa (int16 BE, signed peak delta in 0.1 Pa units)
     *   [4..5] noiseDeciPa (uint16 BE, ambient noise estimate in 0.1 Pa units)
     *   [6..7] durationMs (uint16 BE, pulse duration in milliseconds)
     */
    public static int encodeDoorEventPayload(
            byte[] dst,
            int offset,
            int kind,
            int deltaDeciPa,
            int noiseDeciPa,
            int durationMs) {
        if (dst == null || offset < 0 || offset + DOOR_EVENT_PAYLOAD_LEN > dst.length) {
            throw new IllegalArgumentException("Door event buffer too small");
        }
        dst[offset] = DOOR_EVENT_VERSION;
        dst[offset + 1] = (byte) clampU8(kind);
        putI16BE(dst, offset + 2, deltaDeciPa);
        putU16BE(dst, offset + 4, noiseDeciPa);
        putU16BE(dst, offset + 6, durationMs);
        return DOOR_EVENT_PAYLOAD_LEN;
    }

    public enum PayloadParseError {
        NONE,
        MALFORMED,
        VERSION_MISMATCH
    }

    public static boolean isKnownPcToWatchType(int type) {
        return type == TYPE_SPK_AUDIO
                || type == TYPE_CTRL
                || type == TYPE_HEARTBEAT
                || type == TYPE_KEY_SYNC
                || type == TYPE_DESK_ALERT
                || type == TYPE_ACOUSTIC_CMD;
    }

    public static final class DeskAlertPayload {
        public final int kind;
        public final String label;

        public DeskAlertPayload(int kind, String label) {
            this.kind = kind;
            this.label = label;
        }
    }

    public static final class DeskAlertParseResult {
        public final DeskAlertPayload payload;
        public final PayloadParseError error;
        public final int actualVersion;
        public final int expectedVersion;

        public DeskAlertParseResult(
                DeskAlertPayload payload, PayloadParseError error, int actualVersion, int expectedVersion) {
            this.payload = payload;
            this.error = error;
            this.actualVersion = actualVersion;
            this.expectedVersion = expectedVersion;
        }

        public boolean isOk() {
            return error == PayloadParseError.NONE && payload != null;
        }

        public boolean isVersionMismatch() {
            return error == PayloadParseError.VERSION_MISMATCH;
        }
    }

    /**
     * Parses a PC -> Watch TYPE_DESK_ALERT payload while distinguishing protocol version byte
     * mismatch from malformed/truncated payloads:
     *   [0] version (0x01), [1] kind (1..4), [2] labelLen (0..64), [3..] UTF-8 text.
     */
    public static DeskAlertParseResult parseDeskAlertPayloadDetailed(byte[] data, int offset, int len) {
        if (data == null || offset < 0 || len < 1 || offset + len > data.length) {
            return new DeskAlertParseResult(null, PayloadParseError.MALFORMED, -1, DESK_ALERT_VERSION & 0xFF);
        }
        int version = data[offset] & 0xFF;
        if (version != (DESK_ALERT_VERSION & 0xFF)) {
            return new DeskAlertParseResult(
                    null, PayloadParseError.VERSION_MISMATCH, version, DESK_ALERT_VERSION & 0xFF);
        }
        if (len < DESK_ALERT_HEADER_LEN) {
            return new DeskAlertParseResult(null, PayloadParseError.MALFORMED, version, DESK_ALERT_VERSION & 0xFF);
        }
        int kind = data[offset + 1] & 0xFF;
        if (kind < DESK_ALERT_SUCCESS || kind > DESK_ALERT_DOOR) {
            return new DeskAlertParseResult(null, PayloadParseError.MALFORMED, version, DESK_ALERT_VERSION & 0xFF);
        }
        int labelLen = data[offset + 2] & 0xFF;
        if (labelLen > DESK_ALERT_MAX_LABEL_BYTES || DESK_ALERT_HEADER_LEN + labelLen > len) {
            return new DeskAlertParseResult(null, PayloadParseError.MALFORMED, version, DESK_ALERT_VERSION & 0xFF);
        }
        String raw = new String(
                data, offset + DESK_ALERT_HEADER_LEN, labelLen, java.nio.charset.StandardCharsets.UTF_8);
        StringBuilder clean = new StringBuilder(raw.length());
        for (int i = 0; i < raw.length(); i++) {
            char c = raw.charAt(i);
            if (c >= 0x20 && c != 0x7F) {
                clean.append(c);
            } else if (c == '\t' || c == '\n' || c == '\r') {
                clean.append(' ');
            }
        }
        return new DeskAlertParseResult(
                new DeskAlertPayload(kind, clean.toString().trim()),
                PayloadParseError.NONE,
                version,
                DESK_ALERT_VERSION & 0xFF);
    }

    /**
     * Parses a PC -> Watch TYPE_DESK_ALERT payload:
     *   [0] version (0x01), [1] kind (1..4), [2] labelLen (0..64), [3..] UTF-8 text.
     */
    public static DeskAlertPayload parseDeskAlertPayload(byte[] data, int offset, int len) {
        return parseDeskAlertPayloadDetailed(data, offset, len).payload;
    }

    public static final class AcousticCmdPayload {
        public final int cmd;
        public final int arg0;
        public final int arg1;

        public AcousticCmdPayload(int cmd, int arg0, int arg1) {
            this.cmd = cmd;
            this.arg0 = arg0;
            this.arg1 = arg1;
        }
    }

    public static final class AcousticCmdParseResult {
        public final AcousticCmdPayload payload;
        public final PayloadParseError error;
        public final int actualVersion;
        public final int expectedVersion;

        public AcousticCmdParseResult(
                AcousticCmdPayload payload, PayloadParseError error, int actualVersion, int expectedVersion) {
            this.payload = payload;
            this.error = error;
            this.actualVersion = actualVersion;
            this.expectedVersion = expectedVersion;
        }

        public boolean isOk() {
            return error == PayloadParseError.NONE && payload != null;
        }

        public boolean isVersionMismatch() {
            return error == PayloadParseError.VERSION_MISMATCH;
        }
    }

    public static AcousticCmdParseResult parseAcousticCmdPayloadDetailed(byte[] data, int offset, int len) {
        if (data == null || offset < 0 || len < 1 || offset + len > data.length) {
            return new AcousticCmdParseResult(null, PayloadParseError.MALFORMED, -1, ACOUSTIC_CMD_VERSION & 0xFF);
        }
        int version = data[offset] & 0xFF;
        if (version != (ACOUSTIC_CMD_VERSION & 0xFF)) {
            return new AcousticCmdParseResult(
                    null, PayloadParseError.VERSION_MISMATCH, version, ACOUSTIC_CMD_VERSION & 0xFF);
        }
        if (len < ACOUSTIC_CMD_PAYLOAD_LEN) {
            return new AcousticCmdParseResult(null, PayloadParseError.MALFORMED, version, ACOUSTIC_CMD_VERSION & 0xFF);
        }
        int cmd = data[offset + 1] & 0xFF;
        int arg0 = data[offset + 2] & 0xFF;
        int arg1 = data[offset + 3] & 0xFF;
        return new AcousticCmdParseResult(
                new AcousticCmdPayload(cmd, arg0, arg1),
                PayloadParseError.NONE,
                version,
                ACOUSTIC_CMD_VERSION & 0xFF);
    }

    public static AcousticCmdPayload parseAcousticCmdPayload(byte[] data, int offset, int len) {
        return parseAcousticCmdPayloadDetailed(data, offset, len).payload;
    }

    public static int encodeAcousticCmdPayload(byte[] dst, int offset, int cmd, int arg0, int arg1) {
        if (dst == null || offset < 0 || offset + ACOUSTIC_CMD_PAYLOAD_LEN > dst.length) {
            throw new IllegalArgumentException("Acoustic cmd buffer too small");
        }
        dst[offset] = ACOUSTIC_CMD_VERSION;
        dst[offset + 1] = (byte) clampU8(cmd);
        dst[offset + 2] = (byte) clampU8(arg0);
        dst[offset + 3] = (byte) clampU8(arg1);
        return ACOUSTIC_CMD_PAYLOAD_LEN;
    }

    /**
     * Encodes a 12-byte visibility-gated live sensor telemetry snapshot into dst[offset..offset+11]:
     *   [0] version (0x01)
     *   [1] flags (bit0=HAS_LIGHT, bit1=HAS_BARO)
     *   [2..3] currentLux (uint16 BE)
     *   [4..5] baselineLux (uint16 BE)
     *   [6..7] baroDeltaDeciPa (int16 BE, signed 0.1 Pa)
     *   [8..9] baroThresholdDeciPa (uint16 BE, 0.1 Pa)
     *   [10..11] baroBaseCentiHpaOffset (uint16 BE, (baseHpa - 800.0) * 100)
     */
    public static int encodeSensorLivePayload(
            byte[] dst,
            int offset,
            int sensorFlags,
            int currentLux,
            int baselineLux,
            int baroDeltaDeciPa,
            int baroThresholdDeciPa,
            int baroBaseCentiHpaOffset) {
        if (dst == null || offset < 0 || offset + SENSOR_LIVE_PAYLOAD_LEN > dst.length) {
            throw new IllegalArgumentException("Sensor live buffer too small");
        }
        dst[offset] = SENSOR_LIVE_VERSION;
        dst[offset + 1] = (byte) clampU8(sensorFlags);
        putU16BE(dst, offset + 2, currentLux);
        putU16BE(dst, offset + 4, baselineLux);
        putI16BE(dst, offset + 6, baroDeltaDeciPa);
        putU16BE(dst, offset + 8, baroThresholdDeciPa);
        putU16BE(dst, offset + 10, baroBaseCentiHpaOffset);
        return SENSOR_LIVE_PAYLOAD_LEN;
    }

    public static final String DISCOVER_WATCH_PREFIX = "NOMI_WATCH_HELLO:";
    public static final String DISCOVER_PC_PREFIX = "NOMI_PC_HERE:";

    private Protocol() {}
}
