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
    public static final byte TYPE_PAIR_PSK = 0x05;  // USB-only: provisions 256-bit Wi-Fi PSK
    public static final byte TYPE_HS_INIT = 0x10;   // Wi-Fi UDP handshake msg 1 (Watch -> PC)
    public static final byte TYPE_HS_RESP = 0x11;   // Wi-Fi UDP handshake msg 2 (PC -> Watch)
    public static final byte TYPE_HS_FIN = 0x12;    // Wi-Fi UDP handshake msg 3 (Watch -> PC)

    public static final byte WIFI_PROTO_VERSION = 0x01;
    public static final int WIFI_PSK_LEN = 32;
    public static final int WIFI_NONCE_LEN = 16;
    public static final int WIFI_MAC_LEN = 32;
    public static final int WIFI_AEAD_KEY_LEN = 16;
    public static final int WIFI_AEAD_NONCE_LEN = 12;
    public static final int WIFI_AEAD_HEADER_LEN = 16;
    public static final int WIFI_AEAD_TAG_LEN = 16;
    public static final int WIFI_AEAD_MIN_PACKET_LEN = WIFI_AEAD_HEADER_LEN + WIFI_AEAD_TAG_LEN;
    public static final int WIFI_HS_INIT_LEN = 2 + 4 + WIFI_NONCE_LEN + WIFI_MAC_LEN;          // 54
    public static final int WIFI_HS_RESP_LEN = 2 + 4 + WIFI_NONCE_LEN * 2 + WIFI_MAC_LEN;      // 70
    public static final int WIFI_HS_FIN_LEN = 2 + 4 + WIFI_MAC_LEN;                            // 38
    public static final int WIFI_REPLAY_WINDOW_SIZE = 64;

    public static final byte FLAG_MUTED = 0x01;
    public static final byte FLAG_DUPLEX = 0x02;

    public static final int SR_USB = 48000;
    public static final int SR_WIFI = 16000;
    public static final int SR_BT = 16000;

    // 10ms frames on USB for ultra-low latency; 20ms frames on Wi-Fi/BT for wireless efficiency
    public static final int USB_FRAME_MS = 10;
    public static final int WIRELESS_FRAME_MS = 20;

    public static int frameSamples(int sampleRate, int frameMs) {
        return (sampleRate * frameMs) / 1000;
    }

    public static int frameBytes(int sampleRate, int frameMs) {
        return frameSamples(sampleRate, frameMs) * 2;
    }

    public static final String DISCOVER_WATCH_PREFIX = "NOMI_WATCH_HELLO:";
    public static final String DISCOVER_PC_PREFIX = "NOMI_PC_HERE:";

    private Protocol() {}
}
