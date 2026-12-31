package com.nomi.watchmic;

import java.lang.reflect.Method;
import java.util.Arrays;

/**
 * Unit tests for AudioBridgeService DSP Pass 2 PCM16 tanh lookup table,
 * postScale branch hoisting, clamping, and little-endian byte packing.
 */
public class AudioBridgeDspTest {

    public static void main(String[] args) throws Exception {
        TestSupport.resetPassed();
        testLutPropertiesAndAccuracy();
        testProcessShortsAccuracyAcrossRange();
        testPostScaleEdgeCases();
        testZeroAndNegativeSamples();
        testLittleEndianPackingAndOffset();
        testMultiFrameContinuityNormalizedEquivalence();
        testWifiMicQuietGainContinuity();
        testOddSampleCounts();
        testQuietFrameLinearEquivalence();
        testQuietFrameTransientSpikeFallback();
        testLutBoundarySaturationAndNonFiniteFallback();
        testComputeSpkRms();
        System.out.println("AudioBridgeDspTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static void testWifiMicQuietGainContinuity() throws Exception {
        AudioBridgeService svc = newResetService(16000, 20);
        TestSupport.setField(svc, "currentMode", Mode.WIFI_MIC);
        short[] pcm = new short[320];
        byte[] out = new byte[640];
        float min = Float.MAX_VALUE;
        float max = 0f;
        // Alternate around the old threshold (about 16.4 PCM units RMS).
        for (int frame = 0; frame < 60; frame++) {
            int amplitude = 23 + (frame & 1);
            for (int i = 0; i < pcm.length; i++) {
                pcm[i] = (short) Math.round(amplitude * Math.sin(2 * Math.PI * i / 16));
            }
            svc.processShortsToLeBytes(pcm, pcm.length, out, 0, 24f, 1f);
            float level = svc.computeSpkRms(out, 0, out.length);
            min = Math.min(min, level);
            max = Math.max(max, level);
        }
        TestSupport.assertTrue("quiet mic must remain audible without gain chatter", min > 0.003f && max < min * 1.4f);
        // Two PCM counts at 12x quiet gain fit entirely in the old LUT zero bin.
        svc = newResetService(16000, 20);
        TestSupport.setField(svc, "currentMode", Mode.WIFI_MIC);
        for (int i = 0; i < pcm.length; i++) pcm[i] = (short) Math.round(2 * Math.sin(2 * Math.PI * i / 16));
        svc.processShortsToLeBytes(pcm, pcm.length, out, 0, 24f, 1f);
        float quiet = svc.computeSpkRms(out, 0, out.length);
        TestSupport.assertTrue("preserve low-level PCM below a single LUT step", quiet > 0.00035f && quiet < 0.00065f);
        AudioBridgeService usb = newResetService(48000, 10);
        TestSupport.setField(usb, "currentMode", Mode.USB);
        short[] softUsb = new short[480];
        byte[] usbBytes = new byte[960];
        for (int i = 0; i < softUsb.length; i++) {
            softUsb[i] = (short) Math.round(2 * Math.sin(2 * Math.PI * 913 * i / 48000));
        }
        usb.processShortsToLeBytes(softUsb, softUsb.length, usbBytes, 0, 24f, 1f);
        float usbQuiet = usb.computeSpkRms(usbBytes, 0, usbBytes.length);
        TestSupport.assertTrue("USB low-level input must survive a 10 ms frame", usbQuiet > 0.00035f && usbQuiet < 0.00065f);

        AudioBridgeService reference = newResetService(16000, 20);
        byte[] normal = new byte[640];
        for (int i = 0; i < pcm.length; i++) pcm[i] = (short) (800 * Math.sin(2 * Math.PI * i / 16));
        svc = newResetService(16000, 20);
        TestSupport.setField(svc, "currentMode", Mode.WIFI_MIC);
        svc.processShortsToLeBytes(pcm, pcm.length, out, 0, 24f, 1f);
        reference.processShortsToLeBytes(pcm, pcm.length, normal, 0, 24f, 1f);
        TestSupport.assertTrue("speech gain unchanged above the quiet knee", Arrays.equals(out, normal));
    }

    private static float padeTanh(float x) {
        if (x >= 3.0f) return 1.0f;
        if (x <= -3.0f) return -1.0f;
        float x2 = x * x;
        return x * (27.0f + x2) / (27.0f + 9.0f * x2);
    }

    private static short[] referencePadeProcess(
            short[] src, int samples, float hpAlpha, float baseGain, float postScale) {
        float prevIn = 0f;
        float prevOut = 0f;
        float[] hpBuf = new float[samples];
        float rawSumSq = 0f;
        final float inv32768 = 1.0f / 32768.0f;
        for (int s = 0; s < samples; s++) {
            float raw = src[s] * inv32768;
            float hp = hpAlpha * (prevOut + raw - prevIn);
            prevIn = raw;
            prevOut = hp;
            hpBuf[s] = hp;
            rawSumSq += hp * hp;
        }
        float rawRms = (float) Math.sqrt(rawSumSq / samples);
        float agcEnv = 0.005f;
        if (rawRms > agcEnv) {
            agcEnv += (rawRms - agcEnv) * 0.45f;
        } else if (rawRms > 0.0008f) {
            agcEnv += (rawRms - agcEnv) * 0.03f;
        }
        float targetGain = 0.18f / Math.max(0.0022f, agcEnv);
        float maxAllowed = Math.min(55.0f, baseGain * 1.8f);
        float minAllowed = Math.max(2.0f, baseGain * 0.25f);
        float effGain = Math.max(minAllowed, Math.min(maxAllowed, targetGain));
        if (rawRms < 0.0005f) {
            effGain = Math.min(effGain, baseGain * 0.5f);
        }

        short[] out = new short[samples];
        for (int s = 0; s < samples; s++) {
            float x = hpBuf[s] * effGain;
            float limited = padeTanh(x) * postScale;
            int outS = (int) (limited * 32767.0f);
            if (outS > 32767) outS = 32767;
            else if (outS < -32768) outS = -32768;
            out[s] = (short) outS;
        }
        return out;
    }

    private static AudioBridgeService newResetService(int sampleRate, int frameMs) throws Exception {
        AudioBridgeService svc = new AudioBridgeService();
        Method reset = AudioBridgeService.class.getDeclaredMethod("resetDspForRate", int.class, int.class);
        reset.setAccessible(true);
        reset.invoke(svc, sampleRate, frameMs);
        return svc;
    }

    private static short readLeShort(byte[] buf, int offset) {
        int lo = buf[offset] & 0xFF;
        int hi = buf[offset + 1] & 0xFF;
        return (short) ((hi << 8) | lo);
    }

    private static void testLutPropertiesAndAccuracy() {
        short[] lut = (short[]) TestSupport.getField(new AudioBridgeService(), "TANH_LUT");
        TestSupport.assertEquals("TANH_LUT length", 2049, lut.length);
        TestSupport.assertEquals("TANH_LUT negative endpoint", -32767, lut[0]);
        TestSupport.assertEquals("TANH_LUT center zero", 0, lut[1024]);
        TestSupport.assertEquals("TANH_LUT positive endpoint", 32767, lut[2048]);

        for (int i = 0; i < lut.length; i++) {
            TestSupport.assertEquals("TANH_LUT odd symmetry at i=" + i, -lut[i], lut[2048 - i]);
            if (i > 0) {
                TestSupport.assertTrue("TANH_LUT non-decreasing at i=" + i, lut[i] >= lut[i - 1]);
            }
        }

        // Verify LUT accuracy across [-5.0f, 5.0f] against exact Math.tanh and Padé reference
        final float lutScale = 1024.0f / 3.0f;
        final float lutMid = 1024.5f;
        for (int step = -500; step <= 500; step++) {
            float x = step * 0.01f;
            int idx = (int) (x * lutScale + lutMid);
            if (idx < 0) idx = 0;
            else if (idx > 2048) idx = 2048;
            float lutVal = lut[idx] / 32767.0f;
            float exactVal = (float) Math.tanh(x);
            // Within 0.0016 of exact Math.tanh on (-3, 3), and within 0.0051 at |x| >= 3 saturation
            float tanhTol = (Math.abs(x) < 2.995f) ? 0.0016f : 0.0051f;
            TestSupport.assertFloatNear("LUT vs Math.tanh at x=" + x, exactVal, lutVal, tanhTol);
            // Legacy Padé [3/2] deviates from Math.tanh by up to 0.0235 around |x|=1.57
            float padeVal = padeTanh(x);
            TestSupport.assertFloatNear("LUT vs Pade at x=" + x, padeVal, lutVal, 0.025f);
        }
    }

    private static void testProcessShortsAccuracyAcrossRange() throws Exception {
        final int samples = 480;
        short[] src = new short[samples];
        // Sweep amplitudes from quiet through hard-limiting (effective x across [-5.0, 5.0])
        for (int i = 0; i < samples; i++) {
            double phase = 2.0 * Math.PI * 1000.0 * i / Protocol.SR_USB;
            double env = (double) i / (samples - 1);
            src[i] = (short) Math.round(Math.sin(phase) * env * 32767.0);
        }

        AudioBridgeService svc = newResetService(Protocol.SR_USB, Protocol.USB_FRAME_MS);
        float hpAlpha = ((Float) TestSupport.getField(svc, "hpAlpha")).floatValue();
        byte[] dst = new byte[samples * 2];
        float vis = svc.processShortsToLeBytes(src, samples, dst, 0, AudioBridgeService.DEFAULT_MIC_GAIN, 1.0f);
        TestSupport.assertTrue("visual energy in [0, 1]", vis >= 0f && vis <= 1.0f);

        short[] expectedPade = referencePadeProcess(
                src, samples, hpAlpha, AudioBridgeService.DEFAULT_MIC_GAIN, 1.0f);

        int maxDiff = 0;
        for (int i = 0; i < samples; i++) {
            short actual = readLeShort(dst, i * 2);
            int diff = Math.abs(actual - expectedPade[i]);
            if (diff > maxDiff) maxDiff = diff;
        }
        // Within Padé's 0.025 max deviation from Math.tanh (32767 * 0.025 ≈ 819)
        TestSupport.assertTrue("max PCM16 diff vs Pade reference (" + maxDiff + ") <= 820", maxDiff <= 820);

        // Verify extreme saturating inputs hit exact endpoints without overflow
        AudioBridgeService satSvc = newResetService(Protocol.SR_USB, Protocol.USB_FRAME_MS);
        short[] satSrc = new short[64];
        for (int i = 0; i < satSrc.length; i++) {
            satSrc[i] = (i % 2 == 0) ? (short) 32767 : (short) -32768;
        }
        byte[] satDst = new byte[satSrc.length * 2];
        satSvc.processShortsToLeBytes(satSrc, satSrc.length, satDst, 0, AudioBridgeService.MIC_GAIN_MAX, 1.0f);
        TestSupport.assertEquals("positive saturation hits +32767", 32767, readLeShort(satDst, 0));
        TestSupport.assertEquals("negative saturation hits -32767", -32767, readLeShort(satDst, 2));
    }

    private static void testPostScaleEdgeCases() throws Exception {
        final int samples = 64;
        short[] src = new short[samples];
        for (int i = 0; i < samples; i++) {
            src[i] = (short) Math.round(Math.sin(2.0 * Math.PI * 1000.0 * i / 16000.0) * 28000.0);
        }

        float[] scales = {0.0f, 0.5f, 1.0f, -1.0f, 1.5f, -1.5f, Float.NaN, Float.POSITIVE_INFINITY, Float.NEGATIVE_INFINITY};
        byte[] unitDst = new byte[samples * 2];
        AudioBridgeService unitSvc = newResetService(Protocol.SR_WIFI, Protocol.WIRELESS_FRAME_MS);
        unitSvc.processShortsToLeBytes(src, samples, unitDst, 0, AudioBridgeService.DEFAULT_MIC_GAIN, 1.0f);

        for (float scale : scales) {
            AudioBridgeService svc = newResetService(Protocol.SR_WIFI, Protocol.WIRELESS_FRAME_MS);
            byte[] dst = new byte[samples * 2];
            svc.processShortsToLeBytes(src, samples, dst, 0, AudioBridgeService.DEFAULT_MIC_GAIN, scale);

            for (int i = 0; i < samples; i++) {
                short baseVal = readLeShort(unitDst, i * 2);
                short actual = readLeShort(dst, i * 2);
                if (scale == 0.0f || Float.isNaN(scale)) {
                    TestSupport.assertEquals("scale=" + scale + " sample " + i + " must be 0", 0, actual);
                } else if (scale == 1.0f) {
                    TestSupport.assertEquals("scale=1.0 sample " + i, baseVal, actual);
                } else if (scale == 0.5f || scale == -1.0f) {
                    int expected = (int) (baseVal * scale);
                    TestSupport.assertEquals("scale=" + scale + " sample " + i, expected, actual);
                } else {
                    int expected = (int) (baseVal * scale);
                    if (expected > 32767) expected = 32767;
                    else if (expected < -32768) expected = -32768;
                    TestSupport.assertEquals("clamped scale=" + scale + " sample " + i, expected, actual);
                }
            }
        }
    }

    private static void testZeroAndNegativeSamples() throws Exception {
        AudioBridgeService svc = newResetService(Protocol.SR_USB, Protocol.USB_FRAME_MS);
        short[] src = new short[] {1000, -1000};
        byte[] dst = new byte[] {0x11, 0x22, 0x33, 0x44};
        byte[] before = Arrays.copyOf(dst, dst.length);

        float visZero = svc.processShortsToLeBytes(src, 0, dst, 0, AudioBridgeService.DEFAULT_MIC_GAIN, 1.0f);
        TestSupport.assertFloatNear("zero samples returns 0f", 0f, visZero, 0f);
        TestSupport.assertBytesEquals("zero samples leaves dst untouched", before, dst);

        float visNeg = svc.processShortsToLeBytes(src, -5, dst, 0, AudioBridgeService.DEFAULT_MIC_GAIN, 1.0f);
        TestSupport.assertFloatNear("negative samples returns 0f", 0f, visNeg, 0f);
        TestSupport.assertBytesEquals("negative samples leaves dst untouched", before, dst);
    }

    private static void testLittleEndianPackingAndOffset() throws Exception {
        AudioBridgeService svc = newResetService(Protocol.SR_USB, Protocol.USB_FRAME_MS);
        short[] src = new short[] {32767, -32768, 0, 12000};
        final int offset = 8;
        byte[] dst = new byte[offset + src.length * 2 + 4];
        Arrays.fill(dst, (byte) 0x5A);

        svc.processShortsToLeBytes(src, src.length, dst, offset, AudioBridgeService.MIC_GAIN_MAX, 1.0f);

        // Guard bytes before and after must remain untouched
        for (int i = 0; i < offset; i++) {
            TestSupport.assertEquals("prefix guard byte " + i, (byte) 0x5A, dst[i]);
        }
        for (int i = offset + src.length * 2; i < dst.length; i++) {
            TestSupport.assertEquals("suffix guard byte " + i, (byte) 0x5A, dst[i]);
        }

        // First sample saturates to +32767 = 0x7FFF -> LE bytes [0xFF, 0x7F]
        TestSupport.assertEquals("sample 0 lo byte", 0xFF, dst[offset] & 0xFF);
        TestSupport.assertEquals("sample 0 hi byte", 0x7F, dst[offset + 1] & 0xFF);
        // Second sample saturates to -32767 = 0x8001 -> LE bytes [0x01, 0x80]
        TestSupport.assertEquals("sample 1 lo byte", 0x01, dst[offset + 2] & 0xFF);
        TestSupport.assertEquals("sample 1 hi byte", 0x80, dst[offset + 3] & 0xFF);
    }

    private static final class NormalizedDspReference {
        private final float hpAlpha;
        private final float noiseFloorDownAlpha;
        private final float noiseFloorUpAlpha;
        private final short[] tanhLut;
        private float hpPrevIn = 0f;
        private float hpPrevOut = 0f;
        private float agcEnv = 0.005f;
        private float ambientNoiseFloor = 0.0008f;

        NormalizedDspReference(AudioBridgeService svc) {
            this.hpAlpha = ((Float) TestSupport.getField(svc, "hpAlpha")).floatValue();
            this.noiseFloorDownAlpha = ((Float) TestSupport.getField(svc, "noiseFloorDownAlpha")).floatValue();
            this.noiseFloorUpAlpha = ((Float) TestSupport.getField(svc, "noiseFloorUpAlpha")).floatValue();
            this.tanhLut = (short[]) TestSupport.getField(svc, "TANH_LUT");
        }

        float process(short[] src, int samples, byte[] dst, int dstOffset, float baseGain, float postScale) {
            if (samples <= 0) return 0f;
            float[] hpBuf = new float[samples];
            float prevIn = hpPrevIn;
            float prevOut = hpPrevOut;
            float rawSumSq = 0f;
            final float inv32768 = 1.0f / 32768.0f;

            for (int s = 0; s < samples; s++) {
                float raw = src[s] * inv32768;
                float hp = hpAlpha * (prevOut + raw - prevIn);
                prevIn = raw;
                prevOut = hp;
                hpBuf[s] = hp;
                rawSumSq += hp * hp;
            }
            hpPrevIn = prevIn;
            hpPrevOut = prevOut;

            float rawRms = (float) Math.sqrt(rawSumSq / samples);
            if (rawRms > agcEnv) {
                agcEnv += (rawRms - agcEnv) * 0.45f;
            } else if (rawRms > 0.0008f) {
                agcEnv += (rawRms - agcEnv) * 0.03f;
            }

            float targetGain = 0.18f / Math.max(0.0022f, agcEnv);
            float maxAllowed = Math.min(55.0f, baseGain * 1.8f);
            float minAllowed = Math.max(2.0f, baseGain * 0.25f);
            float effGain = Math.max(minAllowed, Math.min(maxAllowed, targetGain));
            if (rawRms < 0.0005f) {
                effGain = Math.min(effGain, baseGain * 0.5f);
            }

            if (rawRms < ambientNoiseFloor) {
                ambientNoiseFloor += (rawRms - ambientNoiseFloor) * noiseFloorDownAlpha;
            } else {
                ambientNoiseFloor += (rawRms - ambientNoiseFloor) * noiseFloorUpAlpha;
            }
            if (ambientNoiseFloor < 0.0003f) ambientNoiseFloor = 0.0003f;
            else if (ambientNoiseFloor > 0.015f) ambientNoiseFloor = 0.015f;

            final float lutGain = effGain * (1024.0f / 3.0f);
            final float lutMid = 1024.5f;
            int o = dstOffset;
            for (int s = 0; s < samples; s++) {
                int idx = Math.max(0, Math.min(2048, (int) (hpBuf[s] * lutGain + lutMid)));
                int outS;
                if (postScale == 1.0f) {
                    outS = tanhLut[idx];
                } else {
                    outS = (int) (tanhLut[idx] * postScale);
                    if (outS > 32767) outS = 32767;
                    else if (outS < -32768) outS = -32768;
                }
                dst[o++] = (byte) (outS & 0xFF);
                dst[o++] = (byte) ((outS >> 8) & 0xFF);
            }

            float snrGate = Math.max(0.0016f, ambientNoiseFloor * 2.3f + 0.0008f);
            float excess = rawRms - snrGate;
            if (excess <= 0f) return 0f;
            float span = Math.max(0.012f, ambientNoiseFloor * 8.0f);
            return Math.min(1.0f, (float) Math.sqrt(excess / span));
        }
    }

    private static void verifyMultiFrameEquivalence(int sampleRate, int frameMs, int samples) throws Exception {
        AudioBridgeService svc = newResetService(sampleRate, frameMs);
        NormalizedDspReference ref = new NormalizedDspReference(svc);

        short[] src = new short[samples];
        byte[] actualDst = new byte[samples * 2];
        byte[] refDst = new byte[samples * 2];
        int maxDiff = 0;
        int boundaryDiffCount = 0;

        final int totalFrames = 12;
        for (int frame = 0; frame < totalFrames; frame++) {
            float postScale = 1.0f;
            if (frame == 7 || frame == 8) postScale = 0.5f;
            else if (frame == 9) postScale = 1.25f;

            for (int i = 0; i < samples; i++) {
                int globalIdx = frame * samples + i;
                double t = (double) globalIdx / sampleRate;
                double val;
                if (frame == 0) {
                    val = 0.0;
                } else if (frame <= 3) {
                    // Quiet multi-tone with DC bias to exercise HPF state continuity
                    val = 1200.0 + 900.0 * Math.sin(2.0 * Math.PI * 300.0 * t)
                            + 450.0 * Math.sin(2.0 * Math.PI * 1100.0 * t);
                } else if (frame <= 6) {
                    // Loud saturating signal including full-scale extremes
                    val = 30000.0 * Math.sin(2.0 * Math.PI * 800.0 * t)
                            + 4000.0 * Math.cos(2.0 * Math.PI * 2400.0 * t);
                } else if (frame <= 9) {
                    val = 12000.0 * Math.sin(2.0 * Math.PI * 500.0 * t) - 600.0;
                } else {
                    // Decaying tail
                    double decay = Math.exp(-3.0 * (frame - 9));
                    val = 2000.0 * decay * Math.sin(2.0 * Math.PI * 440.0 * t);
                }
                long rounded = Math.round(val);
                if (rounded > 32767) rounded = 32767;
                else if (rounded < -32768) rounded = -32768;
                src[i] = (short) rounded;
            }

            float actualVis = svc.processShortsToLeBytes(
                    src, samples, actualDst, 0, AudioBridgeService.DEFAULT_MIC_GAIN, postScale);
            float refVis = ref.process(
                    src, samples, refDst, 0, AudioBridgeService.DEFAULT_MIC_GAIN, postScale);

            // 2-way algebraic lookahead reassociates float arithmetic across 4,800 IIR steps
            // (max visual energy delta ~1.22e-6 on 480-sample frame 10, 0.0 on 320-sample).
            TestSupport.assertFloatNear(
                    "multi-frame visual energy (" + samples + " samples, frame " + frame + ")",
                    refVis, actualVis, 2e-6f);

            for (int i = 0; i < samples; i++) {
                short actual = readLeShort(actualDst, i * 2);
                short expected = readLeShort(refDst, i * 2);
                int diff = Math.abs(actual - expected);
                if (diff > 0) boundaryDiffCount++;
                if (diff > maxDiff) maxDiff = diff;
            }
        }
        // Float reassociation in Pass 1 keeps 320-sample continuity at 0 LSB; on 480-sample
        // frame 8 sample 166 (pos ~288.0), a 1-ULP shift crosses a single LUT bin midpoint (2 LSB).
        int allowedMaxDiff = (samples == 320) ? 0 : 2;
        int allowedDiffCount = (samples == 320) ? 0 : 1;
        TestSupport.assertTrue(
                "multi-frame max PCM16 LSB diff (" + samples + " samples): " + maxDiff + " <= " + allowedMaxDiff,
                maxDiff <= allowedMaxDiff);
        TestSupport.assertTrue(
                "multi-frame LUT midpoint crossings (" + samples + " samples): " + boundaryDiffCount + " <= " + allowedDiffCount,
                boundaryDiffCount <= allowedDiffCount);
    }

    private static void testMultiFrameContinuityNormalizedEquivalence() throws Exception {
        verifyMultiFrameEquivalence(Protocol.SR_WIFI, Protocol.WIRELESS_FRAME_MS, 320);
        verifyMultiFrameEquivalence(Protocol.SR_USB, Protocol.USB_FRAME_MS, 480);
    }

    private static void testOddSampleCounts() throws Exception {
        int[] oddLengths = {1, 3, 5, 319, 481};
        for (int len : oddLengths) {
            AudioBridgeService svc = newResetService(Protocol.SR_USB, Protocol.USB_FRAME_MS);
            NormalizedDspReference ref = new NormalizedDspReference(svc);
            short[] src = new short[len];
            byte[] actualDst = new byte[len * 2];
            byte[] refDst = new byte[len * 2];
            for (int frame = 0; frame < 4; frame++) {
                for (int i = 0; i < len; i++) {
                    double t = (double) (frame * len + i) / Protocol.SR_USB;
                    src[i] = (short) Math.round(4500.0 * Math.sin(2.0 * Math.PI * 620.0 * t)
                            + 1200.0 * Math.cos(2.0 * Math.PI * 1750.0 * t));
                }
                float actualVis = svc.processShortsToLeBytes(
                        src, len, actualDst, 0, AudioBridgeService.DEFAULT_MIC_GAIN, 1.0f);
                float refVis = ref.process(
                        src, len, refDst, 0, AudioBridgeService.DEFAULT_MIC_GAIN, 1.0f);
                TestSupport.assertFloatNear("odd len=" + len + " frame=" + frame + " vis", refVis, actualVis, 2e-6f);

                float actualPrevIn = ((Float) TestSupport.getField(svc, "hpPrevIn")).floatValue();
                float expectedPrevIn = src[len - 1];
                TestSupport.assertFloatNear("odd len=" + len + " frame=" + frame + " hpPrevIn",
                        expectedPrevIn, actualPrevIn, 0f);

                float actualPrevOut = ((Float) TestSupport.getField(svc, "hpPrevOut")).floatValue();
                float refPrevOutScaled = ((Float) TestSupport.getField(ref, "hpPrevOut")).floatValue() * 32768.0f;
                TestSupport.assertFloatNear("odd len=" + len + " frame=" + frame + " hpPrevOut",
                        refPrevOutScaled, actualPrevOut, 1e-2f);

                for (int i = 0; i < len; i++) {
                    short actual = readLeShort(actualDst, i * 2);
                    short expected = readLeShort(refDst, i * 2);
                    int diff = Math.abs(actual - expected);
                    TestSupport.assertTrue("odd len=" + len + " frame=" + frame + " sample=" + i + " diff=" + diff,
                            diff <= 100);
                }
            }
        }
    }

    private static void testQuietFrameLinearEquivalence() throws Exception {
        int[][] configs = {
                {Protocol.SR_USB, Protocol.USB_FRAME_MS, 480, 0},
                {Protocol.SR_WIFI, Protocol.WIRELESS_FRAME_MS, 320, 1}
        };
        for (int[] cfg : configs) {
            int sr = cfg[0];
            int frameMs = cfg[1];
            int samples = cfg[2];
            Mode mode = cfg[3] == 0 ? Mode.USB : Mode.WIFI_MIC;

            AudioBridgeService svc = newResetService(sr, frameMs);
            TestSupport.setField(svc, "currentMode", mode);
            short[] src = new short[samples];
            // Amplitude 25 -> rawRms ~0.00054 < 0.0012, effGain ~12..17 -> maxAbsX ~0.013 < 0.04
            for (int i = 0; i < samples; i++) {
                src[i] = (short) Math.round(25.0 * Math.sin(2.0 * Math.PI * 733.0 * i / sr));
            }
            byte[] dst = new byte[samples * 2];
            svc.processShortsToLeBytes(src, samples, dst, 0, AudioBridgeService.DEFAULT_MIC_GAIN, 1.0f);

            float[] hpBuf = (float[]) TestSupport.getField(svc, "hpScratchBuf");
            float sumSq = 0f;
            for (int i = 0; i < samples; i++) sumSq += hpBuf[i] * hpBuf[i];
            float inv32768 = 1.0f / 32768.0f;
            float rawRms = (float) Math.sqrt(sumSq / samples) * inv32768;
            float agcEnv = ((Float) TestSupport.getField(svc, "agcEnv")).floatValue();
            float baseGain = AudioBridgeService.DEFAULT_MIC_GAIN;
            float effGain = Math.max(Math.max(2.0f, baseGain * 0.25f),
                    Math.min(Math.min(55.0f, baseGain * 1.8f), 0.18f / Math.max(0.0022f, agcEnv)));
            if (mode == Mode.WIFI_MIC) {
                float quietGain = Math.min(effGain, baseGain * 0.5f);
                float t = Math.min(1f, Math.max(0f, (rawRms - 0.0004f) / 0.0008f));
                effGain = quietGain + (effGain - quietGain) * t * t * (3f - 2f * t);
            } else if (rawRms < 0.0005f) {
                effGain = Math.min(effGain, baseGain * 0.5f);
            }

            int maxDiff = 0;
            for (int i = 0; i < samples; i++) {
                double x = hpBuf[i] * inv32768 * effGain;
                int expected = (int) Math.round(Math.tanh(x) * 32767.0);
                short actual = readLeShort(dst, i * 2);
                int diff = Math.abs(actual - expected);
                if (diff > maxDiff) maxDiff = diff;
            }
            TestSupport.assertTrue("quiet linear fast path (" + mode + ") within 1 LSB of Math.tanh (got " + maxDiff + ")",
                    maxDiff <= 1);
        }
    }

    private static void testQuietFrameTransientSpikeFallback() throws Exception {
        // Quiet frame (rawRms < 0.0012f) with a single sharp impulse where maxAbsX >= 0.04f.
        // Spike of 600 in 480 samples -> rawRms ~0.00083 < 0.0012, effGain ~12..36 -> maxAbsX ~0.22..0.66 >= 0.04.
        for (Mode mode : new Mode[] {Mode.USB, Mode.WIFI_MIC}) {
            int sr = (mode == Mode.USB) ? Protocol.SR_USB : Protocol.SR_WIFI;
            int frameMs = (mode == Mode.USB) ? Protocol.USB_FRAME_MS : Protocol.WIRELESS_FRAME_MS;
            int samples = (mode == Mode.USB) ? 480 : 320;

            AudioBridgeService svc = newResetService(sr, frameMs);
            TestSupport.setField(svc, "currentMode", mode);
            short[] src = new short[samples];
            int spikeIdx = samples / 2;
            src[spikeIdx] = 550;
            byte[] dst = new byte[samples * 2];
            svc.processShortsToLeBytes(src, samples, dst, 0, AudioBridgeService.DEFAULT_MIC_GAIN, 1.0f);

            float[] hpBuf = (float[]) TestSupport.getField(svc, "hpScratchBuf");
            float sumSq = 0f;
            for (int i = 0; i < samples; i++) sumSq += hpBuf[i] * hpBuf[i];
            float inv32768 = 1.0f / 32768.0f;
            float rawRms = (float) Math.sqrt(sumSq / samples) * inv32768;
            TestSupport.assertTrue("spike frame must remain in quiet rawRms band (" + rawRms + ")", rawRms < 0.0012f);

            float agcEnv = ((Float) TestSupport.getField(svc, "agcEnv")).floatValue();
            float baseGain = AudioBridgeService.DEFAULT_MIC_GAIN;
            float effGain = Math.max(Math.max(2.0f, baseGain * 0.25f),
                    Math.min(Math.min(55.0f, baseGain * 1.8f), 0.18f / Math.max(0.0022f, agcEnv)));
            if (mode == Mode.WIFI_MIC) {
                float quietGain = Math.min(effGain, baseGain * 0.5f);
                float t = Math.min(1f, Math.max(0f, (rawRms - 0.0004f) / 0.0008f));
                effGain = quietGain + (effGain - quietGain) * t * t * (3f - 2f * t);
            } else if (rawRms < 0.0005f) {
                effGain = Math.min(effGain, baseGain * 0.5f);
            }

            double spikeX = hpBuf[spikeIdx] * inv32768 * effGain;
            TestSupport.assertTrue("spike maxAbsX must exceed 0.04f (" + spikeX + ")", Math.abs(spikeX) >= 0.04);
            int expectedTanh = (int) Math.round(Math.tanh(spikeX) * 32767.0);
            int linearApprox = (int) Math.round(spikeX * 32767.0);
            short actual = readLeShort(dst, spikeIdx * 2);
            TestSupport.assertTrue("spike (" + mode + ") soft-limited within 2 LSB of Math.tanh: actual="
                    + actual + " expected=" + expectedTanh, Math.abs(actual - expectedTanh) <= 2);
            TestSupport.assertTrue("spike (" + mode + ") must not use linear fast path: actual="
                    + actual + " linear=" + linearApprox, Math.abs(actual - linearApprox) > 20);
        }
    }

    private static void testLutBoundarySaturationAndNonFiniteFallback() throws Exception {
        final int samples = 128;
        final short[] lut = (short[]) TestSupport.getField(new AudioBridgeService(), "TANH_LUT");
        // Sweep amplitudes crossing the exact inLutBounds threshold (|x| = 3 * 1023 / 1024 ~= 2.997)
        int[] amplitudes = {4000, 12000, 16300, 16400, 24000, 32767};
        for (float postScale : new float[] {1.0f, 0.5f}) {
            for (int amp : amplitudes) {
                AudioBridgeService svc = newResetService(Protocol.SR_USB, Protocol.USB_FRAME_MS);
                short[] src = new short[samples];
                for (int i = 0; i < samples; i++) {
                    src[i] = (short) ((i % 2 == 0) ? amp : -amp);
                }
                byte[] dst = new byte[samples * 2];
                svc.processShortsToLeBytes(src, samples, dst, 0, AudioBridgeService.DEFAULT_MIC_GAIN, postScale);

                float[] hpBuf = (float[]) TestSupport.getField(svc, "hpScratchBuf");
                float agcEnv = ((Float) TestSupport.getField(svc, "agcEnv")).floatValue();
                float effGain = Math.max(6.0f, Math.min(43.2f, 0.18f / Math.max(0.0022f, agcEnv)));
                float lutGain = effGain * ((1024.0f / 3.0f) / 32768.0f);
                for (int i = 0; i < samples; i++) {
                    int idx = Math.max(0, Math.min(2048, (int) (hpBuf[i] * lutGain + 1024.5f)));
                    int expected = (postScale == 1.0f) ? lut[idx] : (int) (lut[idx] * postScale);
                    short actual = readLeShort(dst, i * 2);
                    TestSupport.assertEquals("LUT boundary amp=" + amp + " postScale=" + postScale + " i=" + i,
                            expected, actual);
                }
            }
        }

        // Non-finite HPF state must safely fall back to clamped LUT indexing without throwing.
        for (float badState : new float[] {Float.NaN, Float.POSITIVE_INFINITY, Float.NEGATIVE_INFINITY}) {
            AudioBridgeService svc = newResetService(Protocol.SR_USB, Protocol.USB_FRAME_MS);
            TestSupport.setField(svc, "currentMode", Mode.USB);
            TestSupport.setField(svc, "hpPrevOut", badState);
            short[] src = new short[] {10, -10, 20, -20, 5};
            byte[] dst = new byte[src.length * 2];
            svc.processShortsToLeBytes(src, src.length, dst, 0, AudioBridgeService.DEFAULT_MIC_GAIN, 1.0f);
            for (int i = 0; i < src.length; i++) {
                short outVal = readLeShort(dst, i * 2);
                TestSupport.assertTrue("non-finite state=" + badState + " sample=" + i + " in PCM16 bounds",
                        outVal >= -32767 && outVal <= 32767);
            }
        }
    }

    private static void writeLeShort(byte[] buf, int offset, short value) {
        buf[offset] = (byte) (value & 0xFF);
        buf[offset + 1] = (byte) ((value >> 8) & 0xFF);
    }

    private static void testComputeSpkRms() {
        AudioBridgeService svc = new AudioBridgeService();

        // Silence
        byte[] silence = new byte[640];
        TestSupport.assertFloatNear("computeSpkRms silence", 0.0f, svc.computeSpkRms(silence, 0, silence.length), 0.0f);

        // Full-scale -32768 (320 samples)
        byte[] fullNeg = new byte[640];
        for (int i = 0; i < 320; i++) {
            writeLeShort(fullNeg, i * 2, Short.MIN_VALUE);
        }
        TestSupport.assertFloatNear("computeSpkRms full-scale -32768", 1.0f,
                svc.computeSpkRms(fullNeg, 0, fullNeg.length), 1e-6f);

        // Full-scale +32767 (320 samples)
        byte[] fullPos = new byte[640];
        for (int i = 0; i < 320; i++) {
            writeLeShort(fullPos, i * 2, Short.MAX_VALUE);
        }
        TestSupport.assertFloatNear("computeSpkRms full-scale +32767", 32767.0f / 32768.0f,
                svc.computeSpkRms(fullPos, 0, fullPos.length), 1e-6f);

        // Non-zero offset with loud guard bytes before and after
        byte[] sliced = new byte[24];
        Arrays.fill(sliced, (byte) 0x7F);
        writeLeShort(sliced, 6, (short) 16384);
        writeLeShort(sliced, 8, (short) -16384);
        TestSupport.assertFloatNear("computeSpkRms non-zero offset", 0.5f,
                svc.computeSpkRms(sliced, 6, 4), 1e-6f);

        // len <= 1 returns 0f without reading out of bounds
        TestSupport.assertFloatNear("computeSpkRms len=0", 0.0f, svc.computeSpkRms(fullNeg, 0, 0), 0.0f);
        TestSupport.assertFloatNear("computeSpkRms len=1", 0.0f, svc.computeSpkRms(fullNeg, 0, 1), 0.0f);
        TestSupport.assertFloatNear("computeSpkRms len=-4", 0.0f, svc.computeSpkRms(fullNeg, 0, -4), 0.0f);

        // Odd byte length ignores trailing single byte
        byte[] oddBuf = new byte[5];
        writeLeShort(oddBuf, 0, (short) 16384);
        writeLeShort(oddBuf, 2, (short) -16384);
        oddBuf[4] = (byte) 0x7F;
        TestSupport.assertFloatNear("computeSpkRms odd len=5", 0.5f,
                svc.computeSpkRms(oddBuf, 0, oddBuf.length), 1e-6f);

        // Mixed 320-sample waveform vs double normalized reference
        byte[] mixed = new byte[640];
        double refSumSq = 0.0;
        for (int i = 0; i < 320; i++) {
            short sample = (short) Math.round(
                    Math.sin(2.0 * Math.PI * 650.0 * i / 16000.0) * 24000.0
                            + Math.cos(2.0 * Math.PI * 1900.0 * i / 16000.0) * 6000.0);
            writeLeShort(mixed, i * 2, sample);
            double norm = sample / 32768.0;
            refSumSq += norm * norm;
        }
        float expectedMixed = (float) Math.sqrt(refSumSq / 320.0);
        TestSupport.assertFloatNear("computeSpkRms mixed 320-sample waveform", expectedMixed,
                svc.computeSpkRms(mixed, 0, mixed.length), 1e-6f);
    }
}
