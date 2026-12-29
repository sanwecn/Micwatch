package android.bluetooth;

import java.io.IOException;
import java.util.UUID;

public class BluetoothAdapter {
    public static final String ACTION_STATE_CHANGED = "android.bluetooth.adapter.action.STATE_CHANGED";
    public static final String EXTRA_STATE = "android.bluetooth.adapter.extra.STATE";
    public static final int STATE_OFF = 10;
    public static final int STATE_ON = 12;
    public static final int ERROR = Integer.MIN_VALUE;

    private static volatile BluetoothAdapter testAdapter;

    public volatile boolean enabled = false;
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
