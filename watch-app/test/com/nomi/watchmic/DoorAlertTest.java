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

        // Round/square safe-area padding for DoorAlertActivity (12dp base @ 2.0x = 24px)
        int[] sqPad = WatchPolicy.doorAlertSafePadding(368, 448, false, 0, 2.0f);
        assertEquals("Square door alert left", 24, sqPad[0]);
        assertEquals("Square door alert top", 24, sqPad[1]);
        assertEquals("Square door alert right", 24, sqPad[2]);
        assertEquals("Square door alert bottom", 24, sqPad[3]);

        int[] r384Pad = WatchPolicy.doorAlertSafePadding(384, 384, true, 0, 2.0f);
        assertEquals("Round 384 door alert left", 57, r384Pad[0]);
        assertEquals("Round 384 door alert top", 57, r384Pad[1]);
        assertEquals("Round 384 door alert right", 57, r384Pad[2]);
        assertEquals("Round 384 door alert bottom", 57, r384Pad[3]);

        int[] r450ChinPad = WatchPolicy.doorAlertSafePadding(450, 450, true, 30, 2.0f);
        assertEquals("Round 450 door alert left", 66, r450ChinPad[0]);
        assertEquals("Round 450 door alert top", 66, r450ChinPad[1]);
        assertEquals("Round 450 door alert right", 66, r450ChinPad[2]);
        assertEquals("Round 450+chin door alert bottom", 66 + 30, r450ChinPad[3]);

        Path dir = Files.createTempDirectory("watch-alert-test");
        Context context = new Context() {
            @Override public File getExternalFilesDir(String type) { return dir.toFile(); }
        };
        DoorAlertSound sound = new DoorAlertSound();
        Path part = dir.resolve("door-alert.audio.part");
        Path file = dir.resolve("door-alert.audio");
        try {
            Files.write(part, new byte[]{1, 2});
            sound.play(context);
            MediaPlayer first = MediaPlayer.latest;
            assertTrue("Incomplete upload ignored", !first.custom);
            Files.move(part, file);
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
