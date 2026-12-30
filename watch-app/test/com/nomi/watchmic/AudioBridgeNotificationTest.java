package com.nomi.watchmic;

import android.app.Notification;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Intent;

import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

/**
 * JVM unit tests verifying live foreground notification formatting, quick action buttons,
 * state-driven NotificationManager.notify refreshes, onStartCommand intent dispatch,
 * and teardown/stale-intent guards.
 */
public class AudioBridgeNotificationTest {

    private static final class TestAudioBridgeService extends AudioBridgeService {
        final NotificationManager notificationManager = new NotificationManager();

        @Override
        @SuppressWarnings("unchecked")
        public <T> T getSystemService(Class<T> serviceClass) {
            if (serviceClass == NotificationManager.class) {
                return (T) notificationManager;
            }
            return super.getSystemService(serviceClass);
        }
    }

    public static void main(String[] args) throws Exception {
        testFormatNotificationTextAllStates();
        testBuildNotificationStructureAndDynamicActions();
        testStartModePostsLiveFormattedForegroundNotification();
        testRefreshNotificationOnMuteAndConnectionTransitions();
        testOnStartCommandToggleMuteAndStopActions();
        testStaleIntentsIgnoredWhenIdleOrDestroying();
        testTeardownPathsNeverRepostNotification();
        System.out.println("AudioBridgeNotificationTest: ALL TESTS PASSED");
    }

    private static void testFormatNotificationTextAllStates() {
        for (Mode mode : new Mode[]{Mode.USB, Mode.WIFI, Mode.WIFI_MIC, Mode.BLUETOOTH}) {
            assertEquals(mode.waitingLabel,
                    AudioBridgeService.formatNotificationText(mode, false, false),
                    "Disconnected + unmuted should use waitingLabel for " + mode);
            assertEquals(mode.label + " · 采集中",
                    AudioBridgeService.formatNotificationText(mode, true, false),
                    "Connected + unmuted should show live capture for " + mode);
            assertEquals(mode.label + " · 已静音",
                    AudioBridgeService.formatNotificationText(mode, true, true),
                    "Connected + muted should show muted status for " + mode);
            assertEquals(mode.label + " · 已静音",
                    AudioBridgeService.formatNotificationText(mode, false, true),
                    "Disconnected + muted should show muted status for " + mode);
        }
        assertEquals(Mode.NONE.label,
                AudioBridgeService.formatNotificationText(Mode.NONE, false, false),
                "Mode.NONE should fall back to Mode.NONE.label");
        assertEquals(Mode.NONE.label,
                AudioBridgeService.formatNotificationText(null, true, false),
                "Null mode should fall back to Mode.NONE.label");
        System.out.println("PASS testFormatNotificationTextAllStates");
    }

