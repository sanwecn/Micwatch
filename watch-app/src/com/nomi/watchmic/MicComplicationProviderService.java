package com.nomi.watchmic;

import android.Manifest;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.graphics.drawable.Icon;
import android.os.Binder;
import android.os.IBinder;
import android.os.Parcel;
import android.os.RemoteException;
import android.support.wearable.complications.ComplicationData;
import android.support.wearable.complications.ComplicationText;
import android.util.Log;

import java.util.Locale;

/**
 * Wear OS watch-face Complication data source service implementing the minimal
 * {@code IComplicationProvider} / {@code IComplicationManager} Binder wire contract
 * directly against Android SDK API 28 (minSdkVersion 26) with zero Gradle dependencies.
 *
 * Supports SHORT_TEXT, LONG_TEXT, and SMALL_IMAGE slots with localized EN/ZH status and
 * explicit PendingIntent tap actions.
 */
public class MicComplicationProviderService extends Service {
    private static final String TAG = "NomiComplication";

    static final String ACTION_COMPLICATION_UPDATE_REQUEST =
            "android.support.wearable.complications.ACTION_COMPLICATION_UPDATE_REQUEST";
    static final String PROVIDER_DESCRIPTOR =
            "android.support.wearable.complications.IComplicationProvider";
    static final String MANAGER_DESCRIPTOR =
            "android.support.wearable.complications.IComplicationManager";

    static final int TRANSACTION_ON_UPDATE = IBinder.FIRST_CALL_TRANSACTION;
    static final int TRANSACTION_ON_DEACTIVATED = IBinder.FIRST_CALL_TRANSACTION + 1;
    static final int TRANSACTION_ON_ACTIVATED = IBinder.FIRST_CALL_TRANSACTION + 2;
    static final int TRANSACTION_GET_API_VERSION = IBinder.FIRST_CALL_TRANSACTION + 3;
    static final int TRANSACTION_UPDATE_COMPLICATION_DATA = IBinder.FIRST_CALL_TRANSACTION;
    static final int API_VERSION = 1;

