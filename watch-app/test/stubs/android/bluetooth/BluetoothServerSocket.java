package android.bluetooth;

import android.os.SystemClock;

import java.io.Closeable;
import java.io.IOException;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

public class BluetoothServerSocket implements Closeable {
    public final AtomicInteger acceptWithTimeoutCalls = new AtomicInteger(0);
    public final AtomicInteger acceptWithoutTimeoutCalls = new AtomicInteger(0);
    public final AtomicInteger lastAcceptTimeoutMs = new AtomicInteger(-1);
    public final AtomicBoolean closed = new AtomicBoolean(false);
    public volatile Runnable onAcceptTimeoutHook;

    public BluetoothSocket accept() throws IOException {
        acceptWithoutTimeoutCalls.incrementAndGet();
        throw new IOException("Unbounded accept() should not be used");
    }

    public BluetoothSocket accept(int timeout) throws IOException {
        acceptWithTimeoutCalls.incrementAndGet();
        lastAcceptTimeoutMs.set(timeout);
        if (closed.get()) {
            throw new IOException("Socket closed");
        }
        Runnable hook = onAcceptTimeoutHook;
        if (hook != null) {
            hook.run();
        } else {
            SystemClock.advanceBy(timeout);
        }
        throw new IOException("Try again");
    }

    @Override
    public void close() throws IOException {
        closed.set(true);
    }
}