    private static void testBuildNotificationStructureAndDynamicActions() throws Exception {
        TestAudioBridgeService service = new TestAudioBridgeService();
        try {
            Notification unmutedNotif = service.buildNotification("USB 麦克风 · 采集中");
            assertEquals("NOMI 麦克风", String.valueOf(unmutedNotif.contentTitle), "Title should match");
            assertEquals("USB 麦克风 · 采集中", String.valueOf(unmutedNotif.contentText), "Text should match");
            assertTrue(unmutedNotif.ongoing, "Notification must be ongoing");
            assertTrue(unmutedNotif.onlyAlertOnce, "Notification must set onlyAlertOnce(true)");
            assertTrue(unmutedNotif.contentIntent != null && !unmutedNotif.contentIntent.isService,
                    "Content intent must remain an Activity PendingIntent");
            assertEquals(MainActivity.class, unmutedNotif.contentIntent.intent.componentClass,
                    "Content intent must target MainActivity");
            assertEquals(2, unmutedNotif.actions.size(), "Notification must have 2 quick actions");

            Notification.Action muteAction = unmutedNotif.actions.get(0);
            Notification.Action stopAction = unmutedNotif.actions.get(1);

            assertEquals("静音", String.valueOf(muteAction.title), "Unmuted action title should be 静音");
            assertEquals("停止", String.valueOf(stopAction.title), "Stop action title should be 停止");

            assertTrue(muteAction.actionIntent != null && muteAction.actionIntent.isService,
                    "Mute action must use PendingIntent.getService");
            assertTrue(stopAction.actionIntent != null && stopAction.actionIntent.isService,
                    "Stop action must use PendingIntent.getService");

            assertEquals(PendingIntent.FLAG_UPDATE_CURRENT, muteAction.actionIntent.flags,
                    "Mute action must use FLAG_UPDATE_CURRENT");
            assertEquals(PendingIntent.FLAG_UPDATE_CURRENT, stopAction.actionIntent.flags,
                    "Stop action must use FLAG_UPDATE_CURRENT");

            assertTrue(muteAction.actionIntent.requestCode != stopAction.actionIntent.requestCode,
                    "Mute and Stop actions must use distinct request codes");
            assertTrue(muteAction.actionIntent.requestCode != unmutedNotif.contentIntent.requestCode,
                    "Mute action request code must differ from content intent request code");
            assertTrue(stopAction.actionIntent.requestCode != unmutedNotif.contentIntent.requestCode,
                    "Stop action request code must differ from content intent request code");

            assertEquals(AudioBridgeService.ACTION_TOGGLE_MUTE, muteAction.actionIntent.intent.getAction(),
                    "Mute action intent must carry ACTION_TOGGLE_MUTE");
            assertEquals(AudioBridgeService.ACTION_STOP_BRIDGE, stopAction.actionIntent.intent.getAction(),
                    "Stop action intent must carry ACTION_STOP_BRIDGE");
            assertEquals(AudioBridgeService.class, muteAction.actionIntent.intent.componentClass,
                    "Mute action intent must target AudioBridgeService");
            assertEquals(AudioBridgeService.class, stopAction.actionIntent.intent.componentClass,
                    "Stop action intent must target AudioBridgeService");

            // Flip muted state and verify dynamic action title changes to 取消静音
            setField(service, "muted", true);
            Notification mutedNotif = service.buildNotification("USB 麦克风 · 已静音");
            assertEquals("取消静音", String.valueOf(mutedNotif.actions.get(0).title),
                    "Muted action title should switch to 取消静音");
            assertEquals("停止", String.valueOf(mutedNotif.actions.get(1).title),
                    "Stop action title should remain 停止");
        } finally {
            shutdownService(service);
        }
        System.out.println("PASS testBuildNotificationStructureAndDynamicActions");
    }

    private static void testStartModePostsLiveFormattedForegroundNotification() throws Exception {
        TestAudioBridgeService service = new TestAudioBridgeService();
        try {
            Method startInternal = AudioBridgeService.class.getDeclaredMethod("startModeInternal", Mode.class);
            startInternal.setAccessible(true);

            // Starting from Mode.NONE resets muted=false and posts waitingLabel
            setField(service, "muted", true);
            startInternal.invoke(service, Mode.USB);
            assertTrue(service.startForegroundCalls.get() == 1,
                    "startModeInternal should call startForeground once");
            assertEquals(1001, service.lastStartForegroundId,
                    "startForeground should use NOTIF_ID");
            Notification initialNotif = service.lastStartForegroundNotification;
            assertTrue(initialNotif != null, "startForeground should receive a Notification");
            assertEquals(Mode.USB.waitingLabel, String.valueOf(initialNotif.contentText),
                    "Initial foreground notification should use live waitingLabel");
            assertTrue(initialNotif.onlyAlertOnce, "Initial foreground notification should set onlyAlertOnce");
            assertEquals(2, initialNotif.actions.size(), "Initial foreground notification should have 2 actions");
            assertEquals("静音", String.valueOf(initialNotif.actions.get(0).title),
                    "Initial unmuted notification should show 静音 action");

            // Switching modes while muted preserves mute and posts muted notification immediately
            service.setMuted(true);
            startInternal.invoke(service, Mode.WIFI);
            Notification switchedNotif = service.lastStartForegroundNotification;
            assertEquals("Wi-Fi 项链 · 已静音", String.valueOf(switchedNotif.contentText),
                    "Mode switch while muted should post live muted notification");
            assertEquals("取消静音", String.valueOf(switchedNotif.actions.get(0).title),
                    "Mode switch while muted should show 取消静音 action");
        } finally {
            shutdownService(service);
        }
        System.out.println("PASS testStartModePostsLiveFormattedForegroundNotification");
    }

