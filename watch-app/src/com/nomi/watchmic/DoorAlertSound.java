package com.nomi.watchmic;

import android.content.Context;
import android.media.AudioAttributes;
import android.media.AudioManager;
import android.media.MediaPlayer;
import android.media.RingtoneManager;
import android.media.ToneGenerator;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;

/** Owned by the alert window. All player operations and callbacks run on its main looper. */
final class DoorAlertSound {
    enum AudioStatus {
        CUSTOM_AUDIO,
        SYSTEM_FALLBACK,
        TONE_FALLBACK,
        SILENT
    }

    interface StatusListener {
        void onAudioStatusChanged(AudioStatus status);
    }

    private MediaPlayer player;
    private ToneGenerator beep;
    private StatusListener statusListener;
    private int playGen = 0;

    void play(Context context) {
        play(context, null);
    }

    void play(Context context, StatusListener listener) {
        stop();
        statusListener = listener;
        int gen = playGen;
        try {
            File dir = context.getExternalFilesDir(null);
            if (dir != null) {
                File file = new File(dir, "door-alert.audio");
                if (file.isFile()) {
                    prepare(context, file, gen);
                    return;
                }
            }
        } catch (RuntimeException e) {
            Log.w("DoorAlert", "Custom sound unavailable: " + e);
        }
        reportStatus(gen, AudioStatus.SYSTEM_FALLBACK);
        prepare(context, null, gen);
    }

    private void prepare(Context context, File file, int gen) {
        if (gen != playGen) return;
        try {
            player = new MediaPlayer();
            player.setAudioAttributes(new AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_MEDIA)
                    .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build());
            player.setOnPreparedListener(p -> {
                if (p != player || gen != playGen) return;
                try {
                    p.start();
                    reportStatus(gen, file != null ? AudioStatus.CUSTOM_AUDIO : AudioStatus.SYSTEM_FALLBACK);
                } catch (RuntimeException e) {
                    fallback(context, file, gen);
                }
            });
            player.setOnCompletionListener(p -> {
                if (p == player && gen == playGen) releaseResources();
            });
            player.setOnErrorListener((p, what, extra) -> {
                if (p == player && gen == playGen) fallback(context, file, gen);
                return true;
            });
            if (file == null) {
                player.setDataSource(context, RingtoneManager.getDefaultUri(RingtoneManager.TYPE_NOTIFICATION));
            } else {
                try (FileInputStream input = new FileInputStream(file)) {
                    player.setDataSource(input.getFD());
                }
            }
            player.prepareAsync();
        } catch (IOException | RuntimeException e) {
            fallback(context, file, gen);
        }
    }

    private void fallback(Context context, File failedFile, int gen) {
        releaseResources();
        if (gen != playGen) return;
        if (failedFile != null) {
            Log.w("DoorAlert", "Cannot play uploaded audio, using system notification");
            reportStatus(gen, AudioStatus.SYSTEM_FALLBACK);
            prepare(context, null, gen);
            return;
        }
        try {
            beep = new ToneGenerator(AudioManager.STREAM_MUSIC, 85);
            if (beep.startTone(ToneGenerator.TONE_PROP_BEEP2)) {
                reportStatus(gen, AudioStatus.TONE_FALLBACK);
            } else {
                Log.w("DoorAlert", "ToneGenerator failed to start tone");
                releaseResources();
                reportStatus(gen, AudioStatus.SILENT);
            }
        } catch (RuntimeException e) {
            Log.w("DoorAlert", "No sound available: " + e);
            releaseResources();
            reportStatus(gen, AudioStatus.SILENT);
        }
    }

    private void reportStatus(int gen, AudioStatus status) {
        if (gen != playGen) return;
        StatusListener listener = statusListener;
        if (listener != null) {
            listener.onAudioStatusChanged(status);
        }
    }

    private void releaseResources() {
        if (player != null) {
            player.release();
            player = null;
        }
        if (beep != null) {
            beep.release();
            beep = null;
        }
    }

    void stop() {
        playGen++;
        statusListener = null;
        releaseResources();
    }
}
