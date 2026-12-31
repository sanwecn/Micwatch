package android.media;

public class ToneGenerator {
    public static final int TONE_PROP_BEEP2 = 28;
    public static ToneGenerator latest;
    public boolean started;
    public boolean released;
    public ToneGenerator(int streamType, int volume) { latest = this; }
    public boolean startTone(int tone) { started = true; return true; }
    public void release() { released = true; }
}