    private final Binder providerBinder = new Binder() {
        @Override
        protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) throws RemoteException {
            if (code == INTERFACE_TRANSACTION) {
                reply.writeString(PROVIDER_DESCRIPTOR);
                return true;
            }
            if (code == TRANSACTION_ON_UPDATE) {
                data.enforceInterface(PROVIDER_DESCRIPTOR);
                int complicationId = data.readInt();
                int type = data.readInt();
                IBinder manager = data.readStrongBinder();
                reply.writeNoException();
                handleComplicationUpdate(complicationId, type, manager);
                return true;
            }
            if (code == TRANSACTION_ON_DEACTIVATED) {
                data.enforceInterface(PROVIDER_DESCRIPTOR);
                int complicationId = data.readInt();
                reply.writeNoException();
                onComplicationDeactivated(complicationId);
                return true;
            }
            if (code == TRANSACTION_ON_ACTIVATED) {
                data.enforceInterface(PROVIDER_DESCRIPTOR);
                int complicationId = data.readInt();
                int type = data.readInt();
                IBinder manager = data.readStrongBinder();
                reply.writeNoException();
                onComplicationActivated(complicationId, type, manager);
                return true;
            }
            if (code == TRANSACTION_GET_API_VERSION) {
                data.enforceInterface(PROVIDER_DESCRIPTOR);
                reply.writeNoException();
                reply.writeInt(API_VERSION);
                return true;
            }
            return super.onTransact(code, data, reply, flags);
        }
    };

    @Override
    public IBinder onBind(Intent intent) {
        if (intent != null && ACTION_COMPLICATION_UPDATE_REQUEST.equals(intent.getAction())) {
            return providerBinder;
        }
        return null;
    }

    protected void onComplicationActivated(int complicationId, int type, IBinder manager) {
        // Initial data is pushed when the system invokes onUpdate.
    }

    protected void onComplicationDeactivated(int complicationId) {
        // No per-complication background resources to release.
    }

    void handleComplicationUpdate(int complicationId, int type, IBinder manager) {
        if (manager == null) {
            return;
        }
        SharedPreferences prefs = getSharedPreferences(WatchStrings.PREFS_NAME, MODE_PRIVATE);
        WatchStrings.Lang lang = resolveLanguage(prefs);
        MicComplicationState.Snapshot snapshot = MicComplicationState.loadFromPreferences(prefs);
        boolean hasMicPerm = checkSelfPermission(Manifest.permission.RECORD_AUDIO)
                == PackageManager.PERMISSION_GRANTED;
        ComplicationData complicationData = buildComplicationData(type, snapshot, hasMicPerm, lang);
        sendComplicationData(manager, complicationId, complicationData);
    }

    static WatchStrings.Lang resolveLanguage(SharedPreferences prefs) {
        String storedId = (prefs != null)
                ? prefs.getString(WatchStrings.PREF_LANGUAGE, WatchStrings.LangPref.AUTO.id)
                : WatchStrings.LangPref.AUTO.id;
        return WatchStrings.resolveLanguage(WatchStrings.LangPref.fromId(storedId), Locale.getDefault());
    }

    ComplicationData buildComplicationData(int type,
                                           MicComplicationState.Snapshot snapshot,
                                           boolean hasRecordAudioPermission,
                                           WatchStrings.Lang lang) {
        MicComplicationState.Snapshot safe = (snapshot != null)
                ? snapshot
                : new MicComplicationState.Snapshot(Mode.NONE, false, false, Mode.WIFI, false);
        WatchStrings.ComplicationStatus status = safe.getStatus();
        PendingIntent tapAction = buildTapPendingIntent(safe, hasRecordAudioPermission);
        Icon icon = Icon.createWithResource(this, iconResForStatus(status));
        ComplicationText contentDesc = ComplicationText.plainText(
                WatchStrings.complicationContentDescription(status, lang));

        if (type == ComplicationData.TYPE_SHORT_TEXT) {
            return new ComplicationData.Builder(ComplicationData.TYPE_SHORT_TEXT)
                    .setShortText(ComplicationText.plainText(
                            WatchStrings.complicationShortLabel(status, lang)))
                    .setShortTitle(ComplicationText.plainText(
                            WatchStrings.complicationShortTitle(lang)))
                    .setIcon(icon)
                    .setTapAction(tapAction)
                    .setContentDescription(contentDesc)
                    .build();
        }
        if (type == ComplicationData.TYPE_LONG_TEXT) {
            return new ComplicationData.Builder(ComplicationData.TYPE_LONG_TEXT)
                    .setLongText(ComplicationText.plainText(
                            WatchStrings.complicationLongLabel(safe.mode, safe.connected, safe.muted, lang)))
                    .setLongTitle(ComplicationText.plainText(WatchStrings.appName(lang)))
                    .setIcon(icon)
                    .setTapAction(tapAction)
                    .setContentDescription(contentDesc)
                    .build();
        }
        if (type == ComplicationData.TYPE_SMALL_IMAGE) {
            return new ComplicationData.Builder(ComplicationData.TYPE_SMALL_IMAGE)
                    .setSmallImage(icon)
                    .setImageStyle(ComplicationData.IMAGE_STYLE_ICON)
                    .setTapAction(tapAction)
                    .setContentDescription(contentDesc)
                    .build();
        }
        return new ComplicationData.Builder(ComplicationData.TYPE_NO_DATA).build();
    }

    static int iconResForStatus(WatchStrings.ComplicationStatus status) {
        if (status == WatchStrings.ComplicationStatus.LIVE) {
            return R.drawable.ic_complication_mic_live;
        }
        if (status == WatchStrings.ComplicationStatus.MUTED) {
            return R.drawable.ic_complication_mic_muted;
        }
        return R.drawable.ic_complication_mic;
    }

    private PendingIntent buildTapPendingIntent(MicComplicationState.Snapshot snapshot,
                                                boolean hasRecordAudioPermission) {
        MicComplicationState.TapAction action = MicComplicationState.resolveTapAction(
                snapshot.mode, snapshot.savedMode, hasRecordAudioPermission, snapshot.wifiPaired);
        if (action == MicComplicationState.TapAction.OPEN_MAIN_FOR_SETUP) {
            Intent openIntent = new Intent(this, MainActivity.class);
            openIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            openIntent.putExtra(MainActivity.EXTRA_COMPLICATION_START_MODE, snapshot.savedMode.name());
            return PendingIntent.getActivity(
                    this,
                    AudioBridgeService.COMPLICATION_REQ_OPEN_APP,
                    openIntent,
                    PendingIntent.FLAG_UPDATE_CURRENT);
        }
        Intent tapIntent = new Intent(this, AudioBridgeService.class)
                .setAction(AudioBridgeService.ACTION_COMPLICATION_TAP);
        return PendingIntent.getForegroundService(
                this,
                AudioBridgeService.COMPLICATION_REQ_TAP,
                tapIntent,
                PendingIntent.FLAG_UPDATE_CURRENT);
    }

    static void sendComplicationData(IBinder manager, int complicationId, ComplicationData complicationData) {
        Parcel data = Parcel.obtain();
        Parcel reply = Parcel.obtain();
        try {
            data.writeInterfaceToken(MANAGER_DESCRIPTOR);
            data.writeInt(complicationId);
            if (complicationData != null) {
                data.writeInt(1);
                complicationData.writeToParcel(data, 0);
            } else {
                data.writeInt(0);
            }
            manager.transact(TRANSACTION_UPDATE_COMPLICATION_DATA, data, reply, 0);
            reply.readException();
        } catch (RemoteException e) {
            Log.w(TAG, "Failed to update complication " + complicationId + ": " + e.getMessage());
        } finally {
            reply.recycle();
            data.recycle();
        }
    }
}
