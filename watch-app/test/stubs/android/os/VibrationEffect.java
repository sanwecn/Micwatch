package android.os;

public final class VibrationEffect {
    public final long[] timings;
    public final int[] amplitudes;
    public final int repeat;
    public final long durationMs;
    public final int amplitude;
    public final boolean isWaveform;

    private VibrationEffect(long durationMs, int amplitude) {
        this.durationMs = durationMs;
        this.amplitude = amplitude;
        this.timings = null;
        this.amplitudes = null;
        this.repeat = -1;
        this.isWaveform = false;
    }

    private VibrationEffect(long[] timings, int[] amplitudes, int repeat) {
        this.timings = timings;
        this.amplitudes = amplitudes;
        this.repeat = repeat;
        this.durationMs = 0L;
        this.amplitude = 0;
        this.isWaveform = true;
    }

    public static VibrationEffect createOneShot(long milliseconds, int amplitude) {
        return new VibrationEffect(milliseconds, amplitude);
    }

    public static VibrationEffect createWaveform(long[] timings, int[] amplitudes, int repeat) {
        return new VibrationEffect(timings, amplitudes, repeat);
    }
}
