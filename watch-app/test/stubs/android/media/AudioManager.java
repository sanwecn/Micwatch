package android.media;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

public class AudioManager {
    public static final int AUDIOFOCUS_GAIN_TRANSIENT_EXCLUSIVE = 4;
    public static final int AUDIOFOCUS_GAIN = 1;
    public static final int AUDIOFOCUS_REQUEST_FAILED = 0;
    public static final int AUDIOFOCUS_REQUEST_GRANTED = 1;
    public static final int AUDIOFOCUS_REQUEST_DELAYED = 2;
    public static final int AUDIOFOCUS_LOSS = -1;
    public static final int AUDIOFOCUS_LOSS_TRANSIENT = -2;
    public interface OnAudioFocusChangeListener { void onAudioFocusChange(int change); }
    public int focusCalls;
    public int focusResult = 1;
    public AudioFocusRequest activeRequest;

    public int requestAudioFocus(AudioFocusRequest request) {
        focusCalls++;
        if (focusResult != 0) activeRequest = request;
        return focusResult;
    }

    public int abandonAudioFocusRequest(AudioFocusRequest request) {
        if (request == activeRequest) activeRequest = null;
        return 1;
    }

    public static final int MODE_NORMAL = 0;
    public static final int MODE_RINGTONE = 1;
    public static final int MODE_IN_CALL = 2;
    public static final int MODE_IN_COMMUNICATION = 3;
    public static final int STREAM_MUSIC = 3;
    public static final int AUDIO_SESSION_ID_GENERATE = 0;

    public volatile int mode = MODE_NORMAL;
    public volatile boolean speakerphoneOn = false;
    public volatile int streamMaxVolume = 15;
    public volatile int streamVolume = 7;
    public final AtomicInteger getModeCalls = new AtomicInteger(0);
    public final AtomicInteger setModeCalls = new AtomicInteger(0);
    public final AtomicInteger setSpeakerphoneCalls = new AtomicInteger(0);
    public final AtomicInteger getStreamMaxVolumeCalls = new AtomicInteger(0);
    public final AtomicInteger getStreamVolumeCalls = new AtomicInteger(0);
    public final AtomicInteger setStreamVolumeCalls = new AtomicInteger(0);
    public final AtomicInteger mainThreadAudioCalls = new AtomicInteger(0);
    public volatile Thread trackedMainThread = null;
    public volatile Thread lastSetStreamVolumeThread = null;
    public final List<Integer> appliedVolumes = Collections.synchronizedList(new ArrayList<>());

    public int getMode() {
        getModeCalls.incrementAndGet();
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

    private void recordCallingThread() {
        Thread main = trackedMainThread;
        if (main != null && Thread.currentThread() == main) {
            mainThreadAudioCalls.incrementAndGet();
        }
    }

    public int getStreamMaxVolume(int streamType) {
        getStreamMaxVolumeCalls.incrementAndGet();
        recordCallingThread();
        return streamMaxVolume;
    }

    public int getStreamVolume(int streamType) {
        getStreamVolumeCalls.incrementAndGet();
        recordCallingThread();
        return streamVolume;
    }

    public void setStreamVolume(int streamType, int index, int flags) {
        setStreamVolumeCalls.incrementAndGet();
        recordCallingThread();
        lastSetStreamVolumeThread = Thread.currentThread();
        streamVolume = index;
        appliedVolumes.add(index);
    }
}
