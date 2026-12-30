package com.nomi.watchmic;

import android.content.Context;
import android.media.AudioManager;

/**
 * Unit tests for watch-side Room EQ calibration preflight checks,
 * cancel command encoding, and speaker audibility gating.
 */
public class RoomCalibrationPreflightTest {

    public static void main(String[] args) {
        TestSupport.resetPassed();
        testAcousticCmdPayloadEncoding();
        testPreflightGuards();
        System.out.println("RoomCalibrationPreflightTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static void testAcousticCmdPayloadEncoding() {
        byte[] pkt = new byte[12];
        int written = Protocol.encodeAcousticCmdPayload(pkt, 8, Protocol.ACOUSTIC_CMD_CANCEL_RIR_SWEEP,
                Protocol.ACOUSTIC_CANCEL_REASON_SPEAKER_MUTED, 0x2A);

        TestSupport.assertEquals("written len", Protocol.ACOUSTIC_CMD_PAYLOAD_LEN, written);
        TestSupport.assertEquals("version", Protocol.ACOUSTIC_CMD_VERSION, pkt[8] & 0xFF);
        TestSupport.assertEquals("cmd", Protocol.ACOUSTIC_CMD_CANCEL_RIR_SWEEP, pkt[9] & 0xFF);
        TestSupport.assertEquals("arg0 reason", Protocol.ACOUSTIC_CANCEL_REASON_SPEAKER_MUTED, pkt[10] & 0xFF);
        TestSupport.assertEquals("arg1", 0x2A, pkt[11] & 0xFF);

        Protocol.AcousticCmdPayload parsed = Protocol.parseAcousticCmdPayload(pkt, 8, written);
        TestSupport.assertTrue("parsed non-null", parsed != null);
        TestSupport.assertEquals("parsed cmd", Protocol.ACOUSTIC_CMD_CANCEL_RIR_SWEEP, parsed.cmd);
        TestSupport.assertEquals("parsed arg0", Protocol.ACOUSTIC_CANCEL_REASON_SPEAKER_MUTED, parsed.arg0);
        TestSupport.assertEquals("parsed arg1", 0x2A, parsed.arg1);
    }

    private static void testPreflightGuards() {
        final AudioManager am = new AudioManager();
        AudioBridgeService svc = new AudioBridgeService() {
            @Override
            public Object getSystemService(String name) {
                if (Context.AUDIO_SERVICE.equals(name)) {
                    return am;
                }
                return super.getSystemService(name);
            }
        };

        // 1. Pure preflight guard matrix
        TestSupport.assertEquals("non-USB stream rejected", Protocol.ACOUSTIC_CANCEL_REASON_NOT_USB,
                AudioBridgeService.evaluateAcousticSweepPreflight(false, Mode.USB, true, false, true));
        TestSupport.assertEquals("Wi-Fi mode rejected", Protocol.ACOUSTIC_CANCEL_REASON_NOT_USB,
                AudioBridgeService.evaluateAcousticSweepPreflight(true, Mode.WIFI, true, false, true));
        TestSupport.assertEquals("stopped session rejected", Protocol.ACOUSTIC_CANCEL_REASON_NOT_USB,
                AudioBridgeService.evaluateAcousticSweepPreflight(true, Mode.USB, false, false, true));
        TestSupport.assertEquals("muted mic rejected", Protocol.ACOUSTIC_CANCEL_REASON_MIC_MUTED,
                AudioBridgeService.evaluateAcousticSweepPreflight(true, Mode.USB, true, true, true));
        TestSupport.assertEquals("muted speaker rejected", Protocol.ACOUSTIC_CANCEL_REASON_SPEAKER_MUTED,
                AudioBridgeService.evaluateAcousticSweepPreflight(true, Mode.USB, true, false, false));
        TestSupport.assertEquals("valid USB preflight passes", -1,
                AudioBridgeService.evaluateAcousticSweepPreflight(true, Mode.USB, true, false, true));

        // 2. Live AudioManager speaker audibility check + idle service preflight
        svc.onCreate();
        try {
            TestSupport.assertEquals("idle service rejected as NOT_USB", Protocol.ACOUSTIC_CANCEL_REASON_NOT_USB,
                    svc.checkAcousticSweepPreflight(true));
            am.streamVolume = 0;
            TestSupport.assertTrue("speaker not audible at vol 0", !svc.isWatchSpeakerAudible());
            am.streamVolume = 5;
            TestSupport.assertTrue("speaker audible at vol 5", svc.isWatchSpeakerAudible());

            // 3. Idle cancel is a safe no-op
            TestSupport.assertTrue("not active initially", !svc.isRoomCalibrationActive());
            svc.cancelAcousticSweepCalibration();
            TestSupport.assertTrue("still not active after idle cancel", !svc.isRoomCalibrationActive());
        } finally {
            svc.onDestroy();
        }
    }
}
