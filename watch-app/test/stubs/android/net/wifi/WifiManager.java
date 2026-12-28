package android.net.wifi;

import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

public class WifiManager {
    public WifiLock createTestWifiLock() {
        return new WifiLock();
    }

    public class WifiLock {
        private final AtomicBoolean held = new AtomicBoolean(false);
        public final AtomicInteger releaseCalls = new AtomicInteger(0);

        public void acquire() {
            held.set(true);
        }

        public void release() {
            held.set(false);
            releaseCalls.incrementAndGet();
        }

        public boolean isHeld() {
            return held.get();
        }
    }
}
