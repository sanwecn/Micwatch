package com.nomi.watchmic;

import android.content.Context;
import android.media.MediaPlayer;
import android.media.ToneGenerator;
import java.io.File;
import java.nio.file.Files;
import java.nio.file.Path;

import static com.nomi.watchmic.TestSupport.assertEquals;
import static com.nomi.watchmic.TestSupport.assertTrue;

public final class DoorAlertTest {
    public static void main(String[] args) throws Exception {
        int bright = WatchPolicy.doorAlertColor(0);
        int dim = WatchPolicy.doorAlertColor(500);
        assertTrue("Visible distinct phases", bright != 0 && dim != 0 && bright != dim);
        for (long t = 0; t < 4000; t += 1000) {
            assertEquals("Bright", bright, WatchPolicy.doorAlertColor(t + 499));
            assertEquals("Dim", dim, WatchPolicy.doorAlertColor(t + 999));
        }
        assertEquals("Timeout", 0, WatchPolicy.doorAlertColor(4000));
        assertEquals("Delayed frame cannot restart alert", 0, WatchPolicy.doorAlertColor(9000));

        // Anti-accidental-touch guard (600ms) and door-to-face deferral policy
        assertTrue("Stop blocked at 0ms", !WatchPolicy.isDoorAlertStopAllowed(0));
        assertTrue("Stop blocked at 599ms", !WatchPolicy.isDoorAlertStopAllowed(599));
        assertTrue("Stop allowed at 600ms", WatchPolicy.isDoorAlertStopAllowed(600));
        assertTrue("Stop allowed at 4000ms", WatchPolicy.isDoorAlertStopAllowed(4000));
        assertTrue("Door alert defers face HUD", WatchPolicy.shouldDeferFaceDeskAlert(Protocol.DESK_ALERT_DOOR));
        assertTrue("Success alert does not defer face HUD", !WatchPolicy.shouldDeferFaceDeskAlert(Protocol.DESK_ALERT_SUCCESS));
        assertTrue("Error alert does not defer face HUD", !WatchPolicy.shouldDeferFaceDeskAlert(Protocol.DESK_ALERT_ERROR));
        assertTrue("Info alert does not defer face HUD", !WatchPolicy.shouldDeferFaceDeskAlert(Protocol.DESK_ALERT_INFO));

        Path dir = Files.createTempDirectory("watch-alert-test");
        Context context = new Context() {
            @Override public File getExternalFilesDir(String type) { return dir.toFile(); }
        };
        DoorAlertSound sound = new DoorAlertSound();
        Path part = dir.resolve("door-alert.audio.part");
        Path file = dir.resolve("door-alert.audio");
        java.util.List<DoorAlertSound.AudioStatus> statuses = new java.util.ArrayList<>();
        try {
            Files.write(part, new byte[]{1, 2});
            sound.play(context, statuses::add);
            MediaPlayer first = MediaPlayer.latest;
            assertTrue("Incomplete upload ignored", !first.custom);
            assertEquals("Missing custom audio reports system fallback",
                    DoorAlertSound.AudioStatus.SYSTEM_FALLBACK, statuses.get(statuses.size() - 1));
            Files.move(part, file);
            statuses.clear();
            sound.play(context, statuses::add);
            MediaPlayer custom = MediaPlayer.latest;
            assertTrue("New alert replaces pending playback", first.released && custom.custom);
            first.prepared.onPrepared(first);
            assertTrue("Late callback ignored", !first.started && statuses.isEmpty());
            custom.prepared.onPrepared(custom);
            assertTrue("Uploaded music starts", custom.started);
            assertEquals("Custom audio reports CUSTOM_AUDIO",
                    DoorAlertSound.AudioStatus.CUSTOM_AUDIO, statuses.get(statuses.size() - 1));
            custom.error.onError(custom, 1, 0);
            MediaPlayer fallback = MediaPlayer.latest;
            assertTrue("Decoder failure uses system sound", custom.released && !fallback.custom);
            assertEquals("Custom failure reports SYSTEM_FALLBACK",
                    DoorAlertSound.AudioStatus.SYSTEM_FALLBACK, statuses.get(statuses.size() - 1));
            fallback.error.onError(fallback, 1, 0);
            assertTrue("No system sound uses beep", fallback.released && ToneGenerator.latest.started);
            assertEquals("System failure reports TONE_FALLBACK",
                    DoorAlertSound.AudioStatus.TONE_FALLBACK, statuses.get(statuses.size() - 1));
            sound.stop();
            assertTrue("Dismiss releases beep", ToneGenerator.latest.released);

            // Silent mode when ToneGenerator fails
            ToneGenerator.failStartTone = true;
            try {
                statuses.clear();
                sound.play(context, statuses::add);
                MediaPlayer c2 = MediaPlayer.latest;
                c2.error.onError(c2, 1, 0);
                MediaPlayer sys2 = MediaPlayer.latest;
                sys2.error.onError(sys2, 1, 0);
                assertEquals("Tone failure reports SILENT",
                        DoorAlertSound.AudioStatus.SILENT, statuses.get(statuses.size() - 1));
            } finally {
                ToneGenerator.failStartTone = false;
            }

            sound.play(context);
            MediaPlayer next = MediaPlayer.latest;
            next.prepared.onPrepared(next);
            next.completed.onCompletion(next);
            assertTrue("Completion releases player", next.released);
            statuses.clear();
            sound.play(context, statuses::add);
            MediaPlayer pending = MediaPlayer.latest;
            sound.stop();
            pending.error.onError(pending, 1, 0);
            assertTrue("Dismiss cancels fallback", pending.released && MediaPlayer.latest == pending);
            assertTrue("Dismiss suppresses late status callbacks", statuses.isEmpty());
        } finally {
            ToneGenerator.failStartTone = false;
            sound.stop();
            Files.deleteIfExists(part);
            Files.deleteIfExists(file);
            Files.delete(dir);
        }
        System.out.println("DoorAlertTest PASSED");
    }
}
