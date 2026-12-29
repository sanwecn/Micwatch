package android.media;

public class AudioTrack {
    public static final int STATE_UNINITIALIZED = 0;
    public static final int STATE_INITIALIZED = 1;
    public static final int MODE_STREAM = 1;
    public static final int PERFORMANCE_MODE_NONE = 0;
    public static final int PERFORMANCE_MODE_LOW_LATENCY = 1;

    private final int performanceMode;

    public AudioTrack() {
        this(PERFORMANCE_MODE_NONE);
    }

    private AudioTrack(int performanceMode) {
        this.performanceMode = performanceMode;
    }

    public static int getMinBufferSize(int sampleRateInHz, int channelConfig, int audioFormat) {
        return 1024;
    }

    public int getState() {
        return STATE_INITIALIZED;
    }

    public int getPerformanceMode() {
        return performanceMode;
    }

    public int getBufferSizeInFrames() {
        return 0;
    }

    public int getUnderrunCount() {
        return 0;
    }

    public void play() {}

    public int write(byte[] audioData, int offsetInBytes, int sizeInBytes) {
        return sizeInBytes;
    }

    public void stop() {}

    public void release() {}

    public static class Builder {
        private int performanceMode = PERFORMANCE_MODE_NONE;

        public Builder setAudioAttributes(AudioAttributes attributes) {
            return this;
        }

        public Builder setAudioFormat(AudioFormat format) {
            return this;
        }

        public Builder setBufferSizeInBytes(int bufferSizeInBytes) {
            return this;
        }

        public Builder setTransferMode(int mode) {
            return this;
        }

        public Builder setSessionId(int sessionId) {
            return this;
        }

        public Builder setPerformanceMode(int performanceMode) {
            this.performanceMode = performanceMode;
            return this;
        }

        public AudioTrack build() {
            return new AudioTrack(performanceMode);
        }
    }
}
