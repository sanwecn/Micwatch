package android.content;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

public abstract class Context {
    public final List<BroadcastReceiver> registeredReceivers = new ArrayList<>();
    public final AtomicInteger registerReceiverCalls = new AtomicInteger(0);
    public final AtomicInteger unregisterReceiverCalls = new AtomicInteger(0);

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
