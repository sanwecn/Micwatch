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
    static final String DOOR_ALERT_AUDIO_FILENAME = "door-alert.audio";

    enum PlaybackStatus {
        NONE,
        CUSTOM_PLAYING,
        DEFAULT_PLAYING,
        MEDIA_MUTED,
        CUSTOM_DECODE_FALLBACK_SYSTEM,
        CUSTOM_DECODE_FALLBACK_BEEP
    }

    interface StatusListener {
        void onPlaybackStatus(PlaybackStatus status);
    }

    private MediaPlayer player;
    private ToneGenerator beep;
    private StatusListener activeListener;
    private boolean mediaMuted;
    private boolean customFileFailed;

    static PlaybackStatus classifyInitialStatus(boolean hasCustomFile, int mediaStreamVolume) {
        if (mediaStreamVolume == 0) {
            return PlaybackStatus.MEDIA_MUTED;
        }
        return hasCustomFile ? PlaybackStatus.CUSTOM_PLAYING : PlaybackStatus.DEFAULT_PLAYING;
    }

    static PlaybackStatus classifyFallbackStatus(boolean fromCustomFile, boolean systemNotificationFallback) {
        if (!fromCustomFile) {
            return PlaybackStatus.NONE;
        }
        return systemNotificationFallback
                ? PlaybackStatus.CUSTOM_DECODE_FALLBACK_SYSTEM
                : PlaybackStatus.CUSTOM_DECODE_FALLBACK_BEEP;
    }

    static String diagnosticHint(PlaybackStatus status, WatchStrings.Lang lang) {
        if (status == null) {
            return "";
        }
        switch (status) {
            case MEDIA_MUTED:
                return WatchStrings.strongAlertDiagMediaMuted(lang);
            case CUSTOM_DECODE_FALLBACK_SYSTEM:
                return WatchStrings.strongAlertDiagDecodeFallback(lang);
            case CUSTOM_DECODE_FALLBACK_BEEP:
                return WatchStrings.strongAlertDiagDecodeFallbackBeep(lang);
            default:
                return "";
        }
    }

    static int readMediaStreamVolume(Context context) {
        if (context == null) {
            return -1;
        }
        try {
            Object svc = context.getSystemService(Context.AUDIO_SERVICE);
            if (svc instanceof AudioManager) {
                return ((AudioManager) svc).getStreamVolume(AudioManager.STREAM_MUSIC);
            }
        } catch (RuntimeException ignored) {
        }
        return -1;
    }

    void play(Context context) {
        play(context, null);
    }

    void play(Context context, StatusListener listener) {
        stop();
        activeListener = listener;
        int mediaVolume = readMediaStreamVolume(context);
        mediaMuted = (mediaVolume == 0);
        if (mediaMuted) {
            notifyStatus(PlaybackStatus.MEDIA_MUTED);
        }
        // Keep the original file name so existing uploads survive the upgrade.
        try {
            File dir = context.getExternalFilesDir(null);
            if (dir != null) {
                File file = new File(dir, DOOR_ALERT_AUDIO_FILENAME);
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

    private void notifyStatus(PlaybackStatus status) {
        if (activeListener != null && status != null && status != PlaybackStatus.NONE) {
            activeListener.onPlaybackStatus(status);
        }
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
                    if (!mediaMuted && !customFileFailed) {
                        notifyStatus(file != null ? PlaybackStatus.CUSTOM_PLAYING : PlaybackStatus.DEFAULT_PLAYING);
                    }
                } catch (RuntimeException e) {
                    fallback(context, file);
                }
            });
            player.setOnCompletionListener(p -> {
                if (p == player) releasePlayers();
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
        releasePlayers();
        if (failedFile != null) {
            customFileFailed = true;
            Log.w("StrongAlert", "Cannot play uploaded audio, using system notification");
            notifyStatus(classifyFallbackStatus(true, true));
            prepare(context, null);
            return;
        }
        if (customFileFailed) {
            notifyStatus(classifyFallbackStatus(true, false));
        }
        try {
            beep = new ToneGenerator(AudioManager.STREAM_MUSIC, 85);
            beep.startTone(ToneGenerator.TONE_PROP_BEEP2);
        } catch (RuntimeException e) {
            Log.w("StrongAlert", "No sound available: " + e);
        }
    }

    private void releasePlayers() {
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
        activeListener = null;
        mediaMuted = false;
        customFileFailed = false;
        releasePlayers();
    }
}
