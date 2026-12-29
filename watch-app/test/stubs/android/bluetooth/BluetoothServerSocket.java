package android.bluetooth;

import java.io.Closeable;
import java.io.IOException;

public final class BluetoothServerSocket implements Closeable {
    public BluetoothSocket accept() throws IOException {
        throw new IOException("Bluetooth stub");
    }

    @Override
    public void close() throws IOException {}
}
