package android.content;

import java.util.HashMap;
import java.util.Map;

/**
 * Minimal JVM test stub for android.content.Intent.
 */
public class Intent {
    public static final String ACTION_BATTERY_CHANGED = "android.intent.action.BATTERY_CHANGED";

    private final Map<String, Integer> intExtras = new HashMap<>();

    public Intent() {}

    public Intent(String action) {}

    public Intent(Context packageContext, Class<?> cls) {}

    public Intent putExtra(String name, int value) {
        intExtras.put(name, value);
        return this;
    }

    public int getIntExtra(String name, int defaultValue) {
        Integer value = intExtras.get(name);
        return value != null ? value : defaultValue;
    }
}
