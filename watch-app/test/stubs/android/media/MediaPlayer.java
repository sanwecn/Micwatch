package android.media;

import android.content.Context;
import java.io.FileDescriptor;
import java.io.IOException;

public class MediaPlayer {
    public interface OnPreparedListener { void onPrepared(MediaPlayer player); }
    public interface OnCompletionListener { void onCompletion(MediaPlayer player); }
    public interface OnErrorListener { boolean onError(MediaPlayer player, int what, int extra); }

    public static MediaPlayer latest;
    public OnPreparedListener prepared;
    public OnCompletionListener completed;
    public OnErrorListener error;
    public boolean custom;
    public boolean started;
    public boolean released;

    public MediaPlayer() { latest = this; }
    public void setAudioAttributes(AudioAttributes attrs) {}
    public void setOnPreparedListener(OnPreparedListener listener) { prepared = listener; }
    public void setOnCompletionListener(OnCompletionListener listener) { completed = listener; }
    public void setOnErrorListener(OnErrorListener listener) { error = listener; }
    public void setDataSource(Context context, android.net.Uri uri) {}
    public void setDataSource(FileDescriptor fd) throws IOException {
        if (!fd.valid()) throw new IOException("Invalid file descriptor");
        custom = true;
    }
    public void prepareAsync() {}
    public void start() { started = true; }
    public void release() { released = true; }
}
