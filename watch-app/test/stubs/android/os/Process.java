package android.os;

public class Process {
    public static final int THREAD_PRIORITY_DEFAULT = 0;
    public static final int THREAD_PRIORITY_URGENT_AUDIO = -19;

    public static void setThreadPriority(int priority) {
        // no-op in JVM tests
    }
}