    private static void testRefreshNotificationOnMuteAndConnectionTransitions() throws Exception {
        TestAudioBridgeService service = new TestAudioBridgeService();
        try {
            activateSession(service, Mode.WIFI);

            invokeNotifyConnected(service, true);
            assertEquals(1, service.notificationManager.getNotifyCount(),
                    "notifyConnected(true) should refresh foreground notification");
            assertEquals(1001, service.notificationManager.getLastId(), "Should refresh NOTIF_ID");
            Notification n1 = service.notificationManager.getLastNotification();
            assertEquals("Wi-Fi 项链 · 采集中", String.valueOf(n1.contentText),
                    "Connected notification should show live capture");
            assertEquals("静音", String.valueOf(n1.actions.get(0).title),
                    "Unmuted notification should offer 静音 action");

            service.setMuted(true);
            assertEquals(2, service.notificationManager.getNotifyCount(),
                    "setMuted(true) should refresh foreground notification");
            Notification n2 = service.notificationManager.getLastNotification();
            assertEquals("Wi-Fi 项链 · 已静音", String.valueOf(n2.contentText),
                    "Muted notification should show muted status");
            assertEquals("取消静音", String.valueOf(n2.actions.get(0).title),
                    "Muted notification should offer 取消静音 action");

            service.setMuted(false);
            assertEquals(3, service.notificationManager.getNotifyCount(),
                    "setMuted(false) should refresh foreground notification");
            Notification n3 = service.notificationManager.getLastNotification();
            assertEquals("Wi-Fi 项链 · 采集中", String.valueOf(n3.contentText),
                    "Unmuting while connected should restore live capture text");
            assertEquals("静音", String.valueOf(n3.actions.get(0).title),
                    "Unmuting should restore 静音 action");

            invokeNotifyConnected(service, false);
            assertEquals(4, service.notificationManager.getNotifyCount(),
                    "notifyConnected(false) while active should refresh foreground notification");
            Notification n4 = service.notificationManager.getLastNotification();
            assertEquals(Mode.WIFI.waitingLabel, String.valueOf(n4.contentText),
                    "Disconnected active session should show waitingLabel");
        } finally {
            shutdownService(service);
        }
        System.out.println("PASS testRefreshNotificationOnMuteAndConnectionTransitions");
    }

