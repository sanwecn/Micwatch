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
    public static final byte TYPE_KEY_SYNC = 0x05;  // USB loopback 256-bit paired key sync
    public static final byte TYPE_HANDSHAKE_INIT = 0x10;
    public static final byte TYPE_HANDSHAKE_RESP = 0x11;

    public static final byte FLAG_MUTED = 0x01;
    public static final byte FLAG_DUPLEX = 0x02;

    // Versioned AES-256-GCM UDP packet envelope:
    // [0] version (0x01), [1] type, [2] flags, [3] battery, [4] srKhz, [5] reserved (0x00),
    // [6..9] sessionId (BE uint32), [10..17] counter (BE uint64),
    // [18..18+N-1] ciphertext, [18+N..34+N-1] 16-byte GCM tag.
    public static final byte CRYPTO_VERSION_V1 = 0x01;
    public static final int UDP_ENC_HEADER_LEN = 18;
    public static final int GCM_NONCE_LEN = 12;
    public static final int GCM_TAG_LEN = 16;
    public static final int GCM_TAG_BITS = 128;
    public static final int KEY_LEN = 32;
    public static final int NONCE_CHALLENGE_LEN = 16;
    public static final int HMAC_LEN = 32;
    public static final int HANDSHAKE_PACKET_LEN = 2 + 4 + NONCE_CHALLENGE_LEN + HMAC_LEN; // 54 bytes
    public static final byte DIR_UPLINK = 0x01;   // Watch -> PC
    public static final byte DIR_DOWNLINK = 0x02; // PC -> Watch
    // Enforce rekey well before 56-bit nonce counter limit (2^56 - 1)
    public static final long MAX_PACKET_COUNTER = (1L << 55);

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
