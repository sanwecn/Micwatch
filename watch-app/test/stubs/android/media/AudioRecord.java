package android.media;

import java.util.concurrent.atomic.AtomicBoolean;

public class AudioRecord {
    public static final int ERROR_INVALID_OPERATION = -3;
    public static final int ERROR_BAD_VALUE = -2;
    public static final int ERROR_DEAD_OBJECT = -6;
    public static final int STATE_UNINITIALIZED = 0;
    public static final int STATE_INITIALIZED = 1;

    private final int state;
    public final int audioSource;
    public final AtomicBoolean released = new AtomicBoolean(false);

    public AudioRecord(int audioSource, int state) {
        this.audioSource = audioSource;
        this.state = state;
    }

    public AudioRecord(
            int audioSource,
            int sampleRateInHz,
            int channelConfig,
            int audioFormat,
            int bufferSizeInBytes) {
        this.audioSource = audioSource;
        this.state = STATE_INITIALIZED;
    }

    public static int getMinBufferSize(int sampleRateInHz, int channelConfig, int audioFormat) {
        return 4096;
    }

    public int getState() {
        return state;
    }

    public void startRecording() {}

    public void stop() {}

    public void release() {
        released.set(true);
    }

    public int read(short[] audioData, int offsetInShorts, int sizeInShorts) {
        return 0;
    }
}
