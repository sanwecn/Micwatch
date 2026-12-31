package android.content;

import android.content.pm.PackageManager;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

public abstract class Context {
    public static final int MODE_PRIVATE = 0;
    public static final String AUDIO_SERVICE = "audio";
    public static final String POWER_SERVICE = "power";
    public static final String WIFI_SERVICE = "wifi";
    public static final String SENSOR_SERVICE = "sensor";

    private final java.util.Map<String, SharedPreferences> sharedPrefs = new java.util.HashMap<>();

    public final List<BroadcastReceiver> registeredReceivers = new ArrayList<>();
    public final AtomicInteger registerReceiverCalls = new AtomicInteger(0);
    public final AtomicInteger unregisterReceiverCalls = new AtomicInteger(0);
    public final List<Intent> sentBroadcasts = Collections.synchronizedList(new ArrayList<Intent>());
    public final List<Intent> startedActivities = Collections.synchronizedList(new ArrayList<Intent>());

    public String getPackageName() {
        return "com.nomi.watchmic";
    }

    public int checkSelfPermission(String permission) {
        return PackageManager.PERMISSION_GRANTED;
    }

    public void sendBroadcast(Intent intent) {
        if (intent != null) {
            sentBroadcasts.add(intent);
        }
    }

    public void startActivity(Intent intent) {
        if (intent != null) {
            startedActivities.add(intent);
        }
    }

    public synchronized SharedPreferences getSharedPreferences(String name, int mode) {
        SharedPreferences prefs = sharedPrefs.get(name);
        if (prefs == null) {
            prefs = new SharedPreferences.InMemory();
            sharedPrefs.put(name, prefs);
        }
        return prefs;
    }

    public java.io.File getFilesDir() {
        return null;
    }

    public Object getSystemService(String name) {
        return null;
    }

    public <T> T getSystemService(Class<T> serviceClass) {
        return null;
    }

    public Context getApplicationContext() {
        return this;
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
