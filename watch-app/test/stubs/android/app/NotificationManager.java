package android.app;

import java.util.ArrayList;
import java.util.List;

public class NotificationManager {
    public static final int IMPORTANCE_LOW = 2;

    public final List<Integer> postedIds = new ArrayList<>();
    public final List<Notification> postedNotifications = new ArrayList<>();

    public void createNotificationChannel(NotificationChannel channel) {}

    public synchronized void notify(int id, Notification notification) {
        postedIds.add(id);
        postedNotifications.add(notification);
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

    public synchronized void clear() {
        postedIds.clear();
        postedNotifications.clear();
    }
}
