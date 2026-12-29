package android.content;

public class IntentFilter {
    public final String action;

    public IntentFilter() {
        this.action = null;
    }

    public IntentFilter(String action) {
        this.action = action;
    }
}
