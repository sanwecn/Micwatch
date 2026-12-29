package android.media;

import java.util.concurrent.atomic.AtomicBoolean;

public class AudioRecord {
    public static final int STATE_UNINITIALIZED = 0;
    public static final int STATE_INITIALIZED = 1;

    private final int state;
    public final int audioSource;
    public final AtomicBoolean released = new AtomicBoolean(false);

    public AudioRecord(int audioSource, int state) {
        this.audioSource = audioSource;
        this.state = state;
    }

    public static int getMinBufferSize(int sampleRateInHz, int channelConfig, int audioFormat) {
        return 1024;
    }

    public int getState() {
        return state;
    }

    public void startRecording() {}

    public void stop() {}

    public void release() {
        released.set(true);
    }
}
