package android.system;

import java.io.FileDescriptor;

public final class Os {
    private Os() {}

    public static int poll(StructPollfd[] fds, int timeoutMs) throws ErrnoException {
        return 1;
    }

    public static void shutdown(FileDescriptor fd, int how) throws ErrnoException {}
}
