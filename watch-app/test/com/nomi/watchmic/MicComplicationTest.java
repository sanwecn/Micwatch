package com.nomi.watchmic;

import android.Manifest;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.ComponentName;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.os.Binder;
import android.os.IBinder;
import android.os.Parcel;
import android.os.RemoteException;
import android.support.wearable.complications.ComplicationData;

import java.lang.reflect.Field;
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
 * JVM unit tests verifying Wear OS watch-face Complication formatting, dual-language EN/ZH
 * labels, tap action routing, Binder IComplicationProvider/IComplicationManager wire contract,
 * SharedPreferences snapshot persistence, and state-transition broadcast throttling.
 */
public class MicComplicationTest {

    private static final class TestComplicationService extends MicComplicationProviderService {
        boolean micPermissionGranted = true;

        @Override
        public int checkSelfPermission(String permission) {
            if (Manifest.permission.RECORD_AUDIO.equals(permission)) {
                return micPermissionGranted
                        ? PackageManager.PERMISSION_GRANTED
                        : PackageManager.PERMISSION_DENIED;
            }
            return super.checkSelfPermission(permission);
        }
    }

    private static final class TestAudioBridgeService extends AudioBridgeService {
        final NotificationManager notificationManager = new NotificationManager();
        boolean micPermissionGranted = true;
        final List<Mode> startedModes = new ArrayList<>();
        boolean interceptStartMode = false;

        @Override
        public int checkSelfPermission(String permission) {
            if (Manifest.permission.RECORD_AUDIO.equals(permission)) {
                return micPermissionGranted
                        ? PackageManager.PERMISSION_GRANTED
                        : PackageManager.PERMISSION_DENIED;
            }
            return super.checkSelfPermission(permission);
        }

        @Override
        @SuppressWarnings("unchecked")
        public <T> T getSystemService(Class<T> serviceClass) {
            if (serviceClass == NotificationManager.class) {
                return (T) notificationManager;
            }
            return super.getSystemService(serviceClass);
        }

        @Override
        public void startMode(Mode mode) {
            startedModes.add(mode);
            if (!interceptStartMode) {
                super.startMode(mode);
            }
        }
    }

    public static void main(String[] args) throws Exception {
        testDualLanguageLabelsAndContentDescriptions();
        testTapActionRoutingPolicy();
        testComplicationDataFormattingAllTypes();
        testBinderRoundTripUpdateAndApiVersion();
        testAudioBridgeServiceTapHandling();
        testStateTransitionsPersistSnapshotAndThrottleBroadcasts();
        System.out.println("MicComplicationTest: ALL TESTS PASSED");
    }