    private static void testOnStartCommandToggleMuteAndStopActions() throws Exception {
        TestAudioBridgeService service = new TestAudioBridgeService();
        try {
            activateSession(service, Mode.USB);
            invokeNotifyConnected(service, true);
            service.notificationManager.clear();

            List<Boolean> muteEvents = new ArrayList<>();
            AtomicReference<Mode> stoppedModeRef = new AtomicReference<>();
            AtomicReference<Mode> modeObservedInStopCallback = new AtomicReference<>();
            AtomicInteger stopCallbackCount = new AtomicInteger(0);

            service.setCallback(new AudioBridgeService.BridgeCallback() {
                @Override
                public void onConnectionChanged(boolean connected) {}

                @Override
                public void onAudioLevel(float level) {}

                @Override
                public void onMuteChanged(boolean muted) {
                    muteEvents.add(muted);
                }

                @Override
                public void onSessionStopped(Mode stoppedMode) {
                    stopCallbackCount.incrementAndGet();
                    stoppedModeRef.set(stoppedMode);
                    modeObservedInStopCallback.set(service.getCurrentMode());
                }
            });

            // 1. Toggle mute ON via notification action intent
            Intent muteIntent = new Intent(service, AudioBridgeService.class)
                    .setAction(AudioBridgeService.ACTION_TOGGLE_MUTE);
            int rc1 = service.onStartCommand(muteIntent, 0, 1);
            assertEquals(Service.START_STICKY, rc1, "onStartCommand must return START_STICKY");
            assertTrue(service.isMuted(), "ACTION_TOGGLE_MUTE should mute active session");
            assertEquals(1, muteEvents.size(), "Mute callback should fire once");
            assertTrue(muteEvents.get(0), "Mute callback should report true");
            assertEquals(1, service.notificationManager.getNotifyCount(),
                    "ACTION_TOGGLE_MUTE should refresh notification");
            assertEquals("USB 麦克风 · 已静音",
                    String.valueOf(service.notificationManager.getLastNotification().contentText),
                    "Notification text should reflect muted state");
            assertEquals("取消静音",
                    String.valueOf(service.notificationManager.getLastNotification().actions.get(0).title),
                    "Action label should switch to 取消静音");

            // 2. Toggle mute OFF via notification action intent
            service.onStartCommand(muteIntent, 0, 2);
            assertTrue(!service.isMuted(), "Second ACTION_TOGGLE_MUTE should unmute");
            assertEquals(2, muteEvents.size(), "Mute callback should fire twice");
            assertTrue(!muteEvents.get(1), "Second mute callback should report false");
            assertEquals(2, service.notificationManager.getNotifyCount(),
                    "Second ACTION_TOGGLE_MUTE should refresh notification");
            assertEquals("USB 麦克风 · 采集中",
                    String.valueOf(service.notificationManager.getLastNotification().contentText),
                    "Notification text should return to live capture");

            // 3. Stop session via notification action intent
            service.notificationManager.clear();
            Intent stopIntent = new Intent(service, AudioBridgeService.class)
                    .setAction(AudioBridgeService.ACTION_STOP_BRIDGE);
            int rc2 = service.onStartCommand(stopIntent, 0, 3);
            assertEquals(Service.START_STICKY, rc2, "Stop action must return START_STICKY");
            assertEquals(Mode.NONE, service.getCurrentMode(), "currentMode must reset to NONE");
            assertEquals(1, stopCallbackCount.get(), "onSessionStopped must be invoked once");
            assertEquals(Mode.USB, stoppedModeRef.get(), "onSessionStopped must receive previous active mode");
            assertEquals(Mode.NONE, modeObservedInStopCallback.get(),
                    "currentMode must already be Mode.NONE when onSessionStopped runs");
            assertEquals(0, service.notificationManager.getNotifyCount(),
                    "Stopping via notification action must not re-post notification");

            // Wait for enqueued stopBridgeInternal() to finish stopForeground
            drainControlExecutor(service);
            assertTrue(service.stopForegroundCalls.get() >= 1,
                    "stopBridge must call stopForeground(STOP_FOREGROUND_REMOVE)");
        } finally {
            shutdownService(service);
        }
        System.out.println("PASS testOnStartCommandToggleMuteAndStopActions");
    }

