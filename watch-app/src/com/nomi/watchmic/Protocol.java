package com.nomi.watchmic;

import java.util.UUID;

public final class Protocol {
    public static final int TCP_USB_PORT = 19681;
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
    public static final byte TYPE_PAIR_KEY = 0x05;  // Trusted USB-only 32-byte Wi-Fi PSK provisioning

    public static final byte FLAG_MUTED = 0x01;
    public static final byte FLAG_DUPLEX = 0x02;
    public static final byte FLAG_ENCRYPTED = 0x04; // Audio payload encrypted with AES-128-GCM

    // Authenticated Wi-Fi UDP packet layout (Encrypt-then-MAC):
    // [0] type, [1] flags, [2] batt, [3] srKhz, [4..7] sessionId (BE), [8..13] seq48 (BE)
    // followed by optional AEAD ciphertext + 16-byte GCM tag, followed by 16-byte truncated HMAC-SHA256 tag.
    public static final int UDP_PSK_LEN = 32;
    public static final int UDP_NONCE_LEN = 16;
    public static final int UDP_HEADER_LEN = 14;
    public static final int UDP_HMAC_TAG_LEN = 16;
    public static final int UDP_GCM_TAG_LEN = 16;
    public static final int UDP_GCM_IV_LEN = 12;
    public static final int UDP_MIN_AUTH_PACKET_LEN = UDP_HEADER_LEN + UDP_HMAC_TAG_LEN;
    public static final byte UDP_DIR_WATCH_TO_PC = 0x01;
    public static final byte UDP_DIR_PC_TO_WATCH = 0x02;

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
    public static final String DISCOVER_PC_PROBE_PREFIX = "NOMI_PC_PROBE:";

    private Protocol() {}
}