    private static void testDualLanguageLabelsAndContentDescriptions() {
        TestSupport.assertEquals("EN short title", "Mic", WatchStrings.complicationShortTitle(WatchStrings.Lang.EN));
        TestSupport.assertEquals("ZH short title", "麦克风", WatchStrings.complicationShortTitle(WatchStrings.Lang.ZH));

        TestSupport.assertEquals("EN idle short", "Idle",
                WatchStrings.complicationShortLabel(WatchStrings.ComplicationStatus.IDLE, WatchStrings.Lang.EN));
        TestSupport.assertEquals("EN waiting short", "Wait",
                WatchStrings.complicationShortLabel(WatchStrings.ComplicationStatus.WAITING, WatchStrings.Lang.EN));
        TestSupport.assertEquals("EN live short", "Live",
                WatchStrings.complicationShortLabel(WatchStrings.ComplicationStatus.LIVE, WatchStrings.Lang.EN));
        TestSupport.assertEquals("EN muted short", "Muted",
                WatchStrings.complicationShortLabel(WatchStrings.ComplicationStatus.MUTED, WatchStrings.Lang.EN));

        TestSupport.assertEquals("ZH idle short", "待机",
                WatchStrings.complicationShortLabel(WatchStrings.ComplicationStatus.IDLE, WatchStrings.Lang.ZH));
        TestSupport.assertEquals("ZH waiting short", "等待",
                WatchStrings.complicationShortLabel(WatchStrings.ComplicationStatus.WAITING, WatchStrings.Lang.ZH));
        TestSupport.assertEquals("ZH live short", "采集中",
                WatchStrings.complicationShortLabel(WatchStrings.ComplicationStatus.LIVE, WatchStrings.Lang.ZH));
        TestSupport.assertEquals("ZH muted short", "已静音",
                WatchStrings.complicationShortLabel(WatchStrings.ComplicationStatus.MUTED, WatchStrings.Lang.ZH));

        TestSupport.assertEquals("EN idle long", "NOMI Mic · Idle",
                WatchStrings.complicationLongLabel(Mode.NONE, false, false, WatchStrings.Lang.EN));
        TestSupport.assertEquals("ZH idle long", "NOMI 麦克风 · 待机",
                WatchStrings.complicationLongLabel(Mode.NONE, false, false, WatchStrings.Lang.ZH));
        TestSupport.assertEquals("EN live long", "Wi-Fi Duplex · Live",
                WatchStrings.complicationLongLabel(Mode.WIFI, true, false, WatchStrings.Lang.EN));
        TestSupport.assertEquals("ZH muted long", "USB 麦克风 · 已静音",
                WatchStrings.complicationLongLabel(Mode.USB, true, true, WatchStrings.Lang.ZH));
        TestSupport.assertEquals("EN waiting long", "BT Mic · Waiting",
                WatchStrings.complicationLongLabel(Mode.BLUETOOTH, false, false, WatchStrings.Lang.EN));

        for (WatchStrings.ComplicationStatus s : WatchStrings.ComplicationStatus.values()) {
            String enDesc = WatchStrings.complicationContentDescription(s, WatchStrings.Lang.EN);
            String zhDesc = WatchStrings.complicationContentDescription(s, WatchStrings.Lang.ZH);
            TestSupport.assertTrue("EN content description non-empty for " + s, enDesc != null && !enDesc.isEmpty());
            TestSupport.assertTrue("ZH content description non-empty for " + s, zhDesc != null && !zhDesc.isEmpty());
        }
        System.out.println("PASS testDualLanguageLabelsAndContentDescriptions");
    }

    private static void testTapActionRoutingPolicy() {
        TestSupport.assertEquals("Active mode always toggles mute",
                MicComplicationState.TapAction.TOGGLE_MUTE,
                MicComplicationState.resolveTapAction(Mode.WIFI, Mode.WIFI, false, false));

        TestSupport.assertEquals("Idle without RECORD_AUDIO opens MainActivity",
                MicComplicationState.TapAction.OPEN_MAIN_FOR_SETUP,
                MicComplicationState.resolveTapAction(Mode.NONE, Mode.USB, false, true));

        TestSupport.assertEquals("Idle in unpaired WIFI opens MainActivity",
                MicComplicationState.TapAction.OPEN_MAIN_FOR_SETUP,
                MicComplicationState.resolveTapAction(Mode.NONE, Mode.WIFI, true, false));

        TestSupport.assertEquals("Idle in unpaired WIFI_MIC opens MainActivity",
                MicComplicationState.TapAction.OPEN_MAIN_FOR_SETUP,
                MicComplicationState.resolveTapAction(Mode.NONE, Mode.WIFI_MIC, true, false));

        TestSupport.assertEquals("Idle with default null savedMode falls back to WIFI and requires pairing",
                MicComplicationState.TapAction.OPEN_MAIN_FOR_SETUP,
                MicComplicationState.resolveTapAction(Mode.NONE, null, true, false));

        TestSupport.assertEquals("Idle in paired WIFI starts mode",
                MicComplicationState.TapAction.START_MODE,
                MicComplicationState.resolveTapAction(Mode.NONE, Mode.WIFI, true, true));

        TestSupport.assertEquals("Idle in USB starts without Wi-Fi pairing",
                MicComplicationState.TapAction.START_MODE,
                MicComplicationState.resolveTapAction(Mode.NONE, Mode.USB, true, false));

        TestSupport.assertEquals("Idle in BLUETOOTH starts without Wi-Fi pairing",
                MicComplicationState.TapAction.START_MODE,
                MicComplicationState.resolveTapAction(Mode.NONE, Mode.BLUETOOTH, true, false));

        SharedPreferences prefs = new SharedPreferences.InMemory();
        TestSupport.assertEquals("Missing PREF_LAST_MODE defaults to WIFI",
                Mode.WIFI, MicComplicationState.loadSavedMode(prefs));
        prefs.edit().putString(MicComplicationState.PREF_LAST_MODE, Mode.USB.name()).apply();
        TestSupport.assertEquals("Saved PREF_LAST_MODE loaded",
                Mode.USB, MicComplicationState.loadSavedMode(prefs));

        System.out.println("PASS testTapActionRoutingPolicy");
    }

