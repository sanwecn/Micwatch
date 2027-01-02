package com.nomi.watchmic;

import android.content.Context;
import android.media.AudioManager;
import android.media.MediaPlayer;
import android.media.ToneGenerator;
import java.io.File;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;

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
        Path part = dir.resolve(StrongAlertSound.DOOR_ALERT_AUDIO_FILENAME + ".part");
        Path file = dir.resolve(StrongAlertSound.DOOR_ALERT_AUDIO_FILENAME);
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

            // Pure status classification helpers
            assertEquals("Muted custom -> MEDIA_MUTED", StrongAlertSound.PlaybackStatus.MEDIA_MUTED,
                    StrongAlertSound.classifyInitialStatus(true, 0));
            assertEquals("Muted default -> MEDIA_MUTED", StrongAlertSound.PlaybackStatus.MEDIA_MUTED,
                    StrongAlertSound.classifyInitialStatus(false, 0));
            assertEquals("Audible custom -> CUSTOM_PLAYING", StrongAlertSound.PlaybackStatus.CUSTOM_PLAYING,
                    StrongAlertSound.classifyInitialStatus(true, 7));
            assertEquals("Audible default -> DEFAULT_PLAYING", StrongAlertSound.PlaybackStatus.DEFAULT_PLAYING,
                    StrongAlertSound.classifyInitialStatus(false, 7));
            assertEquals("Custom fallback system", StrongAlertSound.PlaybackStatus.CUSTOM_DECODE_FALLBACK_SYSTEM,
                    StrongAlertSound.classifyFallbackStatus(true, true));
            assertEquals("Custom fallback beep", StrongAlertSound.PlaybackStatus.CUSTOM_DECODE_FALLBACK_BEEP,
                    StrongAlertSound.classifyFallbackStatus(true, false));
            assertEquals("Default fallback -> NONE", StrongAlertSound.PlaybackStatus.NONE,
                    StrongAlertSound.classifyFallbackStatus(false, false));

            // Diagnostic hint strings (ZH & EN)
            assertEquals("ZH muted hint", "媒体音量为 0",
                    StrongAlertSound.diagnosticHint(StrongAlertSound.PlaybackStatus.MEDIA_MUTED, WatchStrings.Lang.ZH));
            assertEquals("EN muted hint", "Media volume is 0",
                    StrongAlertSound.diagnosticHint(StrongAlertSound.PlaybackStatus.MEDIA_MUTED, WatchStrings.Lang.EN));
            assertEquals("ZH decode fallback hint", "音频无法解码，已回退默认音",
                    StrongAlertSound.diagnosticHint(StrongAlertSound.PlaybackStatus.CUSTOM_DECODE_FALLBACK_SYSTEM,
                            WatchStrings.Lang.ZH));
            assertEquals("EN decode fallback hint", "Decode failed; using default",
                    StrongAlertSound.diagnosticHint(StrongAlertSound.PlaybackStatus.CUSTOM_DECODE_FALLBACK_SYSTEM,
                            WatchStrings.Lang.EN));
            assertEquals("ZH decode beep hint", "音频无法解码，已回退蜂鸣音",
                    StrongAlertSound.diagnosticHint(StrongAlertSound.PlaybackStatus.CUSTOM_DECODE_FALLBACK_BEEP,
                            WatchStrings.Lang.ZH));
            assertEquals("EN decode beep hint", "Decode failed; using beep",
                    StrongAlertSound.diagnosticHint(StrongAlertSound.PlaybackStatus.CUSTOM_DECODE_FALLBACK_BEEP,
                            WatchStrings.Lang.EN));
            assertEquals("Normal playback has empty hint", "",
                    StrongAlertSound.diagnosticHint(StrongAlertSound.PlaybackStatus.CUSTOM_PLAYING,
                            WatchStrings.Lang.ZH));

            // Small round screen (320x320 @ 2.0 density, round inset ceil(320 * 0.146467) = 47px -> 113dp usable width)
            // Verify every ZH & EN diagnostic hint fits within 2 lines at 11sp with zero clipping.
            final float smallRoundSafeWidthDp = (320f - 2f * (float) Math.ceil(320f * 0.146467f)) / 2.0f;
            final StrongAlertSound.PlaybackStatus[] diagStatuses = {
                StrongAlertSound.PlaybackStatus.MEDIA_MUTED,
                StrongAlertSound.PlaybackStatus.CUSTOM_DECODE_FALLBACK_SYSTEM,
                StrongAlertSound.PlaybackStatus.CUSTOM_DECODE_FALLBACK_BEEP
            };
            for (WatchStrings.Lang lang : WatchStrings.Lang.values()) {
                for (StrongAlertSound.PlaybackStatus st : diagStatuses) {
                    String hint = StrongAlertSound.diagnosticHint(st, lang);
                    int lines = estimateWrappedLines(hint, smallRoundSafeWidthDp, 11f);
                    assertTrue("Diagnostic hint fits within 2 lines on 320px round screen (" + lang + " " + st + "): "
                            + hint + " -> " + lines + " lines", lines <= 2);
                }
            }
            // Confirm long messages exceed 1 line at 14sp on small round screen (proving why a dedicated diagnostic
            // TextView is required instead of newline concatenation inside a 2-line TextView).
            assertTrue("Long ZH message wraps past 1 line at 14sp on small round screen",
                    estimateWrappedLines("会议室门口检测到推门动作（气压 -2.4 Pa）", smallRoundSafeWidthDp, 14f) >= 2);
            assertTrue("Long EN message wraps past 1 line at 14sp on small round screen",
                    estimateWrappedLines("Door sentinel detected pressure pulse (-2.4 Pa) in office",
                            smallRoundSafeWidthDp, 14f) >= 2);

            // Live listener callbacks with AudioManager stub
            AudioManager audioManager = new AudioManager();
            Context audioContext = new Context() {
                @Override public File getExternalFilesDir(String type) { return dir.toFile(); }
                @Override public Object getSystemService(String name) {
                    return Context.AUDIO_SERVICE.equals(name) ? audioManager : null;
                }
            };
            List<StrongAlertSound.PlaybackStatus> events = new ArrayList<>();

            // Case 1: media volume is 0 -> immediate MEDIA_MUTED callback
            audioManager.streamVolume = 0;
            sound.play(audioContext, events::add);
            assertEquals("Muted callback count", 1, events.size());
            assertEquals("Muted callback status", StrongAlertSound.PlaybackStatus.MEDIA_MUTED, events.get(0));
            MediaPlayer.latest.prepared.onPrepared(MediaPlayer.latest);
            assertEquals("Prepared does not overwrite muted status", 1, events.size());

            // Case 2: audible volume + custom audio succeeds -> CUSTOM_PLAYING
            events.clear();
            audioManager.streamVolume = 8;
            sound.play(audioContext, events::add);
            assertEquals("No pre-prepare callback when audible", 0, events.size());
            MediaPlayer.latest.prepared.onPrepared(MediaPlayer.latest);
            assertEquals("Custom playing callback", StrongAlertSound.PlaybackStatus.CUSTOM_PLAYING, events.get(0));

            // Case 3: custom audio decode error -> system fallback -> beep fallback
            events.clear();
            sound.play(audioContext, events::add);
            MediaPlayer badCustom = MediaPlayer.latest;
            badCustom.error.onError(badCustom, 1, 0);
            assertEquals("Decode fallback system callback",
                    StrongAlertSound.PlaybackStatus.CUSTOM_DECODE_FALLBACK_SYSTEM, events.get(0));
            MediaPlayer badSystem = MediaPlayer.latest;
            badSystem.error.onError(badSystem, 1, 0);
            assertEquals("Decode fallback beep callback",
                    StrongAlertSound.PlaybackStatus.CUSTOM_DECODE_FALLBACK_BEEP, events.get(1));

            // Case 4: stop() suppresses late error callbacks
            events.clear();
            sound.play(audioContext, events::add);
            MediaPlayer stopped = MediaPlayer.latest;
            sound.stop();
            stopped.error.onError(stopped, 1, 0);
            assertEquals("Stopped alert emits no late status", 0, events.size());
        } finally {
            sound.stop();
            Files.deleteIfExists(part);
            Files.deleteIfExists(file);
            Files.delete(dir);
        }
        System.out.println("DoorAlertTest PASSED");
    }

    private static float charWidthDp(char c, float textSizeSp) {
        if (c == ' ') return textSizeSp * 0.32f;
        if (c >= 0x2E80) return textSizeSp * 1.0f; // CJK / full-width punctuation
        return textSizeSp * 0.58f; // Conservative Latin glyph width
    }

    private static int estimateWrappedLines(String text, float maxWidthDp, float textSizeSp) {
        if (text == null || text.isEmpty()) return 0;
        int lines = 1;
        float lineWidth = 0f;
        int i = 0;
        int n = text.length();
        while (i < n) {
            char c = text.charAt(i);
            if (c == '\n') {
                lines++;
                lineWidth = 0f;
                i++;
                continue;
            }
            if (c == ' ') {
                float sp = charWidthDp(c, textSizeSp);
                if (lineWidth > 0f && lineWidth + sp <= maxWidthDp) {
                    lineWidth += sp;
                }
                i++;
                continue;
            }
            if (c >= 0x2E80) {
                float w = charWidthDp(c, textSizeSp);
                if (lineWidth > 0f && lineWidth + w > maxWidthDp) {
                    lines++;
                    lineWidth = w;
                } else {
                    lineWidth += w;
                }
                i++;
                continue;
            }
            // Accumulate ASCII/Latin word so word-wrap is modeled accurately
            int start = i;
            float wordWidth = 0f;
            while (i < n) {
                char wc = text.charAt(i);
                if (wc == ' ' || wc == '\n' || wc >= 0x2E80) break;
                wordWidth += charWidthDp(wc, textSizeSp);
                i++;
            }
            if (lineWidth > 0f && lineWidth + wordWidth > maxWidthDp) {
                lines++;
                lineWidth = wordWidth;
            } else {
                lineWidth += wordWidth;
            }
            if (i == start) i++;
        }
        return lines;
    }
}
