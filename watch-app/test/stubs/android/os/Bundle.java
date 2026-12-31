package android.os;

import java.util.HashMap;
import java.util.Map;

public final class Bundle {
    private final Map<String, Object> map = new HashMap<>();

    public void putCharSequence(String key, CharSequence value) {
        map.put(key, value);
    }

    public CharSequence getCharSequence(String key) {
        Object v = map.get(key);
        return (v instanceof CharSequence) ? (CharSequence) v : null;
    }

    public void putInt(String key, int value) {
        map.put(key, value);
    }

    public int getInt(String key, int defaultValue) {
        Object v = map.get(key);
        return (v instanceof Integer) ? ((Integer) v).intValue() : defaultValue;
    }

    public void putParcelable(String key, Parcelable value) {
        map.put(key, value);
    }

    @SuppressWarnings("unchecked")
    public <T extends Parcelable> T getParcelable(String key) {
        return (T) map.get(key);
    }

    public void remove(String key) {
        map.remove(key);
    }
}
