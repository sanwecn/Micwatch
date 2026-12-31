package android.content;

import android.os.Parcelable;

import java.util.HashMap;
import java.util.Map;

/**
 * Minimal JVM test stub for android.content.Intent.
 */
public class Intent {
    public static final String ACTION_BATTERY_CHANGED = "android.intent.action.BATTERY_CHANGED";
    public static final int FLAG_ACTIVITY_NEW_TASK = 0x10000000;

    private final Map<String, Integer> intExtras = new HashMap<>();
    private final Map<String, String> stringExtras = new HashMap<>();
    private final Map<String, Parcelable> parcelableExtras = new HashMap<>();
    private String action;
    private String targetPackage;
    private int flags;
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

    public Intent setPackage(String packageName) {
        this.targetPackage = packageName;
        return this;
    }

    public String getPackage() {
        return targetPackage;
    }

    public Intent addFlags(int flags) {
        this.flags |= flags;
        return this;
    }

    public int getFlags() {
        return flags;
    }

    public Intent putExtra(String name, int value) {
        intExtras.put(name, value);
        return this;
    }

    public int getIntExtra(String name, int defaultValue) {
        Integer value = intExtras.get(name);
        return value != null ? value : defaultValue;
    }

    public Intent putExtra(String name, String value) {
        stringExtras.put(name, value);
        return this;
    }

    public String getStringExtra(String name) {
        return stringExtras.get(name);
    }

    public Intent putExtra(String name, Parcelable value) {
        parcelableExtras.put(name, value);
        return this;
    }

    @SuppressWarnings("unchecked")
    public <T extends Parcelable> T getParcelableExtra(String name) {
        return (T) parcelableExtras.get(name);
    }
}
