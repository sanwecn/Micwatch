package android.app;

import android.content.Context;
import android.content.Intent;
import android.os.Parcel;
import android.os.Parcelable;

public class PendingIntent implements Parcelable {
    public static final int FLAG_UPDATE_CURRENT = 0x08000000;

    public final Context context;
    public final int requestCode;
    public final Intent intent;
    public final int flags;
    public final boolean isService;
    public final boolean isForegroundService;

    private PendingIntent(Context context, int requestCode, Intent intent, int flags,
                          boolean isService, boolean isForegroundService) {
        this.context = context;
        this.requestCode = requestCode;
        this.intent = intent;
        this.flags = flags;
        this.isService = isService;
        this.isForegroundService = isForegroundService;
    }

    public static PendingIntent getActivity(Context context, int requestCode, Intent intent, int flags) {
        return new PendingIntent(context, requestCode, intent, flags, false, false);
    }

    public static PendingIntent getService(Context context, int requestCode, Intent intent, int flags) {
        return new PendingIntent(context, requestCode, intent, flags, true, false);
    }

    public static PendingIntent getForegroundService(Context context, int requestCode, Intent intent, int flags) {
        return new PendingIntent(context, requestCode, intent, flags, true, true);
    }

    @Override
    public int describeContents() {
        return 0;
    }

    @Override
    public void writeToParcel(Parcel dest, int flags) {
        dest.writeInt(requestCode);
    }
}
