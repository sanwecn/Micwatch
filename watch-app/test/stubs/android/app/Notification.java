package android.app;

import android.content.Context;
import android.graphics.drawable.Icon;

import java.util.ArrayList;
import java.util.List;

public class Notification {
    public String channelId;
    public CharSequence contentTitle;
    public CharSequence contentText;
    public int smallIcon;
    public PendingIntent contentIntent;
    public boolean ongoing;
    public boolean onlyAlertOnce;
    public boolean autoCancel;
    public final List<Action> actions = new ArrayList<>();

    public static class Action {
        private final Icon icon;
        public final CharSequence title;
        public final PendingIntent actionIntent;

        public Action(Icon icon, CharSequence title, PendingIntent intent) {
            this.icon = icon;
            this.title = title;
            this.actionIntent = intent;
        }

        public Icon getIcon() {
            return icon;
        }

        public static class Builder {
            private final Icon icon;
            private final CharSequence title;
            private final PendingIntent intent;

            public Builder(Icon icon, CharSequence title, PendingIntent intent) {
                this.icon = icon;
                this.title = title;
                this.intent = intent;
            }

            public Action build() {
                return new Action(icon, title, intent);
            }
        }
    }

    public static class Builder {
        private final Notification notification = new Notification();

        public Builder(Context context, String channelId) {
            notification.channelId = channelId;
        }

        public Builder setContentTitle(CharSequence title) {
            notification.contentTitle = title;
            return this;
        }

        public Builder setContentText(CharSequence text) {
            notification.contentText = text;
            return this;
        }

        public Builder setSmallIcon(int icon) {
            notification.smallIcon = icon;
            return this;
        }

        public Builder setContentIntent(PendingIntent intent) {
            notification.contentIntent = intent;
            return this;
        }

        public Builder setOngoing(boolean ongoing) {
            notification.ongoing = ongoing;
            return this;
        }

        public Builder setOnlyAlertOnce(boolean onlyAlertOnce) {
            notification.onlyAlertOnce = onlyAlertOnce;
            return this;
        }

        public Builder setAutoCancel(boolean autoCancel) {
            notification.autoCancel = autoCancel;
            return this;
        }

        public Builder addAction(Action action) {
            if (action != null) {
                notification.actions.add(action);
            }
            return this;
        }

        public Notification build() {
            return notification;
        }
    }
}