    private static void testComplicationDataFormattingAllTypes() {
        TestComplicationService provider = new TestComplicationService();

        // Live SHORT_TEXT (EN) -> foreground service tap to toggle mute
        MicComplicationState.Snapshot liveSnap =
                new MicComplicationState.Snapshot(Mode.WIFI, true, false, Mode.WIFI, true);
        ComplicationData shortLive = provider.buildComplicationData(
                ComplicationData.TYPE_SHORT_TEXT, liveSnap, true, WatchStrings.Lang.EN);
        TestSupport.assertEquals("SHORT_TEXT type", ComplicationData.TYPE_SHORT_TEXT, shortLive.getType());
        TestSupport.assertEquals("SHORT_TEXT live text", "Live", String.valueOf(shortLive.getShortText().getText()));
        TestSupport.assertEquals("SHORT_TEXT title", "Mic", String.valueOf(shortLive.getShortTitle().getText()));
        TestSupport.assertEquals("SHORT_TEXT live icon", R.drawable.ic_complication_mic_live, shortLive.getIcon().resId);
        PendingIntent liveTap = shortLive.getTapAction();
        TestSupport.assertTrue("Live tap uses foreground service PendingIntent", liveTap != null && liveTap.isForegroundService);
        TestSupport.assertEquals("Live tap flag FLAG_UPDATE_CURRENT", PendingIntent.FLAG_UPDATE_CURRENT, liveTap.flags);
        TestSupport.assertEquals("Live tap targets AudioBridgeService", AudioBridgeService.class, liveTap.intent.componentClass);
        TestSupport.assertEquals("Live tap action", AudioBridgeService.ACTION_COMPLICATION_TAP, liveTap.intent.getAction());

        // Muted LONG_TEXT (ZH)
        MicComplicationState.Snapshot mutedSnap =
                new MicComplicationState.Snapshot(Mode.USB, true, true, Mode.USB, false);
        ComplicationData longMuted = provider.buildComplicationData(
                ComplicationData.TYPE_LONG_TEXT, mutedSnap, true, WatchStrings.Lang.ZH);
        TestSupport.assertEquals("LONG_TEXT type", ComplicationData.TYPE_LONG_TEXT, longMuted.getType());
        TestSupport.assertEquals("LONG_TEXT muted text", "USB 麦克风 · 已静音",
                String.valueOf(longMuted.getLongText().getText()));
        TestSupport.assertEquals("LONG_TEXT title", "NOMI 麦克风",
                String.valueOf(longMuted.getLongTitle().getText()));
        TestSupport.assertEquals("LONG_TEXT muted icon", R.drawable.ic_complication_mic_muted, longMuted.getIcon().resId);

        // Idle SMALL_IMAGE without permission -> activity PendingIntent to MainActivity
        MicComplicationState.Snapshot idleSnap =
                new MicComplicationState.Snapshot(Mode.NONE, false, false, Mode.WIFI, false);
        ComplicationData smallIdle = provider.buildComplicationData(
                ComplicationData.TYPE_SMALL_IMAGE, idleSnap, false, WatchStrings.Lang.EN);
        TestSupport.assertEquals("SMALL_IMAGE type", ComplicationData.TYPE_SMALL_IMAGE, smallIdle.getType());
        TestSupport.assertEquals("SMALL_IMAGE icon", R.drawable.ic_complication_mic, smallIdle.getSmallImage().resId);
        TestSupport.assertEquals("SMALL_IMAGE style", ComplicationData.IMAGE_STYLE_ICON, smallIdle.getImageStyle());
        PendingIntent setupTap = smallIdle.getTapAction();
        TestSupport.assertTrue("Setup tap uses Activity PendingIntent", setupTap != null && !setupTap.isService);
        TestSupport.assertEquals("Setup tap flag FLAG_UPDATE_CURRENT", PendingIntent.FLAG_UPDATE_CURRENT, setupTap.flags);
        TestSupport.assertEquals("Setup tap targets MainActivity", MainActivity.class, setupTap.intent.componentClass);
        TestSupport.assertEquals("Setup tap carries saved mode", Mode.WIFI.name(),
                setupTap.intent.getStringExtra(MainActivity.EXTRA_COMPLICATION_START_MODE));

        // Unsupported type -> TYPE_NO_DATA
        ComplicationData unsupported = provider.buildComplicationData(
                ComplicationData.TYPE_RANGED_VALUE, liveSnap, true, WatchStrings.Lang.EN);
        TestSupport.assertEquals("Unsupported type yields TYPE_NO_DATA",
                ComplicationData.TYPE_NO_DATA, unsupported.getType());

        System.out.println("PASS testComplicationDataFormattingAllTypes");
    }

