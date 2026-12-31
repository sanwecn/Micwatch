package com.nomi.watchmic;

import android.app.PendingIntent;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.util.Log;

/**
 * Push-update helper matching Wear OS {@code ProviderUpdateRequester.requestUpdateAll()}
 * without external Gradle/Jetpack dependencies.
 */
final class MicComplicationUpdater {
    private static final String TAG = "NomiComplication";
    static final String ACTION_REQUEST_UPDATE_ALL =
            "android.support.wearable.complications.ACTION_REQUEST_UPDATE_ALL";
    static final String UPDATE_REQUEST_RECEIVER_PACKAGE = "com.google.android.wearable.app";
    static final String EXTRA_PROVIDER_COMPONENT =
            "android.support.wearable.complications.EXTRA_PROVIDER_COMPONENT";
    static final String EXTRA_PENDING_INTENT =
            "android.support.wearable.complications.EXTRA_PENDING_INTENT";
    static final int REQ_UPDATE_AUTH = 1006;

    private MicComplicationUpdater() {}

    static Intent buildUpdateAllIntent(Context context) {
        ComponentName providerComponent = new ComponentName(context, MicComplicationProviderService.class);
        Intent authIntent = new Intent(context, MainActivity.class);
        PendingIntent authPendingIntent = PendingIntent.getActivity(
                context, REQ_UPDATE_AUTH, authIntent, PendingIntent.FLAG_UPDATE_CURRENT);

        Intent intent = new Intent(ACTION_REQUEST_UPDATE_ALL);
        intent.setPackage(UPDATE_REQUEST_RECEIVER_PACKAGE);
        intent.putExtra(EXTRA_PROVIDER_COMPONENT, providerComponent);
        intent.putExtra(EXTRA_PENDING_INTENT, authPendingIntent);
        return intent;
    }

    static void requestUpdateAll(Context context) {
        if (context == null) {
            return;
        }
        try {
            context.sendBroadcast(buildUpdateAllIntent(context));
        } catch (RuntimeException e) {
            Log.w(TAG, "Complication update broadcast failed: " + e.getMessage());
        }
    }
}
