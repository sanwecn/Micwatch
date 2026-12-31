package android.os;

import java.util.ArrayList;
import java.util.List;

public final class Parcel {
    private final List<Object> items = new ArrayList<>();
    private int readPos = 0;

    private Parcel() {}

    public static Parcel obtain() {
        return new Parcel();
    }

    public void recycle() {
        items.clear();
        readPos = 0;
    }

    public void setDataPosition(int pos) {
        readPos = pos;
    }

    public void writeInterfaceToken(String interfaceName) {
        items.add(interfaceName);
    }

    public void enforceInterface(String interfaceName) {
        String actual = readString();
        if (interfaceName == null || !interfaceName.equals(actual)) {
            throw new SecurityException("Expected interface " + interfaceName + " but got " + actual);
        }
    }

    public void writeInt(int val) {
        items.add(Integer.valueOf(val));
    }

    public int readInt() {
        return ((Integer) items.get(readPos++)).intValue();
    }

    public void writeString(String val) {
        items.add(val);
    }

    public String readString() {
        return (String) items.get(readPos++);
    }

    public void writeStrongBinder(IBinder val) {
        items.add(val);
    }

    public IBinder readStrongBinder() {
        return (IBinder) items.get(readPos++);
    }

    public void writeBundle(Bundle val) {
        items.add(val);
    }

    public Bundle readBundle(ClassLoader loader) {
        return (Bundle) items.get(readPos++);
    }

    public void writeNoException() {
        items.add(Integer.valueOf(0));
    }

    public void readException() {
        int code = readInt();
        if (code != 0) {
            throw new RuntimeException("Parcel exception code=" + code);
        }
    }
}
