package android.net;

import java.io.FileDescriptor;
import java.io.IOException;
import java.util.concurrent.BlockingQueue;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * Minimal Android API 28 LocalServerSocket stub for standalone JVM tests.
 * Intentionally does NOT implement java.io.Closeable to match android-28 android.jar.
 */
public class LocalServerSocket {
    private static final LocalSocket CLOSE_SENTINEL = new LocalSocket();

    public final String name;
    public final AtomicBoolean closed = new AtomicBoolean(false);
    private final BlockingQueue<LocalSocket> pendingClients = new LinkedBlockingQueue<>();

    public LocalServerSocket(String name) throws IOException {
        if (name == null || name.isEmpty()) {
            throw new IOException("Invalid LocalServerSocket name");
        }
        this.name = name;
    }

    public FileDescriptor getFileDescriptor() {
        return null;
    }

    public void enqueueClientForTest(LocalSocket client) {
        if (client != null) {
            pendingClients.offer(client);
        }
    }

    public LocalSocket accept() throws IOException {
        if (closed.get()) {
            throw new IOException("LocalServerSocket closed");
        }
        try {
            LocalSocket next = pendingClients.take();
            if (next == CLOSE_SENTINEL || closed.get()) {
                throw new IOException("LocalServerSocket closed");
            }
            return next;
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            throw new IOException("LocalServerSocket accept interrupted", e);
        }
    }

    public void close() throws IOException {
        if (closed.compareAndSet(false, true)) {
            pendingClients.offer(CLOSE_SENTINEL);
        }
    }
}