    private static void testStaleIntentsIgnoredWhenIdleOrDestroying() throws Exception {
        TestAudioBridgeService service = new TestAudioBridgeService();
        try {
            AtomicInteger muteCallbacks = new AtomicInteger(0);
            AtomicInteger stopCallbacks = new AtomicInteger(0);
            service.setCallback(new AudioBridgeService.BridgeCallback() {
                @Override
                public void onConnectionChanged(boolean connected) {}

                @Override
                public void onAudioLevel(float level) {}

                @Override
                public void onMuteChanged(boolean muted) {
                    muteCallbacks.incrementAndGet();
                }

                @Override
                public void onSessionStopped(Mode stoppedMode) {
                    stopCallbacks.incrementAndGet();
                }
            });

            // Null intent and actionless intent
            assertEquals(Service.START_STICKY, service.onStartCommand(null, 0, 1),
                    "Null intent should return START_STICKY");
            assertEquals(Service.START_STICKY,
                    service.onStartCommand(new Intent(service, AudioBridgeService.class), 0, 2),
                    "Actionless intent should return START_STICKY");

            // Stale mute and stop intents when idle (Mode.NONE, running=false)
            service.onStartCommand(new Intent(service, AudioBridgeService.class)
                    .setAction(AudioBridgeService.ACTION_TOGGLE_MUTE), 0, 3);
            service.onStartCommand(new Intent(service, AudioBridgeService.class)
                    .setAction(AudioBridgeService.ACTION_STOP_BRIDGE), 0, 4);

            assertTrue(!service.isMuted(), "Stale mute intent when idle must not toggle mute");
            assertEquals(0, muteCallbacks.get(), "Stale mute intent must not fire callback");
            assertEquals(0, stopCallbacks.get(), "Stale stop intent must not fire callback");
            assertEquals(0, service.notificationManager.getNotifyCount(),
                    "Idle state must not post notifications");

            // Direct setMuted / notifyConnected when idle must not post notification
            service.setMuted(true);
            invokeNotifyConnected(service, true);
            assertEquals(0, service.notificationManager.getNotifyCount(),
                    "State setters when idle must not post notifications");

            // Stale intents when destroying=true
            activateSession(service, Mode.WIFI_MIC);
            ((AtomicBoolean) getField(service, "destroying")).set(true);
            muteCallbacks.set(0);
            stopCallbacks.set(0);
            service.notificationManager.clear();

            service.onStartCommand(new Intent(service, AudioBridgeService.class)
                    .setAction(AudioBridgeService.ACTION_TOGGLE_MUTE), 0, 5);
            service.onStartCommand(new Intent(service, AudioBridgeService.class)
                    .setAction(AudioBridgeService.ACTION_STOP_BRIDGE), 0, 6);
            assertEquals(0, muteCallbacks.get(), "Mute intent during destroy must be ignored");
            assertEquals(0, stopCallbacks.get(), "Stop intent during destroy must be ignored");
            assertEquals(0, service.notificationManager.getNotifyCount(),
                    "Destroy state must not post notifications");
        } finally {
            shutdownService(service);
        }
        System.out.println("PASS testStaleIntentsIgnoredWhenIdleOrDestroying");
    }

