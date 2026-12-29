package android.bluetooth;

import java.io.IOException;
import java.util.UUID;

public class BluetoothAdapter {
    private static volatile BluetoothAdapter testAdapter;

    private volatile boolean enabled = true;
    private volatile BluetoothServerSocket nextServerSocket;

    public static void setTestAdapter(BluetoothAdapter adapter) {
        testAdapter = adapter;
    }

    public static BluetoothAdapter getDefaultAdapter() {
        return testAdapter;
    }

    public void setEnabledForTest(boolean enabled) {
        this.enabled = enabled;
    }

    public void setNextServerSocketForTest(BluetoothServerSocket serverSocket) {
        this.nextServerSocket = serverSocket;
    }

    public boolean isEnabled() {
        return enabled;
    }

    public BluetoothServerSocket listenUsingRfcommWithServiceRecord(String name, UUID uuid) throws IOException {
        if (!enabled) {
            throw new IOException("Bluetooth disabled");
        }
        BluetoothServerSocket server = nextServerSocket;
        if (server == null) {
            throw new IOException("No test BluetoothServerSocket configured");
        }
        return server;
    }
}
