package android.content;

import java.util.HashMap;
import java.util.Map;

/**
 * Minimal JVM test stub for android.content.Intent.
 */
public class Intent {
    public static final String ACTION_BATTERY_CHANGED = "android.intent.action.BATTERY_CHANGED";

    private final Map<String, Integer> intExtras = new HashMap<>();
    private String action;
    public Class<?> componentClass;

    public Intent() {}

    public Intent(String action) {
        this.action = action;
    }

    public Intent(Context packageContext, Class<?> cls) {
        this.componentClass = cls;
    }

    public Intent setAction(String action) {
        this.action = action;
        return this;
    }

    public String getAction() {
        return action;
    }

    public Intent putExtra(String name, int value) {
        intExtras.put(name, value);
        return this;
    }

    public int getIntExtra(String name, int defaultValue) {
        Integer value = intExtras.get(name);
        return value != null ? value : defaultValue;
    }
}
