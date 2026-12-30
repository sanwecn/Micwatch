package android.app;

import android.content.Context;
import android.content.Intent;
import android.os.IBinder;

import java.util.concurrent.atomic.AtomicInteger;

public abstract class Service extends Context {
    public static final int START_STICKY = 1;
    public static final int START_NOT_STICKY = 2;
    public static final int STOP_FOREGROUND_REMOVE = 1;

    public final AtomicInteger stopForegroundCalls = new AtomicInteger(0);
    public final AtomicInteger onDestroyCalls = new AtomicInteger(0);
    public final AtomicInteger startForegroundCalls = new AtomicInteger(0);
    public final AtomicInteger stopSelfCalls = new AtomicInteger(0);
    public volatile int lastStartForegroundId = -1;
    public volatile Notification lastStartForegroundNotification;
    public volatile int lastStopSelfStartId = -1;

    public void onCreate() {}

    public abstract IBinder onBind(Intent intent);

    public int onStartCommand(Intent intent, int flags, int startId) {
        return START_STICKY;
    }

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
        lastStartForegroundId = id;
        lastStartForegroundNotification = notification;
        startForegroundCalls.incrementAndGet();
    }

    public final void stopSelf() {
        lastStopSelfStartId = -1;
        stopSelfCalls.incrementAndGet();
    }

    public final void stopSelf(int startId) {
        lastStopSelfStartId = startId;
        stopSelfCalls.incrementAndGet();
    }
}
