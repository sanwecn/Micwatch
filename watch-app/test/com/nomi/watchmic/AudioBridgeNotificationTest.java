package com.nomi.watchmic;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Intent;
import android.os.Vibrator;

import java.lang.reflect.Method;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.CountDownLatch;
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
        final Vibrator vibrator = new Vibrator();

        @Override
        @SuppressWarnings("unchecked")
        public <T> T getSystemService(Class<T> serviceClass) {
            if (serviceClass == NotificationManager.class) {
                return (T) notificationManager;
            }
            if (serviceClass == Vibrator.class) {
                return (T) vibrator;
            }
            return super.getSystemService(serviceClass);
        }
    }

    public static void main(String[] args) throws Exception {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        testFormatNotificationTextAllStates();
        testBuildNotificationStructureAndDynamicActions();
        testStartModePostsLiveFormattedForegroundNotification();
        testRefreshNotificationOnMuteAndConnectionTransitions();
        testAsyncRefreshReChecksStateBeforeNotify();
        testOnStartCommandToggleMuteAndStopActions();
        testStaleIntentsIgnoredWhenIdleOrDestroying();
        testTeardownPathsNeverRepostNotification();
        testEnglishNotificationFormattingAndLanguageRefresh();
        testActiveSensorNotificationIndicatorAndWatchOptOut();
        testWifiDuplexDowngradeAndRestoreNotificationSync();
        testAlertChannelAndBackgroundDeskAlertFallback();
        System.out.println("AudioBridgeNotificationTest: ALL TESTS PASSED");
    }

    private static void testEnglishNotificationFormattingAndLanguageRefresh() throws Exception {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.EN);
        try {
            TestSupport.assertEquals("EN disconnected + unmuted",
                    "USB Mic · Waiting",
                    AudioBridgeService.formatNotificationText(Mode.USB, false, false));
            TestSupport.assertEquals("EN connected + unmuted",
                    "Wi-Fi Duplex · Live",
                    AudioBridgeService.formatNotificationText(Mode.WIFI, true, false));
            TestSupport.assertEquals("EN connected + muted",
                    "BT Mic · Muted",
                    AudioBridgeService.formatNotificationText(Mode.BLUETOOTH, true, true));
            TestSupport.assertEquals("EN disconnected + muted",
                    "Wi-Fi Mic · Waiting (Muted)",
                    AudioBridgeService.formatNotificationText(Mode.WIFI_MIC, false, true));

            TestAudioBridgeService service = new TestAudioBridgeService();
            try {
                activateSession(service, Mode.USB);
                invokeNotifyConnected(service, true);
                drainControlExecutor(service);
                Notification enNotif = service.notificationManager.getLastNotification();
                TestSupport.assertEquals("EN title", "NOMI Mic", String.valueOf(enNotif.contentTitle));
                TestSupport.assertEquals("EN contentText", "USB Mic · Live", String.valueOf(enNotif.contentText));
                TestSupport.assertEquals("EN Mute action", "Mute", String.valueOf(enNotif.actions.get(0).title));
                TestSupport.assertEquals("EN Stop action", "Stop", String.valueOf(enNotif.actions.get(1).title));

                WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
                service.refreshNotificationLanguage();
                drainControlExecutor(service);
                Notification zhNotif = service.notificationManager.getLastNotification();
                TestSupport.assertEquals("Refreshed ZH title", "NOMI 麦克风", String.valueOf(zhNotif.contentTitle));
                TestSupport.assertEquals("Refreshed ZH text", "USB 麦克风 · 采集中", String.valueOf(zhNotif.contentText));
            } finally {
                shutdownService(service);
            }
        } finally {
            WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO);
        }
        System.out.println("PASS testEnglishNotificationFormattingAndLanguageRefresh");
    }

    private static void testActiveSensorNotificationIndicatorAndWatchOptOut() throws Exception {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        TestSupport.assertEquals("ZH active sensors suffix appended",
                "USB 麦克风 · 采集中 · 传感器",
                AudioBridgeService.formatNotificationText(Mode.USB, true, false, true, WatchStrings.Lang.ZH));
        TestSupport.assertEquals("ZH inactive sensors omits suffix",
                "USB 麦克风 · 采集中",
                AudioBridgeService.formatNotificationText(Mode.USB, true, false, false, WatchStrings.Lang.ZH));

        WatchStrings.setActiveLangForTest(WatchStrings.Lang.EN);
        TestSupport.assertEquals("EN active sensors suffix appended",
                "Wi-Fi Duplex · Live · Sensors",
                AudioBridgeService.formatNotificationText(Mode.WIFI, true, false, true, WatchStrings.Lang.EN));
        TestSupport.assertEquals("EN inactive sensors omits suffix",
                "Wi-Fi Duplex · Live",
                AudioBridgeService.formatNotificationText(Mode.WIFI, true, false, false, WatchStrings.Lang.EN));

        TestAudioBridgeService service = new TestAudioBridgeService();
        try {
            activateSession(service, Mode.WIFI);
            invokeNotifyConnected(service, true);
            drainControlExecutor(service);
            TestSupport.assertEquals("Baseline WIFI notification has no sensor suffix",
                    "Wi-Fi Duplex · Live",
                    String.valueOf(service.notificationManager.getLastNotification().contentText));

            // Enabling sensor live stream appends active sensor indicator
            service.handleAcousticCmdPayload(
                    new byte[]{Protocol.ACOUSTIC_CMD_VERSION, (byte) Protocol.ACOUSTIC_CMD_SET_SENSOR_LIVE, 1, 0},
                    0, 4, false);
            drainControlExecutor(service);
            TestSupport.assertEquals("Active sensor live stream appends EN sensor indicator",
                    "Wi-Fi Duplex · Live · Sensors",
                    String.valueOf(service.notificationManager.getLastNotification().contentText));

            // Pausing sensors on watch clears the indicator immediately
            service.setWatchSensorsPaused(true);
            drainControlExecutor(service);
            TestSupport.assertEquals("Watch opt-out clears sensor indicator from notification",
                    "Wi-Fi Duplex · Live",
                    String.valueOf(service.notificationManager.getLastNotification().contentText));
        } finally {
            WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
            shutdownService(service);
        }
        System.out.println("PASS testActiveSensorNotificationIndicatorAndWatchOptOut");
    }

    private static void testWifiDuplexDowngradeAndRestoreNotificationSync() throws Exception {
        // 1. Format matrix for Mode.WIFI downgraded vs restored (ZH & EN, live/muted/waiting/sensors)
        TestSupport.assertEquals("ZH WIFI downgraded live",
                "Wi-Fi 项链 (纯麦) · 采集中",
                AudioBridgeService.formatNotificationText(Mode.WIFI, true, false, false, false, WatchStrings.Lang.ZH));
        TestSupport.assertEquals("ZH WIFI downgraded muted",
                "Wi-Fi 项链 (纯麦) · 已静音",
                AudioBridgeService.formatNotificationText(Mode.WIFI, true, true, false, false, WatchStrings.Lang.ZH));
        TestSupport.assertEquals("ZH WIFI downgraded live + sensors",
                "Wi-Fi 项链 (纯麦) · 采集中 · 传感器",
                AudioBridgeService.formatNotificationText(Mode.WIFI, true, false, true, false, WatchStrings.Lang.ZH));
        TestSupport.assertEquals("ZH WIFI downgraded muted + sensors",
                "Wi-Fi 项链 (纯麦) · 已静音 · 传感器",
                AudioBridgeService.formatNotificationText(Mode.WIFI, true, true, true, false, WatchStrings.Lang.ZH));
        TestSupport.assertEquals("ZH WIFI waiting ignores downgrade tag",
                "Wi-Fi 项链 · 等待连接",
                AudioBridgeService.formatNotificationText(Mode.WIFI, false, false, false, false, WatchStrings.Lang.ZH));
        TestSupport.assertEquals("ZH WIFI waiting muted ignores downgrade tag",
                "Wi-Fi 项链 · 等待连接 (已静音)",
                AudioBridgeService.formatNotificationText(Mode.WIFI, false, true, false, false, WatchStrings.Lang.ZH));
        TestSupport.assertEquals("ZH WIFI restored live",
                "Wi-Fi 项链 · 采集中",
                AudioBridgeService.formatNotificationText(Mode.WIFI, true, false, false, true, WatchStrings.Lang.ZH));

        TestSupport.assertEquals("EN WIFI downgraded live",
                "Wi-Fi Duplex (Mic Only) · Live",
                AudioBridgeService.formatNotificationText(Mode.WIFI, true, false, false, false, WatchStrings.Lang.EN));
        TestSupport.assertEquals("EN WIFI downgraded muted",
                "Wi-Fi Duplex (Mic Only) · Muted",
                AudioBridgeService.formatNotificationText(Mode.WIFI, true, true, false, false, WatchStrings.Lang.EN));
        TestSupport.assertEquals("EN WIFI downgraded live + sensors",
                "Wi-Fi Duplex (Mic Only) · Live · Sensors",
                AudioBridgeService.formatNotificationText(Mode.WIFI, true, false, true, false, WatchStrings.Lang.EN));
        TestSupport.assertEquals("EN WIFI waiting ignores downgrade tag",
                "Wi-Fi Duplex · Waiting",
                AudioBridgeService.formatNotificationText(Mode.WIFI, false, false, false, false, WatchStrings.Lang.EN));
        TestSupport.assertEquals("EN WIFI waiting muted ignores downgrade tag",
                "Wi-Fi Duplex · Waiting (Muted)",
                AudioBridgeService.formatNotificationText(Mode.WIFI, false, true, false, false, WatchStrings.Lang.EN));
        TestSupport.assertEquals("EN WIFI restored live",
                "Wi-Fi Duplex · Live",
                AudioBridgeService.formatNotificationText(Mode.WIFI, true, false, false, true, WatchStrings.Lang.EN));

        // Non-WIFI modes are unaffected by wifiDuplexActive=false
        TestSupport.assertEquals("USB ignores wifiDuplexActive=false",
                "USB 麦克风 · 采集中",
                AudioBridgeService.formatNotificationText(Mode.USB, true, false, false, false, WatchStrings.Lang.ZH));
        TestSupport.assertEquals("WIFI_MIC ignores wifiDuplexActive=false",
                "Wi-Fi Mic · Live",
                AudioBridgeService.formatNotificationText(Mode.WIFI_MIC, true, false, false, false, WatchStrings.Lang.EN));

        // 2. handleControlFlags() toggling FLAG_DUPLEX off and back on triggers async NotificationManager.notify()
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        TestAudioBridgeService service = new TestAudioBridgeService();
        try {
            activateSession(service, Mode.WIFI);
            invokeNotifyConnected(service, true);
            drainControlExecutor(service);
            TestSupport.assertEquals("Initial connected WIFI notification is duplex",
                    "Wi-Fi 项链 · 采集中",
                    String.valueOf(service.notificationManager.getLastNotification().contentText));

            Method handleFlags = AudioBridgeService.class.getDeclaredMethod("handleControlFlags", int.class);
            handleFlags.setAccessible(true);

            // PC clears FLAG_DUPLEX -> downgrade to mic-only
            service.notificationManager.clear();
            handleFlags.invoke(service, 0);
            drainControlExecutor(service);
            TestSupport.assertEquals("Downgrade via handleControlFlags posts 1 notification update",
                    1, service.notificationManager.getNotifyCount());
            TestSupport.assertEquals("Downgraded ZH notification text",
                    "Wi-Fi 项链 (纯麦) · 采集中",
                    String.valueOf(service.notificationManager.getLastNotification().contentText));

            // Duplicate FLAG_DUPLEX=0 frame does not repost redundant notification
            service.notificationManager.clear();
            handleFlags.invoke(service, 0);
            drainControlExecutor(service);
            TestSupport.assertEquals("Duplicate FLAG_DUPLEX=0 does not repost notification",
                    0, service.notificationManager.getNotifyCount());

            // Switch language to EN and restore FLAG_DUPLEX=1
            WatchStrings.setActiveLangForTest(WatchStrings.Lang.EN);
            service.notificationManager.clear();
            handleFlags.invoke(service, Protocol.FLAG_DUPLEX);
            drainControlExecutor(service);
            TestSupport.assertEquals("Restore via handleControlFlags posts 1 notification update",
                    1, service.notificationManager.getNotifyCount());
            TestSupport.assertEquals("Restored EN notification text",
                    "Wi-Fi Duplex · Live",
                    String.valueOf(service.notificationManager.getLastNotification().contentText));
        } finally {
            WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
            shutdownService(service);
        }
        System.out.println("PASS testWifiDuplexDowngradeAndRestoreNotificationSync");
    }

    private static byte[] encodeDeskAlert(int kind, String label) {
        byte[] labelBytes = label.getBytes(java.nio.charset.StandardCharsets.UTF_8);
        byte[] payload = new byte[3 + labelBytes.length];
        payload[0] = Protocol.DESK_ALERT_VERSION;
        payload[1] = (byte) kind;
        payload[2] = (byte) labelBytes.length;
        System.arraycopy(labelBytes, 0, payload, 3, labelBytes.length);
        return payload;
    }

    private static void testAlertChannelAndBackgroundDeskAlertFallback() throws Exception {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        TestAudioBridgeService service = new TestAudioBridgeService();
        try {
            // 1. Verify high-priority alert channel is created alongside low-priority foreground channel
            service.refreshNotificationLanguage();
            boolean sawLowChannel = false;
            boolean sawHighAlertChannel = false;
            for (NotificationChannel ch : service.notificationManager.createdChannels) {
                if ("nomi_mic_channel".equals(ch.id) && ch.importance == NotificationManager.IMPORTANCE_LOW) {
                    sawLowChannel = true;
                }
                if (AudioBridgeService.ALERT_CHANNEL_ID.equals(ch.id)
                        && ch.importance == NotificationManager.IMPORTANCE_HIGH) {
                    sawHighAlertChannel = true;
                }
            }
            TestSupport.assertTrue("Low-priority foreground channel must be created", sawLowChannel);
            TestSupport.assertTrue("High-priority alert channel must be created", sawHighAlertChannel);

            // 2. Active mic capture session continues uninterrupted when background alerts arrive
            activateSession(service, Mode.USB);
            service.setCallback(null);
            service.notificationManager.clear();
            service.vibrator.clear();

            byte[] doorPayload = encodeDeskAlert(Protocol.DESK_ALERT_DOOR, "DOOR -6.5Pa");
            service.handleDeskAlertPayload(doorPayload, 0, doorPayload.length);
            TestSupport.assertEquals("Background alert must not interrupt active mic mode",
                    Mode.USB, service.getCurrentMode());
            TestSupport.assertTrue("Background alert must not stop mic session",
                    ((AtomicBoolean) TestSupport.getField(service, "running")).get());
            TestSupport.assertEquals("Background door alert should post 1 notification",
                    1, service.notificationManager.getNotifyCount());
            TestSupport.assertEquals("Background alert should use ALERT_NOTIF_ID",
                    AudioBridgeService.ALERT_NOTIF_ID, service.notificationManager.getLastId());
            Notification doorNotif = service.notificationManager.getLastNotification();
            TestSupport.assertEquals("Background alert must use ALERT_CHANNEL_ID",
                    AudioBridgeService.ALERT_CHANNEL_ID, doorNotif.channelId);
            TestSupport.assertEquals("Door alert title should match ZH", "推门提醒", String.valueOf(doorNotif.contentTitle));
            TestSupport.assertEquals("Door alert body should match label", "DOOR -6.5Pa", String.valueOf(doorNotif.contentText));
            TestSupport.assertTrue("Background alert should be autoCancel", doorNotif.autoCancel);
            TestSupport.assertTrue("Background alert should launch MainActivity",
                    doorNotif.contentIntent != null && !doorNotif.contentIntent.isService
                            && doorNotif.contentIntent.intent.componentClass == MainActivity.class);
            TestSupport.assertEquals("Background door alert should trigger vibration", 1, service.vibrator.getVibrateCount());
            TestSupport.assertTrue("Door vibration should be waveform", service.vibrator.getLastEffect().isWaveform);

            // Legacy source labels keep useful localized titles and share the public vibration.
            byte[] successPayload = encodeDeskAlert(Protocol.DESK_ALERT_SUCCESS, "Build OK");
            service.handleDeskAlertPayload(successPayload, 0, successPayload.length);
            TestSupport.assertEquals("Success alert title should match ZH",
                    "任务完成", String.valueOf(service.notificationManager.getLastNotification().contentTitle));
            TestSupport.assertTrue("Success vibration should be waveform", service.vibrator.getLastEffect().isWaveform);

            byte[] errorPayload = encodeDeskAlert(Protocol.DESK_ALERT_ERROR, "Test failed");
            service.handleDeskAlertPayload(errorPayload, 0, errorPayload.length);
            TestSupport.assertEquals("Error alert title should match ZH",
                    "异常提醒", String.valueOf(service.notificationManager.getLastNotification().contentTitle));
            TestSupport.assertTrue("Error vibration should be waveform", service.vibrator.getLastEffect().isWaveform);

            byte[] infoPayload = encodeDeskAlert(Protocol.DESK_ALERT_INFO, "Build finished");
            service.handleDeskAlertPayload(infoPayload, 0, infoPayload.length);
            TestSupport.assertEquals("Background info alert should post notification",
                    4, service.notificationManager.getNotifyCount());
            TestSupport.assertEquals("Info alert title should match ZH",
                    "提醒", String.valueOf(service.notificationManager.getLastNotification().contentTitle));
            TestSupport.assertEquals("Info alert should vibrate", 4, service.vibrator.getVibrateCount());
            TestSupport.assertTrue("Legacy info uses the shared double vibration",
                    java.util.Arrays.equals(new long[]{0, 55, 45, 55}, service.vibrator.getLastEffect().timings));

            byte[] strongPayload = encodeDeskAlert(Protocol.DESK_ALERT_STRONG, "Meeting");
            service.handleDeskAlertPayload(strongPayload, 0, strongPayload.length);
            Notification strongNotif = service.notificationManager.getLastNotification();
            TestSupport.assertEquals("generic alert title", "提醒", String.valueOf(strongNotif.contentTitle));
            TestSupport.assertEquals("generic strong alert detail", "Meeting", String.valueOf(strongNotif.contentText));
            TestSupport.assertTrue("strong alert uses waveform", service.vibrator.getLastEffect().isWaveform);
            TestSupport.assertTrue("unrecognized kind rejected", Protocol.parseDeskAlertPayload(
                    new byte[]{1, 6, 0}, 0, 3) == null);

            // 3. While bound,
            //    forward to onDeskAlert once without posting duplicate background notification/vibration
            service.notificationManager.clear();
            service.vibrator.clear();
            AtomicInteger cbAlertCount = new AtomicInteger(0);
            AtomicInteger cbKind = new AtomicInteger(-1);
            AtomicReference<String> cbLabel = new AtomicReference<>();
            AtomicInteger cbMuteCount = new AtomicInteger(0);
            service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
                @Override
                public void onDeskAlert(int kind, String label) {
                    cbAlertCount.incrementAndGet();
                    cbKind.set(kind);
                    cbLabel.set(label);
                }

                @Override
                public void onMuteChanged(boolean muted) {
                    cbMuteCount.incrementAndGet();
                }
            });
            byte[] okPayload = encodeDeskAlert(Protocol.DESK_ALERT_SUCCESS, "Tests passed");
            service.handleDeskAlertPayload(okPayload, 0, okPayload.length);
            TestSupport.assertEquals("Foreground callback should be invoked once", 1, cbAlertCount.get());
            TestSupport.assertEquals("Foreground callback should receive kind", Protocol.DESK_ALERT_SUCCESS, cbKind.get());
            TestSupport.assertEquals("Foreground callback should receive label", "Tests passed", cbLabel.get());
            TestSupport.assertEquals("Foreground alert must not post duplicate background notification",
                    0, service.notificationManager.getNotifyCount());
            TestSupport.assertEquals("Foreground alert must not duplicate service vibration",
                    0, service.vibrator.getVibrateCount());
            TestSupport.assertEquals("Foreground alert must not interrupt active mic mode",
                    Mode.USB, service.getCurrentMode());

            // 4. The activity stays bound while the full-screen alert is covering it.
            //    Replacements must use the same callback regardless of the legacy kind.
            service.notificationManager.clear();
            service.vibrator.clear();
            cbAlertCount.set(0);
            cbMuteCount.set(0);

            byte[] stoppedPayload = encodeDeskAlert(Protocol.DESK_ALERT_SUCCESS, "Background build done");
            service.handleDeskAlertPayload(stoppedPayload, 0, stoppedPayload.length);
            TestSupport.assertEquals("Bound legacy success must update the alert once", 1, cbAlertCount.get());
            TestSupport.assertEquals("Bound alert label", "Background build done", cbLabel.get());
            TestSupport.assertEquals("No duplicate system notification", 0, service.notificationManager.getNotifyCount());
            TestSupport.assertEquals("No duplicate vibration", 0, service.vibrator.getVibrateCount());
            service.handleDeskAlertPayload(errorPayload, 0, errorPayload.length);
            service.handleDeskAlertPayload(infoPayload, 0, infoPayload.length);
            TestSupport.assertEquals("Legacy error and info each update once", 3, cbAlertCount.get());
            TestSupport.assertEquals("Last replacement wins", "Build finished", cbLabel.get());
            TestSupport.assertEquals("No duplicate system notification", 0, service.notificationManager.getNotifyCount());
            TestSupport.assertEquals("No duplicate vibration", 0, service.vibrator.getVibrateCount());
            TestSupport.assertEquals("Stopped-but-bound alert must not interrupt active mic mode",
                    Mode.USB, service.getCurrentMode());

            // Verify other callbacks are unaffected while stopped-but-bound
            service.toggleMute();
            drainControlExecutor(service);
            TestSupport.assertEquals("Other service callbacks (onMuteChanged) must still fire while stopped-but-bound",
                    1, cbMuteCount.get());

            // 4b. Door events use the same callback.
            service.notificationManager.clear();
            service.vibrator.clear();
            cbAlertCount.set(0);
            cbKind.set(-1);
            cbLabel.set(null);

            byte[] bgDoorPayload = encodeDeskAlert(Protocol.DESK_ALERT_DOOR, "DOOR -7.1Pa");
            service.handleDeskAlertPayload(bgDoorPayload, 0, bgDoorPayload.length);
            TestSupport.assertEquals("Stopped-but-bound door alert must invoke bound onDeskAlert",
                    1, cbAlertCount.get());
            TestSupport.assertEquals("Stopped-but-bound door alert kind must be DESK_ALERT_DOOR",
                    Protocol.DESK_ALERT_DOOR, cbKind.get());
            TestSupport.assertEquals("Stopped-but-bound door alert label must match",
                    "DOOR -7.1Pa", cbLabel.get());
            TestSupport.assertEquals("Stopped-but-bound door alert must not post duplicate background notification",
                    0, service.notificationManager.getNotifyCount());
            TestSupport.assertEquals("Stopped-but-bound door alert must not duplicate service vibration",
                    0, service.vibrator.getVibrateCount());
            TestSupport.assertEquals("Stopped-but-bound door alert must not interrupt active mic mode",
                    Mode.USB, service.getCurrentMode());

            // 4c. Consecutive door alerts update the same window.
            service.notificationManager.clear();
            service.vibrator.clear();
            cbAlertCount.set(0);
            cbKind.set(-1);
            cbLabel.set(null);

            byte[] firstDoorPayload = encodeDeskAlert(Protocol.DESK_ALERT_DOOR, "DOOR #1 -6.5Pa");
            service.handleDeskAlertPayload(firstDoorPayload, 0, firstDoorPayload.length);
            TestSupport.assertEquals("First door alert must invoke onDeskAlert once", 1, cbAlertCount.get());
            TestSupport.assertEquals("First door alert label must match", "DOOR #1 -6.5Pa", cbLabel.get());

            byte[] secondDoorPayload = encodeDeskAlert(Protocol.DESK_ALERT_DOOR, "DOOR #2 -8.2Pa");
            service.handleDeskAlertPayload(secondDoorPayload, 0, secondDoorPayload.length);
            TestSupport.assertEquals("Second consecutive door alert while paused must still invoke onDeskAlert",
                    2, cbAlertCount.get());
            TestSupport.assertEquals("Second consecutive door alert kind must be DESK_ALERT_DOOR",
                    Protocol.DESK_ALERT_DOOR, cbKind.get());
            TestSupport.assertEquals("Second consecutive door alert label must update for onNewIntent",
                    "DOOR #2 -8.2Pa", cbLabel.get());
            TestSupport.assertEquals("Consecutive door alerts must not post duplicate background notifications",
                    0, service.notificationManager.getNotifyCount());
            TestSupport.assertEquals("Consecutive door alerts must not duplicate service vibrations",
                    0, service.vibrator.getVibrateCount());

            service.handleDeskAlertPayload(strongPayload, 0, strongPayload.length);
            TestSupport.assertEquals("strong alert can replace door alert while paused", 3, cbAlertCount.get());
            TestSupport.assertEquals("generic strong kind preserved", Protocol.DESK_ALERT_STRONG, cbKind.get());
            TestSupport.assertEquals("replacement detail", "Meeting", cbLabel.get());
            TestSupport.assertEquals("no duplicate notification", 0, service.notificationManager.getNotifyCount());
            TestSupport.assertEquals("mic stays active", Mode.USB, service.getCurrentMode());

            // An older client can also replace a full-screen alert.
            service.notificationManager.clear();
            service.vibrator.clear();
            cbAlertCount.set(0);
            service.handleDeskAlertPayload(okPayload, 0, okPayload.length);
            TestSupport.assertEquals("Legacy replacement callback should receive alert again", 1, cbAlertCount.get());
            TestSupport.assertEquals("Legacy replacement alert must not post background notification",
                    0, service.notificationManager.getNotifyCount());
            TestSupport.assertEquals("Legacy replacement alert must not duplicate service vibration",
                    0, service.vibrator.getVibrateCount());

            // 5. Notification failure (NotificationManager.notify throws RuntimeException):
            //    exception must be isolated, vibration must still run, and active mic capture must stay alive.
            service.setCallback(null);
            service.notificationManager.clear();
            service.vibrator.clear();
            service.notificationManager.notifyException = new SecurityException("POST_NOTIFICATIONS denied");
            try {
                service.handleDeskAlertPayload(errorPayload, 0, errorPayload.length);
            } finally {
                service.notificationManager.notifyException = null;
            }
            TestSupport.assertEquals("Failed notification should not record posted notification",
                    0, service.notificationManager.getNotifyCount());
            TestSupport.assertEquals("Vibration must still be attempted when notify throws RuntimeException",
                    1, service.vibrator.getVibrateCount());
            TestSupport.assertTrue("Failed notification fallback should still use matching error waveform",
                    service.vibrator.getLastEffect() != null && service.vibrator.getLastEffect().isWaveform);
            TestSupport.assertEquals("Notification failure must not interrupt active mic mode",
                    Mode.USB, service.getCurrentMode());
            TestSupport.assertTrue("Notification failure must not stop mic session",
                    ((AtomicBoolean) TestSupport.getField(service, "running")).get());

            // 6. When destroying == true, suppress background alert notification and vibration
            service.setCallback(null);
            service.notificationManager.clear();
            service.vibrator.clear();
            ((AtomicBoolean) TestSupport.getField(service, "destroying")).set(true);
            service.handleDeskAlertPayload(doorPayload, 0, doorPayload.length);
            TestSupport.assertEquals("Destroying service must not post background alert notification",
                    0, service.notificationManager.getNotifyCount());
            TestSupport.assertEquals("Destroying service must not vibrate",
                    0, service.vibrator.getVibrateCount());
        } finally {
            shutdownService(service);
        }
        System.out.println("PASS testAlertChannelAndBackgroundDeskAlertFallback");
    }

    private static void testFormatNotificationTextAllStates() {
        for (Mode mode : new Mode[]{Mode.USB, Mode.WIFI, Mode.WIFI_MIC, Mode.BLUETOOTH}) {
            TestSupport.assertEquals("Disconnected + unmuted should use waitingLabel for " + mode,
                    mode.waitingLabel, AudioBridgeService.formatNotificationText(mode, false, false));
            TestSupport.assertEquals("Connected + unmuted should show live capture for " + mode,
                    mode.label + " · 采集中", AudioBridgeService.formatNotificationText(mode, true, false));
            TestSupport.assertEquals("Connected + muted should show muted status for " + mode,
                    mode.label + " · 已静音", AudioBridgeService.formatNotificationText(mode, true, true));
            TestSupport.assertEquals("Disconnected + muted should preserve waiting state for " + mode,
                    mode.label + " · 等待连接 (已静音)", AudioBridgeService.formatNotificationText(mode, false, true));
        }
        TestSupport.assertEquals("Mode.NONE should fall back to Mode.NONE.label",
                Mode.NONE.label, AudioBridgeService.formatNotificationText(Mode.NONE, false, false));
        TestSupport.assertEquals("Null mode should fall back to Mode.NONE.label",
                Mode.NONE.label, AudioBridgeService.formatNotificationText(null, true, false));
        System.out.println("PASS testFormatNotificationTextAllStates");
    }

    private static void testBuildNotificationStructureAndDynamicActions() throws Exception {
        TestAudioBridgeService service = new TestAudioBridgeService();
        try {
            Notification unmutedNotif = service.buildNotification("USB 麦克风 · 采集中");
            TestSupport.assertEquals("Title should match", "NOMI 麦克风", String.valueOf(unmutedNotif.contentTitle));
            TestSupport.assertEquals("Text should match", "USB 麦克风 · 采集中", String.valueOf(unmutedNotif.contentText));
            TestSupport.assertTrue("Notification must be ongoing", unmutedNotif.ongoing);
            TestSupport.assertTrue("Notification must set onlyAlertOnce(true)", unmutedNotif.onlyAlertOnce);
            TestSupport.assertTrue("Content intent must remain an Activity PendingIntent",
                    unmutedNotif.contentIntent != null && !unmutedNotif.contentIntent.isService);
            TestSupport.assertEquals("Content intent must target MainActivity",
                    MainActivity.class, unmutedNotif.contentIntent.intent.componentClass);
            TestSupport.assertEquals("Notification must have 2 quick actions", 2, unmutedNotif.actions.size());

            Notification.Action muteAction = unmutedNotif.actions.get(0);
            Notification.Action stopAction = unmutedNotif.actions.get(1);

            TestSupport.assertEquals("Mute action icon should be null", null, muteAction.getIcon());
            TestSupport.assertEquals("Stop action icon should be null", null, stopAction.getIcon());
            TestSupport.assertEquals("Unmuted action title should be 静音", "静音", String.valueOf(muteAction.title));
            TestSupport.assertEquals("Stop action title should be 停止", "停止", String.valueOf(stopAction.title));

            TestSupport.assertTrue("Mute action must use PendingIntent.getService",
                    muteAction.actionIntent != null && muteAction.actionIntent.isService);
            TestSupport.assertTrue("Stop action must use PendingIntent.getService",
                    stopAction.actionIntent != null && stopAction.actionIntent.isService);

            TestSupport.assertEquals("Mute action must use FLAG_UPDATE_CURRENT",
                    PendingIntent.FLAG_UPDATE_CURRENT, muteAction.actionIntent.flags);
            TestSupport.assertEquals("Stop action must use FLAG_UPDATE_CURRENT",
                    PendingIntent.FLAG_UPDATE_CURRENT, stopAction.actionIntent.flags);

            TestSupport.assertTrue("Mute and Stop actions must use distinct request codes",
                    muteAction.actionIntent.requestCode != stopAction.actionIntent.requestCode);
            TestSupport.assertTrue("Mute action request code must differ from content intent request code",
                    muteAction.actionIntent.requestCode != unmutedNotif.contentIntent.requestCode);
            TestSupport.assertTrue("Stop action request code must differ from content intent request code",
                    stopAction.actionIntent.requestCode != unmutedNotif.contentIntent.requestCode);

            TestSupport.assertEquals("Mute action intent must carry ACTION_TOGGLE_MUTE",
                    AudioBridgeService.ACTION_TOGGLE_MUTE, muteAction.actionIntent.intent.getAction());
            TestSupport.assertEquals("Stop action intent must carry ACTION_STOP_BRIDGE",
                    AudioBridgeService.ACTION_STOP_BRIDGE, stopAction.actionIntent.intent.getAction());
            TestSupport.assertEquals("Mute action intent must target AudioBridgeService",
                    AudioBridgeService.class, muteAction.actionIntent.intent.componentClass);
            TestSupport.assertEquals("Stop action intent must target AudioBridgeService",
                    AudioBridgeService.class, stopAction.actionIntent.intent.componentClass);

            // Flip muted state and verify dynamic action title changes to 取消静音
            TestSupport.setField(service, "muted", true);
            Notification mutedNotif = service.buildNotification("USB 麦克风 · 已静音");
            TestSupport.assertEquals("Muted action icon should remain null", null, mutedNotif.actions.get(0).getIcon());
            TestSupport.assertEquals("Stop action icon should remain null", null, mutedNotif.actions.get(1).getIcon());
            TestSupport.assertEquals("Muted action title should switch to 取消静音",
                    "取消静音", String.valueOf(mutedNotif.actions.get(0).title));
            TestSupport.assertEquals("Stop action title should remain 停止",
                    "停止", String.valueOf(mutedNotif.actions.get(1).title));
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
            TestSupport.setField(service, "muted", true);
            startInternal.invoke(service, Mode.USB);
            TestSupport.assertTrue("startModeInternal should call startForeground once",
                    service.startForegroundCalls.get() == 1);
            TestSupport.assertEquals("startForeground should use NOTIF_ID", 1001, service.lastStartForegroundId);
            Notification initialNotif = service.lastStartForegroundNotification;
            TestSupport.assertTrue("startForeground should receive a Notification", initialNotif != null);
            TestSupport.assertEquals("Initial foreground notification should use live waitingLabel",
                    Mode.USB.waitingLabel, String.valueOf(initialNotif.contentText));
            TestSupport.assertTrue("Initial foreground notification should set onlyAlertOnce", initialNotif.onlyAlertOnce);
            TestSupport.assertEquals("Initial foreground notification should have 2 actions", 2, initialNotif.actions.size());
            TestSupport.assertEquals("Initial unmuted notification should show 静音 action",
                    "静音", String.valueOf(initialNotif.actions.get(0).title));

            // Switching modes while muted preserves mute and posts waiting+muted notification immediately
            service.setMuted(true);
            startInternal.invoke(service, Mode.WIFI);
            Notification switchedNotif = service.lastStartForegroundNotification;
            TestSupport.assertEquals("Mode switch while muted and waiting should preserve waiting state",
                    "Wi-Fi 项链 · 等待连接 (已静音)", String.valueOf(switchedNotif.contentText));
            TestSupport.assertEquals("Mode switch while muted should show 取消静音 action",
                    "取消静音", String.valueOf(switchedNotif.actions.get(0).title));
        } finally {
            shutdownService(service);
        }
        System.out.println("PASS testStartModePostsLiveFormattedForegroundNotification");
    }

    private static void testRefreshNotificationOnMuteAndConnectionTransitions() throws Exception {
        TestAudioBridgeService service = new TestAudioBridgeService();
        try {
            activateSession(service, Mode.WIFI);
            Thread callerThread = Thread.currentThread();

            invokeNotifyConnected(service, true);
            drainControlExecutor(service);
            TestSupport.assertEquals("notifyConnected(true) should refresh foreground notification",
                    1, service.notificationManager.getNotifyCount());
            TestSupport.assertTrue("notifyConnected(true) must dispatch NotificationManager.notify off the caller thread",
                    service.notificationManager.getLastNotifyThread() != callerThread);
            TestSupport.assertEquals("Should refresh NOTIF_ID", 1001, service.notificationManager.getLastId());
            Notification n1 = service.notificationManager.getLastNotification();
            TestSupport.assertEquals("Connected notification should show live capture",
                    "Wi-Fi 项链 · 采集中", String.valueOf(n1.contentText));
            TestSupport.assertEquals("Unmuted notification should offer 静音 action",
                    "静音", String.valueOf(n1.actions.get(0).title));

            service.setMuted(true);
            drainControlExecutor(service);
            TestSupport.assertEquals("setMuted(true) should refresh foreground notification",
                    2, service.notificationManager.getNotifyCount());
            TestSupport.assertTrue("setMuted(true) must dispatch NotificationManager.notify off the caller thread",
                    service.notificationManager.getLastNotifyThread() != callerThread);
            Notification n2 = service.notificationManager.getLastNotification();
            TestSupport.assertEquals("Muted notification should show muted status",
                    "Wi-Fi 项链 · 已静音", String.valueOf(n2.contentText));
            TestSupport.assertEquals("Muted notification should offer 取消静音 action",
                    "取消静音", String.valueOf(n2.actions.get(0).title));

            invokeNotifyConnected(service, false);
            drainControlExecutor(service);
            TestSupport.assertEquals("notifyConnected(false) while muted should refresh foreground notification",
                    3, service.notificationManager.getNotifyCount());
            Notification n3 = service.notificationManager.getLastNotification();
            TestSupport.assertEquals("Disconnected + muted active session should show waiting + muted text",
                    "Wi-Fi 项链 · 等待连接 (已静音)", String.valueOf(n3.contentText));
            TestSupport.assertEquals("Muted waiting notification should keep 取消静音 action",
                    "取消静音", String.valueOf(n3.actions.get(0).title));

            service.setMuted(false);
            drainControlExecutor(service);
            TestSupport.assertEquals("setMuted(false) should refresh foreground notification",
                    4, service.notificationManager.getNotifyCount());
            Notification n4 = service.notificationManager.getLastNotification();
            TestSupport.assertEquals("Disconnected + unmuted active session should show waitingLabel",
                    Mode.WIFI.waitingLabel, String.valueOf(n4.contentText));
            TestSupport.assertEquals("Unmuting should restore 静音 action", "静音", String.valueOf(n4.actions.get(0).title));
        } finally {
            shutdownService(service);
        }
        System.out.println("PASS testRefreshNotificationOnMuteAndConnectionTransitions");
    }

    private static void testAsyncRefreshReChecksStateBeforeNotify() throws Exception {
        // 1. Queued refresh must be skipped if session stops before controlExecutor executes it
        TestAudioBridgeService s1 = new TestAudioBridgeService();
        try {
            activateSession(s1, Mode.USB);
            ExecutorService exec = (ExecutorService) TestSupport.getField(s1, "controlExecutor");
            CountDownLatch entered = new CountDownLatch(1);
            CountDownLatch release = new CountDownLatch(1);
            exec.execute(() -> {
                entered.countDown();
                try {
                    release.await(5, TimeUnit.SECONDS);
                } catch (InterruptedException ignored) {}
            });
            TestSupport.assertTrue("Blocker task should start on controlExecutor", entered.await(5, TimeUnit.SECONDS));

            // Call notifyConnected(true) while controlExecutor is blocked: must return immediately without notify
            invokeNotifyConnected(s1, true);
            s1.setMuted(true);
            TestSupport.assertEquals("notifyConnected/setMuted must not call nm.notify synchronously on caller thread",
                    0, s1.notificationManager.getNotifyCount());

            // Invalidate session before queued notification tasks run
            Method signalStop = AudioBridgeService.class.getDeclaredMethod("signalStopNonBlocking");
            signalStop.setAccessible(true);
            signalStop.invoke(s1);

            release.countDown();
            drainControlExecutor(s1);
            TestSupport.assertEquals("Queued refresh must re-check active session state and skip nm.notify after stop",
                    0, s1.notificationManager.getNotifyCount());
        } finally {
            shutdownService(s1);
        }

        // 2. Queued refresh must be skipped if waitingForBluetooth becomes true before execution
        TestAudioBridgeService s2 = new TestAudioBridgeService();
        try {
            activateSession(s2, Mode.BLUETOOTH);
            ExecutorService exec = (ExecutorService) TestSupport.getField(s2, "controlExecutor");
            CountDownLatch entered = new CountDownLatch(1);
            CountDownLatch release = new CountDownLatch(1);
            exec.execute(() -> {
                entered.countDown();
                try {
                    release.await(5, TimeUnit.SECONDS);
                } catch (InterruptedException ignored) {}
            });
            TestSupport.assertTrue("Blocker task should start on controlExecutor", entered.await(5, TimeUnit.SECONDS));

            invokeNotifyConnected(s2, true);
            ((AtomicBoolean) TestSupport.getField(s2, "waitingForBluetooth")).set(true);

            release.countDown();
            drainControlExecutor(s2);
            TestSupport.assertEquals("Queued refresh must re-check waitingForBluetooth and skip nm.notify",
                    0, s2.notificationManager.getNotifyCount());
        } finally {
            shutdownService(s2);
        }
        System.out.println("PASS testAsyncRefreshReChecksStateBeforeNotify");
    }

    private static void testOnStartCommandToggleMuteAndStopActions() throws Exception {
        TestAudioBridgeService service = new TestAudioBridgeService();
        try {
            activateSession(service, Mode.USB);
            invokeNotifyConnected(service, true);
            drainControlExecutor(service);
            service.notificationManager.clear();

            List<Boolean> muteEvents = new ArrayList<>();
            AtomicReference<Mode> stoppedModeRef = new AtomicReference<>();
            AtomicReference<Mode> modeObservedInStopCallback = new AtomicReference<>();
            AtomicInteger stopCallbackCount = new AtomicInteger(0);

            service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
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
            drainControlExecutor(service);
            TestSupport.assertEquals("ACTION_TOGGLE_MUTE must return START_STICKY", Service.START_STICKY, rc1);
            TestSupport.assertTrue("ACTION_TOGGLE_MUTE should mute active session", service.isMuted());
            TestSupport.assertEquals("Mute callback should fire once", 1, muteEvents.size());
            TestSupport.assertTrue("Mute callback should report true", muteEvents.get(0));
            TestSupport.assertEquals("ACTION_TOGGLE_MUTE should refresh notification",
                    1, service.notificationManager.getNotifyCount());
            TestSupport.assertEquals("Notification text should reflect muted state",
                    "USB 麦克风 · 已静音", String.valueOf(service.notificationManager.getLastNotification().contentText));
            TestSupport.assertEquals("Action label should switch to 取消静音",
                    "取消静音", String.valueOf(service.notificationManager.getLastNotification().actions.get(0).title));

            // 2. Toggle mute OFF via notification action intent
            service.onStartCommand(muteIntent, 0, 2);
            drainControlExecutor(service);
            TestSupport.assertTrue("Second ACTION_TOGGLE_MUTE should unmute", !service.isMuted());
            TestSupport.assertEquals("Mute callback should fire twice", 2, muteEvents.size());
            TestSupport.assertTrue("Second mute callback should report false", !muteEvents.get(1));
            TestSupport.assertEquals("Second ACTION_TOGGLE_MUTE should refresh notification",
                    2, service.notificationManager.getNotifyCount());
            TestSupport.assertEquals("Notification text should return to live capture",
                    "USB 麦克风 · 采集中", String.valueOf(service.notificationManager.getLastNotification().contentText));

            // 3. Stop session via notification action intent
            service.notificationManager.clear();
            Intent stopIntent = new Intent(service, AudioBridgeService.class)
                    .setAction(AudioBridgeService.ACTION_STOP_BRIDGE);
            int rc2 = service.onStartCommand(stopIntent, 0, 3);
            TestSupport.assertEquals("Stop action must return START_NOT_STICKY", Service.START_NOT_STICKY, rc2);
            TestSupport.assertEquals("currentMode must reset to NONE", Mode.NONE, service.getCurrentMode());
            TestSupport.assertEquals("onSessionStopped must be invoked once", 1, stopCallbackCount.get());
            TestSupport.assertEquals("onSessionStopped must receive previous active mode", Mode.USB, stoppedModeRef.get());
            TestSupport.assertEquals("currentMode must already be Mode.NONE when onSessionStopped runs",
                    Mode.NONE, modeObservedInStopCallback.get());

            // Wait for enqueued stopBridgeInternal() and stopSelf(startId) to finish
            drainControlExecutor(service);
            TestSupport.assertEquals("Stopping via notification action must not re-post notification",
                    0, service.notificationManager.getNotifyCount());
            TestSupport.assertTrue("stopBridge must call stopForeground(STOP_FOREGROUND_REMOVE)",
                    service.stopForegroundCalls.get() >= 1);
            TestSupport.assertEquals("ACTION_STOP_BRIDGE must call stopSelf(startId) after teardown",
                    1, service.stopSelfCalls.get());
            TestSupport.assertEquals("stopSelf must be invoked with the ACTION_STOP_BRIDGE startId",
                    3, service.lastStopSelfStartId);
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
            service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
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
            TestSupport.assertEquals("Null intent should return START_STICKY",
                    Service.START_STICKY, service.onStartCommand(null, 0, 1));
            TestSupport.assertEquals("Actionless intent should return START_STICKY",
                    Service.START_STICKY, service.onStartCommand(new Intent(service, AudioBridgeService.class), 0, 2));

            // Stale mute and stop intents when idle (Mode.NONE, running=false)
            TestSupport.assertEquals("Idle mute intent should return START_STICKY",
                    Service.START_STICKY,
                    service.onStartCommand(new Intent(service, AudioBridgeService.class)
                            .setAction(AudioBridgeService.ACTION_TOGGLE_MUTE), 0, 3));
            TestSupport.assertEquals("Idle stop intent should return START_NOT_STICKY",
                    Service.START_NOT_STICKY,
                    service.onStartCommand(new Intent(service, AudioBridgeService.class)
                            .setAction(AudioBridgeService.ACTION_STOP_BRIDGE), 0, 4));
            drainControlExecutor(service);

            TestSupport.assertTrue("Stale mute intent when idle must not toggle mute", !service.isMuted());
            TestSupport.assertEquals("Stale mute intent must not fire callback", 0, muteCallbacks.get());
            TestSupport.assertEquals("Stale stop intent must not fire callback", 0, stopCallbacks.get());
            TestSupport.assertEquals("Idle ACTION_STOP_BRIDGE should call stopSelf(startId) to avoid leaving idle service alive",
                    1, service.stopSelfCalls.get());
            TestSupport.assertEquals("Idle ACTION_STOP_BRIDGE should pass its startId to stopSelf",
                    4, service.lastStopSelfStartId);
            TestSupport.assertEquals("Idle state must not post notifications",
                    0, service.notificationManager.getNotifyCount());

            // Direct setMuted / notifyConnected when idle must not post notification
            service.setMuted(true);
            invokeNotifyConnected(service, true);
            drainControlExecutor(service);
            TestSupport.assertEquals("State setters when idle must not post notifications",
                    0, service.notificationManager.getNotifyCount());

            // Stale intents when destroying=true
            activateSession(service, Mode.WIFI_MIC);
            ((AtomicBoolean) TestSupport.getField(service, "destroying")).set(true);
            muteCallbacks.set(0);
            stopCallbacks.set(0);
            service.stopSelfCalls.set(0);
            service.notificationManager.clear();

            TestSupport.assertEquals("Mute intent during destroy should return START_STICKY",
                    Service.START_STICKY,
                    service.onStartCommand(new Intent(service, AudioBridgeService.class)
                            .setAction(AudioBridgeService.ACTION_TOGGLE_MUTE), 0, 5));
            TestSupport.assertEquals("Stop intent during destroy should return START_NOT_STICKY",
                    Service.START_NOT_STICKY,
                    service.onStartCommand(new Intent(service, AudioBridgeService.class)
                            .setAction(AudioBridgeService.ACTION_STOP_BRIDGE), 0, 6));
            drainControlExecutor(service);
            TestSupport.assertEquals("Mute intent during destroy must be ignored", 0, muteCallbacks.get());
            TestSupport.assertEquals("Stop intent during destroy must be ignored", 0, stopCallbacks.get());
            TestSupport.assertEquals("Stop intent during destroy must not call stopSelf", 0, service.stopSelfCalls.get());
            TestSupport.assertEquals("Destroy state must not post notifications",
                    0, service.notificationManager.getNotifyCount());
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
            drainControlExecutor(s1);
            TestSupport.assertEquals("failSession teardown must not re-post notification",
                    0, s1.notificationManager.getNotifyCount());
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
            drainControlExecutor(s2);
            TestSupport.assertEquals("cleanupOnWorkerExit teardown must not re-post notification",
                    0, s2.notificationManager.getNotifyCount());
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
            drainControlExecutor(s3);
            TestSupport.assertEquals("stopBridgeInternal teardown must not re-post notification",
                    0, s3.notificationManager.getNotifyCount());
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
            drainControlExecutor(s4);
            TestSupport.assertEquals("enterBluetoothWaitingState must not re-post notification after stopForeground",
                    0, s4.notificationManager.getNotifyCount());
            TestSupport.assertTrue("enterBluetoothWaitingState must remove foreground notification",
                    s4.stopForegroundCalls.get() >= 1);
        } finally {
            shutdownService(s4);
        }

        // 5. onDestroy must not re-post notification
        TestAudioBridgeService s5 = new TestAudioBridgeService();
        activateSession(s5, Mode.WIFI);
        s5.notificationManager.clear();
        s5.onDestroy();
        ExecutorService exec = (ExecutorService) TestSupport.getField(s5, "controlExecutor");
        TestSupport.assertTrue("controlExecutor should terminate", exec.awaitTermination(5, TimeUnit.SECONDS));
        TestSupport.assertEquals("onDestroy teardown must not re-post notification",
                0, s5.notificationManager.getNotifyCount());

        System.out.println("PASS testTeardownPathsNeverRepostNotification");
    }

    private static int activateSession(AudioBridgeService service, Mode mode) throws Exception {
        AtomicInteger sessionGen = (AtomicInteger) TestSupport.getField(service, "sessionGen");
        int gen = sessionGen.incrementAndGet();
        TestSupport.setField(service, "currentMode", mode);
        TestSupport.setField(service, "muted", false);
        TestSupport.setField(service, "connected", false);
        TestSupport.setField(service, "wifiDuplexActive", mode == Mode.WIFI);
        ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
        ((AtomicBoolean) TestSupport.getField(service, "destroying")).set(false);
        ((AtomicBoolean) TestSupport.getField(service, "waitingForBluetooth")).set(false);
        return gen;
    }

    private static void invokeNotifyConnected(AudioBridgeService service, boolean conn) throws Exception {
        Method m = AudioBridgeService.class.getDeclaredMethod("notifyConnected", boolean.class);
        m.setAccessible(true);
        m.invoke(service, conn);
    }

    private static void drainControlExecutor(AudioBridgeService service) throws Exception {
        ExecutorService exec = (ExecutorService) TestSupport.getField(service, "controlExecutor");
        exec.submit(() -> {}).get(5, TimeUnit.SECONDS);
    }

    private static void shutdownService(AudioBridgeService service) throws Exception {
        service.onDestroy();
        ExecutorService exec = (ExecutorService) TestSupport.getField(service, "controlExecutor");
        exec.awaitTermination(5, TimeUnit.SECONDS);
    }

}
