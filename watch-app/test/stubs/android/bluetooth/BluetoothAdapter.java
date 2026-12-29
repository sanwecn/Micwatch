package android.bluetooth;

import java.io.IOException;
import java.util.UUID;

public class BluetoothAdapter {
    public static BluetoothAdapter getDefaultAdapter() {
        return null;
    }

    public boolean isEnabled() {
        return false;
    }

    public BluetoothServerSocket listenUsingRfcommWithServiceRecord(String name, UUID uuid) throws IOException {
        throw new IOException("Bluetooth stub");
    }
}
