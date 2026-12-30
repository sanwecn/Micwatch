package android.app;

import android.content.Context;
import android.content.Intent;

public class PendingIntent {
    public static final int FLAG_UPDATE_CURRENT = 0x08000000;

    public final Context context;
    public final int requestCode;
    public final Intent intent;
    public final int flags;
    public final boolean isService;

    private PendingIntent(Context context, int requestCode, Intent intent, int flags, boolean isService) {
        this.context = context;
        this.requestCode = requestCode;
        this.intent = intent;
        this.flags = flags;
        this.isService = isService;
    }

    public static PendingIntent getActivity(Context context, int requestCode, Intent intent, int flags) {
        return new PendingIntent(context, requestCode, intent, flags, false);
    }

    public static PendingIntent getService(Context context, int requestCode, Intent intent, int flags) {
        return new PendingIntent(context, requestCode, intent, flags, true);
    }
}