    private static void testBinderRoundTripUpdateAndApiVersion() throws Exception {
        TestComplicationService provider = new TestComplicationService();
        TestSupport.assertTrue("Unrelated bind action returns null",
                provider.onBind(new Intent("com.example.OTHER")) == null);

        IBinder binder = provider.onBind(new Intent(MicComplicationProviderService.ACTION_COMPLICATION_UPDATE_REQUEST));
        TestSupport.assertTrue("Complication bind returns non-null IBinder", binder != null);

        // Verify getApiVersion returns 1
        Parcel verData = Parcel.obtain();
        Parcel verReply = Parcel.obtain();
        verData.writeInterfaceToken(MicComplicationProviderService.PROVIDER_DESCRIPTOR);
        TestSupport.assertTrue("getApiVersion handled",
                binder.transact(MicComplicationProviderService.TRANSACTION_GET_API_VERSION, verData, verReply, 0));
        verReply.readException();
        TestSupport.assertEquals("API version is 1", 1, verReply.readInt());
        verData.recycle();
        verReply.recycle();

        // Seed persisted snapshot in nomi_watch_prefs
        SharedPreferences prefs = provider.getSharedPreferences(WatchStrings.PREFS_NAME, 0);
        prefs.edit().putString(WatchStrings.PREF_LANGUAGE, WatchStrings.LangPref.EN.id).apply();
        MicComplicationState.saveStatusSnapshot(prefs, Mode.WIFI_MIC, false, false);

        // Capture IComplicationManager.updateComplicationData callback
        final AtomicInteger receivedId = new AtomicInteger(-1);
        final AtomicReference<ComplicationData> receivedData = new AtomicReference<>();
        Binder fakeManager = new Binder() {
            @Override
            protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) throws RemoteException {
                if (code == MicComplicationProviderService.TRANSACTION_UPDATE_COMPLICATION_DATA) {
                    data.enforceInterface(MicComplicationProviderService.MANAGER_DESCRIPTOR);
                    receivedId.set(data.readInt());
                    int present = data.readInt();
                    if (present != 0) {
                        receivedData.set(ComplicationData.CREATOR.createFromParcel(data));
                    }
                    reply.writeNoException();
                    return true;
                }
                return super.onTransact(code, data, reply, flags);
            }
        };

        Parcel updData = Parcel.obtain();
        Parcel updReply = Parcel.obtain();
        updData.writeInterfaceToken(MicComplicationProviderService.PROVIDER_DESCRIPTOR);
        updData.writeInt(42);
        updData.writeInt(ComplicationData.TYPE_SHORT_TEXT);
        updData.writeStrongBinder(fakeManager);
        TestSupport.assertTrue("onUpdate handled",
                binder.transact(MicComplicationProviderService.TRANSACTION_ON_UPDATE, updData, updReply, 0));
        updReply.readException();
        updData.recycle();
        updReply.recycle();

