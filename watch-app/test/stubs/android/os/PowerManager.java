package android.os;

import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

public class PowerManager {
    public static final int PARTIAL_WAKE_LOCK = 1;
    public volatile boolean interactive = true;

    public boolean isInteractive() {
        return interactive;
    }

    public WakeLock newWakeLock(int levelAndFlags, String tag) {
        return new WakeLock();
    }

    public WakeLock createTestWakeLock() {
        return new WakeLock();
    }

    public class WakeLock {
        private final AtomicBoolean held = new AtomicBoolean(false);
        public final AtomicInteger acquireCalls = new AtomicInteger(0);
        public final AtomicInteger releaseCalls = new AtomicInteger(0);
        public volatile long lastAcquireTimeoutMs = -1L;
        public volatile boolean referenceCounted = true;
        public volatile Runnable onAcquireHook;

        public void setReferenceCounted(boolean value) {
            referenceCounted = value;
        }

        public void acquire() {
            Runnable hook = onAcquireHook;
            if (hook != null) {
                hook.run();
            }
            held.set(true);
            acquireCalls.incrementAndGet();
            lastAcquireTimeoutMs = -1L;
        }

        public void acquire(long timeout) {
            Runnable hook = onAcquireHook;
            if (hook != null) {
                hook.run();
            }
            held.set(true);
            acquireCalls.incrementAndGet();
            lastAcquireTimeoutMs = timeout;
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
