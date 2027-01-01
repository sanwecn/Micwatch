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
        assertEquals("Timeout", 4000L, WatchPolicy.STRONG_ALERT_DURATION_MS);
        assertEquals("Eight animation beats", 8L,
                WatchPolicy.STRONG_ALERT_DURATION_MS / WatchPolicy.STRONG_ALERT_PHASE_MS);

        // Anti-accidental-touch guard (600ms): ignored during guard window, allowed at/after 600ms
        assertTrue("Stop blocked at negative elapsed", !WatchPolicy.isStrongAlertStopAllowed(-1));
        assertTrue("Stop blocked at 0ms", !WatchPolicy.isStrongAlertStopAllowed(0));
        assertTrue("Stop blocked at 599ms", !WatchPolicy.isStrongAlertStopAllowed(599));
        assertTrue("Stop allowed at 600ms", WatchPolicy.isStrongAlertStopAllowed(600));
        assertTrue("Stop allowed at 4000ms", WatchPolicy.isStrongAlertStopAllowed(4000));
        assertEquals("ZH door alert title", "推门提醒", WatchStrings.doorAlertTitle(WatchStrings.Lang.ZH));
        assertEquals("EN door alert title", "Door alert", WatchStrings.doorAlertTitle(WatchStrings.Lang.EN));
        assertEquals("ZH accessibility action", "停止提醒", WatchStrings.strongAlertStopButton(WatchStrings.Lang.ZH));
        assertEquals("EN accessibility action", "Stop alert", WatchStrings.strongAlertStopButton(WatchStrings.Lang.EN));

        Path dir = Files.createTempDirectory("watch-alert-test");
        Context context = new Context() {
            @Override public File getExternalFilesDir(String type) { return dir.toFile(); }
        };
        StrongAlertSound sound = new StrongAlertSound();
        Path part = dir.resolve("door-alert.audio.part");
        Path file = dir.resolve("door-alert.audio");
        try {
            Files.write(part, new byte[]{1, 2});
            sound.play(context);
            MediaPlayer first = MediaPlayer.latest;
            assertTrue("Incomplete upload ignored", !first.custom);
            Files.move(part, file);
            sound.play(context);
            assertTrue("Public alert reuses the existing upload without a kind or label", MediaPlayer.latest.custom);
            sound.play(context);
            MediaPlayer custom = MediaPlayer.latest;
            assertTrue("New alert replaces pending playback", first.released && custom.custom);
            first.prepared.onPrepared(first);
            assertTrue("Late callback ignored", !first.started);
            custom.prepared.onPrepared(custom);
            assertTrue("Uploaded music starts", custom.started);
            custom.error.onError(custom, 1, 0);
            MediaPlayer fallback = MediaPlayer.latest;
            assertTrue("Decoder failure uses system sound", custom.released && !fallback.custom);
            fallback.error.onError(fallback, 1, 0);
            assertTrue("No system sound uses beep", fallback.released && ToneGenerator.latest.started);
            sound.stop();
            assertTrue("Dismiss releases beep", ToneGenerator.latest.released);
            sound.play(context);
            MediaPlayer next = MediaPlayer.latest;
            assertTrue("next alert still uses the same uploaded sound", next.custom);
            next.prepared.onPrepared(next);
            next.completed.onCompletion(next);
            assertTrue("Completion releases player", next.released);
            sound.play(context);
            MediaPlayer pending = MediaPlayer.latest;
            sound.stop();
            pending.error.onError(pending, 1, 0);
            assertTrue("Dismiss cancels fallback", pending.released && MediaPlayer.latest == pending);
        } finally {
            sound.stop();
            Files.deleteIfExists(part);
            Files.deleteIfExists(file);
            Files.delete(dir);
        }
        System.out.println("DoorAlertTest PASSED");
    }
}
