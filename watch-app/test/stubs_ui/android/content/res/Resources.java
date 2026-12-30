package android.content.res;

import android.util.DisplayMetrics;

public class Resources {
    private final DisplayMetrics dm = new DisplayMetrics();
    private final Configuration config = new Configuration();
    public int getDisplayMetricsCount = 0;

    public DisplayMetrics getDisplayMetrics() {
        getDisplayMetricsCount++;
        return dm;
    }

    public Configuration getConfiguration() {
        return config;
    }
}
