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
        System.out.println("AudioBridgeDspTest: all " + TestSupport.passedCount() + " assertions passed.");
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
}