    private static void testTeardownPathsNeverRepostNotification() throws Exception {
        // 1. failSession calls notifyConnected(false) after resetting running & currentMode
        TestAudioBridgeService s1 = new TestAudioBridgeService();
        try {
            int gen = activateSession(s1, Mode.WIFI);
            s1.notificationManager.clear();
            s1.failSession(gen, BridgeError.NETWORK_BIND_FAILED);
            assertEquals(0, s1.notificationManager.getNotifyCount(),
                    "failSession teardown must not re-post notification");
        } finally {
            shutdownService(s1);
        }

        // 2. cleanupOnWorkerExit calls notifyConnected(false) after resetting running & currentMode
        TestAudioBridgeService s2 = new TestAudioBridgeService();
        try {
            int gen = activateSession(s2, Mode.BLUETOOTH);
            s2.notificationManager.clear();
            Method cleanup = AudioBridgeService.class.getDeclaredMethod("cleanupOnWorkerExit", int.class);
            cleanup.setAccessible(true);
            cleanup.invoke(s2, gen);
            assertEquals(0, s2.notificationManager.getNotifyCount(),
                    "cleanupOnWorkerExit teardown must not re-post notification");
        } finally {
            shutdownService(s2);
        }

        // 3. stopBridgeInternal calls signalStopNonBlocking -> notifyConnected(false)
        TestAudioBridgeService s3 = new TestAudioBridgeService();
        try {
            activateSession(s3, Mode.USB);
            s3.notificationManager.clear();
            Method stopInternal = AudioBridgeService.class.getDeclaredMethod("stopBridgeInternal");
            stopInternal.setAccessible(true);
            stopInternal.invoke(s3);
            assertEquals(0, s3.notificationManager.getNotifyCount(),
                    "stopBridgeInternal teardown must not re-post notification");
        } finally {
            shutdownService(s3);
        }

        // 4. enterBluetoothWaitingState calls stopForeground then notifyConnected(false)
        TestAudioBridgeService s4 = new TestAudioBridgeService();
        try {
            int gen = activateSession(s4, Mode.BLUETOOTH);
            s4.notificationManager.clear();
            Method enterBtWait = AudioBridgeService.class.getDeclaredMethod(
                    "enterBluetoothWaitingState", int.class, android.bluetooth.BluetoothAdapter.class);
            enterBtWait.setAccessible(true);
            enterBtWait.invoke(s4, gen, null);
            assertEquals(0, s4.notificationManager.getNotifyCount(),
                    "enterBluetoothWaitingState must not re-post notification after stopForeground");
            assertTrue(s4.stopForegroundCalls.get() >= 1,
                    "enterBluetoothWaitingState must remove foreground notification");
        } finally {
            shutdownService(s4);
        }

        // 5. onDestroy must not re-post notification
        TestAudioBridgeService s5 = new TestAudioBridgeService();
        activateSession(s5, Mode.WIFI);
        s5.notificationManager.clear();
        s5.onDestroy();
        ExecutorService exec = (ExecutorService) getField(s5, "controlExecutor");
        assertTrue(exec.awaitTermination(5, TimeUnit.SECONDS), "controlExecutor should terminate");
        assertEquals(0, s5.notificationManager.getNotifyCount(),
                "onDestroy teardown must not re-post notification");

        System.out.println("PASS testTeardownPathsNeverRepostNotification");
    }

    private static int activateSession(AudioBridgeService service, Mode mode) throws Exception {
        AtomicInteger sessionGen = (AtomicInteger) getField(service, "sessionGen");
        int gen = sessionGen.incrementAndGet();
        setField(service, "currentMode", mode);
        setField(service, "muted", false);
        setField(service, "connected", false);
        ((AtomicBoolean) getField(service, "running")).set(true);
        ((AtomicBoolean) getField(service, "destroying")).set(false);
        ((AtomicBoolean) getField(service, "waitingForBluetooth")).set(false);
        return gen;
    }

    private static void invokeNotifyConnected(AudioBridgeService service, boolean conn) throws Exception {
        Method m = AudioBridgeService.class.getDeclaredMethod("notifyConnected", boolean.class);
        m.setAccessible(true);
        m.invoke(service, conn);
    }

    private static void drainControlExecutor(AudioBridgeService service) throws Exception {
        ExecutorService exec = (ExecutorService) getField(service, "controlExecutor");
        exec.submit(() -> {}).get(5, TimeUnit.SECONDS);
    }

    private static void shutdownService(AudioBridgeService service) throws Exception {
        service.onDestroy();
        ExecutorService exec = (ExecutorService) getField(service, "controlExecutor");
        exec.awaitTermination(5, TimeUnit.SECONDS);
    }

    private static void setField(Object target, String name, Object value) throws Exception {
        Field f = AudioBridgeService.class.getDeclaredField(name);
        f.setAccessible(true);
        f.set(target, value);
    }

    private static Object getField(Object target, String name) throws Exception {
        Field f = AudioBridgeService.class.getDeclaredField(name);
        f.setAccessible(true);
        return f.get(target);
    }

    private static void assertTrue(boolean cond, String msg) {
        if (!cond) {
            throw new AssertionError("Assertion failed: " + msg);
        }
    }

    private static void assertEquals(Object expected, Object actual, String msg) {
        if (expected == null ? actual != null : !expected.equals(actual)) {
            throw new AssertionError(msg + " (expected=" + expected + ", actual=" + actual + ")");
        }
    }
}
