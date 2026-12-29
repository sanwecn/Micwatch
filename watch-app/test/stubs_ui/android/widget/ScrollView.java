package android.widget;

import android.content.Context;

public class ScrollView extends FrameLayout {
    public int lastSmoothScrollY = 0;

    public ScrollView(Context context) {
        super(context);
    }

    public void setFillViewport(boolean fillViewport) {}
    public void setVerticalScrollBarEnabled(boolean enabled) {}
    public void smoothScrollTo(int x, int y) {
        this.lastSmoothScrollY = y;
    }
}
