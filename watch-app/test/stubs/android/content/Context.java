package android.content;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

public abstract class Context {
    public static final String AUDIO_SERVICE = "audio";
    public static final String POWER_SERVICE = "power";
    public static final String WIFI_SERVICE = "wifi";

    public final List<BroadcastReceiver> registeredReceivers = new ArrayList<>();
    public final AtomicInteger registerReceiverCalls = new AtomicInteger(0);
    public final AtomicInteger unregisterReceiverCalls = new AtomicInteger(0);

    public Object getSystemService(String name) {
        return null;
    }

    public <T> T getSystemService(Class<T> serviceClass) {
        return null;
    }

    public Context getApplicationContext() {
        return this;
    }

    public java.io.File getFilesDir() {
        return null;
    }

    public Intent registerReceiver(BroadcastReceiver receiver, IntentFilter filter) {
        registerReceiverCalls.incrementAndGet();
        if (receiver != null) {
            registeredReceivers.add(receiver);
        }
        return null;
    }

    public void unregisterReceiver(BroadcastReceiver receiver) {
        unregisterReceiverCalls.incrementAndGet();
        registeredReceivers.remove(receiver);
    }
}
