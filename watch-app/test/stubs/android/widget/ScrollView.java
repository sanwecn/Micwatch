package android.widget;

import android.content.Context;

public class ScrollView extends FrameLayout {
    public int lastSmoothScrollY = 0;
    private int scrollY = 0;

    public ScrollView(Context context) {
        super(context);
    }

    public void setFillViewport(boolean fillViewport) {}
    public void setVerticalScrollBarEnabled(boolean enabled) {}
    public int getScrollY() {
        return scrollY;
    }
    public void smoothScrollTo(int x, int y) {
        this.lastSmoothScrollY = y;
        int clamped = Math.max(0, y);
        if (getChildCount() > 0 && getHeight() > 0) {
            int viewportH = Math.max(0, getHeight() - getPaddingTop() - getPaddingBottom());
            int maxScroll = Math.max(0, getChildAt(0).getHeight() - viewportH);
            if (clamped > maxScroll) {
                clamped = maxScroll;
            }
        }
        this.scrollY = clamped;
    }
}
