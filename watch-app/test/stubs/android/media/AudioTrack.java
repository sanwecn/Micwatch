package android.media;

public class AudioTrack {
    public static final int STATE_UNINITIALIZED = 0;
    public static final int STATE_INITIALIZED = 1;
    public static final int MODE_STREAM = 1;
    public static final int PERFORMANCE_MODE_NONE = 0;
    public static final int PERFORMANCE_MODE_LOW_LATENCY = 1;
    public static final int WRITE_BLOCKING = 0;
    public static final int WRITE_NON_BLOCKING = 1;
    public static final int ERROR = -1;
    public static final int ERROR_BAD_VALUE = -2;
    public static final int ERROR_INVALID_OPERATION = -3;
    public static final int ERROR_DEAD_OBJECT = -6;

    public static int getMinBufferSize(int sampleRateInHz, int channelConfig, int audioFormat) {
        return 4096;
    }

    public int getState() {
        return STATE_INITIALIZED;
    }

    public int getPerformanceMode() {
        return PERFORMANCE_MODE_NONE;
    }

    public int getBufferSizeInFrames() {
        return 0;
    }

    public int getUnderrunCount() {
        return 0;
    }

    public void play() {}

    public void stop() {}

    public void release() {}

    public int write(byte[] audioData, int offsetInBytes, int sizeInBytes) {
        return sizeInBytes;
    }

    public int write(byte[] audioData, int offsetInBytes, int sizeInBytes, int writeMode) {
        return sizeInBytes;
    }

    public static class Builder {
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
            return this;
        }

        public AudioTrack build() {
            return new AudioTrack();
        }
    }
}
