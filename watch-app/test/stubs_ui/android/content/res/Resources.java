package android.content.res;

import android.util.DisplayMetrics;

public class Resources {
    private final DisplayMetrics dm = new DisplayMetrics();
    private final Configuration config = new Configuration();

    public DisplayMetrics getDisplayMetrics() {
        return dm;
    }

    public Configuration getConfiguration() {
        return config;
    }
}
