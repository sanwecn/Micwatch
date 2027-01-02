package android.os;

public final class SystemClock {
    private static volatile long fakeElapsedMs = -1L;

    public static long uptimeMillis() {
        return System.nanoTime() / 1_000_000L;
    }

    public static long elapsedRealtime() {
        long fake = fakeElapsedMs;
        return fake >= 0L ? fake : (System.nanoTime() / 1_000_000L);
    }

    public static void setElapsedRealtimeForTest(long ms) {
        fakeElapsedMs = ms;
    }

    public static void advanceBy(long deltaMs) {
        long cur = elapsedRealtime();
        fakeElapsedMs = cur + deltaMs;
    }

    public static void resetToSystemClock() {
        fakeElapsedMs = -1L;
    }
}
