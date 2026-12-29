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
    public static final byte TYPE_PAIR_KEY = 0x05; // USB-only provisioning: keyId[8] || key[32]

    public static final byte FLAG_MUTED = 0x01;
    public static final byte FLAG_DUPLEX = 0x02;

    // Authenticated Wi-Fi UDP wire protocol v1 (AES-256-GCM)
    public static final byte WIFI_AUTH_VERSION = 0x01;
    public static final byte WIFI_DIR_WATCH_TO_PC = 0x01;
    public static final byte WIFI_DIR_PC_TO_WATCH = 0x02;
    public static final byte WIFI_DIR_DISCOVERY_WATCH = 0x03;
    public static final byte WIFI_DIR_DISCOVERY_PC = 0x04;

    public static final int WIFI_KEY_BYTES = 32;
    public static final int WIFI_KEY_ID_BYTES = 8;
    public static final int WIFI_PAIR_PAYLOAD_BYTES = WIFI_KEY_ID_BYTES + WIFI_KEY_BYTES;
    public static final int WIFI_AUTH_NONCE_BYTES = 12;
    public static final int WIFI_AUTH_HEADER_BYTES = 20;
    public static final int WIFI_AUTH_TAG_BYTES = 16;
    public static final int WIFI_AUTH_OVERHEAD_BYTES = WIFI_AUTH_HEADER_BYTES + WIFI_AUTH_TAG_BYTES;
    public static final int WIFI_MAX_UDP_PACKET_BYTES = 1200;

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
