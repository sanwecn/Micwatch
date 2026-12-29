package android.bluetooth;

import java.io.IOException;
import java.util.UUID;

public class BluetoothAdapter {
    public static final String ACTION_STATE_CHANGED = "android.bluetooth.adapter.action.STATE_CHANGED";
    public static final String EXTRA_STATE = "android.bluetooth.adapter.extra.STATE";
    public static final int STATE_OFF = 10;
    public static final int STATE_ON = 12;
    public static final int ERROR = Integer.MIN_VALUE;

    public boolean enabled = false;

    public static BluetoothAdapter getDefaultAdapter() {
        return null;
    }

    public boolean isEnabled() {
        return enabled;
    }

    public BluetoothServerSocket listenUsingRfcommWithServiceRecord(String name, UUID uuid) throws IOException {
        throw new IOException("Bluetooth stub");
    }
}
