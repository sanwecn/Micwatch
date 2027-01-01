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
final class StrongAlertSound {
    private MediaPlayer player;
    private ToneGenerator beep;

    void play(Context context) {
        stop();
        // Keep the original file name so existing uploads survive the upgrade.
        try {
            File dir = context.getExternalFilesDir(null);
            if (dir != null) {
                File file = new File(dir, "door-alert.audio");
                if (file.isFile()) {
                    prepare(context, file);
                    return;
                }
            }
        } catch (RuntimeException e) {
            Log.w("StrongAlert", "Custom sound unavailable: " + e);
        }
        prepare(context, null);
    }

    private void prepare(Context context, File file) {
        try {
            player = new MediaPlayer();
            player.setAudioAttributes(new AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_MEDIA)
                    .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build());
            player.setOnPreparedListener(p -> {
                if (p != player) return;
                try {
                    p.start();
                    if (file != null) Log.i("StrongAlert", "Uploaded alert sound started");
                } catch (RuntimeException e) {
                    fallback(context, file);
                }
            });
            player.setOnCompletionListener(p -> {
                if (p == player) stop();
            });
            player.setOnErrorListener((p, what, extra) -> {
                if (p == player) fallback(context, file);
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
            fallback(context, file);
        }
    }

    private void fallback(Context context, File failedFile) {
        stop();
        if (failedFile != null) {
            Log.w("StrongAlert", "Cannot play uploaded audio, using system notification");
            prepare(context, null);
            return;
        }
        try {
            beep = new ToneGenerator(AudioManager.STREAM_MUSIC, 85);
            beep.startTone(ToneGenerator.TONE_PROP_BEEP2);
        } catch (RuntimeException e) {
            Log.w("StrongAlert", "No sound available: " + e);
        }
    }

    void stop() {
        if (player != null) {
            player.release();
            player = null;
        }
        if (beep != null) {
            beep.release();
            beep = null;
        }
    }
}
