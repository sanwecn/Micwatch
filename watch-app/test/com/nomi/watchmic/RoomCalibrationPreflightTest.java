package com.nomi.watchmic;

import android.content.Context;
import android.media.AudioManager;
import java.util.Arrays;

/**
 * Unit tests for watch-side Room EQ calibration preflight checks,
 * cancel command encoding, speaker audibility gating, and RIR sweep synthesis.
 */
public class RoomCalibrationPreflightTest {

    public static void main(String[] args) {
        TestSupport.resetPassed();
        testAcousticCmdPayloadEncoding();
        testPreflightGuards();
        testRirSweepSynthesisParityAndStructure();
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

    private static byte[] synthesizeRirSweepReference(int sr) {
        final int markerN = (int) Math.round(0.060 * sr);
        final int gapN = (int) Math.round(0.040 * sr);
        final int sweepN = (int) Math.round(0.600 * sr);
        final int tailN = (int) Math.round(0.080 * sr);
        final int totalN = markerN + gapN + sweepN + tailN;
        byte[] pcmBytes = new byte[totalN * 2];

        final double amp = 0.22 * 32767.0;
        final int fadeN = 240;
        for (int i = 0; i < markerN; i++) {
            double env = 1.0;
            if (i < fadeN) env = 0.5 - 0.5 * Math.cos(Math.PI * i / fadeN);
            else if (i > markerN - fadeN) env = 0.5 - 0.5 * Math.cos(Math.PI * (markerN - i) / fadeN);
            int v = (int) Math.round(amp * env * Math.sin(2.0 * Math.PI * 4000.0 * i / sr));
            pcmBytes[i * 2] = (byte) (v & 0xFF);
            pcmBytes[i * 2 + 1] = (byte) ((v >> 8) & 0xFF);
        }
        final double f0 = 250.0;
        final double f1 = 12000.0;
        final double dur = 0.600;
        final double kConst = dur * f0 / Math.log(f1 / f0);
        final int sweepStart = markerN + gapN;
        for (int i = 0; i < sweepN; i++) {
            double tt = i / (double) sr;
            double phase = 2.0 * Math.PI * kConst * (Math.exp(tt * Math.log(f1 / f0) / dur) - 1.0);
            double env = 1.0;
            if (i < fadeN) env = 0.5 - 0.5 * Math.cos(Math.PI * i / fadeN);
            else if (i > sweepN - fadeN) env = 0.5 - 0.5 * Math.cos(Math.PI * (sweepN - i) / fadeN);
            int v = (int) Math.round(amp * env * Math.sin(phase));
            int idx = (sweepStart + i) * 2;
            pcmBytes[idx] = (byte) (v & 0xFF);
            pcmBytes[idx + 1] = (byte) ((v >> 8) & 0xFF);
        }
        return pcmBytes;
    }

    private static short readPcm16Le(byte[] pcm, int sampleIndex) {
        int off = sampleIndex * 2;
        return (short) ((pcm[off] & 0xFF) | ((pcm[off + 1] & 0xFF) << 8));
    }

    private static void testRirSweepSynthesisParityAndStructure() {
        final int sr = Protocol.SR_USB;
        final int markerN = (int) Math.round(0.060 * sr);
        final int gapN = (int) Math.round(0.040 * sr);
        final int sweepN = (int) Math.round(0.600 * sr);
        final int tailN = (int) Math.round(0.080 * sr);
        final int totalN = markerN + gapN + sweepN + tailN;
        final int sweepStart = markerN + gapN;
        final int tailStart = sweepStart + sweepN;
        final int fadeN = 240;
        final double amp = 0.22 * 32767.0;
        final int maxAllowedPeak = (int) Math.round(amp);

        byte[] expected = synthesizeRirSweepReference(sr);
        byte[] actual = AudioBridgeService.synthesizeRirSweepPcm16Le(sr);

        TestSupport.assertEquals("total sample count", 37440, totalN);
        TestSupport.assertEquals("PCM16 byte length", totalN * 2, actual.length);

        int maxLsbError = 0;
        int firstDiffSample = -1;
        for (int i = 0; i < totalN; i++) {
            int diff = Math.abs(readPcm16Le(expected, i) - readPcm16Le(actual, i));
            if (diff > maxLsbError) {
                maxLsbError = diff;
                if (firstDiffSample < 0) firstDiffSample = i;
            }
        }
        TestSupport.assertEquals("max LSB error across all 37,440 samples (firstDiff=" + firstDiffSample + ")",
                0, maxLsbError);
        TestSupport.assertTrue("exact byte-for-byte parity", Arrays.equals(expected, actual));

        // Silent gap and tail regions
        int nonZeroGap = 0;
        for (int i = markerN; i < sweepStart; i++) {
            if (readPcm16Le(actual, i) != 0) nonZeroGap++;
        }
        TestSupport.assertEquals("silent gap samples are zero", 0, nonZeroGap);

        int nonZeroTail = 0;
        for (int i = tailStart; i < totalN; i++) {
            if (readPcm16Le(actual, i) != 0) nonZeroTail++;
        }
        TestSupport.assertEquals("silent tail samples are zero", 0, nonZeroTail);

        // Cosine fade-in/fade-out boundaries and peak amplitude bounds for marker
        TestSupport.assertEquals("marker fade-in starts at 0", 0, readPcm16Le(actual, 0));
        int markerEdgeBound = (int) Math.ceil(amp * (0.5 - 0.5 * Math.cos(Math.PI / fadeN))) + 1;
        TestSupport.assertTrue("marker fade-out end near 0",
                Math.abs(readPcm16Le(actual, markerN - 1)) <= markerEdgeBound);
        int maxAbsMarker = 0;
        for (int i = 0; i < markerN; i++) {
            int absVal = Math.abs(readPcm16Le(actual, i));
            if (absVal > maxAbsMarker) maxAbsMarker = absVal;
            if (i < fadeN) {
                int bound = (int) Math.ceil(amp * (0.5 - 0.5 * Math.cos(Math.PI * i / fadeN))) + 1;
                TestSupport.assertTrue("marker fade-in bound at " + i, absVal <= bound);
            } else if (i > markerN - fadeN) {
                int bound = (int) Math.ceil(amp * (0.5 - 0.5 * Math.cos(Math.PI * (markerN - i) / fadeN))) + 1;
                TestSupport.assertTrue("marker fade-out bound at " + i, absVal <= bound);
            }
        }
        TestSupport.assertTrue("marker peak within amplitude cap", maxAbsMarker <= maxAllowedPeak);
        TestSupport.assertTrue("marker reaches expected active amplitude", maxAbsMarker >= maxAllowedPeak - 10);

        // Cosine fade-in/fade-out boundaries and peak amplitude bounds for sweep
        TestSupport.assertEquals("sweep fade-in starts at 0", 0, readPcm16Le(actual, sweepStart));
        TestSupport.assertTrue("sweep fade-out end near 0",
                Math.abs(readPcm16Le(actual, sweepStart + sweepN - 1)) <= markerEdgeBound);
        int maxAbsSweep = 0;
        for (int i = 0; i < sweepN; i++) {
            int absVal = Math.abs(readPcm16Le(actual, sweepStart + i));
            if (absVal > maxAbsSweep) maxAbsSweep = absVal;
            if (i < fadeN) {
                int bound = (int) Math.ceil(amp * (0.5 - 0.5 * Math.cos(Math.PI * i / fadeN))) + 1;
                TestSupport.assertTrue("sweep fade-in bound at " + i, absVal <= bound);
            } else if (i > sweepN - fadeN) {
                int bound = (int) Math.ceil(amp * (0.5 - 0.5 * Math.cos(Math.PI * (sweepN - i) / fadeN))) + 1;
                TestSupport.assertTrue("sweep fade-out bound at " + i, absVal <= bound);
            }
        }
        TestSupport.assertTrue("sweep peak within amplitude cap", maxAbsSweep <= maxAllowedPeak);
        TestSupport.assertTrue("sweep reaches expected active amplitude", maxAbsSweep >= maxAllowedPeak - 10);
    }
}
