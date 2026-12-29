package android.system;

import java.io.FileDescriptor;

public final class StructPollfd {
    public FileDescriptor fd;
    public short events;
    public short revents;
    public Object userData;
}
