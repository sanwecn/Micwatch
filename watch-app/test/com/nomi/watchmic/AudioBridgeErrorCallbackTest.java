package com.nomi.watchmic;

import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * JVM unit test verifying AudioBridgeService.BridgeCallback.onError delivery,
 * session-active suppression, and automatic error clearing on connection recovery.
 */
public class AudioBridgeErrorCallbackTest {

    private static final class RecordingCallback implements AudioBridgeService.BridgeCallback {
        final List<String> errors = new ArrayList<>();
        final List<Boolean> connections = new ArrayList<>();

        @Override
        public void onConnectionChanged(boolean connected) {
            connections.add(connected);
        }

        @Override
        public void onAudioLevel(float level) {}

        @Override
        public void onMuteChanged(boolean muted) {}

        @Override
        public void onError(String code, String message) {
            errors.add(code + "|" + message);
        }
    }

    public static void main(String[] args) throws Exception {
        testErrorNotificationAndRecoveryClear();
        testInactiveSessionSuppressesError();
        testShortErrorMessageSanitization();
        System.out.println("ALL WATCH ERROR CALLBACK TESTS PASSED");
    }

    private static void testErrorNotificationAndRecoveryClear() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        RecordingCallback cb = new RecordingCallback();
        service.setCallback(cb);

        service.notifyError("AUDIO_REC_FAIL", "麦克风初始化失败");
        assertTrue(cb.errors.size() == 1, "Expected 1 error callback");
        assertTrue("AUDIO_REC_FAIL|麦克风初始化失败".equals(cb.errors.get(0)),
                "Unexpected callback payload: " + cb.errors.get(0));
        assertTrue("AUDIO_REC_FAIL".equals(service.getLastErrorCode()), "lastErrorCode should be stored");
        assertTrue("麦克风初始化失败".equals(service.getLastErrorMessage()), "lastErrorMessage should be stored");

        Method notifyConnected = AudioBridgeService.class.getDeclaredMethod("notifyConnected", boolean.class);
        notifyConnected.setAccessible(true);
        notifyConnected.invoke(service, true);

        assertTrue(service.isConnected(), "Service should be connected");
        assertTrue(service.getLastErrorCode() == null, "lastErrorCode must clear on connect");
        assertTrue(service.getLastErrorMessage() == null, "lastErrorMessage must clear on connect");
        assertTrue(cb.connections.size() == 1 && cb.connections.get(0), "Expected connected callback");
        System.out.println("PASS testErrorNotificationAndRecoveryClear");
    }

    private static void testInactiveSessionSuppressesError() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        RecordingCallback cb = new RecordingCallback();
        service.setCallback(cb);

        Field runningField = AudioBridgeService.class.getDeclaredField("running");
        runningField.setAccessible(true);
        Field genField = AudioBridgeService.class.getDeclaredField("sessionGen");
        genField.setAccessible(true);

        ((AtomicBoolean) runningField.get(service)).set(true);
        ((AtomicInteger) genField.get(service)).set(5);

        Method notifyIfActive = AudioBridgeService.class.getDeclaredMethod(
                "notifyErrorIfActive", int.class, String.class, String.class);
        notifyIfActive.setAccessible(true);

        // Stale session generation must be ignored
        notifyIfActive.invoke(service, 4, "WIFI_ERR", "stale");
        assertTrue(cb.errors.isEmpty(), "Stale session error must be suppressed");

        // Active session generation must fire
        notifyIfActive.invoke(service, 5, "WIFI_ERR", "bind failed");
        assertTrue(cb.errors.size() == 1, "Active session error must fire");

        // Stopped service must suppress errors
        ((AtomicBoolean) runningField.get(service)).set(false);
        notifyIfActive.invoke(service, 5, "USB_SOCKET_ERR", "socket closed");
        assertTrue(cb.errors.size() == 1, "Stopped service error must be suppressed");
        System.out.println("PASS testInactiveSessionSuppressesError");
    }

    private static void testShortErrorMessageSanitization() {
        assertTrue("fallback".equals(AudioBridgeService.shortErrorMessage(null, "fallback")),
                "Null exception should use fallback");
        assertTrue("fallback".equals(AudioBridgeService.shortErrorMessage(new RuntimeException("   "), "fallback")),
                "Blank message should use fallback");
        String longMsg = "0123456789012345678901234567890123456789EXTRA";
        String shortened = AudioBridgeService.shortErrorMessage(new RuntimeException(longMsg), "fallback");
        assertTrue(shortened.length() == 36, "Long error message should truncate to 36 chars, got " + shortened.length());
        System.out.println("PASS testShortErrorMessageSanitization");
    }

    private static void assertTrue(boolean cond, String msg) {
        if (!cond) {
            throw new AssertionError(msg);
        }
    }
}
