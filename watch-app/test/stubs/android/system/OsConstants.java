package android.system;

public final class OsConstants {
    public static final int POLLIN = 0x0001;
    public static final int POLLERR = 0x0008;
    public static final int POLLHUP = 0x0010;
    public static final int POLLNVAL = 0x0020;
    public static final int SHUT_RDWR = 2;
    public static final int EINTR = 4;

    private OsConstants() {}
}
