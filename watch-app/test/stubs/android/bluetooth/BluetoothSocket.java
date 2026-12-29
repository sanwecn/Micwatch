package android.bluetooth;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.Closeable;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.concurrent.atomic.AtomicBoolean;

public class BluetoothSocket implements Closeable {
    public final AtomicBoolean closed = new AtomicBoolean(false);
    private final InputStream in = new ByteArrayInputStream(new byte[0]);
    private final OutputStream out = new ByteArrayOutputStream();

    public InputStream getInputStream() throws IOException {
        return in;
    }

    public OutputStream getOutputStream() throws IOException {
        return out;
    }

    @Override
    public void close() throws IOException {
        closed.set(true);
    }
}
