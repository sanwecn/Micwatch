package android.app;

import android.content.Context;

import java.util.concurrent.atomic.AtomicInteger;

public abstract class Service extends Context {
    public static final int STOP_FOREGROUND_REMOVE = 1;

    public final AtomicInteger stopForegroundCalls = new AtomicInteger(0);
    public final AtomicInteger onDestroyCalls = new AtomicInteger(0);
    public final AtomicInteger startForegroundCalls = new AtomicInteger(0);

    public void onCreate() {}

    public void onDestroy() {
        onDestroyCalls.incrementAndGet();
    }

    public final void stopForeground(boolean removeNotification) {
        stopForegroundCalls.incrementAndGet();
    }

    public final void stopForeground(int flags) {
        stopForegroundCalls.incrementAndGet();
    }

    public final void startForeground(int id, Notification notification) {
        startForegroundCalls.incrementAndGet();
    }
}
