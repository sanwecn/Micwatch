package android.bluetooth;

import java.io.Closeable;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

public final class BluetoothSocket implements Closeable {
    public InputStream getInputStream() throws IOException {
        throw new IOException("Bluetooth stub");
    }

    public OutputStream getOutputStream() throws IOException {
        throw new IOException("Bluetooth stub");
    }

    @Override
    public void close() throws IOException {}
}