        TestSupport.assertEquals("Callback received complicationId 42", 42, receivedId.get());
        ComplicationData pushed = receivedData.get();
        TestSupport.assertTrue("Callback received ComplicationData", pushed != null);
        TestSupport.assertEquals("Pushed type SHORT_TEXT", ComplicationData.TYPE_SHORT_TEXT, pushed.getType());
        TestSupport.assertEquals("Pushed waiting text", "Wait", String.valueOf(pushed.getShortText().getText()));

        // Verify activation & deactivation transactions succeed without exception
        Parcel actData = Parcel.obtain();
        Parcel actReply = Parcel.obtain();
        actData.writeInterfaceToken(MicComplicationProviderService.PROVIDER_DESCRIPTOR);
        actData.writeInt(42);
        actData.writeInt(ComplicationData.TYPE_SHORT_TEXT);
        actData.writeStrongBinder(fakeManager);
        TestSupport.assertTrue("onActivated handled",
                binder.transact(MicComplicationProviderService.TRANSACTION_ON_ACTIVATED, actData, actReply, 0));
        actReply.readException();
        actData.recycle();
        actReply.recycle();

        Parcel deactData = Parcel.obtain();
        Parcel deactReply = Parcel.obtain();
        deactData.writeInterfaceToken(MicComplicationProviderService.PROVIDER_DESCRIPTOR);
        deactData.writeInt(42);
        TestSupport.assertTrue("onDeactivated handled",
                binder.transact(MicComplicationProviderService.TRANSACTION_ON_DEACTIVATED, deactData, deactReply, 0));
        deactReply.readException();
        deactData.recycle();
        deactReply.recycle();

