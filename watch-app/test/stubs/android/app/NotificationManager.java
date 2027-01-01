package android.app;

import java.util.ArrayList;
import java.util.List;

public class NotificationManager {
    public static final int IMPORTANCE_LOW = 2;
    public static final int IMPORTANCE_HIGH = 4;

    public final List<NotificationChannel> createdChannels = new ArrayList<>();
    public final List<Integer> postedIds = new ArrayList<>();
    public final List<Notification> postedNotifications = new ArrayList<>();
    public final List<Thread> notifyThreads = new ArrayList<>();
    public RuntimeException notifyException = null;

    public synchronized void createNotificationChannel(NotificationChannel channel) {
        if (channel != null) {
            createdChannels.add(channel);
        }
    }

    public synchronized void notify(int id, Notification notification) {
        if (notifyException != null) {
            throw notifyException;
        }
        postedIds.add(id);
        postedNotifications.add(notification);
        notifyThreads.add(Thread.currentThread());
    }

    public synchronized int getNotifyCount() {
        return postedNotifications.size();
    }

    public synchronized Notification getLastNotification() {
        if (postedNotifications.isEmpty()) {
            return null;
        }
        return postedNotifications.get(postedNotifications.size() - 1);
    }

    public synchronized int getLastId() {
        if (postedIds.isEmpty()) {
            return -1;
        }
        return postedIds.get(postedIds.size() - 1);
    }

    public synchronized Thread getLastNotifyThread() {
        if (notifyThreads.isEmpty()) {
            return null;
        }
        return notifyThreads.get(notifyThreads.size() - 1);
    }

    public synchronized void clear() {
        postedIds.clear();
        postedNotifications.clear();
        notifyThreads.clear();
    }
}
