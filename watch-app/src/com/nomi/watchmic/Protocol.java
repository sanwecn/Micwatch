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

    public static final byte FLAG_MUTED = 0x01;
    public static final byte FLAG_DUPLEX = 0x02;
    public static final byte FLAG_SET_MUTE = 0x04;
    public static final byte FLAG_SET_DUPLEX = 0x08;
    public static final byte FLAG_SET_MIC_GAIN = 0x10;
    public static final byte FLAG_CTRL_ACK = 0x20;
    public static final byte FLAG_TELEMETRY = 0x40;

    public static final int TELEMETRY_PAYLOAD_LEN = 3; // [ctrlAckSeq, micGainX2, spkVolPct]
    public static final int SPK_VOL_UNKNOWN = 0xFF;

    public static byte encodeMicGain(float gain) {
        float clamped = Math.max(6.0f, Math.min(50.0f, gain));
        return (byte) (Math.round(clamped * 2.0f) & 0xFF);
    }

    public static float decodeMicGain(int encoded) {
        int v = encoded & 0xFF;
        if (v < 12 || v > 100) return -1.0f;
        return v * 0.5f;
    }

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
