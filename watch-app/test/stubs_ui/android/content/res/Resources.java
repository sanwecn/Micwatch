package android.content.res;

import android.util.DisplayMetrics;

public class Resources {
    private final DisplayMetrics dm = new DisplayMetrics();

    public DisplayMetrics getDisplayMetrics() {
        return dm;
    }
}
