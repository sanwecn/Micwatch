package android.os;

import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

public class PowerManager {
    public static final int PARTIAL_WAKE_LOCK = 1;

    public WakeLock newWakeLock(int levelAndFlags, String tag) {
        return new WakeLock();
    }

    public WakeLock createTestWakeLock() {
        return new WakeLock();
    }

    public class WakeLock {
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
