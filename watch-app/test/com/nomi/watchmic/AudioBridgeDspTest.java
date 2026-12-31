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

            TestSupport.assertFloatNear(
                    "multi-frame visual energy (" + samples + " samples, frame " + frame + ")",
                    refVis, actualVis, 1e-6f);

            for (int i = 0; i < samples; i++) {
                short actual = readLeShort(actualDst, i * 2);
                short expected = readLeShort(refDst, i * 2);
                int diff = Math.abs(actual - expected);
                if (diff > maxDiff) maxDiff = diff;
            }
        }
        TestSupport.assertEquals(
                "multi-frame max PCM16 LSB diff (" + samples + " samples)", 0, maxDiff);
    }

    private static void testMultiFrameContinuityNormalizedEquivalence() throws Exception {
        verifyMultiFrameEquivalence(Protocol.SR_WIFI, Protocol.WIRELESS_FRAME_MS, 320);
        verifyMultiFrameEquivalence(Protocol.SR_USB, Protocol.USB_FRAME_MS, 480);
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
