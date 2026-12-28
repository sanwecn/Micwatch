package android.media;

import java.util.concurrent.atomic.AtomicInteger;

public class AudioManager {
    public static final int MODE_NORMAL = 0;

    public volatile int mode = MODE_NORMAL;
    public volatile boolean speakerphoneOn = false;
    public final AtomicInteger setModeCalls = new AtomicInteger(0);
    public final AtomicInteger setSpeakerphoneCalls = new AtomicInteger(0);

    public int getMode() {
        return mode;
    }

    public void setMode(int mode) {
        this.mode = mode;
        setModeCalls.incrementAndGet();
    }

    public boolean isSpeakerphoneOn() {
        return speakerphoneOn;
    }

    public void setSpeakerphoneOn(boolean on) {
        this.speakerphoneOn = on;
        setSpeakerphoneCalls.incrementAndGet();
    }
}