        System.out.println("PASS testBinderRoundTripUpdateAndApiVersion");
    }

    private static void testAudioBridgeServiceTapHandling() throws Exception {
        // 1) Idle + ready -> starts saved mode without opening MainActivity
        TestAudioBridgeService startSvc = new TestAudioBridgeService();
        startSvc.interceptStartMode = true;
        try {
            SharedPreferences prefs = startSvc.getSharedPreferences(WatchStrings.PREFS_NAME, 0);
            prefs.edit().putString(MicComplicationState.PREF_LAST_MODE, Mode.USB.name()).apply();
            int res = startSvc.onStartCommand(
                    new Intent(AudioBridgeService.ACTION_COMPLICATION_TAP), 0, 10);
            TestSupport.assertEquals("Idle start returns START_STICKY", Service.START_STICKY, res);
            TestSupport.assertEquals("startMode called once", 1, startSvc.startedModes.size());
            TestSupport.assertEquals("startMode uses saved PREF_LAST_MODE", Mode.USB, startSvc.startedModes.get(0));
            TestSupport.assertEquals("No MainActivity launched", 0, startSvc.startedActivities.size());
            TestSupport.assertTrue("Foreground notification posted immediately", startSvc.startForegroundCalls.get() >= 1);
        } finally {
            shutdownService(startSvc);
        }

        // 2) Active -> toggles mute without opening MainActivity
        TestAudioBridgeService activeSvc = new TestAudioBridgeService();
        try {
            activateSession(activeSvc, Mode.WIFI);
            activeSvc.sentBroadcasts.clear();
            int res = activeSvc.onStartCommand(
                    new Intent(AudioBridgeService.ACTION_COMPLICATION_TAP), 0, 11);
            TestSupport.assertEquals("Active mute tap returns START_STICKY", Service.START_STICKY, res);
            TestSupport.assertTrue("Mute toggled on", activeSvc.isMuted());
            TestSupport.assertEquals("No MainActivity launched on mute toggle", 0, activeSvc.startedActivities.size());
            TestSupport.assertTrue("Complication update broadcast sent on mute", activeSvc.sentBroadcasts.size() >= 1);

            SharedPreferences prefs = activeSvc.getSharedPreferences(WatchStrings.PREFS_NAME, 0);
            MicComplicationState.Snapshot snap = MicComplicationState.loadFromPreferences(prefs);
            TestSupport.assertEquals("Persisted status is MUTED",
                    WatchStrings.ComplicationStatus.MUTED, snap.getStatus());
        } finally {
            shutdownService(activeSvc);
        }

        // 3) Idle + missing RECORD_AUDIO -> launches MainActivity with EXTRA_COMPLICATION_START_MODE
        TestAudioBridgeService permSvc = new TestAudioBridgeService();
        permSvc.micPermissionGranted = false;
        permSvc.interceptStartMode = true;
        try {
            SharedPreferences prefs = permSvc.getSharedPreferences(WatchStrings.PREFS_NAME, 0);
            prefs.edit().putString(MicComplicationState.PREF_LAST_MODE, Mode.BLUETOOTH.name()).apply();
            int res = permSvc.onStartCommand(
                    new Intent(AudioBridgeService.ACTION_COMPLICATION_TAP), 0, 12);
            TestSupport.assertEquals("Missing permission returns START_NOT_STICKY", Service.START_NOT_STICKY, res);
            TestSupport.assertEquals("startMode not called", 0, permSvc.startedModes.size());
            TestSupport.assertEquals("MainActivity launched once", 1, permSvc.startedActivities.size());
            Intent launch = permSvc.startedActivities.get(0);
            TestSupport.assertEquals("Launches MainActivity", MainActivity.class, launch.componentClass);
            TestSupport.assertEquals("Launch includes NEW_TASK flag",
                    Intent.FLAG_ACTIVITY_NEW_TASK, launch.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK);
            TestSupport.assertEquals("Launch passes saved mode", Mode.BLUETOOTH.name(),
                    launch.getStringExtra(MainActivity.EXTRA_COMPLICATION_START_MODE));
            TestSupport.assertEquals("stopSelf called for startId 12", 12, permSvc.lastStopSelfStartId);
        } finally {
            shutdownService(permSvc);
        }

        // 4) Idle + unpaired default WIFI -> launches MainActivity for pairing
        TestAudioBridgeService pairSvc = new TestAudioBridgeService();
        pairSvc.interceptStartMode = true;
        try {
            int res = pairSvc.onStartCommand(
                    new Intent(AudioBridgeService.ACTION_COMPLICATION_TAP), 0, 13);
            TestSupport.assertEquals("Unpaired WIFI returns START_NOT_STICKY", Service.START_NOT_STICKY, res);
            TestSupport.assertEquals("startMode not called when unpaired", 0, pairSvc.startedModes.size());
            TestSupport.assertEquals("MainActivity launched for pairing", 1, pairSvc.startedActivities.size());
            TestSupport.assertEquals("Launch passes default WIFI mode", Mode.WIFI.name(),
                    pairSvc.startedActivities.get(0).getStringExtra(MainActivity.EXTRA_COMPLICATION_START_MODE));
        } finally {
            shutdownService(pairSvc);
        }

        System.out.println("PASS testAudioBridgeServiceTapHandling");
    }

    private static void testStateTransitionsPersistSnapshotAndThrottleBroadcasts() throws Exception {
        TestAudioBridgeService svc = new TestAudioBridgeService();
        try {
            SharedPreferences prefs = svc.getSharedPreferences(WatchStrings.PREFS_NAME, 0);

            // Transition to WAITING (USB active, disconnected)
            activateSession(svc, Mode.USB);
            invokeNotifyConnected(svc, false);
            int afterStart = svc.sentBroadcasts.size();
            TestSupport.assertEquals("Waiting transition sends 1 broadcast", 1, afterStart);
            TestSupport.assertEquals("Waiting snapshot persisted",
                    WatchStrings.ComplicationStatus.WAITING,
                    MicComplicationState.loadFromPreferences(prefs).getStatus());

            // Verify broadcast intent structure
            Intent bcast = svc.sentBroadcasts.get(0);
            TestSupport.assertEquals("Broadcast action",
                    MicComplicationUpdater.ACTION_REQUEST_UPDATE_ALL, bcast.getAction());
            TestSupport.assertEquals("Broadcast package",
                    MicComplicationUpdater.UPDATE_REQUEST_RECEIVER_PACKAGE, bcast.getPackage());
            ComponentName cn = bcast.getParcelableExtra(MicComplicationUpdater.EXTRA_PROVIDER_COMPONENT);
            TestSupport.assertTrue("Broadcast includes provider ComponentName", cn != null);
            TestSupport.assertEquals("Provider class name",
                    MicComplicationProviderService.class.getName(), cn.getClassName());
            PendingIntent authPi = bcast.getParcelableExtra(MicComplicationUpdater.EXTRA_PENDING_INTENT);
            TestSupport.assertTrue("Broadcast includes auth PendingIntent", authPi != null);

            // Transition to LIVE
            invokeNotifyConnected(svc, true);
            TestSupport.assertEquals("Live transition sends 1 broadcast", afterStart + 1, svc.sentBroadcasts.size());
            TestSupport.assertEquals("Live snapshot persisted",
                    WatchStrings.ComplicationStatus.LIVE,
                    MicComplicationState.loadFromPreferences(prefs).getStatus());

            // Audio level updates MUST NOT trigger broadcasts
            Method notifyLevel = AudioBridgeService.class.getDeclaredMethod("notifyLevel", float.class);
            notifyLevel.setAccessible(true);
            int beforeLevels = svc.sentBroadcasts.size();
            for (int i = 0; i < 25; i++) {
                notifyLevel.invoke(svc, 0.1f + (i % 5) * 0.15f);
            }
            TestSupport.assertEquals("Audio level frames never trigger complication broadcasts",
                    beforeLevels, svc.sentBroadcasts.size());

            // Mute transition -> 1 broadcast; redundant setMuted(true) -> 0 broadcasts
            svc.setMuted(true);
            TestSupport.assertEquals("Mute transition sends 1 broadcast", beforeLevels + 1, svc.sentBroadcasts.size());
            svc.setMuted(true);
            TestSupport.assertEquals("Redundant setMuted sends 0 broadcasts", beforeLevels + 1, svc.sentBroadcasts.size());
            TestSupport.assertEquals("Muted snapshot persisted",
                    WatchStrings.ComplicationStatus.MUTED,
                    MicComplicationState.loadFromPreferences(prefs).getStatus());

            // Stop bridge -> IDLE snapshot + 1 broadcast
            int beforeStop = svc.sentBroadcasts.size();
            svc.stopBridge();
            drainControlExecutor(svc);
            TestSupport.assertEquals("Stop transition sends 1 broadcast", beforeStop + 1, svc.sentBroadcasts.size());
            TestSupport.assertEquals("Idle snapshot persisted",
                    WatchStrings.ComplicationStatus.IDLE,
                    MicComplicationState.loadFromPreferences(prefs).getStatus());
        } finally {
            shutdownService(svc);
        }
        System.out.println("PASS testStateTransitionsPersistSnapshotAndThrottleBroadcasts");
    }

    private static void activateSession(AudioBridgeService service, Mode mode) throws Exception {
        Field modeField = AudioBridgeService.class.getDeclaredField("currentMode");
        modeField.setAccessible(true);
        modeField.set(service, mode);
        Field runningField = AudioBridgeService.class.getDeclaredField("running");
        runningField.setAccessible(true);
        ((AtomicBoolean) runningField.get(service)).set(true);
        Field genField = AudioBridgeService.class.getDeclaredField("sessionGen");
        genField.setAccessible(true);
        ((AtomicInteger) genField.get(service)).incrementAndGet();
    }

    private static void invokeNotifyConnected(AudioBridgeService service, boolean connected) throws Exception {
        Method m = AudioBridgeService.class.getDeclaredMethod("notifyConnected", boolean.class);
        m.setAccessible(true);
        m.invoke(service, connected);
    }

    private static void drainControlExecutor(AudioBridgeService service) throws Exception {
        Field f = AudioBridgeService.class.getDeclaredField("controlExecutor");
        f.setAccessible(true);
        ExecutorService exec = (ExecutorService) f.get(service);
        CountDownLatch latch = new CountDownLatch(1);
        exec.execute(latch::countDown);
        TestSupport.assertTrue("controlExecutor drained", latch.await(2, TimeUnit.SECONDS));
    }

    private static void shutdownService(AudioBridgeService service) {
        if (service != null) {
            service.onDestroy();
        }
    }
}
