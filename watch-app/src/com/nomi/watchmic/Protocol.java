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
    public static final byte TYPE_VERSION_HELLO = 0x06; // Optional USB/BT protocol & app version negotiation

    public static final String APP_VERSION = "1.6.0";
    public static final int STREAM_PROTOCOL_VERSION = 2;
    public static final int STREAM_PROTOCOL_MIN_VERSION = 1;
    public static final int VERSION_HELLO_MAX_APP_LEN = 32;

    public static final class VersionHelloInfo {
        public final int protocolVersion;
        public final int minProtocolVersion;
        public final String appVersion;

        public VersionHelloInfo(int protocolVersion, int minProtocolVersion, String appVersion) {
            this.protocolVersion = protocolVersion;
            this.minProtocolVersion = minProtocolVersion;
            this.appVersion = appVersion;
        }
    }

    public static byte[] buildVersionHelloPayload(int protocolVersion, int minProtocolVersion, String appVersion) {
        String ver = (appVersion != null) ? appVersion : "";
        byte[] verBytes = ver.getBytes(java.nio.charset.StandardCharsets.UTF_8);
        int len = Math.min(verBytes.length, VERSION_HELLO_MAX_APP_LEN);
        byte[] payload = new byte[3 + len];
        payload[0] = (byte) (protocolVersion & 0xFF);
        payload[1] = (byte) (minProtocolVersion & 0xFF);
        payload[2] = (byte) (len & 0xFF);
        System.arraycopy(verBytes, 0, payload, 3, len);
        return payload;
    }

    public static byte[] buildVersionHelloPayload() {
        return buildVersionHelloPayload(STREAM_PROTOCOL_VERSION, STREAM_PROTOCOL_MIN_VERSION, APP_VERSION);
    }

    public static VersionHelloInfo parseVersionHelloPayload(byte[] data, int offset, int length) {
        if (data == null || offset < 0 || length < 3 || offset + length > data.length) {
            return null;
        }
        int protoVer = data[offset] & 0xFF;
        int minProtoVer = data[offset + 1] & 0xFF;
        int appLen = data[offset + 2] & 0xFF;
        if (protoVer == 0 || minProtoVer == 0 || minProtoVer > protoVer) {
            return null;
        }
        if (appLen > VERSION_HELLO_MAX_APP_LEN || length != 3 + appLen) {
            return null;
        }
        for (int i = 0; i < appLen; i++) {
            int c = data[offset + 3 + i] & 0xFF;
            if (c < 0x20 || c > 0x7E) {
                return null;
            }
        }
        String appVer = new String(data, offset + 3, appLen, java.nio.charset.StandardCharsets.US_ASCII);
        return new VersionHelloInfo(protoVer, minProtoVer, appVer);
    }

    public static boolean isStreamProtocolCompatible(int localProto, int localMinProto, int peerProto, int peerMinProto) {
        if (localProto <= 0 || localMinProto <= 0 || peerProto <= 0 || peerMinProto <= 0) {
            return false;
        }
        return peerProto >= localMinProto && localProto >= peerMinProto;
    }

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

    public static final String DISCOVER_WATCH_PREFIX = "NOMI_WATCH_HELLO:";
    public static final String DISCOVER_PC_PREFIX = "NOMI_PC_HERE:";

    private Protocol() {}
}
